// SPDX-License-Identifier: GPL-3.0-or-later
#include "rate_routes.hpp"

#include "public_reply.hpp"
#include <QDate>
#include <charconv>
#include <sodium.h>

namespace subathon::server::program::rates {
namespace {
using namespace auth_body;
using milestone::Access;
using rate_sync::Cause;
using rate_sync::Outcome;
constexpr std::size_t longest = 512;

struct Request {
    std::string id, key; // The operation ID in hex and in decoded bytes.
    std::uint64_t expected{};
};
// Allocates only for `out`.
std::optional<BodyCause> read(Route route, std::span<const std::byte> body, Request *out) {
    constexpr auto wrong = BodyCause::invalid_primitive;
    static constexpr MemberRule rules[]{{"operation_id", 1024, longest},
                                        {"expected_revision", 1024, longest},
                                        {"source", 1024, longest}};
    const std::size_t all = route == Route::status ? 0 : route == Route::choose ? 3 : 2;
    MemberSlot slots[3];
    RootShape root;
    if (auto cause =
            scan_body(body, std::span(rules).first(all), std::span(slots).first(all), root))
        return cause;
    if (!root.object || root.members != all)
        return wrong;
    char room[3][longest];
    std::string_view value[3];
    for (std::size_t i = 0; i < all; ++i) {
        const auto &slot = slots[i];
        if (!slot.present || slot.kind != ValueKind::string ||
            !decode_string(body.subspan(slot.token_at, slot.token_size),
                           std::as_writable_bytes(std::span(room[i]).first(slot.decoded_size))))
            return wrong;
        value[i] = {room[i], slot.decoded_size};
    }
    if (route == Route::status)
        return {};
    const auto [id, seen, source] = value;
    unsigned char key[longest / 2];
    std::size_t size = 0;
    std::uint64_t expected{};
    const auto [end, error] = std::from_chars(seen.data(), seen.data() + seen.size(), expected);
    if (id.empty() || id.size() % 2 ||
        id.find_first_not_of("0123456789abcdef") != std::string_view::npos ||
        sodium_hex2bin(key, sizeof key, id.data(), id.size(), nullptr, &size, nullptr) ||
        error != std::errc{} || end != seen.data() + seen.size() ||
        (seen[0] == '0' && seen.size() != 1) ||
        (route == Route::choose && source != "frankfurter_ecb"))
        return wrong;
    if (out)
        *out = {std::string(id), {reinterpret_cast<const char *>(key), size}, expected};
    return {};
}
template <Route route> std::optional<BodyCause> check(std::span<const std::byte> body) noexcept {
    return read(route, body, nullptr);
}

std::string text(std::string_view word) { return '"' + std::string(word) + '"'; }
std::string number(auto value) { return text(std::to_string(value)); }
std::string or_null(const auto &value) { return value ? number(*value) : std::string("null"); }
// What the schema names for a command that waits and for a failed fetch. The store accepts more in
// its saved state, which no shipped program writes. Such a state gets 503 instead of a wrong reply.
bool waits(Cause cause) {
    using enum Cause;
    return cause == busy || cause == retry || cause == provider_wait || cause == clock_unknown ||
           cause == denied;
}
bool fails(Cause cause) {
    using enum Cause;
    return cause == provider_wait || cause == transient || cause == invalid_reply ||
           cause == stale_binding;
}
// Null without a reason.
std::string reason(Cause cause) {
    using enum Cause;
    using Named = std::pair<Cause, std::string_view>;
    for (const auto &[one, name] : {Named{busy, "busy"},
                                    {retry, "retry"},
                                    {provider_wait, "provider_wait"},
                                    {clock_unknown, "clock_unknown"},
                                    {denied, "denied"},
                                    {transient, "transient"},
                                    {invalid_reply, "invalid_reply"},
                                    {stale_binding, "stale_binding"}})
        if (one == cause)
            return text(name);
    return "null";
}
// In the order of their enumerators in rate_sync.hpp. A past day has no route.
constexpr std::string_view warnings[]{"unknown", "no_fetch", "clear", "due"},
    histories[]{"unknown", "never_succeeded", "succeeded"},
    outcomes[]{"accepted", "unchanged", "joined", "", "pending", "held"};

std::string state(const rate_sync::View &v) {
    std::string basis, waits;
    for (const auto &row : v.basis) {
        const auto &day = row.rate_date;
        const auto date = day ? text(QDate(int(day->year()), int(unsigned(day->month())),
                                           int(unsigned(day->day())))
                                         .toString(Qt::ISODate)
                                         .toStdString())
                              : std::string("null");
        basis += (basis.empty() ? R"({"rate_date":)" : R"(,{"rate_date":)") + date +
                 R"(,"date_warning":)" + text(warnings[int(row.date_warning)]) +
                 R"(,"fetched_utc_ms":)" + or_null(row.fetched_at_utc_ms) + '}';
    }
    // A wait holds until the clocks prove that it is over.
    const auto holds = [](const auto &hold) { return hold && hold->met != true; };
    for (const auto &[held, name] : {std::pair{holds(v.retry), "retry"},
                                     {holds(v.relative) || holds(v.absolute_utc), "provider_wait"},
                                     {holds(v.unreadable), "unreadable_wait"},
                                     {holds(v.embargo), "endless_wait"},
                                     {holds(v.unresolved_date), "unresolved_date"}})
        if (held)
            waits += (waits.empty() ? "" : ",") + text(name);
    return R"({"source":"frankfurter_ecb","interval_ms":)" + number(v.settings.interval.count()) +
           R"(,"fetch_threshold_ms":)" + number(v.settings.fetch_threshold.count()) +
           R"(,"publication_threshold_ms":)" + number(v.settings.publication_threshold.count()) +
           R"(,"newest":)" + or_null(v.newest) + R"(,"press":)" +
           reason(v.press.value_or(Cause::none)) + R"(,"next_slot_utc_ms":)" +
           or_null(v.next_slot) + R"(,"permitted_utc_ms":)" + or_null(v.permitted_utc) +
           R"(,"history":)" + text(histories[int(v.history)]) + R"(,"success_utc_ms":)" +
           or_null(v.success_utc) + R"(,"fetch_age_ms":)" + or_null(v.fetch_age_ms) +
           R"(,"fetch_warning":)" + text(warnings[int(v.fetch_warning)]) + R"(,"result":)" +
           reason(v.result) + R"(,"last_failure":)" +
           (v.failed ? R"({"attempt":)" + number(v.failed->attempt) + R"(,"utc_ms":)" +
                           or_null(v.failed->utc) + '}'
                     : std::string("null")) +
           R"(,"basis":[)" + basis + R"(],"requests":)" + number(v.requests) + R"(,"uncertain":)" +
           number(v.uncertain) + R"(,"waits":[)" + waits + "]}";
}

api_negotiation::Reply ok(std::string body) {
    return {
        200, {public_reply::no_store, public_reply::json, public_reply::nosniff}, std::move(body)};
}
api_negotiation::Reply unavailable() { return public_reply::failure(503, "unavailable"); }
api_negotiation::Reply refusal(Access access) {
    if (access == Access::denied)
        return public_reply::failure(403, "not_authorized");
    if (access != Access::unauthorized)
        return unavailable();
    auto reply = public_reply::failure(401, "not_authorized");
    reply.headers.push_back({"WWW-Authenticate", "Bearer realm=\"subathon\""});
    return reply;
}
api_negotiation::Reply status(const std::variant<rate_sync::View, Cause> &read) {
    const auto *view = std::get_if<rate_sync::View>(&read);
    if (!view && std::get<Cause>(read) != Cause::not_chosen)
        return unavailable();
    if (view && ((view->result != Cause::none && !fails(view->result)) ||
                 (view->press.value_or(Cause::none) != Cause::none && !waits(*view->press))))
        return unavailable();
    return ok(R"({"available":["frankfurter_ecb"],"revision":)" +
              number(view ? view->revision : 0) + R"(,"state":)" +
              (view ? state(*view) : std::string("null")) + '}');
}
api_negotiation::Reply receipt(const Request &asked, const rate_sync::Reply &reply) {
    if (reply.outcome == Outcome::conflict || reply.cause == Cause::stale_binding ||
        reply.cause == Cause::not_chosen)
        return public_reply::failure(409, "conflict");
    const bool waiting = reply.outcome == Outcome::pending || reply.outcome == Outcome::held;
    if (reply.outcome > Outcome::held || reply.outcome == Outcome::stored || reply.attempt == 0 ||
        (reply.outcome == Outcome::joined && !reply.attempt) ||
        (waiting ? !waits(reply.cause) : reply.cause != Cause::none || reply.eligible_utc))
        return unavailable();
    return ok(R"({"operation_id":)" + text(asked.id) + R"(,"outcome":)" +
              text(outcomes[int(reply.outcome)]) + R"(,"cause":)" + reason(reply.cause) +
              R"(,"attempt":)" + or_null(reply.attempt) + R"(,"eligible_utc_ms":)" +
              or_null(reply.eligible_utc) + R"(,"replayed":)" +
              (reply.replayed ? "true}" : "false}"));
}
} // namespace

const std::array<protected_post::PostRoute, 3> &routes() {
    static const std::array<protected_post::PostRoute, 3> all{
        {{"/api/v1/rates/status", false, check<Route::status>},
         {"/api/v1/rates/choose", false, check<Route::choose>},
         {"/api/v1/rates/refresh", false, check<Route::refresh>}}};
    return all;
}

std::optional<api_negotiation::Reply> answer(const Ports &ports, Route route,
                                             const protected_post::Input &input) {
    Request asked;
    if (read(route, input.body, &asked))
        return {};
    RateRunner::Owner owner;      // The account of the first check. Every later one needs the same.
    auto access = Access::permit; // The first refusal stays.
    owner.allowed = [&] {
        auto now = Access::unavailable;
        const auto work = ports.writer.run_idle_owner_work([&](SqliteWorkContext context) {
            const auto session = context.begin();
            now = ports.owner(session, input.command.lookup, [&](const auto &actor) {
                if (owner.account.empty())
                    owner.account = actor.account_ref;
                return actor.account_ref == owner.account ? Access::permit : Access::denied;
            });
            session.rollback();
            return QVariant();
        });
        if (work.transaction != TransactionOutcome::rolled_back ||
            work.error != WorkError::not_committed)
            now = Access::unavailable;
        if (access == Access::permit)
            access = now;
        return access == Access::permit;
    };
    if (!owner.allowed())
        return refusal(access);
    auto *runner = ports.runner ? ports.runner() : nullptr;
    if (!runner)
        return unavailable();
    if (route == Route::status) {
        auto reply = status(runner->view(owner));
        return owner.allowed() ? std::move(reply) : refusal(access);
    }
    const auto [reply, saved, cut] = route == Route::choose
                                         ? runner->choose(owner, asked.key, asked.expected)
                                         : runner->refresh(owner, asked.key, asked.expected);
    // What became of the save comes before the right. Once a step is stored, a later one that the
    // store refuses ends without a reply, also the last check.
    if (reply.cause == Cause::unresolved)
        return public_reply::failure(503, "outcome_unknown");
    if (cut)
        return {};
    if (access != Access::permit) // Lost before the save or before the request left.
        return refusal(access);
    if (owner.allowed())
        return receipt(asked, reply);
    if (saved && access == Access::unavailable)
        return {};
    return refusal(access);
}
} // namespace subathon::server::program::rates
