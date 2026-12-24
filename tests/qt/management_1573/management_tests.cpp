// SPDX-License-Identifier: GPL-3.0-or-later
// #1573 rows 1-9 and 11-13 (http-api-twitch-setup-v1 §2, twitch-authorization-state-v1 §3): the
// owner check on real SQLite, through the production grant store. The permission rig of #1465 and
// the store helpers of #963 are shared by include. Every refusal has a permitted control.
#include "../twitch_001/audit_fixture.hpp"
// The included suite brings its own entry point, which this program does not run.
#define main permissions_main
#include "../api_009a_2a/permissions_tests.cpp"
#undef main
#include "program/management_authority.hpp"

namespace {
namespace tw = subathon::server::twitch;
namespace ta = twitch_audit;
using Decision = std::optional<tw::ManagementDecision>;
using tw::Operation;
using tw::Slot;
using tw::StageResult;
constexpr auto broadcaster = tw::GrantRole::broadcaster;
constexpr auto configure = Operation::configure_application;
constexpr auto link = Operation::link_grant;
// The seeded sign-in is at 1000. Fresh means less than 300,000 ms old.
constexpr std::int64_t last_fresh = 300'999, first_old = 301'000;
// The seeded session expires at this time.
constexpr std::int64_t expiry = 86'401'000;

// Written by an exchange on the authorization thread, read on the writer's thread.
struct TestClock final : CurrentSessionClock {
    std::atomic<std::int64_t> now{last_fresh};
    std::atomic<bool> known{true};
    SessionClockResolution sample_current() override {
        if (!known)
            return SessionSourceUnavailable{};
        return SessionClockSample{now};
    }
};

tw::SessionBinding bound_to(const SessionRecordFacts &row) {
    return {row.installation_ref, row.digest, row.session_ref, row.account_ref};
}
const auto owner = bound_to(epoch::record());

enum class Seed { provisioned, missing, older_catalog };
struct Rig {
    ::Store db;
    TestClock clock;
    credential_test_support::KeyFixture keys;
    std::optional<CredentialKey> key;
    std::unique_ptr<SqliteWriter> writer = std::make_unique<SqliteWriter>();
    std::optional<subathon::server::program::ManagementAuthority> authority;
    std::optional<tw::SqliteGrantStore> store;

    explicit Rig(Seed seed = Seed::provisioned) {
        if (seed == Seed::provisioned)
            db.provisioned(Grants{}, "file");
        else if (seed == Seed::older_catalog)
            db.seed(trust());
        const auto path = keys.file();
        credential_test_support::KeyFixture::write(path);
        auto made = credential_test_support::provision_path(path);
        key.emplace(std::get<CredentialKey>(std::move(made)));
        db.open(*writer);
        authority.emplace(*writer, clock);
        store.emplace(*writer, *key, "I", "twitch", *authority);
    }
    QString path() const { return db.dir.filePath("I"); }
    // One committed unit on the open writer.
    void work(const std::function<void(Session)> &body) {
        (void)run(*writer, [&](auto context) -> QVariant {
            auto session = context.begin();
            Cleanup clean{session};
            body(session);
            session.commit();
            return 1;
        });
    }
    void sql(const QString &text) {
        work([&](Session s) { (void)s.execute({text, {}}); });
    }
    Decision current(const tw::SessionBinding &who, Operation op, std::optional<tw::GrantRole> role,
                     bool fresh) {
        auto out = ta::off_owner([&] { return authority->current(who, op, role, fresh); });
        require(out.has_value(), "current() returns");
        return *out;
    }
    Decision in_unit(const tw::SessionBinding &who, Operation op, std::optional<tw::GrantRole> role,
                     bool fresh) {
        Decision out;
        work([&](Session s) { out = authority->in_unit(s, who, op, role, fresh); });
        return out;
    }
    // Both checks give this account and session the decision, with the graph's revision 4.
    bool permits(const SessionRecordFacts &row, Operation op = configure,
                 std::optional<tw::GrantRole> role = {}, bool fresh = true) {
        const auto exact = [&](const Decision &d) {
            return d && d->operation == op && d->role == role &&
                   d->account_ref == row.account_ref && d->session_ref == row.session_ref &&
                   d->decision_ref == "4";
        };
        return exact(current(bound_to(row), op, role, fresh)) &&
               exact(in_unit(bound_to(row), op, role, fresh));
    }
    bool refuses(const tw::SessionBinding &who, Operation op = configure,
                 std::optional<tw::GrantRole> role = {}, bool fresh = true) {
        return !current(who, op, role, fresh) && !in_unit(who, op, role, fresh);
    }
    // A management write of the application, or of the broadcaster link. `before` is its guard.
    tw::StageOutcome write(const tw::SessionBinding &who, Operation op, const ta::Bytes &value,
                           const ta::Bytes *before = nullptr) {
        const bool linking = op == link;
        const auto slot = linking ? Slot::broadcaster : Slot::application;
        const tw::ManagementContext context{
            tw::UnitAuthority{who, op, linking ? std::optional(broadcaster) : std::nullopt,
                              !linking},
            linking ? std::optional(tw::AuthorizationIntent::link) : std::nullopt};
        return ta::manage(*store, {ta::guard(slot, before)}, {ta::put(slot, value)}, context);
    }
    std::size_t stored() const { return std::size_t(ta::credential_rows(path()).size()); }
    std::size_t audited() const {
        const auto rows = ta::audit_rows(path());
        require(rows.has_value(), "The audit table reads");
        return std::size_t(rows->size());
    }
    bool empty() const { return stored() == 0 && audited() == 0; }
};

const auto pair_bytes = ta::application_bytes("cid-A", "sec-1");
const auto changed_bytes = ta::application_bytes("cid-A", "sec-2");

// The service over the real store and check, with the scripted Twitch of TWITCH-001.
struct Service {
    ta::FakeHttp http;
    ta::FakeClock clock;
    ta::FakeStateSource states;
    ta::RecordingObserver observer;
    ta::RecordingAudit audit;
    tw::Authorization auth;
    explicit Service(Rig &r) : auth(http, clock, states, *r.store, *r.authority, observer, audit) {
        require(ta::off_owner([&] { return (auth.start(), true); }).has_value(), "start() returns");
        http.reply(ta::Endpoint::token, 200, ta::json({{"access_token", "\"app-1\""}}));
        http.reply(ta::Endpoint::validate, 200,
                   ta::json({{"client_id", "\"cid-A\""},
                             {"login", "null"},
                             {"scopes", "[]"},
                             {"user_id", "null"},
                             {"expires_in", "5011271"}}));
    }
    // nullopt: configured.
    std::optional<tw::Refusal> submit() {
        auto out = ta::off_owner([&] {
            return auth.submit_application(owner, "cid-A", ta::bytes_of("sec-1"), ta::context());
        });
        require(out.has_value(), "submit_application returns");
        const auto *refusal = std::get_if<tw::Refusal>(&*out);
        return refusal ? std::optional(*refusal) : std::nullopt;
    }
};

class Management final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void r01_owner_with_a_fresh_sign_in() {
        scenario([] {
            Rig r;
            QVERIFY(r.permits(epoch::record()));
        });
    }
    void r02_no_fresh_sign_in_data() {
        QTest::addColumn<bool>("clock_known");
        QTest::newRow("300000 ms old") << true;
        QTest::newRow("clock unknown") << false;
    }
    void r02_no_fresh_sign_in() {
        QFETCH(bool, clock_known);
        scenario([&] {
            Rig r;
            QVERIFY(r.permits(epoch::record()));
            r.clock.known = clock_known;
            r.clock.now = clock_known ? first_old : last_fresh;
            QVERIFY(r.refuses(owner));
            QVERIFY(r.write(owner, configure, pair_bytes).result == StageResult::denied);
            QVERIFY(r.empty());
        });
    }
    // Rows 3 and 4: the sign-in is too old before the first request, or becomes so during it.
    void r03_r04_service_data() {
        QTest::addColumn<bool>("old_before");
        QTest::newRow("r03 before any request") << true;
        QTest::newRow("r04 in the write") << false;
    }
    void r03_r04_service() {
        QFETCH(bool, old_before);
        scenario([&] {
            {
                Rig control;
                Service twitch(control);
                QVERIFY(!twitch.submit());
                QCOMPARE(twitch.http.seen.size(), 2u);
                QCOMPARE(control.stored(), 1u);
                QCOMPARE(control.audited(), 1u);
            }
            Rig r;
            Service twitch(r);
            if (old_before)
                r.clock.now = first_old;
            else
                twitch.http.on_exchange = [&](const auto &) { r.clock.now = first_old; };
            QVERIFY(twitch.submit() == tw::Refusal::denied);
            QCOMPARE(twitch.http.seen.size(), old_before ? 0u : 2u);
            QVERIFY(r.empty());
        });
    }
    void r05_link_with_an_old_sign_in() {
        scenario([] {
            Rig r;
            r.clock.now = expiry - 1;
            QVERIFY(r.permits(epoch::record(), link, broadcaster, false));
            QVERIFY(r.refuses(owner));
        });
    }
    // A link needs no fresh sign-in, so only the named change can refuse it.
    void r06_change_after_current_data() {
        QTest::addColumn<QString>("change");
        QTest::newRow("revoked") << "UPDATE main.subathon_account_sessions SET state=1 "
                                    "WHERE account_ref=X'41'";
        QTest::newRow("expired") << QString();
        QTest::newRow("access off")
            << "UPDATE main.subathon_accounts SET application_access_enabled=0 "
               "WHERE account_ref=X'41'";
    }
    void r06_change_after_current() {
        QFETCH(QString, change);
        scenario([&] {
            Rig r;
            QVERIFY(r.current(owner, link, broadcaster, false).has_value());
            if (change.isEmpty())
                r.clock.now = expiry;
            else
                r.sql(change);
            QVERIFY(r.write(owner, link, pair_bytes).result == StageResult::denied);
            QVERIFY(r.empty());
        });
    }
    void r07_another_session_never_stands_in() {
        scenario([] {
            Rig r;
            auto second = epoch::record();
            second.session_ref = "sA2";
            second.digest.fill(0x5a);
            r.work([&](Session s) {
                (void)s.execute({"INSERT INTO main.subathon_account_sessions "
                                 "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)",
                                 epoch::session_row(second)});
                (void)s.execute({"UPDATE main.subathon_account_sessions SET state=1 "
                                 "WHERE session_ref=?",
                                 {blob("sA")}});
            });
            QVERIFY(r.permits(second));
            QVERIFY(r.refuses(owner));
            QVERIFY(r.write(owner, configure, pair_bytes).result == StageResult::denied);
            QVERIFY(r.empty());
        });
    }
    void r08_another_member_of_the_binding_data() {
        QTest::addColumn<int>("member");
        QTest::newRow("account") << 0;
        QTest::newRow("session reference") << 1;
        QTest::newRow("installation") << 2;
    }
    void r08_another_member_of_the_binding() {
        QFETCH(int, member);
        scenario([&] {
            Rig r;
            QVERIFY(r.permits(epoch::record()));
            auto other = owner;
            (member == 0   ? other.account_ref
             : member == 1 ? other.session_ref
                           : other.installation_ref) = member == 1 ? "sB" : "B";
            QVERIFY(r.refuses(other));
        });
    }
    void r09_another_account() {
        scenario([] {
            Rig r;
            QVERIFY(r.permits(epoch::record()));
            const auto other = bound_to(epoch::record('B'));
            QVERIFY(r.refuses(other));
            QVERIFY(r.write(other, configure, pair_bytes).result == StageResult::denied);
            QVERIFY(r.empty());
        });
    }
    void r11_unreadable_graph_data() {
        QTest::addColumn<int>("seed");
        QTest::newRow("missing") << int(Seed::missing);
        QTest::newRow("damaged") << int(Seed::provisioned);
        QTest::newRow("unknown revision") << int(Seed::older_catalog);
    }
    void r11_unreadable_graph() {
        QFETCH(int, seed);
        scenario([&] {
            Rig control;
            QVERIFY(control.permits(epoch::record()));
            Rig r{Seed(seed)};
            if (Seed(seed) == Seed::provisioned)
                r.sql("UPDATE main.subathon_permission_head SET catalog=X'00'");
            QVERIFY(r.refuses(owner));
            // denied, never writer_terminal, and the writer keeps working.
            QVERIFY(r.write(owner, configure, pair_bytes).result == StageResult::denied);
            QVERIFY(r.empty());
            r.sql("UPDATE main.subathon_account_sessions SET retention=1");
        });
    }
    void r12_changed_record() {
        scenario([] {
            Rig r;
            QVERIFY(r.write(owner, configure, pair_bytes).result == StageResult::committed);
            const auto before = ta::credential_rows(r.path());
            // The guard expects no record, but one is stored.
            QVERIFY(r.write(owner, configure, changed_bytes).result == StageResult::stale);
            r.clock.now = first_old;
            QVERIFY(r.write(owner, configure, changed_bytes).result == StageResult::denied);
            QVERIFY(ta::credential_rows(r.path()) == before);
            QCOMPARE(r.audited(), 1u);
        });
    }
    void r13_permitted_write() {
        scenario([] {
            Rig r;
            const auto outcome = r.write(owner, configure, pair_bytes);
            QVERIFY(outcome.result == StageResult::committed);
            QVERIFY(outcome.decision && outcome.decision->decision_ref == "4");
            QCOMPARE(r.stored(), 1u);
            const auto loaded =
                ta::off_owner([&] { return r.store->load(std::array{Slot::application}); });
            const auto *value = loaded ? ta::value_of(*loaded, Slot::application) : nullptr;
            QVERIFY(value && ta::bytes_of(value->bytes()) == pair_bytes);
            QVERIFY(ta::audit_rows(r.path()) ==
                    ta::expected({{"I", "twitch", 1, "configure_application", "A", "4",
                                   std::nullopt, "application_configured"}}));
        });
    }
};
} // namespace
QTEST_GUILESS_MAIN(Management)
#include "management_tests.moc"
