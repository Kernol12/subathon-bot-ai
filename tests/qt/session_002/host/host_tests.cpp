// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-002 (#262) T2: the host-dispatch and handoff rows of host-rows-deferred.md (case
// table rows 38, 39, 65-69, 71-73, 76-81) on the ACCESS-008 rig. LA, LC, C, R, R2, R3 are the
// docs/contracts files named in the case table; H is api_host_auth.hpp (Z1, 262.11). Each line
// cite is grep -n at 7138d636. Expected values come from those lines, never from the code.
#include "composition.hpp"

using namespace session002;
namespace {
using Out = TransactionOutcome;
const QString reset_revision =
    "UPDATE subathon_local_credentials SET revision_ref=X'5a' WHERE account_ref=X'41'";
const QString absent_table = "INSERT INTO main.absent_session_table VALUES(1)";
SqliteWorkResult committed() {
    SqliteWorkResult w;
    w.transaction = Out::committed;
    w.value = QVariant(1);
    return w;
}
bool reserved(const Reserve &v) { return std::holds_alternative<ll::ReservedLogin>(v); }
bool refused_as(const Reserve &v, Category c) {
    return std::holds_alternative<Category>(v) && std::get<Category>(v) == c;
}
template <class T> bool admitted(const auth::AuthResult<T> &r) {
    return std::holds_alternative<T>(r);
}

struct HostRig : LoginRig {
    std::shared_ptr<Composition> comp = std::make_shared<Composition>();
    std::shared_ptr<Emitter> emitter = std::make_shared<Emitter>();
    std::vector<std::unique_ptr<SessionLifecycleService>> services;
    std::vector<Result> done;
    // start_login with Z1's AuthPorts::lifecycle (H l.235); `d` replaces the owner for row 80.
    void start_host(std::shared_ptr<auth::AuthStageDispatcher> d = {}) {
        owner = std::make_shared<ll::LocalLoginOwner>(options);
        owner->set_handoff(keep);
        comp->logins = &keep->taken;
        comp->owner = owner.get();
        transport->retain_replies = true;
        start();
        at(1000);
        auth::AuthPorts ports{{}, dir, comp};
        ports.dispatchers[auth::AuthPurpose::sign_in] = d ? d : owner;
        auth_host = std::make_unique<auth::AuthHost>(*instance, *policy, std::move(ports));
        AuthAccess::register_simulated_producer(*auth_host, [this](const auto &) {
            return std::optional<auth::testing::SimulatedInput>{{selection, password}};
        });
        AuthAccess::register_simulated_budget(*auth_host, [this] { return edge; });
        watch_releases();
    }
    // One accepted login kept by the handoff port, password work drained; its keep index.
    std::size_t accept(const host::PeerLease &p, const char *where) {
        const auto n = keep->taken.size(), v = views().size();
        (void)login(p);
        finished(where, v);
        require(keep->taken.size() == n + 1, where);
        released(where);
        return n;
    }
    ll::AcceptanceView acc(std::size_t i) const {
        for (const auto &v : views())
            if (v.accepted && same_token(v.accepted->attempt_ref, keep->taken.at(i).attempt_ref()))
                return *v.accepted;
        throw AssertionFailure("Acceptance view of the kept login");
    }
    // H l.533: Q's binding after drain; the composition learns its correlation.
    auth::LifecycleBinding binding(std::size_t i, const char *where) {
        auto b = ok(keep->taken.at(i).request().lifecycle_binding(), where);
        comp->requests[b.request] = i;
        return b;
    }
    IssueAccountSession issue_cmd(std::size_t i) const {
        const auto inst =
            text(rows("SELECT installation_ref FROM subathon_account_installation")[0][0]);
        return {
            {inst, "P"}, std::string(keep->taken.at(i).attempt_ref()), SessionRetention::normal};
    }
    auth::AuthResult<std::uint64_t> submit(auth::AuthRequestHandle &q,
                                           const auth::LifecycleBinding &b,
                                           const IssueAccountSession &cmd) {
        auto &svc = services.emplace_back(std::make_unique<SessionLifecycleService>(*b.ports));
        return q.try_lifecycle(
            svc->make_work(cmd, emitter.get(), [this](Result r) { done.push_back(std::move(r)); }));
    }
    // One issue work on login i's own Q (binding taken now), waited to its settlement.
    std::uint64_t issue(std::size_t i, const char *where) {
        const auto b = binding(i, where);
        return dispatch(i, b, issue_cmd(i), where);
    }
    std::uint64_t dispatch(std::size_t i, const auth::LifecycleBinding &b,
                           const IssueAccountSession &cmd, const char *where) {
        const auto n = comp->settles.size();
        const auto w = ok(submit(keep->taken.at(i).request(), b, cmd), where);
        settled(n + 1, where);
        return w;
    }
    void settled(std::size_t n, const char *where) {
        require(QTest::qWaitFor([&] { return comp->settles.size() >= n; }, wait_ms), where);
    }
    auth::testing::RequestLeaves leaves() const { return AuthAccess::requests(*auth_host).at(0); }
    // LC l.429-431: started = authenticated = execution UTC, expiry + 86400000 (normal default).
    bool issued(std::int64_t at_utc) const {
        const auto &m = emitter->sent;
        return emitter->calls == 1 && m && same_token(m->account_ref, "A") &&
               m->retention == SessionRetention::normal && m->lifetime_started_utc_ms == at_utc &&
               m->authenticated_utc_ms == at_utc && m->expires_utc_ms == at_utc + 86400000;
    }
    void aged(std::uint64_t age_ms) { // elapsed age after acceptance at 1000, fresh edge
        at(1000 + age_ms);
        edge = (1000 + age_ms + 16000) * ms;
    }
};
// No-leak: the bearer reaches only the emitter (N l.188-190). Positive control first.
void no_leak(HostRig &r, const char *where) {
    qInfo("detection control s002-planted-marker");
    require(Messages::contain("s002-planted-marker"), where);
    require(r.emitter->token.size() == 64 && !Messages::contain(r.emitter->token), where);
    for (const auto &reply : r.replies())
        require(reply.find(r.emitter->token) == std::string::npos, where);
    const auto hex = QByteArray::fromStdString(r.emitter->token).toHex().toUpper();
    for (const auto &row : r.store.sessions())
        for (const auto &cell : row)
            require(cell.toByteArray() != hex, where);
}
} // namespace

class Session002HostTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // Row 65 (LA l.405-413, l.689): X's work with Q's exact t, by Q correlation or by attempt.
    void R65_foreign_q_data() {
        QTest::addColumn<bool>("by_attempt");
        QTest::newRow("copied-ref") << false;
        QTest::newRow("foreign-login") << true;
    }
    void R65_foreign_q() {
        QFETCH(bool, by_attempt);
        scenario([by_attempt] {
            Messages m;
            HostRig r;
            r.start_host();
            auto p = r.peer(), p2 = r.peer();
            r.accept(p, "65: Q accepted");
            r.accept(p2, "65: X accepted");
            r.utc->now = 2000;
            r.comp->by_attempt = by_attempt;
            const auto before = r.everything();
            (void)r.dispatch(1, r.binding(1, "65: X's binding"), r.issue_cmd(0), "65: X's work");
            require(r.comp->reserved.size() == 1 && !reserved(r.comp->reserved[0]),
                    "65: no membership, no reservation");
            require(r.comp->samples == 0, "65: no execution sample before membership (LA l.412)");
            require(r.everything() == before && r.emitter->calls == 0,
                    "65: no session, no emission");
            require(r.acc(0).mint == ll::Mint::available && r.acc(1).mint == ll::Mint::available,
                    "65: both mints untouched");
        });
    }
    // Row 66 (LA l.417-422, LC l.351-355): accepted at INT64_MIN, observed INT64_MAX: ordered
    // age UINT64_MAX is stale in the mint check and in the rehash pipeline; no refresh.
    void R66_full_domain_age_data() {
        QTest::addColumn<bool>("rehash");
        QTest::newRow("mint") << false;
        QTest::newRow("rehash") << true;
    }
    void R66_full_domain_age() {
        QFETCH(bool, rehash);
        scenario([rehash] {
            HostRig r;
            if (rehash) {
                r.seed(credential_sql("41", pv::hashcat_record));
                r.password = std::string(pv::hashcat_password);
            }
            r.utc->now = std::numeric_limits<std::int64_t>::min();
            r.start_host();
            auto p = r.peer();
            if (rehash) {
                const auto credential = r.credential();
                const auto held = r.hold(StageKind::upgrade_check_before);
                (void)r.login(p);
                r.held(held, "66: the upgrade check is held");
                r.utc->now = std::numeric_limits<std::int64_t>::max();
                r.resume();
                r.finished("66: the rehash pipeline ends");
                const auto v = r.view();
                require(category_seen(v, Category::stale),
                        "66: the rehash check is stale (LA l.422)");
                require(r.credential() == credential, "66: no replacement saved");
                return require(v.accepted && v.accepted->accepted_utc_ms ==
                                                 std::numeric_limits<std::int64_t>::min(),
                               "66: acceptance not refreshed");
            }
            r.accept(p, "66: accepted at INT64_MIN");
            r.utc->now = std::numeric_limits<std::int64_t>::max();
            const auto before = r.everything();
            (void)r.issue(0, "66: the mint work");
            require(r.comp->reserved.size() == 1 &&
                        refused_as(r.comp->reserved[0], Category::stale),
                    "66: the mint check is stale (LA l.422)");
            require(r.acc(0).accepted_utc_ms == std::numeric_limits<std::int64_t>::min() &&
                        r.everything() == before && r.emitter->calls == 0,
                    "66: no refresh, no session");
        });
    }
    // Row 67 and row 38 reset (LA l.405-413, l.443-446, LC l.413-417): lineage changed before
    // the sample, or between reservation and mutation.
    void R67_lineage_data() {
        QTest::addColumn<bool>("at_mutation");
        QTest::newRow("before-sample") << false;
        QTest::newRow("at-mutation") << true;
    }
    void R67_lineage() {
        QFETCH(bool, at_mutation);
        scenario([at_mutation] {
            HostRig r;
            r.start_host();
            auto p = r.peer();
            r.accept(p, "67: accepted");
            r.utc->now = 2000;
            if (at_mutation)
                r.comp->before_mutation = [](Unit &u) { (void)u.s.execute({reset_revision, {}}); };
            else
                r.apply(p, {reset_revision});
            const auto sessions = r.store.sessions();
            (void)r.issue(0, "67: the work");
            if (!at_mutation)
                return require(r.comp->reserved.size() == 1 && !reserved(r.comp->reserved[0]) &&
                                   r.comp->samples == 0 && r.store.sessions() == sessions,
                               "67: failed lineage, no sample, no session");
            require(r.comp->reserved.size() == 1 && reserved(r.comp->reserved[0]),
                    "67: one reservation only");
            require(r.comp->revalidated.size() == 1 && r.comp->revalidated[0].has_value(),
                    "67: the recheck at mutation fails (LA l.443-445)");
            require(r.comp->writes == 0 && r.store.sessions() == sessions && r.emitter->calls == 0,
                    "67: no mutation");
        });
    }
    // Row 68 (LA l.437-463, l.690): one reservation per attempt; a second reservation by this
    // or another work fails; a stale W completion settles nothing for W2.
    void R68_exclusive_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("twice") << "twice";
        QTest::newRow("other-work") << "other-work";
        QTest::newRow("stale-completion") << "stale-completion";
    }
    void R68_exclusive() {
        QFETCH(QString, kind);
        scenario([kind] {
            Messages m;
            HostRig r;
            r.start_host();
            auto p = r.peer();
            r.accept(p, "68: accepted");
            r.utc->now = 2000;
            std::optional<ll::Mint> after_stale;
            if (kind == "stale-completion") {
                r.comp->after_insert = [](Unit &u) { (void)u.s.execute({absent_table, {}}); };
                (void)r.issue(0, "68: W rolls back");
                require(r.comp->settles.at(0).second == Out::rolled_back, "68: W known rollback");
                r.comp->after_insert = {};
                const auto w = r.comp->reservations.begin()->second;
                r.comp->after_reserve = [&r, w, &after_stale](Unit &) {
                    r.owner->settle_mint(w, committed());
                    after_stale = r.acc(0).mint;
                };
            } else {
                r.comp->after_reserve = [kind](Unit &u) {
                    u.c.reserved.push_back(u.c.owner->reserve_mint(
                        *u.login, u.id.work + (kind == "other-work"), u.login->attempt_ref(),
                        current_in(u.s), *u.clock, u.c.limits));
                };
            }
            (void)r.issue(0, "68: the explicit work");
            if (kind == "stale-completion")
                require(after_stale == ll::Mint::reserved, "68: stale W settles nothing for W2");
            else
                require(r.comp->reserved.size() == 2 && reserved(r.comp->reserved[0]) &&
                            !reserved(r.comp->reserved[1]),
                        "68: no second reservation (LA l.437-438)");
            require(!r.comp->revalidated.empty() && r.comp->revalidated.back() == std::nullopt,
                    "68: revalidation passes");
            require(r.comp->settles.back().second == Out::committed &&
                        r.acc(0).mint == ll::Mint::consumed && r.issued(2000),
                    "68: the reserved work commits and consumes once");
            no_leak(r, "68: no bearer outside the emitter");
        });
    }
    // Row 69 (LC l.656, LA l.453-460, l.691, R l.259): after a known rollback, no automatic
    // retry; explicit new work on the same live Q reserves at age 300000, never 300001; an
    // ended Q cannot retry.
    void R69_after_rollback_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("300000") << "300000";
        QTest::newRow("300001") << "300001";
        QTest::newRow("ended") << "ended";
    }
    void R69_after_rollback() {
        QFETCH(QString, kind);
        scenario([kind] {
            Messages m;
            HostRig r;
            r.start_host();
            auto p = r.peer();
            r.accept(p, "69: accepted at 1000");
            r.utc->now = 2000;
            r.comp->after_insert = [](Unit &u) { (void)u.s.execute({absent_table, {}}); };
            const auto b = r.binding(0, "69: the binding");
            (void)r.dispatch(0, b, r.issue_cmd(0), "69: W rolls back");
            r.comp->after_insert = {};
            QTest::qWait(200);
            require(r.comp->settles.size() == 1 && r.comp->settles[0].second == Out::rolled_back &&
                        r.comp->units == 1,
                    "69: one known rollback, no automatic retry");
            require(r.acc(0).mint == ll::Mint::available, "69: released while current");
            const auto sessions = r.store.sessions();
            if (kind == "ended") {
                r.keep->taken[0].request().cancel();
                const auto again = r.submit(r.keep->taken[0].request(), b, r.issue_cmd(0));
                return require(!admitted(again) && r.comp->units == 1 &&
                                   r.store.sessions() == sessions,
                               "69: an ended Q cannot retry");
            }
            r.utc->now = kind == "300000" ? 301000 : 301001;
            (void)r.dispatch(0, b, r.issue_cmd(0), "69: explicit W2");
            if (kind == "300001")
                return require(refused_as(r.comp->reserved.back(), Category::stale) &&
                                   r.store.sessions() == sessions,
                               "69: age 300001 is stale (LA l.422)");
            require(reserved(r.comp->reserved.back()) &&
                        std::get<ll::ReservedLogin>(r.comp->reserved.back())
                                .facts.accepted.accepted_utc_ms == 1000,
                    "69: age 300000 reserves, acceptance time not refreshed");
            require(r.issued(301000) && r.emitter->sent->expires_utc_ms == 86701000,
                    "69: issued at 301000 (LC l.655)");
            no_leak(r, "69: no bearer outside the emitter");
        });
    }
    // Rows 39 and 69 compared rollback (R2 l.46-63, R l.255-259): an installation fact changed
    // before the work: the host comparison fails before the unit, Q ends unavailable.
    void R39_compared_data() {
        QTest::addColumn<QString>("column");
        QTest::newRow("epoch") << "session_epoch_ref";
        QTest::newRow("revision") << "revision_ref";
    }
    void R39_compared() {
        QFETCH(QString, column);
        scenario([column] {
            HostRig r;
            r.start_host();
            auto p = r.peer();
            r.accept(p, "39: accepted");
            r.utc->now = 2000;
            r.apply(p, {"UPDATE subathon_account_installation SET " + column + "=X'59'"});
            const auto b = r.binding(0, "39: the binding");
            (void)r.dispatch(0, b, r.issue_cmd(0), "39: the work");
            require(r.comp->units == 0, "39: no unit, no facts exposed");
            const auto s = r.keep->taken[0].request().status();
            require(s.state == auth::RequestState::ended && s.cause == AuthFailure::unavailable,
                    "39: Q ends unavailable (R l.259)");
            require(r.comp->settles.size() == 1 && r.replies().empty() && r.emitter->calls == 0,
                    "39: settled once, no reply");
            require(r.acc(0).validity == ll::Validity::invalidated, "39: invalidated (LA l.428)");
            require(!admitted(r.submit(r.keep->taken[0].request(), b, r.issue_cmd(0))),
                    "69: no retry after a compared rollback");
        });
    }
    // Row 38 upgrade (LA l.699, LC l.262-263): an acknowledged rehash advanced the lineage;
    // the mint uses the current lineage and keeps acceptance time 1000.
    void R38_upgraded() {
        scenario([] {
            Messages m;
            HostRig r;
            r.seed(credential_sql("41", pv::hashcat_record));
            r.password = std::string(pv::hashcat_password);
            r.start_host();
            auto p = r.peer();
            r.accept(p, "38: accepted and upgraded");
            r.utc->now = 2000;
            (void)r.issue(0, "38: the work");
            const auto &got = r.comp->reserved.at(0);
            require(reserved(got), "38: the upgraded lineage reserves");
            const auto &a = std::get<ll::ReservedLogin>(got).facts.accepted;
            require(a.accepted_utc_ms == 1000 &&
                        same_token(a.authenticator_revision_ref, r.credential().first),
                    "38: current lineage, acceptance 1000");
            require(r.issued(2000), "38: issued at 2000");
            no_leak(r, "38: no bearer outside the emitter");
        });
    }
    // Row 71 (LA l.457, l.692): lost commit acknowledgement poisons; no bearer, no replay.
    void R71_unknown() {
        scenario([] {
            HostRig r;
            r.start_host();
            auto p = r.peer();
            r.accept(p, "71: accepted");
            r.utc->now = 2000;
            const auto b = r.binding(0, "71: the binding");
            using subathon::server::testing::WorkControlFault;
            success(hooks::HostAccess::inject_next_control_ack_loss(
                        *r.instance, WorkControlFault::lose_next_commit_ack),
                    "Arm one lost commit acknowledgement");
            (void)r.dispatch(0, b, r.issue_cmd(0), "71: the work");
            require(r.comp->settles.at(0).second == Out::outcome_unknown, "71: outcome_unknown");
            require(r.acc(0).validity == ll::Validity::poisoned, "71: poisoned (LA l.457)");
            require(r.emitter->calls == 0 && r.replies().empty(), "71: no bearer, no reply");
            (void)r.submit(r.keep->taken[0].request(), b, r.issue_cmd(0));
            QTest::qWait(200);
            require(r.comp->reserved.size() == 1, "71: no second reservation");
        });
    }
    // Rows 72 and 73 (LA l.456, l.693, LC l.554-559): committed consumes once, whatever the
    // delivery; no replay and no second session.
    void R72_committed_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("handed") << "handed";
        QTest::newRow("unknown") << "unknown";
        QTest::newRow("throw") << "throw";
    }
    void R72_committed() {
        QFETCH(QString, kind);
        scenario([kind] {
            Messages m;
            HostRig r;
            r.start_host();
            auto p = r.peer();
            r.accept(p, "72: accepted");
            r.utc->now = 2000;
            r.emitter->mode = kind == "unknown" ? CredentialPublication::delivery_unknown
                                                : CredentialPublication::handed_to_emitter;
            r.emitter->fail = kind == "throw";
            const auto sessions = r.store.sessions().size();
            const auto b = r.binding(0, "72: the binding");
            (void)r.dispatch(0, b, r.issue_cmd(0), "72: the work");
            require(r.comp->settles.at(0).second == Out::committed && r.issued(2000),
                    "72: committed, one handoff");
            require(r.acc(0).mint == ll::Mint::consumed, "72: consumed (LA l.456)");
            require(r.done.size() == 1 &&
                        r.done[0].publication == (kind == "handed"
                                                      ? CredentialPublication::handed_to_emitter
                                                      : CredentialPublication::delivery_unknown),
                    "72: publication truth (N l.188-190)");
            require(r.store.sessions().size() == sessions + 1, "72: one durable session");
            (void)r.submit(r.keep->taken[0].request(), b, r.issue_cmd(0));
            QTest::qWait(200);
            require(r.emitter->calls == 1 && r.store.sessions().size() == sessions + 1 &&
                        (r.comp->reserved.size() == 1 || !reserved(r.comp->reserved.back())),
                    "73: no replay, no second session");
            no_leak(r, "72: no bearer outside the emitter");
        });
    }
    // Row 76 (LA l.459-471, l.694): Q ended, owner restart, slot reused: no prior authority.
    void R76_no_member_data() {
        QTest::addColumn<QString>("kind");
        QTest::newRow("ended") << "ended";
        QTest::newRow("restart") << "restart";
        QTest::newRow("slot-reused") << "slot-reused";
    }
    void R76_no_member() {
        QFETCH(QString, kind);
        scenario([kind] {
            HostRig r;
            if (kind == "slot-reused")
                r.options.slot_count = 1;
            r.start_host();
            auto p = r.peer();
            r.accept(p, "76: accepted");
            r.utc->now = 2000;
            const auto sessions = r.store.sessions();
            if (kind == "ended") {
                r.keep->taken[0].request().cancel();
                refused(r.keep->taken[0].request().lifecycle_binding(), AuthFailure::unavailable,
                        "76: an ended Q has no binding (H l.531-532)");
                return require(r.store.sessions() == sessions, "76: no session");
            }
            if (kind == "restart") {
                ll::LocalLoginOwner second(test_options());
                r.comp->owner = &second;
                (void)r.issue(0, "76: the work on the restarted owner");
                r.comp->owner = r.owner.get();
                return require(r.comp->reserved.size() == 1 && !reserved(r.comp->reserved[0]) &&
                                   r.store.sessions() == sessions &&
                                   r.acc(0).mint == ll::Mint::available,
                               "76: no member after restart, no session");
            }
            r.aged(300000);
            auto p2 = r.peer();
            require(!r.login(p2), "76: the slot is reused");
            r.finished("76: the new login ends");
            require(r.keep->taken.size() == 2, "76: the new login is kept");
            r.released("76: drained");
            r.comp->by_attempt = true;
            (void)r.dispatch(1, r.binding(1, "76: the new Q's binding"), r.issue_cmd(0),
                             "76: the old t on the new Q");
            require(!reserved(r.comp->reserved.at(0)) && r.store.sessions() == sessions &&
                        r.acc(1).mint == ll::Mint::available,
                    "76: the retired login reaches no new occupant");
        });
    }
    // Row 77 (LA l.201-203, l.422-429, C l.80-89): retention 5000 ms below the lease; elapsed
    // age 4999 / 5000 / 5001 with UTC fresh; lifecycle_elapsed reads inside the work only.
    void R77_retention_data() {
        QTest::addColumn<int>("age");
        QTest::newRow("before") << 4999;
        QTest::newRow("at") << 5000;
        QTest::newRow("after") << 5001;
    }
    void R77_retention() {
        QFETCH(int, age);
        scenario([age] {
            HostRig r;
            r.options.retention_ms = 5000;
            r.start_host();
            auto p = r.peer();
            r.accept(p, "77: accepted at elapsed 1000");
            r.utc->now = 2000;
            r.at(1000 + std::uint64_t(age));
            std::optional<auth::AuthResult<std::uint64_t>> inside, other;
            r.comp->after_reserve = [&](Unit &u) {
                inside = u.login->request().lifecycle_elapsed(u.id.work);
                other = u.login->request().lifecycle_elapsed(u.id.work + 1);
            };
            const auto sessions = r.store.sessions();
            const auto w = r.issue(0, "77: the work");
            if (age >= 5000)
                return require(!reserved(r.comp->reserved.at(0)) && r.store.sessions() == sessions,
                               "77: retention expiry includes equality (LA l.429)");
            require(reserved(r.comp->reserved.at(0)) && r.issued(2000), "77: inside retention");
            require(inside && admitted(*inside) &&
                        std::get<std::uint64_t>(*inside) == (1000 + std::uint64_t(age)) * ms,
                    "77: the host elapsed value inside the work (R2 l.22-24)");
            require(other && !admitted(*other) &&
                        !admitted(r.keep->taken[0].request().lifecycle_elapsed(w)),
                    "77: no elapsed for another or ended work");
        });
    }
    // Row 78 (C l.58-94, R l.246-253): lease equality, cancelled, refused writer admission,
    // pending stop: no unit, no fabricated settlement; capacity recovers.
    void R78_no_entry_data() {
        QTest::addColumn<QString>("kind");
        for (const auto *k : {"lease", "cancelled", "admission", "stop"})
            QTest::newRow(k) << QString(k);
    }
    void R78_no_entry() {
        QFETCH(QString, kind);
        scenario([kind] {
            HostRig r;
            r.start_host();
            auto p = r.peer();
            r.accept(p, "78: accepted");
            r.utc->now = 2000;
            const auto b = r.binding(0, "78: the binding");
            auto &q = r.keep->taken[0].request();
            if (kind == "lease")
                r.at(13000); // min(1000 + 12000, 16000 - 2000); equality expires (C l.81)
            if (kind == "cancelled")
                q.cancel();
            if (kind == "admission")
                AuthAccess::refuse_next_writer_admission(*r.auth_host, StorageError::queue_full);
            if (kind == "stop")
                r.instance->request_stop();
            const auto got = r.submit(q, b, r.issue_cmd(0));
            QTest::qWait(200);
            require(kind == "admission" || !admitted(got), "78: no entry");
            require(r.comp->units == 0 && r.comp->settles.empty() && r.emitter->calls == 0,
                    "78: no unit, no fabricated settlement (R l.252-253)");
            if (kind != "admission")
                return require(QTest::qWaitFor([&] { return r.live_requests() == 0; }, wait_ms),
                               "78: request capacity recovers");
            require(r.acc(0).mint == ll::Mint::available &&
                        q.status().state == auth::RequestState::live,
                    "78: no reservation, Q live");
            (void)r.dispatch(0, b, r.issue_cmd(0), "78: explicit W2");
            require(r.issued(2000), "78: the explicit work issues");
        });
    }
    // Row 79 (C l.75, R l.243-258, R2 l.22-24): only a drained Q binds; one charged attempt per
    // work; 16 attempts per Q including known-rollback resubmissions.
    void R79_dispatch_data() {
        QTest::addColumn<QString>("kind");
        for (const auto *k : {"drained", "borrow", "exhausted"})
            QTest::newRow(k) << QString(k);
    }
    void R79_dispatch() {
        QFETCH(QString, kind);
        scenario([kind] {
            HostRig r;
            r.start_host();
            auto p = r.peer();
            if (kind == "borrow") {
                auto q = ok(r.begin(p), "79: plain Q admitted");
                {
                    auto job = ok(q.job(), "79: password job borrowed");
                    refused(q.lifecycle_binding(), AuthFailure::unavailable, "79: before drain");
                    q.end_password_work();
                    refused(q.lifecycle_binding(), AuthFailure::unavailable,
                            "79: borrow outstanding");
                }
                r.released("79: drained");
                return (void)ok(q.lifecycle_binding(), "79: the drained Q binds");
            }
            r.accept(p, "79: accepted");
            r.utc->now = 2000;
            const auto b = r.binding(0, "79: the binding");
            auto &q = r.keep->taken[0].request();
            if (kind == "drained") {
                const auto before = r.leaves().attempts;
                (void)ok(r.submit(q, b, r.issue_cmd(0)), "79: the work enters");
                const auto l = r.leaves();
                require(l.attempts == before + 1 && !l.job_allocated && !l.permit,
                        "79: one charged attempt, no password job (R l.246)");
                r.settled(1, "79: the work settles");
                return require(r.comp->units == 1 && r.issued(2000), "79: one unit, issued");
            }
            r.comp->after_insert = [](Unit &u) { (void)u.s.execute({absent_table, {}}); };
            while (r.leaves().attempts < 16)
                (void)r.dispatch(0, b, r.issue_cmd(0), "79: a known-rollback resubmission");
            const auto units = r.comp->units;
            require(!admitted(r.submit(q, b, r.issue_cmd(0))) && r.comp->units == units,
                    "79: the 17th attempt refuses (C l.75)");
        });
    }
    // Row 80 (R3 l.162-169, l.174-205): kinds 6 and 255 are ignored at registration; both
    // stage paths refuse unavailable with no credit spent; lifecycle adds no kind.
    void R80_unknown_kind_data() {
        QTest::addColumn<int>("kind");
        QTest::addColumn<bool>("completion");
        for (int k : {6, 255})
            for (bool c : {false, true})
                QTest::newRow(qPrintable(QString("%1-%2").arg(k).arg(c ? "completion" : "handle")))
                    << k << c;
    }
    void R80_unknown_kind() {
        QFETCH(int, kind);
        QFETCH(bool, completion);
        scenario([kind, completion] {
            HostRig r;
            auto consumer = std::make_shared<Consumer>();
            consumer->kinds = {StageKind::initial_read, StageKind::accept_verified, StageKind(6),
                               StageKind(255)};
            r.start_host(consumer);
            auto p = r.peer();
            auto q = r.admit(p);
            r.released("80: drained");
            const auto k = StageKind(kind);
            std::optional<bool> inner;
            if (completion) {
                consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &) {
                    const auto before = r.inspect_auth().stage_records;
                    const auto got = c.try_stage(k, payload("x"));
                    inner = std::holds_alternative<AuthFailure>(got) &&
                            std::get<AuthFailure>(got) == AuthFailure::unavailable &&
                            r.inspect_auth().stage_records == before;
                };
                (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "80: initial_read");
                r.wait([&] { return inner.has_value(); }, "80: the completion ran");
                require(*inner, "80: completion path refuses unavailable, nothing reserved");
                r.wait([&] { return r.inspect_auth().stage_records == 0; }, "80: drained stage");
                require(consumer->bodies == 1 && consumer->settled.size() == 1,
                        "80: one stage only");
            }
            const auto before = r.inspect_auth();
            const auto attempts = r.leaves().attempts;
            refused(q.try_stage(k, payload("x")), AuthFailure::unavailable, "80: handle path");
            const auto after = r.inspect_auth();
            require(after.stage_records == before.stage_records && after.jobs == before.jobs &&
                        after.stage_copy_bytes == before.stage_copy_bytes &&
                        r.leaves().attempts == attempts &&
                        q.status().state == auth::RequestState::live,
                    "80: no credit spent, Q live (R3 l.203)");
            (void)ok(q.lifecycle_binding(), "80: lifecycle binding on the same Q");
            refused(q.try_stage(k, payload("x")), AuthFailure::unavailable,
                    "80: lifecycle adds no auth kind");
        });
    }
    // Row 81 (R l.262-270, LA l.447-457): committed mint with completion withheld after Q is
    // cancelled inside the work: settles once, consumes, no emission, then drains.
    void R81_withheld() {
        scenario([] {
            HostRig r;
            r.start_host();
            auto p = r.peer();
            r.accept(p, "81: accepted");
            r.utc->now = 2000;
            r.comp->after_insert = [&r](Unit &) { r.keep->taken[0].request().cancel(); };
            const auto sessions = r.store.sessions().size();
            (void)r.issue(0, "81: the work");
            QTest::qWait(200);
            require(r.comp->settles.size() == 1 && r.comp->settles[0].second == Out::committed,
                    "81: settles exactly once, committed");
            require(r.acc(0).mint == ll::Mint::consumed, "81: consumed (LA l.456)");
            require(r.emitter->calls == 0 && r.replies().empty() &&
                        r.store.sessions().size() == sessions + 1,
                    "81: no emission, durable row");
            require(QTest::qWaitFor([&] { return r.live_requests() == 0; }, wait_ms), "81: drains");
        });
    }
};

QTEST_GUILESS_MAIN(Session002HostTests)
#include "host_tests.moc"
