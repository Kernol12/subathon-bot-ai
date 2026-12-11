// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606) T1 fixture. The host suite's real store, writer, elapsed source and fake
// IO owner (tests/qt/support), a seeded SESSION-010 policy, a minimal scripted consumer and the
// #606 simulated password producer. Each admission's first-read observation (A, R, H) is
// simulated IO input, labelled simulated (TB l.286-287); the foundation observation is owner
// item CG. Expected values come from TB §8 and rulings 606.1/606.2, never from the host.
#pragma once
#include "../../acceptance/session_policy_candidate.hpp"
#include "../support/api_host_fixture.hpp"
#include "budget_access.hpp"

#include <limits>

namespace s012 {
using namespace api_host_fixture;
namespace auth = host::auth;
namespace sp = session_policy;
namespace si = session_ingress;
using auth::AuthFailure;
using auth::StageKind;
constexpr std::uint64_t ms = 1000000; // elapsed nanoseconds per millisecond
// Synthetic ids: pinned Caddy binary, D1 template (e0f06e6e…), stock grammar; base fe400a33….
constexpr auth::EdgeIdentity pair{11, 12, 1};
constexpr sp::Identity base_template = 13;

inline sp::Facts facts() {
    session_policy_candidate::Facts f;
    f.edge_artifact = pair.artifact;
    f.edge_config = pair.config;
    f.forwarding_grammar = pair.grammar;
    return f;
}
inline si::Handoff handoff_for(sp::Pin pin, std::uint64_t sequence) {
    std::array<char, 46> address{'1', '2', '7', '.', '0', '.', '0', '.', '1'};
    return {si::Outcome{AccountTransportResult{BrowserSignInGuard{pin ? pin->reference : ""}}},
            {pin, 1, 1, sequence, address, 40000, 0, 0}};
}
template <class T> T ok(auth::AuthResult<T> r, const char *where) {
    if (std::holds_alternative<host::NotImplemented>(r))
        throw AssertionFailure(std::string("UNIMPLEMENTED SESSION-012: ") + where);
    require(std::holds_alternative<T>(r), where);
    return std::get<T>(std::move(r));
}
// The whole AuthFailure token.
template <class T> void refused(const auth::AuthResult<T> &r, AuthFailure f, const char *where) {
    require(std::holds_alternative<AuthFailure>(r) && std::get<AuthFailure>(r) == f, where);
}

// One admission's simulated IO-side input (TB §8 defaults: A 1000, request_ms >= 15000).
struct Inputs {
    bool attach = true;    // false: no first-read observation reaches admission (TB24)
    bool buffered = false; // a buffered successor: A unknown, R from before_parse at 1400 (TB02)
    std::uint64_t anchor = 1000 * ms, request_ms = 15000;
    std::optional<std::uint64_t> exposed = std::nullopt; // H exposed at admission
    int foreign = 0;        // 1, 2, 3: the observation's listener, connection or sequence differs
    bool no_sample = false; // the Qt elapsed sample at admission is unavailable (HC06)
};

struct LiveReadiness final : sp::ReadinessProducer {
    sp::ReadinessState query(const sp::Readiness &) noexcept override {
        return sp::ReadinessState::live;
    }
};
// Simulated consumer: one stage kind; `during` runs in the stage body, `done` in complete.
struct Consumer final : auth::AuthStageDispatcher {
    std::function<void()> during;
    std::function<void(auth::AuthCompletion &)> done;
    std::atomic<unsigned> settled{0}, completions{0};
    std::array<StageKind, 1> kinds{StageKind::initial_read};
    std::optional<host::OwnedReply> execute(auth::AuthExecution &, auth::StageView) override {
        if (during)
            during();
        return reply("env");
    }
    void settle(const auth::AuthSettlementView &) override { ++settled; }
    void complete(auth::AuthCompletion &c, const auth::StageResultView &) override {
        ++completions;
        if (done)
            done(c);
    }
    std::span<const StageKind> stage_kinds() const noexcept override { return kinds; }
};

struct BudgetRig : Rig {
    std::shared_ptr<LiveReadiness> readiness = std::make_shared<LiveReadiness>();
    std::unique_ptr<sp::Policy> policy;
    std::shared_ptr<Consumer> consumer = std::make_shared<Consumer>();
    std::unique_ptr<auth::AuthHost> auth_host;
    std::string password = "synthetic-pw";
    std::uint64_t sequence = 0;
    explicit BudgetRig(std::function<void(host::Options &)> configure = {})
        : Rig("current", std::move(configure)) {
        const auto f = facts();
        policy = sp::Policy::seed_for_test(
            {1, 1}, {8, 8, 8}, readiness, 1, f,
            {{{1, 41}, 42}, 21, f.profile, f.listener, f.configuration, f.address});
        require(policy && policy->acquire(), "Seeded SESSION-010 policy g1");
        auth::AuthPorts ports;
        ports.dispatchers[auth::AuthPurpose::sign_in] = consumer;
        auth_host = std::make_unique<auth::AuthHost>(*instance, *policy, std::move(ports));
        auth::testing::BudgetAccess::register_simulated_producer(*auth_host,
                                                                 [this] { return password; });
    }
    ~BudgetRig() { auth_host.reset(); }
    // Cold registration of the real producer before Host::start (TB l.105-107), then start.
    void start_budget(bool registered = true) {
        at(500);
        if (registered)
            (void)ok(auth_host->register_budget(pair), "Cold budget registration");
        start();
    }
    void at(std::uint64_t t_ms) { elapsed->now = t_ms * ms; }
    auth::FirstRead first_read(const si::Handoff &h, const Inputs &in) const {
        const auto &p = h.provenance;
        auth::FirstRead r{p.listener + (in.foreign == 1), p.connection + (in.foreign == 2),
                          p.sequence + (in.foreign == 3)};
        if (!in.buffered)
            r.anchor = in.anchor;
        r.request_deadline = (in.buffered ? 1400 * ms : in.anchor) + in.request_ms * ms;
        r.exposed_deadline = in.exposed;
        return r;
    }
    // Q's token is issued on IO with its simulated observation; try_begin_auth runs at t_ms.
    auth::AuthResult<auth::AuthRequestHandle> begin(const host::PeerLease &p, std::uint64_t t_ms,
                                                    const Inputs &in = {}, sp::Pin pin = nullptr,
                                                    bool close = false) {
        const auto h = handoff_for(pin ? pin : policy->acquire(), ++sequence);
        auto token = transport->on_io([&] {
            auto t = success(transport->ingress->auth_peer(p), "IO auth peer token");
            if (in.attach)
                auth::AuthHost::attach_first_read(t, first_read(h, in));
            return t;
        });
        if (close) // the simulated edge closes; the IO owner observes it after release
            disconnect(p);
        at(t_ms);
        elapsed->available = !in.no_sample;
        auto result = auth_host->try_begin_auth(std::move(token), h, auth::AuthPurpose::sign_in);
        elapsed->available = true;
        return result;
    }
    // A simulated policy change on Qt: g2 keeps the edge pair, grammar and channel, so only
    // the generation changes (TB16; AI l.309).
    void publish_g2() {
        auto f = facts();
        f.limits.result_bytes = 1;
        const auto attempt = policy->suspend();
        require(attempt.has_value(), "Suspend g1");
        const auto candidate = policy->validate(*attempt, f);
        require(candidate.has_value(), "Validate g2");
        require(policy->publish(*attempt, {*candidate, 22, f.profile, f.listener, f.configuration,
                                           f.address}) != nullptr,
                "Publish g2");
    }
    auth::AuthRequestHandle admit(std::uint64_t t_ms, const Inputs &in = {}) {
        return ok(begin(peer(), t_ms, in), "Q admitted");
    }
    void wait(const std::function<bool()> &f, const char *where) {
        require(QTest::qWaitFor(f, wait_ms), where);
    }
};
} // namespace s012
