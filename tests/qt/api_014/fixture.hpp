// SPDX-License-Identifier: GPL-3.0-or-later
// API-014 (#603) tests stage fixture. It reuses the API-013 rig (real store, writer, policy,
// elapsed source and fake IO) and adds a scripted guarded consumer, fake ACCESS-001/005
// producers (port behaviour only), the simulated P15 producer and the simulated network input
// and console adapter (GE G2, G3, P15; evidence level "simulated"). #1266 adds the real-input
// mode (rebase part 2 §R4 "Second secret"): the AUTH hook on a guarded route with the test
// grammar TK and the host's reservation port, for the converted rows. Expected values come from
// docs/contracts/guarded-enrollment-recovery-v1.md revision 3 (cited GE), never from the host.
// Seeded store (tests/fixtures/sqlite_account_sessions_vectors.json): installation I (epoch E,
// revision J), account A (epoch F, revision K) with local credential (revision L).
#pragma once
#include "../api_013/fixture.hpp"
#include "guarded_access.hpp"

namespace api014 {
using namespace api013;
using auth::GuardedPurpose;
using auth::GuardedStage;
using GuardedAccess = auth::testing::GuardedAccess;
using LW = LifecycleWriteResult;
using RF = AccountSessionReadFailure;

// GE §2 allowlist, typed independently from the M rows: port letters P1..P14.
inline constexpr std::string_view letters = "acIACdDeEpPrRL";
enum class Route : std::uint8_t { network, console };
struct Purpose {
    GuardedPurpose id;
    const char *name;
    int m;
    GuardedStage select, final;
    std::string_view reads, writes; // M3: d only with a username (not listed here)
    Route route;
};
inline const std::array<Purpose, 13> purposes{{
    {GuardedPurpose::initial_owner, "initial_owner", 1, GuardedStage::select_enrollment,
     GuardedStage::commit_enrollment, "acdepr", "ICDEPRL", Route::network},
    {GuardedPurpose::invitation_registration, "invitation_registration", 2,
     GuardedStage::select_enrollment, GuardedStage::commit_enrollment, "acdepr", "ICDEPRL",
     Route::network},
    {GuardedPurpose::recovery_code_reset, "recovery_code_reset", 3, GuardedStage::select_recovery,
     GuardedStage::commit_reset, "acpr", "ACRL", Route::network},
    {GuardedPurpose::helper_reset, "helper_reset", 3, GuardedStage::select_recovery,
     GuardedStage::commit_reset, "acpr", "ACRL", Route::network},
    {GuardedPurpose::console_owner_reset, "console_owner_reset", 3, GuardedStage::select_recovery,
     GuardedStage::commit_reset, "acpr", "ACRL", Route::network},
    {GuardedPurpose::issue_setup, "issue_setup", 4, GuardedStage::select_issue,
     GuardedStage::commit_issue, "e", "EL", Route::console},
    {GuardedPurpose::issue_invitation, "issue_invitation", 5, GuardedStage::select_issue,
     GuardedStage::commit_issue, "ep", "EL", Route::network},
    {GuardedPurpose::issue_helper_reset, "issue_helper_reset", 7, GuardedStage::select_issue,
     GuardedStage::commit_issue, "apr", "RL", Route::network},
    {GuardedPurpose::issue_console_reset, "issue_console_reset", 7, GuardedStage::select_issue,
     GuardedStage::commit_issue, "apr", "RL", Route::console},
    {GuardedPurpose::replace_recovery_codes, "replace_recovery_codes", 9,
     GuardedStage::select_recovery_set, GuardedStage::commit_recovery_set, "apr", "RL",
     Route::network},
    {GuardedPurpose::revoke_invitation, "revoke_invitation", 6, GuardedStage::select_issue,
     GuardedStage::commit_issue, "ep", "EL", Route::network},
    {GuardedPurpose::revoke_helper_reset, "revoke_helper_reset", 8, GuardedStage::select_issue,
     GuardedStage::commit_issue, "apr", "RL", Route::network},
    // Admission route not stated by GE (open question OQ-4): no row admits it.
    {GuardedPurpose::revoke_console_reset, "revoke_console_reset", 8, GuardedStage::select_issue,
     GuardedStage::commit_issue, "apr", "RL", Route::console},
}};
inline const Purpose &purpose(std::string_view name) {
    for (const auto &p : purposes)
        if (name == p.name)
            return p;
    throw AssertionFailure("Unknown purpose row " + std::string(name));
}
inline const Purpose &purpose(GuardedPurpose id) {
    for (const auto &p : purposes)
        if (id == p.id)
            return p;
    throw AssertionFailure("Unknown purpose id");
}
inline const std::array<std::pair<const char *, GuardedStage>, 8> stages{{
    {"select_enrollment", GuardedStage::select_enrollment},
    {"commit_enrollment", GuardedStage::commit_enrollment},
    {"select_recovery", GuardedStage::select_recovery},
    {"commit_reset", GuardedStage::commit_reset},
    {"select_issue", GuardedStage::select_issue},
    {"commit_issue", GuardedStage::commit_issue},
    {"select_recovery_set", GuardedStage::select_recovery_set},
    {"commit_recovery_set", GuardedStage::commit_recovery_set},
}};
inline GuardedStage stage(std::string_view name) {
    for (const auto &[n, s] : stages)
        if (name == n)
            return s;
    throw AssertionFailure("Unknown stage row " + std::string(name));
}

// Scripted consumer for every GuardedPurpose (simulation of ACCESS-001/005).
using Body = std::function<std::optional<host::OwnedReply>(auth::EnrollmentExecution &,
                                                           auth::GuardedStageView)>;
struct GuardedConsumer final : auth::GuardedStageDispatcher {
    Body body;
    std::function<void(auth::GuardedCompletion &, const auth::GuardedResultView &)> done;
    std::vector<auth::GuardedSettlementView> settled;
    unsigned bodies = 0, completions = 0;
    CallbackFailure failures;
    std::optional<host::OwnedReply> execute(auth::EnrollmentExecution &e,
                                            auth::GuardedStageView v) override {
        ++bodies;
        return failures.call([&] { return body ? body(e, v) : std::optional{reply("env")}; });
    }
    void settle(const auth::GuardedSettlementView &v) override { settled.push_back(v); }
    void complete(auth::GuardedCompletion &c, const auth::GuardedResultView &v) override {
        ++completions;
        failures.call([&] {
            if (done)
                done(c, v);
        });
    }
};
// Fake ACCESS-001/005 producers: healthy answers by default, call counts by port letter and the
// last argument each write port received (port behaviour only, GE Z2).
struct Producers final : auth::GuardedProducers {
    std::map<char, unsigned> calls;
    std::optional<auth::BindingFacts> binding;
    std::optional<auth::ControlTransition> control;
    std::optional<auth::InitialAccess> access;
    std::optional<auth::RecoveryTransition> recovery;
    std::vector<auth::AuditEvent> audits; // appended events only
    bool absence = true;                  // P10 carries an AccessAbsence (M1/M2)
    std::optional<auth::PortRead<auth::AccessFacts>> access_answer; // overrides the default
    std::string recovery_target = "A", staged_ref = "inv-1";
    LW recovery_result = LW::staged;
    // CAS results of P7, P9 and P11 (injected source/CAS mismatches, GE ER00), and a P8 answer
    // that replaces the default one (a later stage or original reads the current control).
    LW binding_result = LW::staged, control_result = LW::staged, access_result = LW::staged;
    std::optional<auth::PortRead<auth::EnrollmentControl>> control_answer;
    auth::PortRead<auth::PortWrite>
    compare_exchange_binding(const std::optional<auth::BindingFacts> &,
                             const auth::BindingFacts &r) override {
        ++calls['D'];
        binding = r;
        return auth::PortWrite{binding_result, {}};
    }
    auth::PortRead<auth::EnrollmentControl> read_enrollment_control(std::string_view i,
                                                                    std::string_view) override {
        ++calls['e'];
        if (control_answer)
            return *control_answer;
        return auth::EnrollmentControl{std::string(i), "c-rev-1", {}};
    }
    auth::PortRead<auth::PortWrite>
    compare_exchange_enrollment_control(const auth::EnrollmentControl &,
                                        const auth::ControlTransition &t) override {
        ++calls['E'];
        control = t;
        return auth::PortWrite{control_result, staged_ref};
    }
    auth::PortRead<auth::AccessFacts> read_access(std::string_view i, std::string_view target,
                                                  std::string_view) override {
        ++calls['p'];
        if (access_answer)
            return *access_answer;
        auth::AccessFacts f{std::string(i), std::string(target), "p-rev-1", {}, std::nullopt};
        if (absence)
            f.absence = auth::AccessAbsence{std::string(i), std::string(target), "p-rev-1"};
        return f;
    }
    auth::PortRead<auth::PortWrite> install_access(const auth::AccessAbsence &,
                                                   const auth::InitialAccess &a) override {
        ++calls['P'];
        access = a;
        return auth::PortWrite{access_result, {}};
    }
    auth::PortRead<auth::RecoveryControl> read_recovery_control(std::string_view i,
                                                                std::string_view) override {
        ++calls['r'];
        return auth::RecoveryControl{std::string(i), recovery_target, "r-rev-1", {}};
    }
    auth::PortRead<auth::PortWrite>
    compare_exchange_recovery_control(const auth::RecoveryControl &,
                                      const auth::RecoveryTransition &t) override {
        ++calls['R'];
        recovery = t;
        return auth::PortWrite{recovery_result, {}};
    }
    auth::PortRead<auth::PortWrite> append_audit(const auth::AuditEvent &e) override {
        ++calls['L'];
        audits.push_back(e);
        return auth::PortWrite{LW::staged, {}};
    }
    unsigned total() const {
        unsigned n = 0;
        for (const auto &[port, count] : calls)
            n += count;
        return n;
    }
};

// P6 directory over the API-013 fake: `entry`, when set, replaces a found entry, so a later
// stage can see the same account with another binding or revision (P6 `same()`, B09).
struct EntryDirectory final : auth::DirectoryPort {
    std::shared_ptr<Directory> base;
    std::optional<auth::DirectoryEntry> entry;
    explicit EntryDirectory(std::shared_ptr<Directory> b) : base(std::move(b)) {}
    auth::DirectoryAnswer resolve(std::string_view i, std::string_view s) override {
        auto a = base->resolve(i, s);
        if (entry && std::holds_alternative<auth::DirectoryEntry>(a))
            return *entry;
        return a;
    }
};

// #1266 real-path twins (1129.11 (a)): while set, every GuardedRig built admits its network
// originals on the real path (the AUTH hook on a guarded route, TK over `input` and the host's
// reservation port on the peer's IO owner, then try_begin_guarded on Qt) instead of the
// simulated input. Default off; only the twins set it.
inline bool guarded_real_mode = false;
struct RealInput {
    RealInput() { guarded_real_mode = true; }
    ~RealInput() { guarded_real_mode = false; }
    RealInput(const RealInput &) = delete;
    RealInput &operator=(const RealInput &) = delete;
};
struct GuardedRig : AuthRig {
    using AuthRig::AuthRig;
    // #1266: the real-input mode and its guarded test grammar (TK); `port` counts the host's
    // reservation port, as on API-013's real path.
    bool real_input = guarded_real_mode;
    std::shared_ptr<tg::GuardedGrammar> guarded_grammar = std::make_shared<tg::GuardedGrammar>();
    std::shared_ptr<GuardedConsumer> guarded = std::make_shared<GuardedConsumer>();
    std::shared_ptr<Producers> producers = std::make_shared<Producers>();
    std::shared_ptr<auth::testing::SimulatedCandidateKeys> keys =
        std::make_shared<auth::testing::SimulatedCandidateKeys>();
    // Per-purpose bindings (M10): an entry here replaces `producers` for that purpose; a null
    // entry leaves the purpose unbound.
    std::map<GuardedPurpose, std::shared_ptr<Producers>> own;
    // Built by start_guarded() from the current `directory`; null when `directory` is null
    // (advisor 603.34 (i)).
    std::shared_ptr<EntryDirectory> entries;
    bool bind_keys = true, bind_producers = true, simulated_input = true;
    // Edits the composition before AuthHost is built (G1 registration rows).
    std::function<void(auth::GuardedPorts &)> compose;
    // Distinct role values (R603T1R-5): actor B, selection target T, P12's M3 target A.
    auth::testing::SimulatedGuardedInput input{std::nullopt,      "c1", "synthetic-pw",
                                               "synthetic-token", "B",  "T"};
    std::vector<auth::testing::StorageCall> storage;
    void start_guarded() {
        start();
        at(1000);
        entries = directory ? std::make_shared<EntryDirectory>(directory) : nullptr;
        auth::AuthPorts ap{{}, entries};
        ap.dispatchers[auth::AuthPurpose::sign_in] = consumer; // login originals (permit rows)
        auth::GuardedPorts gp;
        for (const auto &p : purposes)
            gp.dispatchers[p.id] = guarded;
        for (const auto &p : purposes)
            if (const auto f = own.find(p.id); f != own.end())
                gp.producers[p.id] = f->second;
            else if (bind_producers)
                gp.producers[p.id] = producers;
        if (bind_keys)
            gp.candidate_keys = keys;
        if (compose)
            compose(gp);
        auth_host =
            std::make_unique<auth::AuthHost>(*instance, *policy, std::move(ap), std::move(gp));
        AuthAccess::register_simulated_producer(*auth_host, [this](const auto &) {
            return std::optional<auth::testing::SimulatedInput>{{selection, password}};
        });
        AuthAccess::register_simulated_budget(*auth_host, [this] { return edge; });
        if (real_input)
            port = std::make_shared<tg::CountingPort>(auth_host->reservation_port());
        if (simulated_input && !real_input)
            GuardedAccess::register_simulated_input(*auth_host, [this](const auto &) {
                return std::optional<auth::testing::SimulatedGuardedInput>{input};
            });
        GuardedAccess::observe_storage(*auth_host, [this](const auto &c) { storage.push_back(c); });
    }
    // #1266: the IO step of a guarded route on the peer's IO owner, in the binding's order:
    // the AUTH hook (`with_decoder` false: no guarded decoder, the production shape) over `body`
    // with the scope and current pins, then the inert token.
    Io guarded_io_step(const host::PeerLease &p, std::string body, sp::Pin scope, sp::Pin current,
                       bool with_decoder = true) {
        return transport->on_io([&] {
            auto h = handoff_for(scope);
            h.job = si::AuthHook{grammar, port, with_decoder ? guarded_grammar : nullptr}.run(
                scope, current, tg::raw(body), true);
            auto token = success(transport->ingress->auth_peer(p), "IO auth peer token");
            return Io{std::move(token), std::move(h)};
        });
    }
    // TK over `input` (selection, username, password and code/token) under the current pin.
    std::string tk_input() const {
        return tg::tk_body(input.selection,
                           input.username ? std::optional<std::string_view>(*input.username)
                                          : std::nullopt,
                           input.password, input.token);
    }
    Io guarded_io_step(const host::PeerLease &p) {
        const auto pin = policy->acquire();
        require(pin != nullptr, "Current pin");
        return guarded_io_step(p, tk_input(), pin, pin);
    }
    auth::AuthResult<auth::AuthRequestHandle> begin_guarded(const host::PeerLease &p,
                                                            GuardedPurpose purpose) {
        if (real_input) {
            const auto calls = port->calls.load();
            auto io = guarded_io_step(p);
            require(port->calls.load() == calls + 1,
                    "Real input: the IO step reached the host's reservation port");
            return auth_host->try_begin_guarded(std::move(io.token), io.handoff, purpose);
        }
        auto token = transport->on_io(
            [&] { return success(transport->ingress->auth_peer(p), "IO auth peer token"); });
        return auth_host->try_begin_guarded(std::move(token), handoff(), purpose);
    }
    auth::AuthResult<auth::AuthRequestHandle> begin_console(GuardedPurpose purpose) {
        auto scope = GuardedAccess::console_scope(*auth_host);
        return auth_host->try_begin_console(scope, purpose);
    }
    // Admits an original of `p` on its own route (simulated) and ends no work.
    auth::AuthRequestHandle admit(const host::PeerLease &peer, const Purpose &p) {
        return ok(p.route == Route::console ? begin_console(p.id) : begin_guarded(peer, p.id),
                  "Admit the guarded original");
    }
    void wait_guarded(const std::function<bool()> &f, const char *where) {
        wait(
            [&] {
                guarded->failures.check();
                return f();
            },
            where);
    }
    // Posts one stage with `body` and waits for its settlement (T6).
    const auth::GuardedSettlementView &run(auth::AuthRequestHandle &q, GuardedStage s, Body body,
                                           const char *where) {
        guarded->body = std::move(body);
        const auto n = guarded->settled.size();
        (void)ok(q.try_guarded_stage(s, payload("stage")), where);
        wait_guarded([&] { return guarded->settled.size() > n; }, where);
        guarded->failures.check();
        return guarded->settled.back();
    }
    // #1266: the released job regions are exactly a password region of max(password, 1)
    // bytes and a code/token region of max(token, 1) bytes, in either order, each all zero.
    bool two_wiped_regions(std::size_t password, std::size_t token, std::size_t from = 0) const {
        const auto r = released_regions();
        if (r.size() != from + 2 || !r[from].zero || !r[from + 1].zero)
            return false;
        const auto p = std::max<std::size_t>(password, 1), t = std::max<std::size_t>(token, 1);
        return (r[from].size == p && r[from + 1].size == t) ||
               (r[from].size == t && r[from + 1].size == p);
    }
    // #1266 R2 of a guarded reservation (advisor 1129.5 (a)) against `b`, taken before the IO
    // step: one permit acquisition and one release, requests, records and jobs unchanged, both
    // regions wiped whole, every other charge unchanged. Needs watch_releases().
    void guarded_reservation_released(const Before &b, std::size_t password, std::size_t token,
                                      const char *where) const {
        const auto a = inspect_auth();
        const auto h = instance->inspect();
        require(a.permit_acquisitions == b.a.permit_acquisitions + 1 &&
                    a.permit_releases == b.a.permit_releases + 1 && !a.permit_held,
                where);
        require(a.requests == b.a.requests && a.stage_records == b.a.stage_records &&
                    a.jobs == b.a.jobs,
                where);
        require(two_wiped_regions(password, token, b.regions), where);
        require(h.control_charge == b.h.control_charge &&
                    a.stage_copy_bytes == b.a.stage_copy_bytes &&
                    h.associations == b.h.associations &&
                    h.association_charge == b.h.association_charge &&
                    h.response.capacity == b.h.response.capacity,
                where);
    }
    // #1266 "guarded port-refused": the port was called once and refused; neither pass 2 ran;
    // every leaf equals its value before the IO step (N2, N11).
    void guarded_port_refused(const Before &b, unsigned decoded, const char *where) const {
        require(port->calls.load() == b.calls + 1 && port->refusals.load() == b.refusals + 1 &&
                    guarded_grammar->decoded.load() == decoded &&
                    grammar->decoded.load() == b.decoded && same_leaves(b),
                where);
    }
    unsigned storage_calls(std::string_view operation) const {
        return static_cast<unsigned>(std::count_if(
            storage.begin(), storage.end(), [&](auto &c) { return c.operation == operation; }));
    }
    SqlRows rows(const char *sql) const {
        account_sessions_fixture::Observer r(store.path);
        return r.rows(QString::fromLatin1(sql));
    }
    SqlRows accounts() const {
        return rows("SELECT hex(installation_ref),hex(account_ref),hex(revision_ref) FROM "
                    "subathon_accounts ORDER BY account_ref");
    }
    SqlRows credentials() const {
        return rows("SELECT hex(installation_ref),hex(account_ref),hex(revision_ref) FROM "
                    "subathon_local_credentials ORDER BY account_ref");
    }
};
// The original ended with the whole `unavailable` token (G7, F5, G9).
inline void ended_unavailable(const auth::AuthRequestHandle &q, const char *where) {
    const auto s = q.status();
    require(s.state == auth::RequestState::ended && s.cause == AuthFailure::unavailable, where);
}
inline void not_committed(const auth::GuardedSettlementView &v, const char *where) {
    require(v.transaction != TransactionOutcome::committed, where);
}
inline void committed(const auth::GuardedSettlementView &v, const char *where) {
    require(v.transaction == TransactionOutcome::committed && v.error == WorkError::none, where);
}
// One stored row as hex refs: installation, account, revision.
inline QVariantList row(const char *installation, const char *account, const char *revision) {
    return {QString(installation), QString(account), QString(revision)};
}
// Seeded account A and its credential, as stored.
inline const SqlRows seeded_accounts{row("49", "41", "4B")};
inline const SqlRows seeded_credentials{row("49", "41", "4C")};
// StoredAccountFacts with every key empty: the M1/M2 consumer leaves them to the host (P3, P5).
inline StoredAccountFacts unkeyed_account() { return {{"", "", "F1", true}, "K1"}; }
inline StoredLocalCredential unkeyed_credential() { return {"", {"", "L1", "synthetic-verifier"}}; }
} // namespace api014
