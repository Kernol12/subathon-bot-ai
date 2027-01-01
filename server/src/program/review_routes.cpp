// SPDX-License-Identifier: GPL-3.0-or-later
#include "review_routes.hpp"

#include "review_bounds.hpp"
#include <algorithm>
#include <limits>
#include <sodium.h>

namespace subathon::server::program::review {
namespace {
using namespace auth_body;
using View = std::string_view;
constexpr auto wrong = BodyCause::invalid_primitive;
constexpr std::size_t most = 9, optional = 3, longest = 512;

std::span<const MemberRule> members(Route route) {
    static constexpr MemberRule cid{"contribution_id", 1024, longest},
        receipt{"receipt_id", 1024, longest}, intent{"intent", 1024, longest},
        operation{"operation_id", 1024, longest}, unit{"unit", 1024, longest},
        revision{"expected_revision", 1024, longest},
        reason{"reason", 4096, longest}, // Every valid reason fits, however it is escaped.
        amount{"amount", 1024, longest}, currency{"currency", 1024, longest},
        position{"position", 1024, longest}, policy{"policy", 1024, longest},
        // The optional members, always last and in this order.
        settle{"settle", 1024, longest}, forward{"manual_rate", 1024, longest},
        inverse{"manual_inverse_rate", 1024, longest};
    static constexpr MemberRule list[]{{"after_receipt_id", 1024, longest},
                                       {"stopped_after_receipt_id", 1024, longest}},
        preview[]{cid, receipt, intent, settle, forward, inverse},
        decision[]{cid, receipt, intent, operation, revision, reason, settle, forward, inverse},
        resume[]{cid, receipt, unit, operation}, refund_preview[]{cid, receipt, amount, currency},
        refund[]{cid, receipt, amount, currency, position, operation, revision, reason, policy},
        history[]{cid, receipt, position};
    static constexpr std::span<const MemberRule> all[]{
        list,           preview, decision, resume, std::span(list).first<1>(),
        refund_preview, refund,  history};
    return all[std::size_t(route)];
}

// At most `largest`, which is the signed limit for a position.
constexpr auto position_limit = std::uint64_t(std::numeric_limits<std::int64_t>::max());
std::optional<std::uint64_t>
number(View text, std::uint64_t largest = std::numeric_limits<std::uint64_t>::max()) {
    std::uint64_t value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() ||
        (text[0] == '0' && text.size() != 1) || value > largest)
        return {};
    return value;
}
// The decoded bytes in `room`, or an empty view, which is never a valid value.
View unhex(View text, std::span<unsigned char> room) {
    std::size_t size = 0;
    if (text.size() % 2 || text.find_first_not_of("0123456789abcdef") != View::npos ||
        sodium_hex2bin(room.data(), room.size(), text.data(), text.size(), nullptr, &size, nullptr))
        return {};
    return {reinterpret_cast<const char *>(room.data()), size};
}

// Behind the string that starts at `at` in scanned JSON.
std::size_t behind(View text, std::size_t at) {
    for (++at; text[at] != '"'; ++at)
        at += text[at] == '\\';
    return at + 1;
}
// The names in a scanned array: at least one, each once and in this order.
bool choices(std::span<const std::byte> list, credit::Settle &out) {
    const View text{reinterpret_cast<const char *>(list.data()), list.size()};
    std::size_t at = 1;
    const auto skip = [&] {
        while (View(" \t\r\n,").find(text[at]) != View::npos)
            ++at;
    };
    const auto take = [&](View name) {
        skip();
        if (text[at] != '"')
            return false;
        const auto end = behind(text, at);
        char room[longest];
        const auto decoded = std::span(room).first(name.size());
        if (!decode_string(list.subspan(at, end - at), std::as_writable_bytes(decoded)) ||
            View(room, name.size()) != name)
            return false;
        at = end;
        return true;
    };
    out.paused = take("paused");
    out.completion = take("accept_labelled_completion");
    out.rate = take("use_recorded_rate");
    skip();
    return at + 1 == text.size() && out != credit::Settle{};
}

// Allocates only for `out`. `pair` gets the IDs of a request that has them.
std::optional<BodyCause> read(Route route, std::span<const std::byte> body, Request *out,
                              credit::Selector *pair = nullptr) {
    const auto rules = members(route);
    MemberSlot slots[most];
    RootShape root;
    if (auto cause = scan_body(body, rules, std::span(slots).first(rules.size()), root))
        return cause;
    const bool accepts = route == Route::preview || route == Route::decision;
    const bool credited = route == Route::credited;      // Only the ordinary mark.
    const bool lists = route == Route::list || credited; // One of the members.
    const auto required = lists ? 0 : rules.size() - (accepts ? optional : 0);
    const auto extra = std::span(slots).first(rules.size()).subspan(required);
    const auto given = std::size_t(std::ranges::count(extra, true, &MemberSlot::present));
    if (!root.object || root.members != required + given)
        return wrong;
    char text[most][longest];
    View value[most];
    const auto decode_slot = [&](std::size_t i) {
        const auto &slot = slots[i];
        if (!slot.present || slot.kind != ValueKind::string ||
            !decode_string(body.subspan(slot.token_at, slot.token_size),
                           std::as_writable_bytes(std::span(text[i]).first(slot.decoded_size))))
            return false;
        value[i] = {text[i], slot.decoded_size};
        return true;
    };
    if (lists) {
        if (given != 1)
            return wrong;
        const bool stopped = !slots[0].present;
        std::optional<std::uint64_t> after; // Null is the first page.
        if (slots[stopped].kind != ValueKind::null) {
            if (decode_slot(stopped))
                after = number(value[stopped]);
            if (!after || !*after)
                return wrong;
        }
        if (out && credited)
            *out = CreditedRequest{after};
        else if (out)
            *out = ListRequest{after, stopped};
        return {};
    }
    for (std::size_t i = 0; i < required; ++i)
        if (!decode_slot(i))
            return wrong;
    const auto first = number(value[0]);
    const auto receipt = number(value[1]);
    if (!first || !receipt || !*receipt)
        return wrong;
    const credit::Selector subject{{*first}, {*receipt}};
    if (pair)
        *pair = subject;
    unsigned char room[longest / 2];
    if (route == Route::resume) {
        const auto id = unhex(value[3], room);
        if (!numbered(value[2]) || !operation(id))
            return wrong;
        if (out)
            *out = ResumeRequest{subject, std::string(value[2]), std::string(id)};
        return {};
    }
    if (route == Route::history) {
        const auto at = number(value[2], position_limit);
        if (!at)
            return wrong;
        if (out)
            *out = RefundHistoryRequest{subject, std::int64_t(*at)};
        return {};
    }
    if (route == Route::refund_preview || route == Route::refund) {
        const auto letter = [](char c) { return c >= 'A' && c <= 'Z'; };
        // A rate has the syntax and the bounds of every positive amount.
        if (!rated(value[2]) || value[3].size() != 3 || !std::ranges::all_of(value[3], letter))
            return wrong;
        RefundPreviewRequest asked{subject, {}};
        if (out)
            asked.money = {std::string(value[2]), std::string(value[3])};
        if (route == Route::refund_preview) {
            if (out)
                *out = std::move(asked);
            return {};
        }
        const auto at = number(value[4], position_limit);
        const auto id = unhex(value[5], room);
        credit::Basis revision;
        const bool stop = value[8] == "stop_at_zero";
        if (!at || !operation(id) || unhex(value[6], revision).size() != revision.size() ||
            !reasoned(value[7]) || (!stop && value[8] != "carry_time_debt"))
            return wrong;
        using enum core::RefundDeficitPolicy;
        if (out)
            *out = RefundRecordRequest{std::move(asked),      std::int64_t(*at),
                                       std::string(id),       revision,
                                       std::string(value[7]), stop ? StopAtZero : CarryTimeDebt};
        return {};
    }
    if (value[2] != "accept" && value[2] != "reject")
        return wrong;
    const auto intent = value[2] == "accept" ? credit::Intent::accept : credit::Intent::reject;
    if (given && intent != credit::Intent::accept)
        return wrong;
    credit::Settle settle;
    if (const auto &list = extra[0];
        list.present && (list.kind != ValueKind::array ||
                         !choices(body.subspan(list.token_at, list.token_size), settle)))
        return wrong;
    // At most one rate: the recorded one, or one of the two entered by hand (#1967).
    const bool forward = extra[1].present, inverse = extra[2].present;
    if (forward || inverse) {
        const auto at = required + (forward ? 1 : 2);
        if (settle.rate || (forward && inverse) || !decode_slot(at) || !rated(value[at]))
            return wrong;
        if (out)
            settle.manual = credit::Entered{inverse, std::string(value[at])};
    }
    if (route == Route::preview) {
        if (out)
            *out = PreviewRequest{subject, intent, settle};
        return {};
    }
    const auto id = unhex(value[3], room);
    credit::Basis revision;
    if (!operation(id) || unhex(value[4], revision).size() != revision.size() ||
        !reasoned(value[5]))
        return wrong;
    if (out)
        *out = DecisionRequest{subject, intent, std::string(id), revision, std::string(value[5]),
                               settle};
    return {};
}
// #1677: each item as the client wrote it is one request of `preview`.
std::optional<BodyCause> several(std::span<const std::byte> body, Request *out) {
    static constexpr MemberRule items[]{{"items", 1024, longest}};
    MemberSlot slot[1];
    RootShape root;
    if (auto cause = scan_body(body, items, slot, root))
        return cause;
    if (!root.object || root.members != 1 || slot[0].kind != ValueKind::array)
        return wrong;
    const View text{reinterpret_cast<const char *>(body.data()) + slot[0].token_at,
                    slot[0].token_size};
    credit::Selector pairs[5];
    std::size_t count = 0, at = 1;
    PreviewsRequest all;
    while ((at = text.find_first_not_of(" \t\r\n,", at)) + 1 != text.size()) {
        if (text[at] != '{' || count == std::size(pairs))
            return wrong;
        const auto from = at;
        int open = 0;
        do {
            const char c = text[at];
            open += (c == '{') - (c == '}');
            at = c == '"' ? behind(text, at) : at + 1;
        } while (open);
        Request one;
        auto &pair = pairs[count];
        if (auto cause = read(Route::preview, body.subspan(slot[0].token_at + from, at - from),
                              out ? &one : nullptr, &pair))
            return cause;
        for (const auto &other : std::span(pairs).first(count++))
            if (other.cid.value == pair.cid.value || other.receipt.value == pair.receipt.value)
                return wrong;
        if (out)
            all.items.push_back(std::get<PreviewRequest>(std::move(one)));
    }
    if (!count)
        return wrong;
    std::ranges::sort(all.items, {}, [](const auto &one) { return one.subject.receipt.value; });
    if (out)
        *out = std::move(all);
    return {};
}
template <Route route> std::optional<BodyCause> check(std::span<const std::byte> body) noexcept {
    return route == Route::previews ? several(body, nullptr) : read(route, body, nullptr);
}
} // namespace

std::optional<BodyCause> decode(Route route, std::span<const std::byte> body, Request &out) {
    return route == Route::previews ? several(body, &out) : read(route, body, &out);
}
const std::array<protected_post::PostRoute, 9> &routes() {
    static const std::array<protected_post::PostRoute, 9> all{
        {{"/api/v1/review/list", false, check<Route::list>},
         {"/api/v1/review/preview", false, check<Route::preview>},
         {"/api/v1/review/decision", false, check<Route::decision>},
         {"/api/v1/review/resume", false, check<Route::resume>},
         {"/api/v1/support/credited", false, check<Route::credited>},
         {"/api/v1/support/refund/preview", false, check<Route::refund_preview>},
         {"/api/v1/support/refund", false, check<Route::refund>},
         {"/api/v1/support/refund/history", false, check<Route::history>},
         {"/api/v1/review/previews", false, check<Route::previews>}}};
    return all;
}
} // namespace subathon::server::program::review
