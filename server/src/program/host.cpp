// SPDX-License-Identifier: GPL-3.0-or-later
// #1467: the stock composition around the program's writer (host.hpp).
#include "host.hpp"

#include "adjustment_http.hpp"
#include "auth_login_parts.hpp"
#include "auth_routes.hpp"
#include "identity_console.hpp"
#include "identity_enrollment.hpp"
#include "identity_store.hpp"
#include "logout_route.hpp"
#include "milestone_read.hpp"
#include "overlay_console.hpp"
#include "overlay_links.hpp"
#include "overlay_transport.hpp"
#include "protected_post.hpp"
#include "public_reply.hpp"
#include "rate_routes.hpp"
#include "restore_routes.hpp"
#include "rule_draft.hpp"
#include "session_host.hpp"
#include "setup_milestones.hpp"
#include "setup_rules.hpp"
#include "setup_status.hpp"
#include "setup_time.hpp"
#include "setup_trial.hpp"
#include "timer_ports.hpp"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QTimer>
#include <algorithm>
#include <charconv>
#include <mutex>
#include <sodium.h>
#include <subathon/core/exact_decimal.hpp>
#include <subathon/server/api_host_signal.hpp>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/api_public_routes.hpp>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/overlay_assets.hpp>
#include <subathon/server/protected_route.hpp>
#include <subathon/server/session_clock.hpp>
#include <subathon/server/sqlite_account_sessions.hpp>
#include <sys/stat.h>
#include <unistd.h>

namespace subathon::server::program {
namespace {
namespace ah = api_host;
namespace auth = api_host::auth;
namespace ar = auth_routes;
namespace sp = session_policy;
namespace sh = session_host;
namespace tl = timer_lifecycle;

// combined_permissions.hpp: provisioning requires the pristine reference permission head 1.
constexpr std::uint64_t pristine_reference_head = 1;
// The lifetime policy revision of a normal session (session_lifecycle.hpp defaults).
constexpr auto lifetime_policy_ref = "session-lifetime-default-v1";
constexpr std::string_view owner_setup_capability = "api.owner-setup.v1";
constexpr std::string_view login_capability = "api.login.v1";
constexpr std::string_view progress_capability = "api.milestone-progress.v1";
constexpr std::string_view progress_target = "/api/v1/milestones/progress";
constexpr std::string_view details_capability = "api.milestone-details.v1";
constexpr std::string_view details_target = "/api/v1/milestones/details";
constexpr std::string_view setup_capability = "api.setup-status.v1";
constexpr std::string_view setup_target = "/api/v1/setup/status";
constexpr std::string_view trial_capability = "api.setup-trial.v1";
constexpr std::string_view kinds_capability = "api.setup-trial-kinds.v1";
constexpr std::string_view trial_target = "/api/v1/setup/trial";
constexpr std::string_view provider_capability = "api.provider-status.v1";
constexpr std::string_view provider_target = "/api/v1/providers/status";
constexpr std::string_view twitch_capability = "api.twitch-setup.v1";
constexpr std::string_view twitch_state_target = "/api/v1/providers/twitch/setup";
constexpr std::string_view twitch_enter_target = "/api/v1/providers/twitch/application";
constexpr std::string_view twitch_start_target = "/api/v1/providers/twitch/link/start";
constexpr std::string_view twitch_complete_target = "/api/v1/providers/twitch/link/complete";
// All GETs precede POSTs on the transport. The timer dispatcher retains local indices 0–2.
constexpr std::uint32_t progress_index = 1, setup_index = 2, provider_index = 3,
                        overlay_links_index = 4, twitch_state_index = 5, token_state_index = 6,
                        setup_time_index = 7, setup_rules_index = 8, details_index = 9,
                        setup_milestones_index = 10, backup_index = 11, backup_settings_index = 12,
                        adjustment_state_index = 13, debt_state_index = 14, start_index = 15,
                        pause_index = 16, trial_index = 17, twitch_enter_index = 18,
                        twitch_complete_index = 20, token_enter_index = 21, token_check_index = 22,
                        adjustment_index = 23;
// The three Twitch commands follow each other in the order of twitch_setup::Kind.
constexpr bool twitch_command(std::uint32_t route) {
    return route >= twitch_enter_index && route <= twitch_complete_index;
}
constexpr bool twitch_route(std::uint32_t route) {
    return route == twitch_state_index || twitch_command(route);
}
constexpr std::string_view timer_state_target = "/api/v1/timer";
constexpr std::string_view timer_start_target = "/api/v1/timer/start";
constexpr std::string_view timer_pause_target = "/api/v1/timer/manual-pause";

std::string fresh_ref() {
    std::string ref(32, '\0');
    randombytes_buf(ref.data(), ref.size());
    return ref;
}

AccountSessionReadScope fresh_scope() {
    AccountSessionReadScope scope;
    randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
    return scope;
}

std::unique_ptr<SqliteAccountSessionUnit> session_store(const SqliteWorkSession &session,
                                                        AccountSessionReadScope scope) {
    return std::make_unique<SqliteAccountSessionUnit>(session, scope);
}

// The transport checks the closed body before access. Decode it again on Qt
// from the owned command, retaining only the bounded count during authorization.
std::optional<auth_body::BodyCause> trial_body(std::span<const std::byte> body,
                                               std::uint32_t &bits) noexcept {
    using namespace auth_body;
    constexpr MemberRule rules[]{{"bits", 1024, 512}};
    MemberSlot slots[1];
    RootShape root;
    if (auto cause = scan_body(body, rules, slots, root))
        return cause;
    const auto &value = slots[0];
    if (!root.object || root.members != 1 || !value.present || value.kind != ValueKind::string ||
        value.decoded_size == 0 || value.decoded_size > 7)
        return BodyCause::invalid_primitive;
    std::byte digits[7];
    auto decoded = std::span{digits}.first(value.decoded_size);
    if (!decode_string(body.subspan(value.token_at, value.token_size), decoded) ||
        decoded.front() == std::byte{'0'})
        return BodyCause::invalid_primitive;
    bits = 0;
    for (const auto digit : decoded) {
        if (digit < std::byte{'0'} || digit > std::byte{'9'})
            return BodyCause::invalid_primitive;
        bits = bits * 10 + (std::to_integer<unsigned>(digit) - '0');
    }
    if (bits > 1'000'000)
        return BodyCause::invalid_primitive;
    return {};
}

// The guided trial takes the Bits above or one of four closed samples, which a `kind` names
// (http-api-setup-trial-v1 §1). It is checked and decoded again in the same two places.
std::optional<auth_body::BodyCause> guided_body(std::span<const std::byte> body,
                                                setup::Sample &sample) noexcept {
    using namespace auth_body;
    enum Member { kind, tier, gift_count, amount, all };
    constexpr MemberRule rules[all]{
        {"kind", 1024, 512}, {"tier", 1024, 512}, {"gift_count", 1024, 512}, {"amount", 1024, 512}};
    MemberSlot slots[all];
    RootShape root;
    if (auto cause = scan_body(body, rules, slots, root))
        return cause;
    if (!slots[kind].present)
        return trial_body(body, sample.count);
    try {
        // Empty for a value that is no string. No member takes an empty one.
        const auto text = [&](Member member) {
            const auto &slot = slots[member];
            std::string out(slot.kind == ValueKind::string ? slot.decoded_size : 0, '\0');
            (void)decode_string(body.subspan(slot.token_at, slot.token_size),
                                std::as_writable_bytes(std::span(out)));
            return out;
        };
        // In the order of Sample::Kind.
        constexpr std::array<std::string_view, 5> kinds{"", "new_subscription", "reported_resub",
                                                        "gift_bundle", "tip"};
        const auto form = std::ranges::find(kinds, text(kind)) - kinds.begin();
        const bool tip = form == 4, gifts = form == 3;
        const auto count = text(gift_count);
        const auto *end = count.data() + count.size();
        sample = {setup::Sample::Kind(form), 0, text(tier), text(amount)};
        if (form == 0 || form == 5 || root.unknown_member || slots[tier].present == tip ||
            slots[gift_count].present != gifts || slots[amount].present != tip ||
            (!tip && sample.tier != "1000" && sample.tier != "2000" && sample.tier != "3000") ||
            (gifts && (count.starts_with('0') ||
                       std::from_chars(count.data(), end, sample.count).ptr != end ||
                       sample.count < 1 || sample.count > 1'000'000)) ||
            (tip && core::parse_decimal(sample.amount).value() <= 0))
            return BodyCause::invalid_primitive;
        return {};
    } catch (const std::logic_error &) { // the syntax or a length of the amount
        return BodyCause::invalid_primitive;
    } catch (...) { // no memory
        return BodyCause::resource_limit;
    }
}

// The UTC time of a stored action, from the SESSION-009 Linux monitor that other program work
// outside Host stages uses too.
overlay::Clock utc_clock(std::shared_ptr<CurrentSessionClock> clock) {
    return [clock = std::move(clock)](SqliteWorkContext &) -> std::optional<std::int64_t> {
        if (clock) {
            const auto now = clock->sample_current();
            if (const auto *sample = std::get_if<SessionClockSample>(&now))
                return sample->now_utc_ms;
        }
        return {};
    };
}

std::optional<auth_body::BodyCause> check_trial(std::span<const std::byte> body) noexcept {
    std::uint32_t bits{};
    return trial_body(body, bits);
}
std::optional<auth_body::BodyCause> check_guided(std::span<const std::byte> body) noexcept {
    setup::Sample sample;
    return guided_body(body, sample);
}

// Timer, milestones, setup, providers, trials, provider setups, review, self-logout and own
// sign-ins. Others,
// including internal POST paths and /api-host/ws (Q5 = A, 1467.3), still end without a reply. One
// timer command: a forwarded unit resolves the session again and checks the route's permission in
// its own work (session-transport-v1 l.447-452; TL §1, §5); a grant hands the request to
// timer_lifecycle::Dispatcher over the program's TimerPorts. Those ports run their works on the
// program's writer outside this command, so the command keeps one forwarded no-op unit pending
// until the reply exists: a command with no pending unit ends without a reply, and the Host then
// closes the connection (api_host.hpp CommandHandle).
class TimerDispatcher final : public ah::CommandDispatcher {
  public:
    // Set by Serving::start; `clock` once the Host exists. Without them no command is served.
    Program *program = nullptr;
    session_clock::HostClock *clock = nullptr;    // the units' execution clock
    CurrentSessionClock *session_clock = nullptr; // TimerPorts' session clock
    SqliteReader *reader = nullptr;
    provider::Reader providers;
    twitch_setup::Ports twitch;
    std::optional<std::string> callback; // the Twitch callback address in use
    streamelements_setup::Ports streamelements;
    streamelements_check::Checker *checker = nullptr;
    review::Port review;
    backup_routes::Ports backups;
    SqliteWriter *writer = nullptr;
    std::uint32_t review_index = 0; // the first of the nine; set with `pin`
    std::optional<rates::Ports> rates;
    std::uint32_t rates_index = 0; // the first of the three, after the reviews; set with `rates`
    const std::vector<std::string> *advertised = nullptr;
    sp::Policy *policy = nullptr;
    sp::Pin pin;
    std::optional<logout_route::Dispatcher> logout;
    std::optional<logout_route::Dispatcher> own_sessions; // #976, ordinary service only
    std::optional<overlay_links::Dispatcher> link_routes;
    std::optional<setup_time::Dispatcher> time_route;
    std::optional<setup_rules::Dispatcher> rules_route;
    std::optional<setup_milestones::Dispatcher> milestones_route;
    std::optional<backup_routes::Dispatcher> backups_route;
    std::optional<restore_routes::Dispatcher> restore; // the restricted profile (#1877)

    ah::OwnedReply diagnostic(ah::CommandView) override { return {}; }
    void execute(ah::CommandHandle handle, ah::CommandView view) override;

  private:
    struct Operation;
    struct CheckUnit;
    // The settings in force now. Every use asks again (#1716).
    const ServerFileConfiguration &file() const { return *program->configuration(); }
    void read(ah::CommandHandle, protected_route::Command, setup::Sample trial = {},
              std::shared_ptr<twitch_setup::Request> twitch_request = {},
              std::shared_ptr<CheckUnit> check = {});
    api_negotiation::Reply twitch_reply(twitch::SessionBinding,
                                        std::shared_ptr<twitch_setup::Request>) const;
    api_negotiation::Reply check_reply(twitch::SessionBinding, const ah::CommandHandle &,
                                       bool started, bool &launched) const;
    void conclude(const SqliteWorkResult &, CheckUnit &);
    void enter_token(ah::CommandHandle, protected_route::Command,
                     std::shared_ptr<streamelements_setup::Request>);
    void adjust(ah::CommandHandle, protected_route::Command, std::span<const std::byte> body);
};

// The unit of one request about a check (http-api-streamelements-setup-v1 §6). Only the read of a
// match that waits takes its request, and only then `entry` can exist.
struct TimerDispatcher::CheckUnit {
    streamelements_setup::CheckRequest asked{}; // its kind and ID, never a token
    std::unique_ptr<streamelements_setup::CheckRequest> held{};
    std::optional<streamelements_setup::Entry> entry{};
    std::unique_ptr<const ServerFileConfiguration> next{};
    std::optional<api_negotiation::Reply> result{};
};

struct TimerDispatcher::Operation {
    ah::CommandHandle handle;
    protected_route::Command command;
    std::vector<std::byte> body;
    std::unique_ptr<TimerPorts> ports;
    std::unique_ptr<tl::Dispatcher> dispatcher;
    std::optional<std::optional<api_negotiation::Reply>> reply; // set once by the Dispatcher

    // Finishes with the Dispatcher's reply, or keeps one no-op unit pending until it exists.
    static void settle(const std::shared_ptr<Operation> &op) {
        if (op->reply) {
            if (*op->reply)
                (void)op->handle.finish(ah::OwnedReply{protected_route::encode_reply(**op->reply)});
            else
                (void)op->handle.finish();
            return;
        }
        (void)wait(op);
    }
    // Queues the no-op unit that looks for the reply again. Says whether the writer took it. A
    // refused forward ends the command; the Host then replies or closes (api_host.hpp).
    static bool wait(const std::shared_ptr<Operation> &op) {
        const auto result = op->handle.forward(
            [](SqliteWorkContext context) -> QVariant {
                context.begin().rollback();
                return 1;
            },
            [op](SqliteWorkResult) { settle(op); });
        const auto *admitted = std::get_if<StorageError>(&result);
        return admitted && *admitted == StorageError::none;
    }
};

struct ReadResult {
    milestone::Access access = milestone::Access::unavailable;
    setup::Observation facts;
    twitch::SessionBinding actor; // twitch_route, token check: the session of this unit
    bool stale = false;           // token check: this session signed in too long ago
    // Backup status: read for the owner alone.
    std::optional<BackupPublicKeyStatus> key;
};

api_negotiation::Reply sign_in_again() {
    auto refused = public_reply::failure(403, "not_authorized");
    refused.headers.push_back({"X-Subathon-Reauthenticate", "1"});
    return refused;
}

// The session has just resolved in this unit. Ownership gates the read, while
// timer.start is only a fact reported to that owner before the first Start.
milestone::Access setup_owner(const SqliteWorkSession &session,
                              const ResolvedAccountSession &actor) {
    const auto trust = combined_permission_graph_trust();
    const auto graph = SqlitePermissionGraphUnit(session, actor.installation_ref, trust).load();
    return setup::owner(std::get_if<StoredPermissionGraph>(&graph), actor.account_ref);
}

milestone::Access setup_facts(const SqliteWorkSession &session, const SessionLookupRequest &lookup,
                              CurrentSessionClock &now, std::string_view timer,
                              setup::Observation &facts) {
    using milestone::Access;
    facts.started = SqliteApplicationBundleStore(session).read_state().has_value();
    if (!facts.started) {
        const auto permission = check_timer_permission(session, lookup, fresh_scope(), now,
                                                       TimerPermission::start, timer);
        if (const auto *refusal = std::get_if<TimerRefusal>(&permission)) {
            if (*refusal != TimerRefusal::denied)
                return Access::unavailable;
            facts.denied = true;
        }
    }
    return Access::permit;
}

// Progress and setup share the session and publication gates. Only committed
// setup facts cross to Qt. Progress still reads its snapshot in the completion.
void TimerDispatcher::read(ah::CommandHandle handle, protected_route::Command request,
                           setup::Sample trial,
                           std::shared_ptr<twitch_setup::Request> twitch_request,
                           std::shared_ptr<CheckUnit> check) {
    const auto route = request.route;
    auto command = std::make_shared<ah::CommandHandle>(std::move(handle));
    (void)command->forward(
        [this, route, check,
         lookup = std::move(request.lookup)](SqliteWorkContext context) -> QVariant {
            // First, so that every end of this unit uses the token up.
            if (check && checker)
                check->held = checker->take(lookup.digest, check->asked);
            auto session = context.begin();
            auto now = clock->bind(context);
            SqliteAccountSessionUnit accounts(session, fresh_scope());
            ReadResult result;
            result.access = milestone::authorize(
                policy && policy->is_current(pin), lookup, accounts, *now, [&](const auto &actor) {
                    if (route == progress_index || route == details_index)
                        return milestone::current_use(session, actor, file().milestones.track_ref);
                    const auto access = setup_owner(session, actor);
                    if (twitch_route(route) || route == token_check_index)
                        result.actor = {actor.installation_ref, lookup.digest, actor.session_ref,
                                        actor.account_ref};
                    if (access == milestone::Access::permit && route == token_check_index) {
                        result.stale = !actor.fresh;
                        if (!actor.fresh)
                            return access;
                        const auto time = now->sample_current();
                        const auto *sample = std::get_if<SessionClockSample>(&time);
                        if (!sample)
                            return milestone::Access::unavailable;
                        // Only here: the Start does not matter to a check that runs.
                        using enum streamelements_setup::CheckRequest::Kind;
                        if (check->asked.kind == begin || check->asked.kind == save)
                            result.facts.started =
                                SqliteApplicationBundleStore(session).read_state().has_value();
                        if (check->held && checker->began(result.actor, check->asked))
                            check->entry = streamelements.stage
                                               ? streamelements.stage(
                                                     session, check->held->entry, actor.account_ref,
                                                     sample->now_utc_ms, check->next)
                                               : streamelements_setup::Entry::unavailable;
                        return access;
                    }
                    if (access == milestone::Access::permit && route == backup_index && backups.key)
                        result.key = backups.key();
                    if (access != milestone::Access::permit || route != setup_index)
                        return access;
                    return setup_facts(session, lookup, *now, file().timer.timer_ref, result.facts);
                });
            // Built first: a failed copy after the COMMIT would hide a stored save.
            auto value = QVariant::fromValue(result);
            if (check && check->entry == streamelements_setup::Entry::unavailable)
                session.rollback();
            else
                session.commit();
            return value;
        },
        [this, route, trial = std::move(trial), twitch_request = std::move(twitch_request), command,
         check](SqliteWorkResult work) {
            // Before the reply, and also when the client has gone or the pin has changed.
            if (check && check->held)
                conclude(work, *check);
            const auto result = work.value ? work.value->value<ReadResult>() : ReadResult{};
            bool launched = false;
            // Without an admitted reply nobody has the ID of the check that began here.
            auto withdraw = qScopeGuard([this, &launched, &result] {
                if (launched)
                    checker->revoke(result.actor.digest);
            });
            const auto reply = milestone::complete(
                work, result.access, policy && policy->is_current(pin),
                [this, route, &trial] {
                    const auto capability =
                        twitch_route(route) ? twitch_capability
                        : route == token_state_index || route == token_check_index
                            ? streamelements_setup::capability
                        : route == provider_index ? provider_capability
                        : route == trial_index    ? trial_capability
                        : route == setup_index    ? setup_capability
                        : route == backup_index   ? backup_routes::capability
                        : route == details_index  ? details_capability
                                                  : progress_capability;
                    const auto offers = [this](std::string_view name) {
                        return std::ranges::find(*advertised, name) != advertised->end();
                    };
                    return offers(capability) &&
                           (trial.kind == setup::Sample::Kind::cheer || offers(kinds_capability));
                },
                [this, route, &trial, &twitch_request, &result, &command, &launched, &check,
                 facts = result.facts] {
                    if (route == token_check_index) {
                        if (result.stale)
                            return sign_in_again();
                        if (check->entry)
                            return check->result ? *check->result
                                                 : public_reply::failure(409, "conflict");
                        return check_reply(result.actor, *command, facts.started, launched);
                    }
                    if (twitch_route(route))
                        return twitch_reply(result.actor, twitch_request);
                    if (route == token_state_index) {
                        // Without a channel ID the settings alone answer.
                        if (!file().streamelements_channel_id)
                            return streamelements_setup::project({});
                        const auto state =
                            streamelements.read ? streamelements.read() : std::nullopt;
                        return state ? streamelements_setup::project(*state)
                                     : public_reply::failure(503, "unavailable");
                    }
                    if (route == trial_index)
                        return setup::trial(*program->rules(), trial);
                    if (route == backup_index) {
                        const auto status =
                            result.key && backups.status ? backups.status() : std::nullopt;
                        return status ? backup_routes::project(*status, *result.key)
                                      : public_reply::failure(503, "unavailable");
                    }
                    const auto reason = program->unavailable();
                    if (route == setup_index || route == provider_index) {
                        if (reason && *reason != detail::LiveUnavailable::not_started)
                            return public_reply::failure(503, "unavailable");
                        try {
                            const auto snapshot = providers ? providers() : provider::Snapshot{};
                            if (route == provider_index)
                                return provider::project(file(), snapshot, callback.has_value());
                            auto observed = facts;
                            observed.twitch = callback.has_value();
                            observed.links = provider::links(file(), snapshot, observed.twitch);
                            std::optional<std::int64_t> utc;
                            if (!facts.started && file().timer.config.hard_end_utc_ms)
                                utc = program->sample_utc_ms();
                            // Only the number of rules can differ from file().
                            return setup::project(*program->rules(), observed, reason, utc);
                        } catch (const std::bad_alloc &) {
                            return public_reply::failure(503, "unavailable");
                        }
                    }
                    if (!reader || reason)
                        return public_reply::failure(503, "unavailable");
                    if (route == details_index)
                        return milestone::details(*reader, &file());
                    return milestone::observe(*reader, &file(), milestone::Stored{});
                });
            const auto sent = command->finish(
                reply ? std::optional(ah::OwnedReply{protected_route::encode_reply(*reply)})
                      : std::nullopt);
            if (std::holds_alternative<ah::Admitted>(sent))
                withdraw.dismiss();
        });
}

api_negotiation::Reply accepted(std::uint64_t revision) {
    return {200,
            {public_reply::no_store, public_reply::json, public_reply::nosniff},
            R"({"revision":")" + std::to_string(revision) + R"("})"};
}

// http-api-twitch-setup-v1 §2 and §4, on Qt after the unit. Neither call waits for Twitch.
api_negotiation::Reply
TimerDispatcher::twitch_reply(twitch::SessionBinding actor,
                              std::shared_ptr<twitch_setup::Request> request) const {
    if (!request) {
        // Without a configured callback address nothing is read (§4), so no port is asked.
        if (!callback)
            return twitch_setup::project({.revision = 1, .link = twitch::GrantState::uncertain},
                                         {});
        const auto state = twitch.read ? twitch.read(actor) : std::nullopt;
        return state ? twitch_setup::project(*state, callback)
                     : public_reply::failure(503, "unavailable");
    }
    if (!twitch.enter)
        return public_reply::failure(503, "unavailable");
    const auto entered = twitch.enter(std::move(actor), std::move(request));
    if (const auto *refused = std::get_if<twitch_setup::Refused>(&entered))
        return *refused == twitch_setup::Refused::conflict
                   ? public_reply::failure(409, "conflict")
                   : public_reply::failure(503, "unavailable");
    return accepted(std::get<std::uint64_t>(entered));
}

// The first step after the unit of a read that took a save. Its known commit puts the channel in
// force before any later work, and then the token. Nothing but a result stays of the check.
void TimerDispatcher::conclude(const SqliteWorkResult &work, CheckUnit &check) {
    using streamelements_setup::Entry;
    if (work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
        work.value) {
        if (check.entry == Entry::staged) {
            program->publish(work, std::move(check.next));
            streamelements.stored();
            check.result =
                streamelements_check::result("stored", check.held->entry.expected_revision + 1);
        } else if (check.entry == Entry::first_after_start) {
            check.result = streamelements_check::result("first_after_start");
        } else if (check.entry == Entry::different_after_start) {
            check.result = streamelements_check::result("different_after_start");
        }
    }
    checker->conclude(check.asked, check.result);
}

// http-api-streamelements-setup-v1 §6, on Qt after the unit. The body is decoded again from the
// command, so no queued callback holds a token. `launched` tells that this command began a check.
api_negotiation::Reply TimerDispatcher::check_reply(twitch::SessionBinding actor,
                                                    const ah::CommandHandle &command, bool started,
                                                    bool &launched) const {
    using streamelements_setup::Token;
    const auto unavailable = public_reply::failure(503, "unavailable");
    const auto view = command.input();
    const auto *bytes = std::get_if<ah::CommandView>(&view);
    auto input = bytes ? protected_post::decode_input(bytes->bytes) : std::nullopt;
    if (!input)
        return unavailable;
    const auto wipe =
        qScopeGuard([&body = input->body] { sodium_memzero(body.data(), body.size()); });
    auto request = std::make_unique<streamelements_setup::CheckRequest>();
    if (streamelements_setup::decode(input->body, *request) || !checker || !checker->ready())
        return unavailable;
    using enum streamelements_setup::CheckRequest::Kind;
    if (request->kind != begin && request->kind != save)
        return checker->answer(actor, *request);
    const auto state = streamelements.read ? streamelements.read() : std::nullopt;
    if (!state)
        return unavailable;
    if (checker->busy() ||
        (request->kind == save && request->entry.expected_revision != state->revision))
        return public_reply::failure(409, "conflict");
    const auto &current = file().streamelements_channel_id;
    if (started) {
        // After Start only the token in use can be replaced, by one for the same channel.
        const auto token = current ? state->token : Token::none;
        if (token == Token::unreadable || token == Token::unknown)
            return unavailable;
        if (token == Token::none) {
            checker->forget(); // as every new check
            return streamelements_check::result("first_after_start");
        }
    }
    launched = true;
    return checker->begin(std::move(actor), std::move(request), started, current, state->revision);
}

// http-api-streamelements-setup-v1 §2: one unit checks and writes.
void TimerDispatcher::enter_token(ah::CommandHandle handle, protected_route::Command command,
                                  std::shared_ptr<streamelements_setup::Request> request) {
    using streamelements_setup::Entry;
    auto op = std::make_shared<ah::CommandHandle>(std::move(handle));
    auto outcome = std::make_shared<streamelements_setup::Outcome>();
    (void)op->forward(
        [this, lookup = std::move(command.lookup), request,
         outcome](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            const auto now = clock->bind(context);
            *outcome = streamelements_setup::enter(policy && policy->is_current(pin), session,
                                                   lookup, *now, streamelements, *request);
            if (outcome->access == milestone::Access::permit &&
                outcome->entry == Entry::unavailable)
                session.rollback();
            else
                session.commit();
            return 1;
        },
        [this, op, request, outcome](SqliteWorkResult work) {
            const auto [access, entry] = *outcome;
            // Before the reply, and also when the client has gone or the pin has changed.
            if (work.transaction == TransactionOutcome::committed &&
                work.error == WorkError::none && work.value && entry == Entry::staged)
                streamelements.stored();
            const auto reply = milestone::complete(
                work, access, policy && policy->is_current(pin),
                [this] {
                    return std::ranges::find(*advertised, streamelements_setup::capability) !=
                           advertised->end();
                },
                [&] {
                    if (entry == Entry::staged)
                        return accepted(request->expected_revision + 1);
                    if (entry == Entry::conflict)
                        return public_reply::failure(409, "conflict");
                    return sign_in_again();
                });
            if (reply)
                (void)op->finish(ah::OwnedReply{protected_route::encode_reply(*reply)});
            else
                (void)op->finish();
        });
}

// #1588: the reads and the correction of the remaining time. The port runs a complete command and
// asks session and right itself. Any other request, and each one while the clock is not available,
// gets one read-only unit, so that session and right always come first.
void TimerDispatcher::adjust(ah::CommandHandle handle, protected_route::Command command,
                             std::span<const std::byte> body) {
    namespace http = adjustment_http;
    const bool post = command.route == adjustment_index;
    auto op = std::make_shared<Operation>(
        Operation{std::move(handle), std::move(command), {}, nullptr, nullptr, {}});
    if (!policy || !policy->is_current(pin)) {
        op->reply.emplace(public_reply::failure(503, "unavailable"));
        return Operation::settle(op);
    }
    auto request = post ? http::decode(body) : http::Request{};
    const auto off = program->unavailable();
    const bool available = !off || *off == detail::LiveUnavailable::not_started;
    if (request.command && available) {
        // The order matters: a correction in the last place of the queue would leave none for the
        // no-op, and the Host, which does not know the correction, would answer 503 although it is
        // stored. After the no-op a refused port has written nothing, so its 503 is true.
        if (!Operation::wait(op))
            return;
        auto &[actor, operation, revision, reason, delta] = *request.command;
        op->ports = std::make_unique<TimerPorts>(*program, op->command.lookup, *session_clock);
        return op->ports->adjust(
            delta, std::move(operation), std::move(revision), std::move(reason),
            [op](const AdjustResult &result) { op->reply.emplace(http::reply(result)); });
    }
    auto answer =
        std::make_shared<http::Answer>(public_reply::failure(503, "unavailable"), std::nullopt);
    (void)op->handle.forward(
        [this, op, answer, post, available,
         amount = request.amount](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            const auto now = clock->bind(context);
            const auto &lookup = op->command.lookup;
            const auto selection = op->command.route == debt_state_index
                                       ? http::Selection::with_debt
                                       : http::Selection::adjustment;
            *answer = post ? http::refuse(session, lookup, fresh_scope(), *now,
                                          file().timer.timer_ref, amount, available)
                           : http::read(session, lookup, fresh_scope(), *now, file(), selection);
            session.rollback(); // neither writes anything
            return 1;
        },
        [this, op, answer](const SqliteWorkResult &work) {
            // The clock's state counts when the read is complete, as for TimerPorts::read_state.
            const auto after = program->unavailable();
            const bool fits =
                !answer->started ||
                (*answer->started ? !after : after == detail::LiveUnavailable::not_started);
            const bool sound = work.transaction == TransactionOutcome::rolled_back &&
                               work.error == WorkError::not_committed && policy->is_current(pin);
            op->reply.emplace(fits && sound ? std::move(answer->reply)
                                            : public_reply::failure(503, "unavailable"));
            Operation::settle(op);
        });
}

void TimerDispatcher::execute(ah::CommandHandle handle, ah::CommandView view) {
    if (view.route != ah::RouteId::protected_route || !program || !program->configuration() ||
        !clock || !session_clock)
        return;
    // Before the indices below, which are those of the ordinary profile. After Continue also a
    // logout goes there, and is refused.
    if (restore && (restore->ended() || !(logout && logout->handles(view))))
        return restore->execute(std::move(handle), view);
    // One decoding chooses the route. A POST that it cannot read (allocation) ends here, because
    // each `handles` below would decode it again and does not wipe its copy of the body.
    auto input = protected_post::decode_input(view.bytes);
    auto get = input ? std::nullopt : protected_route::decode_command(view.bytes);
    if (!input && !get)
        return (void)handle.finish(ah::OwnedReply{
            protected_route::encode_reply(public_reply::failure(503, "unavailable"))});
    // First the routes with a secret, for the same reason.
    const bool token = input && input->command.route == token_enter_index;
    const bool check = input && input->command.route == token_check_index;
    if (token || check || (input && twitch_command(input->command.route))) {
        const auto wipe =
            qScopeGuard([&body = input->body] { sodium_memzero(body.data(), body.size()); });
        if (token) {
            auto request = std::make_shared<streamelements_setup::Request>();
            if (streamelements_setup::decode(input->body, *request))
                return (void)handle.finish();
            return enter_token(std::move(handle), std::move(input->command), std::move(request));
        }
        if (check) {
            streamelements_setup::CheckRequest request;
            if (streamelements_setup::decode(input->body, request))
                return (void)handle.finish();
            auto unit = std::make_shared<CheckUnit>();
            unit->asked.kind = request.kind;
            unit->asked.id = request.id;
            return read(std::move(handle), std::move(input->command), {}, {}, std::move(unit));
        }
        auto request = std::make_shared<twitch_setup::Request>();
        const auto kind = twitch_setup::Kind(input->command.route - twitch_enter_index);
        if (twitch_setup::decode(kind, input->body, *request))
            return (void)handle.finish();
        if (!policy || !policy->is_current(pin))
            return (void)handle.finish(ah::OwnedReply{
                protected_route::encode_reply(public_reply::failure(503, "unavailable"))});
        return read(std::move(handle), std::move(input->command), {}, std::move(request));
    }
    if (input && input->command.route == adjustment_index)
        return adjust(std::move(handle), std::move(input->command), input->body);
    if (get && (get->route == adjustment_state_index || get->route == debt_state_index))
        return adjust(std::move(handle), std::move(*get), {});
    if (logout && logout->handles(view)) {
        // The service publishes once at startup. Check that same pin on Qt before forwarding.
        if (!policy || !policy->is_current(pin))
            return (void)handle.finish(ah::OwnedReply{
                protected_route::encode_reply(public_reply::failure(503, "unavailable"))});
        if (checker && input)
            checker->revoke(input->command.lookup.digest);
        return logout->execute(std::move(handle), view);
    }
    // Unlike a logout, neither of these two ends a check before its work is complete.
    if (own_sessions && own_sessions->handles(view)) {
        if (!policy || !policy->is_current(pin))
            return (void)handle.finish(ah::OwnedReply{
                protected_route::encode_reply(public_reply::failure(503, "unavailable"))});
        return own_sessions->execute(std::move(handle), view);
    }
    if (link_routes && link_routes->handles(view))
        return link_routes->execute(std::move(handle), view);
    if (time_route && time_route->handles(view))
        return time_route->execute(std::move(handle), view);
    if (rules_route && rules_route->handles(view))
        return rules_route->execute(std::move(handle), view);
    if (milestones_route && milestones_route->handles(view))
        return milestones_route->execute(std::move(handle), view);
    if (backups_route && backups_route->handles(view))
        return backups_route->execute(std::move(handle), view);
    if (input && rates && input->command.route >= rates_index &&
        input->command.route < rates_index + rates::routes().size()) {
        const auto reply =
            rates::answer(*rates, rates::Route(input->command.route - rates_index), *input);
        return (void)handle.finish(
            reply ? std::optional(ah::OwnedReply{protected_route::encode_reply(*reply)})
                  : std::nullopt);
    }
    if (input && review_index && input->command.route >= review_index &&
        input->command.route < review_index + review::routes().size()) {
        review::Request request;
        if (review::decode(review::Route(input->command.route - review_index), input->body,
                           request))
            return (void)handle.finish();
        // No unit is forwarded: the service runs its own work, which a queued unit would refuse.
        return (void)handle.finish(ah::OwnedReply{protected_route::encode_reply(
            review && reader ? review({*writer, *session_clock, *reader,
                                       [this] { return policy && policy->is_current(pin); },
                                       input->command.lookup, std::move(request)})
                             : public_reply::failure(503, "unavailable"))});
    }
    std::optional<protected_route::Command> command;
    std::vector<std::byte> body;
    if (input) {
        if (input->command.route == trial_index) {
            setup::Sample trial;
            if (guided_body(input->body, trial))
                return (void)handle.finish();
            if (!policy || !policy->is_current(pin))
                return (void)handle.finish(ah::OwnedReply{
                    protected_route::encode_reply(public_reply::failure(503, "unavailable"))});
            return read(std::move(handle), std::move(input->command), std::move(trial));
        }
        if (input->command.route == start_index || input->command.route == pause_index) {
            command = std::move(input->command);
            command->route = std::uint32_t(command->route == start_index ? tl::Route::start
                                                                         : tl::Route::manual_pause);
            body = std::move(input->body);
        }
    } else {
        if (get->route == progress_index || get->route == details_index ||
            get->route == setup_index || get->route == provider_index ||
            get->route == twitch_state_index || get->route == token_state_index ||
            get->route == backup_index)
            return read(std::move(handle), std::move(*get));
        if (get->route == std::uint32_t(tl::Route::state))
            command = std::move(*get);
    }
    if (!command)
        return (void)handle.finish();
    auto op = std::make_shared<Operation>(
        Operation{std::move(handle), std::move(*command), std::move(body), nullptr, nullptr, {}});
    const auto route = op->command.route;
    const auto permission = route == std::uint32_t(tl::Route::state) ? TimerPermission::state_read
                            : route == std::uint32_t(tl::Route::start)
                                ? TimerPermission::start
                                : TimerPermission::manual_pause;
    auto checked = std::make_shared<std::optional<std::variant<std::uint64_t, TimerRefusal>>>();
    (void)op->handle.forward(
        [this, lookup = op->command.lookup, permission,
         checked](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            const auto now = clock->bind(context);
            *checked = check_timer_permission(session, lookup, fresh_scope(), *now, permission,
                                              file().timer.timer_ref);
            session.rollback(); // the check writes nothing
            return 1;
        },
        [this, op, checked](SqliteWorkResult) {
            namespace pr = public_reply;
            const TimerRefusal *refusal = nullptr;
            if (*checked)
                refusal = std::get_if<TimerRefusal>(&**checked);
            if (!*checked || refusal) {
                // TL §5: unauthenticated -> 401 with the challenge, deny -> 403, else 503.
                auto reply = pr::failure(503, "unavailable");
                if (refusal && *refusal == TimerRefusal::unauthenticated) {
                    reply = pr::failure(401, "not_authorized");
                    reply.headers.push_back({"WWW-Authenticate", "Bearer realm=\"subathon\""});
                } else if (refusal && *refusal == TimerRefusal::denied) {
                    reply = pr::failure(403, "not_authorized");
                }
                op->reply.emplace(std::move(reply));
                return Operation::settle(op);
            }
            op->ports = std::make_unique<TimerPorts>(*program, op->command.lookup, *session_clock);
            op->dispatcher = std::make_unique<tl::Dispatcher>(true, *op->ports);
            op->dispatcher->execute(op->command.route, op->body,
                                    [op](std::optional<api_negotiation::Reply> reply) {
                                        if (!op->reply)
                                            op->reply.emplace(std::move(reply));
                                    });
            Operation::settle(op);
        });
}

// The S2 readiness producer of this owner: live for the published readiness only.
class Readiness final : public sp::ReadinessProducer {
  public:
    void acknowledge(const sp::Readiness &ready) { pending_ = ready; }
    void settle(bool published) {
        if (published)
            active_ = std::move(pending_);
        pending_.reset();
    }
    sp::ReadinessState query(const sp::Readiness &request) noexcept override {
        return request == active_ || request == pending_ ? sp::ReadinessState::live
                                                         : sp::ReadinessState::unavailable;
    }

  private:
    std::optional<sp::Readiness> active_, pending_;
};

// Q3 (1467.3): wraps the login emitter. A published token is borrowed only for its digest, which
// enqueues the grant work on the writer before the reply is handed on; it is never kept.
class GrantingEmitter final : public SessionCredentialEmitter {
  public:
    using Grant = std::function<void(std::string_view token_hex)>;
    GrantingEmitter(std::shared_ptr<SessionCredentialEmitter> inner, Grant grant)
        : inner_(std::move(inner)), grant_(std::move(grant)) {}
    CredentialPublication publish(std::span<const char, 64> token_hex,
                                  const SessionCredentialMetadata &metadata,
                                  SessionClockSample publication_time) override {
        if (!inner_)
            return CredentialPublication::delivery_unknown;
        grant_({token_hex.data(), token_hex.size()});
        return inner_->publish(token_hex, metadata, publication_time);
    }

  private:
    std::shared_ptr<SessionCredentialEmitter> inner_;
    Grant grant_;
};

const char *refusal_name(OwnerSetup r) {
    switch (r) {
    case OwnerSetup::unauthenticated:
        return "unauthenticated";
    case OwnerSetup::catalog_unavailable:
        return "catalog_unavailable";
    case OwnerSetup::stale:
        return "stale";
    default:
        return "unavailable";
    }
}
} // namespace

struct Serving::Impl {
    Deployment deployment;
    std::optional<Program::Waiting> waiting; // #1877: only for the restricted profile
    std::string installation;
    QString runtime;
    const ServerFileConfiguration *configuration = nullptr;
    SqliteWriter *writer = nullptr;
    std::function<void(std::function<void()>)> drain;
    bool drained = false; // the program's drain ran (by the Host's barrier or by stop())
    // #1877: after Continue the Host stops by itself, but its teardown ends only once stop() has
    // run. So the process always sees that end, and a stop signal until then prevents the restart.
    bool restart = false, stopping = false;
    std::function<void()> held;

    QObject lifetime;
    std::shared_ptr<Readiness> readiness = std::make_shared<Readiness>();
    std::unique_ptr<sp::Policy> policy;
    sp::Identity acknowledgment = 0;
    std::shared_ptr<ar::AuthBridge> bridge;
    std::shared_ptr<CurrentSessionClock> grant_clock; // also the access resolve's and TimerPorts'
    // #1468 (1468.2 Q2): the access step's read-only session resolve on this (the policy owner)
    // thread. Declared before `host`: the transport's resolve borrows them until it is gone.
    std::unique_ptr<SqliteReader> reader;
    std::unique_ptr<SqliteReaderAccountSessionSource> sessions;
    std::unique_ptr<streamelements_check::Checker> checker; // the dispatcher borrows it
    TimerDispatcher *timer = nullptr;                       // owned by `host`

    mutable std::mutex endpoints_mutex;
    std::optional<ah::ListenerEndpoints> endpoints;
    std::vector<std::string> advertised;

    std::unique_ptr<overlay::Grants> grants;
    // Destroyed in reverse: consoles, AuthHost and its parts, then the Host. ~Impl has the signals.
    std::unique_ptr<ah::Host> host;
    std::unique_ptr<ah::StopSignalBridge> signals;
    std::unique_ptr<session_clock::HostClock> clock; // SESSION-009: the stages' current UTC
    std::shared_ptr<identity::SqlIdentityProducers> producers;
    std::shared_ptr<identity::SetupIssuer> issuer;
    std::shared_ptr<identity::InitialOwner> owner_setup;
    std::shared_ptr<local_login::LocalLoginOwner> login;
    std::shared_ptr<auth_login::LoginIssue> issue;
    std::unique_ptr<auth::AuthHost> auth;
    std::unique_ptr<identity::ConsoleAdapter> console;
    std::unique_ptr<overlay::Console> links;

    // #1877: before a replacement the installed handlers stay, also after the bridge itself, and
    // note every stop signal, so none is lost. Any other end puts the former handlers back first.
    ~Impl() {
        if (signals && replaces()) {
            signals->keep_handlers();
            return;
        }
        links.reset();
        console.reset();
        signals.reset();
    }
    bool replaces() const { return restart && drained && !ah::StopSignalBridge::signalled(); }
    std::optional<ah::ListenerEndpoints> listening() const {
        std::lock_guard lock(endpoints_mutex);
        return endpoints;
    }
    void drain_once(std::function<void()> done) {
        if (drained)
            return done();
        drained = true;
        if (checker)
            checker->stop();
        drain(std::move(done));
    }
    void restart_once() {
        if (std::exchange(restart, true))
            return;
        login->shutdown(); // No sign-in changes the store from here on, also one that runs.
        end_service(QDeadlineTimer(qint64(deployment.host.limits.handoff_ms)));
    }
    // On a later turn, once the connections have the replies of the running commands: the transport
    // writes none after a stop. Other clients delay it by no more than a reply may take.
    void end_service(QDeadlineTimer until) {
        QTimer::singleShot(1, &lifetime, [this, until] {
            if (host->inspect().associations && !until.hasExpired())
                return end_service(until);
            host->request_stop();
        });
    }
    // Q3: one grant work on the writer for a published owner-login token.
    void grant(std::string_view token_hex);
    // Tears down the composition after a refusal: no listener, no console.
    void discard() {
        links.reset();
        console.reset();
        signals.reset();
        auth.reset();
        issue.reset();
        login.reset();
        owner_setup.reset();
        issuer.reset();
        producers.reset();
        clock.reset();
        timer = nullptr;
        host.reset();
        sessions.reset();
        reader.reset();
    }
    // Owner loop, like Program::await_entry: storage activation or the started Host's refusal.
    void await(std::function<void(Serve, std::string)> done);
    void await_stop(std::function<void()> done);
};

void Serving::Impl::grant(std::string_view token_hex) {
    const auto prepared = prepare_account_session(token_hex);
    const auto *digest = std::get_if<AccountSessionDigest>(&prepared);
    if (!digest) {
        qWarning("permissions.provision_refused unauthenticated");
        return;
    }
    AccountSessionReadScope scope;
    randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
    // The writer returns a value only after a commit; a refusal rolls back, so the body's
    // result reaches the completion through `outcome`.
    auto outcome = std::make_shared<std::optional<OwnerSetup>>();
    const auto admitted = writer->enqueue_work(
        [request = SessionLookupRequest{installation, *digest}, scope, operation = fresh_ref(),
         clock = grant_clock, file = configuration,
         outcome](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            const auto result = provision_owner_permissions(session, request, scope, *clock, *file,
                                                            operation, pristine_reference_head);
            if (result == OwnerSetup::staged)
                session.commit();
            else
                session.rollback();
            *outcome = result;
            return int(result);
        },
        [outcome](SqliteWorkResult r) {
            const bool ran =
                *outcome && (**outcome == OwnerSetup::staged
                                 ? r.error == WorkError::none
                                 : r.error == WorkError::not_committed &&
                                       r.transaction == TransactionOutcome::rolled_back);
            const auto result = ran ? **outcome : OwnerSetup::unavailable;
            if (ran && result == OwnerSetup::staged &&
                r.transaction == TransactionOutcome::committed)
                return;
            // already_provisioned is silent; not_owner is no owner login, so no trigger.
            if (ran &&
                (result == OwnerSetup::already_provisioned || result == OwnerSetup::not_owner))
                return;
            qWarning("permissions.provision_refused %s",
                     refusal_name(result == OwnerSetup::staged ? OwnerSetup::unavailable : result));
        });
    if (admitted != StorageError::none)
        qWarning("permissions.provision_refused unavailable");
}

void Serving::Impl::await(std::function<void(Serve, std::string)> done) {
    const auto s = host->inspect();
    if (s.state == ah::State::serving && s.storage_active) {
        const auto e = listening();
        // Log the loopback HTTP port, ephemeral unless fixed by --deployment.
        qInfo("listening %s:%u", e ? e->address.data() : "", e ? unsigned(e->http_port) : 0U);
        if (!deployment.edge)
            qInfo("auth.unavailable: no edge facts; network sign-in and owner setup are off");
        return done(Serve::serving, deployment.edge ? "" : "auth.unavailable");
    }
    if (s.state == ah::State::stopped || s.state == ah::State::failed) {
        discard();
        return done(Serve::refused, "host.refused");
    }
    QTimer::singleShot(1, &lifetime,
                       [this, done = std::move(done)]() mutable { await(std::move(done)); });
}

void Serving::Impl::await_stop(std::function<void()> done) {
    const auto state = host->inspect().state;
    if (state == ah::State::stopped || state == ah::State::failed)
        return drain_once(std::move(done));
    QTimer::singleShot(1, &lifetime,
                       [this, done = std::move(done)]() mutable { await_stop(std::move(done)); });
}

Serving::Serving(Deployment d) : impl_(std::make_unique<Impl>()) {
    impl_->deployment = std::move(d);
}
Serving::~Serving() = default;

void Serving::start(const Program::Waiting &copy, Program &program,
                    std::function<void(Serve, std::string)> done) {
    start(impl_->waiting.emplace(copy).bound(program), std::move(done));
}

bool Serving::replaces() const { return impl_->replaces(); }

void Serving::start(const Program::Bound &bound, std::function<void(Serve, std::string)> done) {
    auto &i = *impl_;
    const auto &d = i.deployment;
    i.installation = bound.installation;
    i.runtime = bound.runtime_directory;
    i.configuration = &bound.configuration;
    i.writer = &bound.writer;
    i.drain = bound.drain;
    const auto refuse = [&i, &done](Serve s, const char *reason) {
        i.discard();
        done(s, reason);
    };
    const bool restricted = i.waiting.has_value();
    // Q2 (1467.3): network AUTH needs the edge facts; the listener stays loopback.
    if ((d.network_auth || restricted) && !d.edge)
        return refuse(Serve::refused, "auth.unavailable");
    // IE C1 and the listener scratch parent: both need a folder that is the server user's only.
    // The runtime directory is tightened to owner-only when that user owns it; otherwise the
    // transport or listen() refuses.
    if (struct stat st{}; ::stat(QFile::encodeName(i.runtime).constData(), &st) == 0 &&
                          S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 077))
        (void)::chmod(QFile::encodeName(i.runtime).constData(), st.st_mode & 0700);

    std::vector<std::string_view> enabled;
    if (restricted)
        enabled = {login_capability, restore_routes::capability};
    else if (d.edge)
        enabled = {progress_capability,
                   tl::capability,
                   owner_setup_capability,
                   login_capability,
                   setup_capability,
                   trial_capability,
                   provider_capability,
                   overlay_links::capability,
                   twitch_capability,
                   streamelements_setup::capability,
                   review::capability,
                   setup_time::capability,
                   setup_rules::capability,
                   details_capability,
                   setup_milestones::capability,
                   backup_routes::capability,
                   backup_routes::settings_capability,
                   backup_routes::now_capability,
                   adjustment_http::capability,
                   review::credited_capability,
                   adjustment_http::debt_capability,
                   review::refund_capability,
                   rates::capability,
                   review::previews_capability,
                   setup_rules::live_capability,
                   kinds_capability,
                   logout_route::capability};
    auto profile = api_negotiation::make_profile(true, enabled, d.origin);
    if (!std::holds_alternative<api_negotiation::Profile>(profile))
        return refuse(Serve::refused, "host.refused");
    i.advertised = std::get<api_negotiation::Profile>(profile).advertised();
    auto options = d.host;
    options.store_path.clear();
    options.installation = bound.installation;
    options.public_routes = ah::compose_public_routes(
        std::get<api_negotiation::Profile>(std::move(profile)), overlay_assets::built());
    if (restricted) // Negotiation comes first. No page follows it.
        options.public_routes.erase(options.public_routes.begin() + 1, options.public_routes.end());

    i.policy = sh::compose_policy(i.lifetime, {1, d.edge ? d.edge->facts.installation : 1},
                                  i.readiness, i.readiness);
    if (!i.policy)
        return refuse(Serve::refused, "host.refused");
    auto observe = [&i](const ah::ListenerEndpoints &e) {
        std::lock_guard lock(i.endpoints_mutex);
        i.endpoints = e;
    };
    ah::Result<std::unique_ptr<ah::Transport>> transport = ah::Failure::unavailable;
    if (d.edge) {
        protected_post::Composition composition;
        composition.base.commands = {{std::string(timer_state_target), false},
                                     {std::string(progress_target), false},
                                     {std::string(setup_target), false},
                                     {std::string(provider_target), false},
                                     {std::string(overlay_links::state_target), false},
                                     {std::string(twitch_state_target), false},
                                     {std::string(streamelements_setup::state_target), false},
                                     {std::string(setup_time::state_target), false},
                                     {std::string(setup_rules::target), false},
                                     {std::string(details_target), false},
                                     {std::string(setup_milestones::target), false},
                                     {std::string(backup_routes::status_target), false},
                                     {std::string(backup_routes::settings_target), false},
                                     {std::string(adjustment_http::state_target), false},
                                     {std::string(adjustment_http::debt_target), false}};
        composition.posts = {
            {std::string(timer_start_target), false, nullptr},
            {std::string(timer_pause_target), false, nullptr},
            {std::string(trial_target), false, check_guided},
            {std::string(twitch_enter_target), true,
             twitch_setup::check<twitch_setup::Application>},
            {std::string(twitch_start_target), false, twitch_setup::check<twitch_setup::Start>},
            {std::string(twitch_complete_target), false,
             twitch_setup::check<twitch_setup::Complete>},
            {std::string(streamelements_setup::token_target), true, streamelements_setup::check},
            {std::string(streamelements_setup::check_target), true,
             streamelements_setup::check_request},
            {std::string(adjustment_http::command_target), false, adjustment_http::check_body}};
        const auto logout_index =
            restricted ? restore_routes::logout_index
                       : static_cast<std::uint32_t>(composition.base.commands.size() +
                                                    composition.posts.size());
        composition.posts.push_back(logout_route::route());
        const overlay_links::Routes link_routes{overlay_links_index, logout_index + 1,
                                                logout_index + 2};
        for (const auto target : {overlay_links::issue_target, overlay_links::revoke_target})
            composition.posts.push_back({std::string(target), false, overlay_links::check_body});
        const setup_time::Routes time_routes{setup_time_index, link_routes.revoke + 1};
        composition.posts.push_back(
            {std::string(setup_time::save_target), false, setup_time::check_body});
        const setup_rules::Routes rules_routes{setup_rules_index, time_routes.save + 1,
                                               time_routes.save + 2, time_routes.save + 3};
        composition.posts.push_back({std::string(setup_rules::try_target), false, check_trial});
        composition.posts.push_back(
            {std::string(setup_rules::draft_target), false, rule_draft::check_body});
        composition.posts.push_back(
            {std::string(setup_rules::save_target), false, rule_draft::check_save_body});
        const setup_milestones::Routes milestones_routes{setup_milestones_index,
                                                         rules_routes.save + 1};
        composition.posts.push_back(
            {std::string(setup_milestones::save_target), false, setup_milestones::check_body});
        const backup_routes::Routes backups_routes{
            backup_settings_index, milestones_routes.save + 1, milestones_routes.save + 2};
        composition.posts.push_back(
            {std::string(backup_routes::save_target), false, backup_routes::check_body});
        composition.posts.push_back(
            {std::string(backup_routes::now_target), false, backup_routes::check_now});
        std::ranges::copy(review::routes(), std::back_inserter(composition.posts));
        std::ranges::copy(rates::routes(), std::back_inserter(composition.posts));
        const auto own_index =
            static_cast<std::uint32_t>(composition.base.commands.size() + composition.posts.size());
        std::ranges::copy(logout_route::own_routes(), std::back_inserter(composition.posts));
        if (restricted) {
            composition.base.commands = {{std::string(restore_routes::review_target), false}};
            composition.posts = {
                {std::string(restore_routes::continue_target), false, restore_routes::check_body},
                logout_route::route()};
        }

        session_access::Composition access;
        access.registry = d.edge->registry;
        access.facts = d.edge->facts;
        access.publish = [&i, logout_index, own_index, link_routes, time_routes, rules_routes,
                          milestones_routes,
                          backups_routes](session_ingress::Binding &b, const sp::Facts &f) {
            const sh::BindingIdentities ids{f.foundation, f.native_abi, f.forwarding_grammar};
            const auto pin =
                sh::publish(*i.policy, &b, f, ids, {{ids.foundation}, {ids.abi}, {ids.grammar}},
                            ++i.acknowledgment, false,
                            [&i](const sp::Readiness &r) { i.readiness->acknowledge(r); });
            i.readiness->settle(pin != nullptr);
            if (pin) {
                i.timer->policy = i.policy.get();
                i.timer->pin = pin;
                i.timer->review_index = backups_routes.now + 1;
                i.timer->logout.emplace(logout_index,
                                        logout_route::Ports{i.installation, pin->reference,
                                                            SessionLifecycleLimits{}, i.clock.get(),
                                                            session_store});
                const auto current = [&i, pin] { return i.policy->is_current(pin); };
                if (i.waiting) {
                    i.timer->restore.emplace(
                        restore_review::Ports{*i.waiting, *i.grant_clock, current},
                        [&i] { i.restart_once(); });
                    return pin;
                }
                i.timer->own_sessions.emplace(
                    own_index,
                    logout_route::Ports{i.installation, pin->reference, SessionLifecycleLimits{},
                                        i.clock.get(), session_store, current,
                                        [&i](const AccountSessionDigest &digest) {
                                            if (i.checker)
                                                i.checker->revoke(digest);
                                        }},
                    true);
                const auto owner_at = [&i, pin](CurrentSessionClock &now,
                                                const SqliteWorkSession &session,
                                                const SessionLookupRequest &lookup,
                                                const milestone::Permission &act) {
                    SqliteAccountSessionUnit accounts(session, fresh_scope());
                    return milestone::authorize(
                        i.policy->is_current(pin), lookup, accounts, now, [&](const auto &actor) {
                            const auto access = setup_owner(session, actor);
                            return access == milestone::Access::permit ? act(actor) : access;
                        });
                };
                const auto owner = [&i, owner_at](SqliteWorkContext &context, const auto &session,
                                                  const auto &lookup, const auto &act) {
                    return owner_at(*i.clock->bind(context), session, lookup, act);
                };
                // Outside a unit of the Host, whose clock knows only those.
                i.timer->rates_index =
                    i.timer->review_index + std::uint32_t(review::routes().size());
                i.timer->rates.emplace(rates::Ports{
                    *i.writer, i.deployment.rates,
                    [&i, owner_at](const auto &session, const auto &lookup, const auto &act) {
                        return owner_at(*i.grant_clock, session, lookup, act);
                    }});
                i.timer->link_routes.emplace(
                    link_routes,
                    overlay_links::Ports{i.grants.get(),
                                         f.origin == i.deployment.origin ? f.origin : std::string{},
                                         current, owner});
                const auto configuration = [program = i.timer->program] {
                    return program->configuration();
                };
                const auto publish = [program = i.timer->program](const SqliteWorkResult &work,
                                                                  auto next) {
                    program->publish(work, std::move(next));
                };
                i.timer->time_route.emplace(
                    time_routes, setup_time::Ports{i.installation, configuration, publish,
                                                   utc_clock(i.grant_clock), current, owner});
                i.timer->rules_route.emplace(rules_routes,
                                             setup_rules::Ports{i.installation, *i.timer->program,
                                                                utc_clock(i.grant_clock), current,
                                                                owner, trial_body});
                i.timer->milestones_route.emplace(
                    milestones_routes, setup_time::Ports{i.installation, configuration, publish,
                                                         utc_clock(i.grant_clock), current, owner});
                i.timer->backups_route.emplace(
                    backups_routes,
                    backup_routes::SettingsPorts{
                        i.installation, configuration,
                        [program = i.timer->program] { return program->backup_settings(); },
                        [program = i.timer->program](const auto &work, const auto &next) {
                            program->publish_backups(work, next);
                        },
                        utc_clock(i.grant_clock), current, owner, i.deployment.backups.back_up,
                        i.deployment.backups.manual_state});
            }
            return pin;
        };
        access.policy = i.policy.get();
        access.installation_ref = bound.installation;
        // #1468 (1468.2 Q2): the access step resolves over a read-only reader of the store with
        // the writer path's SessionLimits; the command's unit resolves again (TimerDispatcher).
        i.grant_clock =
            std::make_shared<session_clock::Monitor>(session_clock::linux_observations());
        i.reader = std::make_unique<SqliteReader>();
        if (i.reader->open(bound.database) != StorageError::none)
            return refuse(Serve::refused, "host.refused");
        i.sessions = std::make_unique<SqliteReaderAccountSessionSource>(*i.reader, fresh_scope());
        access.resolve = [&i](const SessionLookupRequest &request, bool require_fresh) {
            return resolve_current_account_session(request, require_fresh, *i.sessions,
                                                   *i.grant_clock, SessionLimits{});
        };
        i.bridge = std::make_shared<ar::AuthBridge>(restricted);
        composition.base.access = std::move(access);
        composition.auth = i.bridge;
        transport =
            protected_post::make_drogon_transport(d.listeners, observe, std::move(composition));
    } else {
        transport = ah::make_drogon_transport(d.listeners, observe);
    }
    if (!std::holds_alternative<std::unique_ptr<ah::Transport>>(transport))
        return refuse(Serve::refused, "host.refused");
    auto timer = std::make_unique<TimerDispatcher>();
    timer->program = &bound.program;
    timer->reader = i.reader.get();
    timer->providers = d.providers;
    timer->twitch = d.twitch;
    // A deployment that was not bound has the address of the file alone.
    timer->callback = d.twitch_callback ? d.twitch_callback
                                        : bound.configuration.twitch_installation_callback_url;
    timer->streamelements = d.streamelements;
    if (!restricted)
        i.checker = std::make_unique<streamelements_check::Checker>(d.check_io);
    timer->checker = i.checker.get();
    timer->review = d.review;
    timer->backups = d.backups;
    timer->writer = &bound.writer;
    timer->advertised = &i.advertised;
    timer->session_clock = i.grant_clock.get();
    i.timer = timer.get();
    if (!restricted)
        i.grants = std::make_unique<overlay::Grants>(
            bound.installation,
            [&program = bound.program](auto work, auto complete) {
                return program.enqueue(std::move(work), std::move(complete));
            },
            overlay::Sources{utc_clock(i.grant_clock)});
    if (!restricted && d.edge && d.edge->facts.origin == d.origin &&
        !overlay_transport::install(*std::get<std::unique_ptr<ah::Transport>>(transport),
                                    overlay_ports(bound.program, *i.reader, *i.grants)))
        return refuse(Serve::refused, "host.refused");
    i.host = std::make_unique<ah::Host>(
        std::move(options), std::move(std::get<std::unique_ptr<ah::Transport>>(transport)),
        std::move(timer), ah::ProductionStore{bound.writer, [&i](std::function<void()> drained) {
                                                  if (i.restart && !i.stopping)
                                                      i.held = std::move(drained);
                                                  else
                                                      i.drain_once(std::move(drained));
                                              }});

    i.clock = std::make_unique<session_clock::HostClock>(*i.host);
    i.timer->clock = i.clock.get();
    // AUTH (#1280) and M4 (IE): one AuthHost on the Host; its elapsed source is the Host's.
    i.producers = std::make_shared<identity::SqlIdentityProducers>();
    auth::AuthPorts ports{{}, i.producers};
    auth::GuardedPorts guarded;
    if (!restricted) {
        i.issuer = std::make_shared<identity::SetupIssuer>();
        identity::InitialOwner::Seams seams;
        if (i.bridge)
            seams.output = i.bridge->secret_output();
        i.owner_setup = std::make_shared<identity::InitialOwner>(std::move(seams));
        guarded.dispatchers[auth::GuardedPurpose::initial_owner] = i.owner_setup;
        guarded.dispatchers[auth::GuardedPurpose::issue_setup] = i.issuer;
        guarded.producers[auth::GuardedPurpose::initial_owner] = i.producers;
        guarded.producers[auth::GuardedPurpose::issue_setup] =
            std::make_shared<identity::SqlIdentityProducers>(combined_permission_graph_trust());
        guarded.candidate_keys = identity::random_candidate_keys();
    }
    if (d.edge) {
        i.login = std::make_shared<local_login::LocalLoginOwner>();
        auth_login::IssuePorts issue_ports;
        issue_ports.installation_ref = bound.installation;
        issue_ports.lifetime_policy_ref = lifetime_policy_ref;
        issue_ports.store = session_store;
        issue_ports.record_identity = [](const auth::LifecycleWorkIdentity &) {
            return std::optional<LifecycleRecordIdentity>({fresh_ref(), fresh_ref()});
        };
        i.issue = std::make_shared<auth_login::LoginIssue>(
            i.login,
            [&i] {
                return std::make_shared<GrantingEmitter>(
                    i.bridge->claim_login_emitter(),
                    [&i](std::string_view token_hex) { i.grant(token_hex); });
            },
            std::move(issue_ports));
        i.login->set_handoff(i.issue);
        ports.dispatchers[auth::AuthPurpose::sign_in] = i.login;
        ports.lifecycle = i.issue;
    }
    i.auth =
        std::make_unique<auth::AuthHost>(*i.host, *i.policy, std::move(ports), std::move(guarded));
    if (d.edge) {
        if (!std::holds_alternative<auth::BudgetRegistered>(i.auth->register_budget(d.edge->edge)))
            return refuse(Serve::refused, "auth.budget_unavailable");
        i.bridge->bind(
            *i.auth, [&i](auth::AuthRequestHandle q) { i.issue->start_original(std::move(q)); },
            [&i](auth::AuthRequestHandle q) { (void)i.owner_setup->start(std::move(q)); });
    }
    if (!restricted) {
        i.console = std::make_unique<identity::ConsoleAdapter>(
            *i.auth, *i.issuer,
            identity::ConsoleOptions{QDir(i.runtime).filePath(console_socket_name), geteuid()});
        i.links = std::make_unique<overlay::Console>(
            QDir(i.runtime).filePath(overlay::socket_name), geteuid(),
            d.edge && d.edge->facts.origin == d.origin ? d.origin : std::string{},
            [&i](overlay::Projection p, overlay::Deliver deliver) {
                if (i.host->inspect().state != ah::State::serving)
                    return deliver({});
                i.grants->issue(p, [&i, deliver = std::move(deliver)](std::string_view token) {
                    if (i.links && i.host->inspect().state == ah::State::serving)
                        deliver(token);
                });
            });
        if (!i.console->listen() || !i.links->listen())
            return refuse(Serve::console_unavailable, "console.unavailable");
    }
    if (d.stop_on_signal) { // 1464.4: on the Qt main thread before any framework thread
        i.signals = std::make_unique<ah::StopSignalBridge>(*i.host);
        if (!std::holds_alternative<ah::StartAccepted>(i.signals->install()))
            return refuse(Serve::refused, "host.refused");
    }
    const auto started = i.host->start({});
    if (const auto *failure = std::get_if<ah::Failure>(&started)) {
        if (*failure == ah::Failure::invalid_options)
            return refuse(Serve::invalid_options, "host.invalid_options");
        return refuse(Serve::refused, "host.refused");
    }
    i.await(std::move(done));
}

void Serving::stop(std::function<void()> drained) {
    auto &i = *impl_;
    i.stopping = true;
    i.links.reset();
    i.console.reset();
    if (i.checker)
        i.checker->stop();
    if (!i.host) {
        if (i.drain)
            return i.drain_once(std::move(drained));
        return drained();
    }
    i.host->request_stop();
    if (auto held = std::exchange(i.held, {}))
        i.drain_once(std::move(held));
    i.await_stop(std::move(drained));
}

const api_host::Host *Serving::host() const { return impl_->host.get(); }

std::optional<api_host::ListenerEndpoints> Serving::endpoints() const { return impl_->listening(); }

std::vector<std::string> Serving::advertised() const { return impl_->advertised; }

} // namespace subathon::server::program
