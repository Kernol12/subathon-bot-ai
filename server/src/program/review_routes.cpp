// SPDX-License-Identifier: GPL-3.0-or-later
#include "review_routes.hpp"

#include "review_bounds.hpp"
#include <algorithm>
#include <sodium.h>

namespace subathon::server::program::review {
namespace {
using namespace auth_body;
using View = std::string_view;
constexpr auto wrong = BodyCause::invalid_primitive;
constexpr std::size_t most = 6, longest = 512;

std::span<const MemberRule> members(Route route) {
    static constexpr MemberRule cid{"contribution_id", 1024, longest},
        receipt{"receipt_id", 1024, longest}, intent{"intent", 1024, longest},
        operation{"operation_id", 1024, longest}, unit{"unit", 1024, longest},
        revision{"expected_revision", 1024, longest},
        reason{"reason", 4096, longest}; // Every valid reason fits, however it is escaped.
    static constexpr MemberRule list[]{{"after_receipt_id", 1024, longest}},
        preview[]{cid, receipt, intent},
        decision[]{cid, receipt, intent, operation, revision, reason},
        resume[]{cid, receipt, unit, operation};
    static constexpr std::span<const MemberRule> all[]{list, preview, decision, resume};
    return all[std::size_t(route)];
}

std::optional<std::uint64_t> number(View text) {
    std::uint64_t value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() ||
        (text[0] == '0' && text.size() != 1))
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

// Allocates only for `out`.
std::optional<BodyCause> read(Route route, std::span<const std::byte> body, Request *out) {
    const auto rules = members(route);
    MemberSlot slots[most];
    RootShape root;
    if (auto cause = scan_body(body, rules, std::span(slots).first(rules.size()), root))
        return cause;
    if (!root.object || root.members != rules.size())
        return wrong;
    if (route == Route::list && slots[0].present && slots[0].kind == ValueKind::null)
        return {}; // A new Request is the first page.
    char text[most][longest];
    View value[most];
    for (std::size_t i = 0; i < rules.size(); ++i) {
        const auto &slot = slots[i];
        if (!slot.present || slot.kind != ValueKind::string ||
            !decode_string(body.subspan(slot.token_at, slot.token_size),
                           std::as_writable_bytes(std::span(text[i]).first(slot.decoded_size))))
            return wrong;
        value[i] = {text[i], slot.decoded_size};
    }
    const auto first = number(value[0]);
    if (route == Route::list) {
        if (!first || !*first)
            return wrong;
        if (out)
            *out = ListRequest{first};
        return {};
    }
    const auto receipt = number(value[1]);
    if (!first || !receipt || !*receipt)
        return wrong;
    const credit::Selector subject{{*first}, {*receipt}};
    unsigned char room[longest / 2];
    if (route == Route::resume) {
        const auto id = unhex(value[3], room);
        if (!numbered(value[2]) || !operation(id))
            return wrong;
        if (out)
            *out = ResumeRequest{subject, std::string(value[2]), std::string(id)};
        return {};
    }
    if (value[2] != "accept" && value[2] != "reject")
        return wrong;
    const auto intent = value[2] == "accept" ? credit::Intent::accept : credit::Intent::reject;
    if (route == Route::preview) {
        if (out)
            *out = PreviewRequest{subject, intent};
        return {};
    }
    const auto id = unhex(value[3], room);
    credit::Basis revision;
    if (!operation(id) || unhex(value[4], revision).size() != revision.size() ||
        !reasoned(value[5]))
        return wrong;
    if (out)
        *out = DecisionRequest{subject, intent, std::string(id), revision, std::string(value[5])};
    return {};
}
template <Route route> std::optional<BodyCause> check(std::span<const std::byte> body) noexcept {
    return read(route, body, nullptr);
}
} // namespace

std::optional<BodyCause> decode(Route route, std::span<const std::byte> body, Request &out) {
    return read(route, body, &out);
}
const std::array<protected_post::PostRoute, 4> &routes() {
    static const std::array<protected_post::PostRoute, 4> all{
        {{"/api/v1/review/list", false, check<Route::list>},
         {"/api/v1/review/preview", false, check<Route::preview>},
         {"/api/v1/review/decision", false, check<Route::decision>},
         {"/api/v1/review/resume", false, check<Route::resume>}}};
    return all;
}
} // namespace subathon::server::program::review
