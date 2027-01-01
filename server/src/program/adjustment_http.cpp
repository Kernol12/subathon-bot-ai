// SPDX-License-Identifier: GPL-3.0-or-later
#include "adjustment_http.hpp"

#include "clock_head_move_p.hpp"
#include "combined_permissions_internal.hpp"
#include "milestone_read.hpp"
#include "public_reply.hpp"

#include <charconv>
#include <subathon/server/combined_permissions.hpp>

namespace subathon::server::program::adjustment_http {
namespace {
using namespace auth_body;
using api_negotiation::Reply;
using milestone::Access;
using public_reply::failure;

enum Member { operation, expected, reason, payload, members };
constexpr MemberRule rules[members]{{"operation_id", 1024, 512},
                                    {"expected_revision", 1024, 512},
                                    {"reason", 1024, 512},
                                    {"payload", 1024, 512}};
enum Field { kind, requested, policy, fields };
constexpr MemberRule payload_rules[fields]{
    {"kind", 1024, 512}, {"requested_ms", 1024, 512}, {"negative_policy", 1024, 512}};

std::optional<std::string> text(std::span<const std::byte> body, const MemberSlot &slot) {
    std::string out(slot.decoded_size, '\0');
    if (!slot.present || slot.kind != ValueKind::string ||
        !decode_string(body.subspan(slot.token_at, slot.token_size),
                       std::as_writable_bytes(std::span(out))))
        return {};
    return out;
}
// Even lowercase hex. The scan has bounded it to 256 bytes.
std::optional<std::string> bytes(std::span<const std::byte> body, const MemberSlot &slot) {
    const auto hex = text(body, slot);
    if (!hex || hex->size() % 2 || hex->find_first_not_of("0123456789abcdef") != std::string::npos)
        return {};
    return QByteArray::fromHex(QByteArray::fromStdString(*hex)).toStdString();
}
// A canonical Signed64: only the text that the number itself has.
std::optional<std::int64_t> number(const std::optional<std::string> &text) {
    std::int64_t value = 0;
    if (!text ||
        std::from_chars(text->data(), text->data() + text->size(), value).ec != std::errc{} ||
        std::to_string(value) != *text)
        return {};
    return value;
}

std::string quoted(std::int64_t value) { return '"' + std::to_string(value) + '"'; }
Reply ok(std::string body) {
    return {
        200, {public_reply::no_store, public_reply::json, public_reply::nosniff}, std::move(body)};
}

// USE of timer.adjust for exactly `amount`. Without a usable one the question leaves the amount
// out.
Access may_adjust(const SqliteWorkSession &session, const ResolvedAccountSession &actor,
                  const std::string &timer, std::optional<std::int64_t> amount) {
    const auto trust = combined_permission_graph_trust();
    auto read = SqlitePermissionGraphUnit(session, actor.installation_ref, trust).load();
    auto *graph = std::get_if<StoredPermissionGraph>(&read);
    if (!graph)
        return Access::unavailable;
    auto facts = server::detail::expand_permission_policy(graph->use, actor.account_ref,
                                                          PermissionGraphLimits{}.items);
    if (!facts)
        return Access::unavailable;
    core::EffectivePermissionInput input{
        actor.account_ref, actor.snapshot_ref, std::move(graph->catalog),
        graph->owner,      std::move(*facts),  {"timer.adjust", {{"timer", timer}}, {}}};
    if (amount) {
        input.request.quantities = {{"adjustment", "ms", {std::to_string(*amount), "1"}}};
    } else {
        // Only in this private copy the operation has no amount, in the catalog and in each entry.
        // A deny that is limited to some amounts counts as a deny here.
        for (auto &one : input.catalog.operations)
            if (one.operation == "timer.adjust")
                one.quantity_slots.clear();
        for (auto &one : input.policy.entries)
            if (one.operation == "timer.adjust")
                one.quantities.clear();
    }
    try {
        const auto decision = core::evaluate_effective_permission(input);
        return decision.data().outcome == core::PermissionOutcome::permit ? Access::permit
                                                                          : Access::denied;
    } catch (const core::EffectivePermissionFailure &why) {
        return why.code() == core::EffectivePermissionError::facts_unavailable
                   ? Access::denied
                   : Access::unavailable;
    }
}
} // namespace

std::optional<BodyCause> check_body(std::span<const std::byte> body) noexcept {
    MemberSlot slots[members];
    RootShape root;
    return scan_body(body, rules, slots, root);
}

Request decode(std::span<const std::byte> body) {
    Request out;
    MemberSlot slots[members], inner[fields];
    RootShape root, shape;
    if (scan_body(body, rules, slots, root) || !slots[payload].present)
        return out;
    // A member of the body, so it is within the bounds of the scan above.
    const auto nested = body.subspan(slots[payload].token_at, slots[payload].token_size);
    if (scan_body(nested, payload_rules, inner, shape))
        return out;
    out.amount = number(text(nested, inner[requested]));

    adjustment::Command command;
    if (inner[policy].present) {
        using enum core::RefundDeficitPolicy;
        const auto name = text(nested, inner[policy]);
        if (name == "stop_at_zero")
            command.delta.negative_policy = StopAtZero;
        else if (name == "carry_time_debt")
            command.delta.negative_policy = CarryTimeDebt;
        else if (name == "require_review")
            command.delta.negative_policy = RequireReview;
        if (!command.delta.negative_policy || !out.amount || *out.amount >= 0)
            return out;
    }
    const auto id = bytes(body, slots[operation]), seen = bytes(body, slots[expected]);
    command.reason = bytes(body, slots[reason]);
    if (root.unknown_member || shape.unknown_member ||
        text(nested, inner[kind]) != "signed_delta" || !out.amount || !id || id->empty() || !seen ||
        seen->empty() || slots[reason].present != command.reason.has_value())
        return out;
    command.operation = *id;
    command.revision = *seen;
    command.delta.requested_ms = *out.amount;
    out.command = std::move(command);
    return out;
}

Reply reply(const AdjustResult &result) {
    if (const auto *why = std::get_if<AdjustFailure>(&result)) {
        switch (*why) {
        case AdjustFailure::unauthenticated: {
            auto refused = failure(401, "not_authorized");
            refused.headers.push_back({"WWW-Authenticate", "Bearer realm=\"subathon\""});
            return refused;
        }
        case AdjustFailure::forbidden:
            return failure(403, "not_authorized");
        case AdjustFailure::invalid_command:
            return failure(400, "invalid_primitive");
        case AdjustFailure::conflict:
        case AdjustFailure::revision_conflict:
            return failure(409, "conflict");
        case AdjustFailure::outcome_unknown:
            return failure(503, "outcome_unknown");
        case AdjustFailure::unavailable:
            break;
        }
        return failure(503, "unavailable");
    }
    using enum core::TimerEditorialDisposition;
    using enum core::TimerEditorialPrerequisite;
    const auto &done = std::get<Adjusted>(result);
    const auto *disposition =
        done.disposition == accepted                  ? "accepted"
        : done.disposition == prerequisite_not_ready  ? "prerequisite_not_ready"
        : done.disposition == policy_not_ready        ? "policy_not_ready"
        : done.disposition == timer_review_required   ? "timer_review_required"
        : done.disposition == numeric_overflow_review ? "numeric_overflow_review"
                                                      : nullptr;
    if (!disposition || done.warning) // no answer of a signed correction
        return failure(503, "unavailable");
    const auto *prerequisite = done.prerequisite == none              ? "none"
                               : done.prerequisite == finished_policy ? "finished_policy"
                                                                      : "first_start_absolute_main";
    const auto &six = done.adjustment;
    return ok(R"({"disposition":")" + std::string(disposition) + R"(","prerequisite":")" +
              prerequisite + R"(","adjustment":{"requested_ms":)" + quoted(six.requested_ms) +
              R"(,"main_adjustment_ms":)" + quoted(six.main_adjustment_ms) +
              R"(,"debt_repaid_ms":)" + quoted(six.debt_repaid_ms) + R"(,"debt_added_ms":)" +
              quoted(six.debt_added_ms) + R"(,"cap_limited_ms":)" + quoted(six.cap_limited_ms) +
              R"(,"unapplied_ms":)" + quoted(six.unapplied_ms) + R"(},"warning":null})");
}

Answer refuse(const SqliteWorkSession &session, const SessionLookupRequest &lookup,
              AccountSessionReadScope scope, CurrentSessionClock &clock, const std::string &timer,
              std::optional<std::int64_t> amount, bool clock_available) {
    SqliteAccountSessionUnit accounts(session, scope);
    switch (milestone::authorize(true, lookup, accounts, clock, [&](const auto &actor) {
        return may_adjust(session, actor, timer, amount);
    })) {
    case Access::unauthorized:
        return {reply(AdjustFailure::unauthenticated)};
    case Access::denied:
        return {reply(AdjustFailure::forbidden)};
    case Access::permit:
        if (clock_available)
            return {reply(AdjustFailure::invalid_command)};
        break;
    case Access::unavailable:
        break;
    }
    return {reply(AdjustFailure::unavailable)};
}

Answer read(const SqliteWorkSession &session, const SessionLookupRequest &lookup,
            AccountSessionReadScope scope, CurrentSessionClock &clock,
            const ServerFileConfiguration &file, Selection selection) {
    const auto &timer = file.timer.timer_ref;
    const auto access =
        check_timer_permission(session, lookup, scope, clock, TimerPermission::state_read, timer);
    if (const auto *why = std::get_if<TimerRefusal>(&access))
        return {reply(*why == TimerRefusal::unauthenticated ? AdjustFailure::unauthenticated
                      : *why == TimerRefusal::denied        ? AdjustFailure::forbidden
                                                            : AdjustFailure::unavailable)};
    // As TimerPorts::adjust compares it: the committed head before any observation.
    const detail::LiveConfig config{file.configuration_ref, file.timer.config};
    const auto cut =
        detail::LiveClockStore::editable(session, lookup.installation_ref, timer, config);
    const adjustment::Bound bound{lookup.installation_ref, timer,
                                  cut ? cut->timer_lineage : std::string(), config,
                                  file.timer.maximum_main_ms};
    const auto latest = adjustment::latest(session, bound);
    timer_lifecycle::StateRead state = timer_lifecycle::NoCut{};
    std::int64_t debt = 0; // nothing is owed before the Start
    if (cut) {
        const auto sas1 = detail::clock_head::decode_sas1(cut->head.envelope.document);
        if (!sas1)
            return {reply(AdjustFailure::unavailable)};
        debt = cut->head.time_debt_ms;
        if (selection == Selection::with_debt && (debt < 0 || debt != sas1->debt))
            return {reply(AdjustFailure::unavailable)};
        state = timer_lifecycle::StateCut{cut->head.timer, cut->heartbeat, config.config,
                                          cut->pause.reasons, sas1->clock.observed_utc_ms};
    }
    auto shown = timer_lifecycle::state_reply(state);
    if (shown.status != 200)
        return {std::move(shown)};
    const auto revision =
        adjustment::revision(bound, cut ? cut->head.timer : core::TimerState{},
                             cut ? adjustment::pause_mask(cut->pause.reasons) : std::uint8_t{0},
                             latest ? latest->root : qint64{0});
    return {ok(R"({"timer":)" + shown.body + R"(,"revision":")" +
               QByteArray::fromStdString(revision).toHex().toStdString() + '"' +
               (selection == Selection::with_debt ? R"(,"time_debt_ms":)" + quoted(debt)
                                                  : std::string()) +
               '}'),
            cut.has_value()};
}
} // namespace subathon::server::program::adjustment_http
