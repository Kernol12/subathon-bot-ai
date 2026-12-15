// SPDX-License-Identifier: GPL-3.0-or-later
// API-014 (#603) tests stage fixture. It reuses the API-013 rig (real store, writer, policy,
// elapsed source and fake IO) and adds a scripted guarded consumer, fake ACCESS-001/005
// producers (port behaviour only), the simulated P15 producer and the simulated network input
// and console adapter (GE G2, G3, P15; evidence level "simulated"). Expected values come from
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

struct GuardedRig : AuthRig {
    using AuthRig::AuthRig;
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
        if (simulated_input)
            GuardedAccess::register_simulated_input(*auth_host, [this](const auto &) {
                return std::optional<auth::testing::SimulatedGuardedInput>{input};
            });
        GuardedAccess::observe_storage(*auth_host, [this](const auto &c) { storage.push_back(c); });
    }
    auth::AuthResult<auth::AuthRequestHandle> begin_guarded(const host::PeerLease &p,
                                                            GuardedPurpose purpose) {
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
