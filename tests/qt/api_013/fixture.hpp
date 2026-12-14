// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 (#600) T1a fixture. It reuses the host suite's real store, writer, elapsed
// source and fake IO owner, adds a seeded SESSION-010 policy, a scripted consumer, a
// fake ACCESS-001 directory (port behaviour only) and the test-only simulated producer
// and budget (R4, G4). Expected values come from the contract files, never the host.
#pragma once
#include "../../acceptance/session_policy_candidate.hpp"
#include "../support/api_host_fixture.hpp"
#include "auth_access.hpp"
#include "test_grammar.hpp"

namespace api013 {
using namespace api_host_fixture;
namespace auth = host::auth;
namespace sp = session_policy;
namespace si = session_ingress;
using auth::AuthFailure;
using auth::ReplyKind;
using auth::StageKind;
using AuthAccess = auth::testing::AuthAccess;
constexpr std::uint64_t ms = 1000000; // elapsed nanoseconds per millisecond
namespace tg = si::testing;

// #1129 (route 1-A) twins (H3, 1129.11 (a)): while set, every AuthRig built admits Q on the
// real path (the AUTH hook, the host's reservation port and TG on the peer's IO owner, then
// try_begin_auth on Qt) instead of the simulated producer. Default off; only twins set it.
inline bool real_mode = false;
struct RealMode {
    RealMode() { real_mode = true; }
    ~RealMode() { real_mode = false; }
    RealMode(const RealMode &) = delete;
    RealMode &operator=(const RealMode &) = delete;
};
// Each real-path IO step of this process: whether its reservation succeeded (I44, E8b).
inline std::vector<bool> io_reserved;

template <class T> T ok(auth::AuthResult<T> r, const char *where) {
    if (std::holds_alternative<host::NotImplemented>(r))
        throw AssertionFailure(std::string("UNIMPLEMENTED API-013 auth host: ") + where);
    require(std::holds_alternative<T>(r), where);
    return std::get<T>(std::move(r));
}
// An exact refusal: the whole AuthFailure token, not a family.
template <class T> void refused(const auth::AuthResult<T> &r, AuthFailure f, const char *where) {
    if (std::holds_alternative<host::NotImplemented>(r))
        throw AssertionFailure(std::string("UNIMPLEMENTED API-013 auth host: ") + where);
    require(std::holds_alternative<AuthFailure>(r) && std::get<AuthFailure>(r) == f, where);
}
struct LiveReadiness final : sp::ReadinessProducer {
    sp::ReadinessState query(const sp::Readiness &) noexcept override {
        return sp::ReadinessState::live;
    }
};
// Fake ACCESS-001 directory: selection -> account, port behaviour only (C:366-367).
struct Directory final : auth::DirectoryPort {
    std::map<std::string, std::string, std::less<>> accounts{{"alice", "A"}, {"nobody", "Z"}};
    unsigned calls = 0;
    std::function<void()> during; // HC17 re-entry from inside the port, run once
    auth::DirectoryAnswer resolve(std::string_view, std::string_view s) override {
        ++calls;
        if (auto f = std::exchange(during, {}))
            f();
        const auto f = accounts.find(s);
        if (f == accounts.end())
            return AccountSessionReadFailure::missing;
        return auth::DirectoryEntry{f->second, "b1", "r1"};
    }
};
// Scripted consumer (simulation of ACCESS-008). Body and completion are per test.
struct Consumer final : auth::AuthStageDispatcher {
    std::function<std::optional<host::OwnedReply>(auth::AuthExecution &, auth::StageView)> body;
    std::function<void(auth::AuthCompletion &, const auth::StageResultView &)> done;
    std::vector<auth::AuthSettlementView> settled;
    std::vector<std::uint64_t> stages;
    unsigned bodies = 0, completions = 0;
    CallbackFailure failures;
    std::optional<host::OwnedReply> execute(auth::AuthExecution &e, auth::StageView v) override {
        ++bodies;
        stages.push_back(v.stage);
        return failures.call([&] { return body ? body(e, v) : std::optional{reply("env")}; });
    }
    // RC20: the compiled stage-kind list, read once at binding; a row narrows it before
    // start_auth. All six by default, so the other rows keep their registration.
    std::vector<StageKind> kinds{StageKind::initial_read,        StageKind::accept_verified,
                                 StageKind::upgrade_read,        StageKind::upgrade_check_before,
                                 StageKind::upgrade_check_after, StageKind::save_upgrade};
    std::span<const StageKind> stage_kinds() const noexcept override { return kinds; }
    bool throw_settle = false; // HC44: an unexpected consumer exception (C:183-191)
    void settle(const auth::AuthSettlementView &v) override {
        settled.push_back(v);
        if (throw_settle)
            throw std::runtime_error("synthetic settle failure");
    }
    void complete(auth::AuthCompletion &c, const auth::StageResultView &v) override {
        ++completions;
        failures.call([&] {
            if (done)
                done(c, v);
        });
    }
};
// The bound read of the original selection, as a consumer body makes it (C:358-359).
inline auth::AuthResult<auth::BoundRead> bound_read(auth::AuthExecution &e) {
    auto d = e.directory().resolve_original_username();
    if (const auto *f = std::get_if<AuthFailure>(&d)) // the directory's own refusal
        return *f;
    if (std::holds_alternative<host::NotImplemented>(d))
        return host::NotImplemented{};
    return e.credentials().read_bound_local_credential();
}
struct AuthRig : Rig {
    std::shared_ptr<LiveReadiness> readiness = std::make_shared<LiveReadiness>();
    std::unique_ptr<sp::Policy> policy;
    std::shared_ptr<Consumer> consumer = std::make_shared<Consumer>();
    std::shared_ptr<Directory> directory = std::make_shared<Directory>();
    std::unique_ptr<auth::AuthHost> auth_host;
    std::optional<std::uint64_t> edge = 16000 * ms; // C:582-584 simulated edge deadline
    std::vector<auth::AuthPurpose> registered{auth::AuthPurpose::sign_in}; // HC41
    bool producer = true, budget = true; // false: never registered (R4 interim, G4)
    std::string selection = "alice", password = "synthetic-pw";
    std::uint64_t sequence = 0;
    // #1129 route 1-A: the real path, the test grammar and the host's port, counted.
    bool real = real_mode;
    std::shared_ptr<tg::TestGrammar> grammar = std::make_shared<tg::TestGrammar>();
    std::shared_ptr<tg::CountingPort> port;
    explicit AuthRig(std::function<void(host::Options &)> configure = {})
        : Rig("current", std::move(configure)) {
        const sp::Facts f = session_policy_candidate::Facts{};
        policy = sp::Policy::seed_for_test(
            {1, 1}, {8, 8, 8}, readiness, 1, f,
            {{{1, 41}, 42}, 21, f.profile, f.listener, f.configuration, f.address});
        require(policy && policy->acquire(), "Seeded SESSION-010 policy g1");
    }
    ~AuthRig() { auth_host.reset(); }
    void start_auth() {
        start();
        at(1000);
        auth::AuthPorts ports{{}, directory};
        for (const auto purpose : registered)
            ports.dispatchers[purpose] = consumer;
        auth_host = std::make_unique<auth::AuthHost>(*instance, *policy, std::move(ports));
        port = std::make_shared<tg::CountingPort>(auth_host->reservation_port());
        if (producer && !real)
            AuthAccess::register_simulated_producer(*auth_host, [this](const auto &) {
                return std::optional<auth::testing::SimulatedInput>{{selection, password}};
            });
        if (budget)
            AuthAccess::register_simulated_budget(*auth_host, [this] { return edge; });
    }
    void at(std::uint64_t t_ms) { elapsed->now = t_ms * ms; }
    si::Handoff handoff() {
        const auto pin = policy->acquire();
        require(pin != nullptr, "Current pin");
        std::array<char, 46> address{'1', '2', '7', '.', '0', '.', '0', '.', '1'};
        return {si::Outcome{AccountTransportResult{BrowserSignInGuard{pin->reference}}},
                {pin, 1, 1, ++sequence, address, 40000, 0, 0}};
    }
    auth::AuthResult<auth::AuthRequestHandle> begin(const host::PeerLease &p) {
        if (real) {
            auto io = io_step(p);
            return auth_host->try_begin_auth(std::move(io.token), io.handoff,
                                             auth::AuthPurpose::sign_in);
        }
        auto token = transport->on_io(
            [&] { return success(transport->ingress->auth_peer(p), "IO auth peer token"); });
        return auth_host->try_begin_auth(std::move(token), handoff(), auth::AuthPurpose::sign_in);
    }
    // Admits Q and ends its password work at once, so the permit is free afterwards.
    auth::AuthRequestHandle admit(const host::PeerLease &p, bool end_work = true) {
        auto q = ok(begin(p), "Admit Q");
        if (end_work)
            q.end_password_work();
        return q;
    }
    auth::testing::AuthInspection inspect_auth() const { return AuthAccess::inspect(*auth_host); }
    void wait(const std::function<bool()> &f, const char *where) {
        require(QTest::qWaitFor(
                    [&] {
                        consumer->failures.check();
                        return f();
                    },
                    wait_ms),
                where);
    }
    // One ordinary command that runs the given SQL through the actual private writer.
    void change(const host::PeerLease &p, std::vector<QString> sql) {
        dispatch->body = [sql](SqliteWorkContext c) -> QVariant {
            const auto s = c.begin();
            account_sessions_fixture::Cleanup cleanup{s};
            for (const auto &q : sql)
                (void)s.execute({q, {}});
            s.commit();
            return 1;
        };
        // Owned result state: a late completion after an early exit writes here, never
        // into this frame. The guard clears the completion hook on every exit; the body
        // runs on the writer and stays until the next change replaces it.
        const auto committed = std::make_shared<bool>(false);
        dispatch->completion = [committed](host::CommandHandle &h, const SqliteWorkResult &w) {
            *committed = w.transaction == TransactionOutcome::committed &&
                         w.error == WorkError::none && w.value.has_value();
            success(h.finish(), "Change command ends");
        };
        struct Clear {
            Dispatcher &d;
            ~Clear() { d.completion = {}; }
        } clear{*dispatch};
        const auto n = dispatch->completions + 1;
        success(submit(p, "S"), "Ordinary change command");
        wait(
            [&] {
                dispatch->failures.check(); // ordinary command assertions surface here
                return dispatch->completions >= n;
            },
            "Ordinary change completes");
        dispatch->body = {}; // T600-16: only after the completion wait succeeded
        require(*committed, "Ordinary change committed its SQL");
    }
    // Publishes g2 with an effective change (C:258-264): the g1 pin stops being current.
    void publish_g2() {
        sp::Facts f = session_policy_candidate::Facts{};
        f.limits.result_bytes = 1;
        const auto attempt = policy->suspend();
        require(attempt.has_value(), "Suspend g1 for a publish");
        const auto candidate = policy->validate(*attempt, f);
        require(candidate.has_value(), "Validate g2 facts");
        require(policy->publish(*attempt, {*candidate, 22, f.profile, f.listener, f.configuration,
                                           f.address}) != nullptr,
                "Publish g2");
    }
    // #1129 route 1-A harness. The handoff of a request pinned to `pin` (null allowed).
    si::Handoff handoff_for(sp::Pin pin) {
        std::array<char, 46> address{'1', '2', '7', '.', '0', '.', '0', '.', '1'};
        const auto ref = pin ? pin->reference : std::string("g0");
        return {si::Outcome{AccountTransportResult{BrowserSignInGuard{ref}}},
                {std::move(pin), 1, 1, ++sequence, address, 40000, 0, 0}};
    }
    struct Io {
        host::AuthPeer token;
        si::Handoff handoff;
    };
    // The IO step on the peer's IO owner in the binding's order: the AUTH hook over `body`
    // (scope pin, binding's current pin), then the inert token (§R4; §R5 transport).
    Io io_step(const host::PeerLease &p, std::string body, sp::Pin scope, sp::Pin current) {
        const auto calls = port->calls.load(), refusals = port->refusals.load();
        auto io = transport->on_io([&] {
            auto h = handoff_for(scope);
            h.job = si::AuthHook{grammar, port}.run(scope, current, tg::raw(body));
            auto token = success(transport->ingress->auth_peer(p), "IO auth peer token");
            return Io{std::move(token), std::move(h)};
        });
        io_reserved.push_back(port->calls.load() == calls + 1 && port->refusals.load() == refusals);
        return io;
    }
    // The rig's selection and password through TG under the current pin.
    Io io_step(const host::PeerLease &p) {
        const auto pin = policy->acquire();
        require(pin != nullptr, "Current pin");
        return io_step(p, tg::tg_body(selection, password), pin, pin);
    }
    auth::AuthResult<auth::AuthRequestHandle> qt_step(Io &io) {
        return auth_host->try_begin_auth(std::move(io.token), io.handoff,
                                         auth::AuthPurpose::sign_in);
    }
    // Job releases the observer sees (watch_releases): the region size and whether all zero.
    struct Region {
        std::size_t size;
        bool zero;
    };
    std::shared_ptr<std::mutex> regions_mutex = std::make_shared<std::mutex>();
    std::shared_ptr<std::vector<Region>> regions = std::make_shared<std::vector<Region>>();
    void watch_releases() {
        AuthAccess::observe_job_release(
            *auth_host, [m = regions_mutex, v = regions](std::span<const std::byte> b) {
                bool zero = true;
                for (const auto x : b)
                    zero &= x == std::byte{0};
                std::lock_guard lock(*m);
                v->push_back({b.size(), zero});
            });
    }
    std::vector<Region> released_regions() const {
        std::lock_guard lock(*regions_mutex);
        return *regions;
    }
    // Every inspect() leaf and the hook's counters, taken before an IO step.
    struct Before {
        auth::testing::AuthInspection a;
        host::Inspection h;
        unsigned calls = 0, refusals = 0, measured = 0, decoded = 0;
        std::size_t regions = 0;
    };
    Before before() const {
        return {inspect_auth(),           instance->inspect(),      port->calls.load(),
                port->refusals.load(),    grammar->measured.load(), grammar->decoded.load(),
                released_regions().size()};
    }
    // Every auth and host inspection leaf the reservation could touch equals `b`'s.
    bool same_leaves(const Before &b) const {
        const auto a = inspect_auth();
        const auto h = instance->inspect();
        return a.requests == b.a.requests && a.stage_records == b.a.stage_records &&
               a.jobs == b.a.jobs && a.permit_acquisitions == b.a.permit_acquisitions &&
               a.permit_releases == b.a.permit_releases &&
               a.stage_copy_bytes == b.a.stage_copy_bytes && a.permit_held == b.a.permit_held &&
               a.worker_floors == b.a.worker_floors && h.associations == b.h.associations &&
               h.association_charge == b.h.association_charge &&
               h.control_charge == b.h.control_charge && h.accepted_units == b.h.accepted_units &&
               h.input.capacity == b.h.input.capacity && h.input.copies == b.h.input.copies &&
               h.response.capacity == b.h.response.capacity &&
               h.response.copies == b.h.response.copies &&
               h.diagnostic_reserves == b.h.diagnostic_reserves &&
               released_regions().size() == b.regions;
    }
    // "clean" (#1129 legend): the port was not called, pass 2 did not run, nothing changed.
    void clean(const Before &b, const char *where) const {
        require(port->calls.load() == b.calls && grammar->decoded.load() == b.decoded &&
                    same_leaves(b),
                where);
    }
    // "port-refused": the port was called once and refused; pass 2 did not run; every leaf
    // equals its value before the IO step.
    void port_refused(const Before &b, const char *where) const {
        require(port->calls.load() == b.calls + 1 && port->refusals.load() == b.refusals + 1 &&
                    grammar->decoded.load() == b.decoded && same_leaves(b),
                where);
    }
    // R2 "reservation released" (advisor 1129.5 (a), 1129.7), against `b` taken before the IO
    // step of a job of `length` password bytes; needs watch_releases().
    void reservation_released(const Before &b, std::size_t length, const char *where) const {
        const auto a = inspect_auth();
        const auto h = instance->inspect();
        const auto r = released_regions();
        require(a.permit_acquisitions == b.a.permit_acquisitions + 1 &&
                    a.permit_releases == b.a.permit_releases + 1 && !a.permit_held,
                where);
        require(a.requests == b.a.requests && a.stage_records == b.a.stage_records &&
                    a.jobs == b.a.jobs,
                where);
        require(r.size() == b.regions + 1 && r.back().size == std::max<std::size_t>(length, 1) &&
                    r.back().zero,
                where);
        require(h.control_charge == b.h.control_charge &&
                    a.stage_copy_bytes == b.a.stage_copy_bytes &&
                    h.associations == b.h.associations &&
                    h.association_charge == b.h.association_charge &&
                    h.response.capacity == b.h.response.capacity,
                where);
    }
    // Nothing of an auth request is reserved (R:205-209).
    void nothing_reserved(const host::Inspection &before, const char *where) {
        const auto a = inspect_auth();
        const auto h = instance->inspect();
        require(a.requests == 0 && a.stage_records == 0 && a.jobs == 0 && !a.permit_held &&
                    a.permit_acquisitions == 0 && h.associations == before.associations &&
                    h.response.capacity == before.response.capacity,
                where);
    }
};
inline std::span<const std::byte> payload(std::string_view s) { return bytes(s); }
} // namespace api013
