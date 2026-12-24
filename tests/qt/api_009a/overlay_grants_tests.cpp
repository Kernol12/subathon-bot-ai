// SPDX-License-Identifier: GPL-3.0-or-later
#include "../support/sqlite_account_sessions_fixture.hpp"
#include "overlay_grants.hpp"
#include "sqlite_successor_catalog.hpp"
#include <QProcess>
#include <QScopeGuard>
#include <limits>
#include <mutex>
#include <sodium.h>
#include <subathon/server/session_resolution.hpp>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace {
using namespace subathon::server;
using namespace overlay;
using qt_test_support::require;
namespace sql = account_sessions_fixture;
constexpr auto T = Projection::timer, P = Projection::progress;
constexpr auto yes = Answer::permit, no = Answer::deny, off = Answer::unavailable;
constexpr auto grantsSql = "SELECT * FROM subathon_overlay_grants ORDER BY projection";
constexpr auto auditSql =
    "SELECT * FROM subathon_overlay_grant_audit ORDER BY projection,generation";
using Tx = TransactionOutcome;

// #1649: one account row by account A with command id "op".
SqlRow action(const char *category, const char *generation, int utc) {
    return {
        category, QByteArray("op"), QByteArray("A"), QByteArray("timer"), QByteArray(generation),
        utc};
}

std::string token(int n) { return "ov1." + QByteArray(32, char(n)).toHex().toStdString(); }

// Contract §2 for the one-byte installations in these examples.
QByteArray digest(char installation, int projection, int n) {
    QByteArray frame("subathon.overlay-grant.v1");
    frame.append(QByteArray(4, '\0')).append('\1').append(installation).append(char(projection));
    frame += QByteArray(32, char(n));
    QByteArray result(32, '\0');
    require(sodium_init() >= 0 &&
                crypto_generichash(reinterpret_cast<unsigned char *>(result.data()), 32,
                                   reinterpret_cast<const unsigned char *>(frame.constData()),
                                   static_cast<unsigned long long>(frame.size()), nullptr, 0) == 0,
            "Independent BLAKE2b-256");
    return result;
}

template <class V, class Request> V settle(Request submit) {
    std::optional<V> result;
    int calls = 0;
    submit([&](V v) {
        ++calls;
        result = std::move(v);
    });
    require(QTest::qWaitFor([&] { return bool(result); }, 5000) && calls == 1, "One completion");
    return *result;
}

struct Store {
    QTemporaryDir dir;
    QString path;
    SqliteWriter writer;
    int sequence = 0, admissions = 0;
    bool crypto = true, entropy = true, abnormal = false;
    std::optional<std::int64_t> now{1000};
    SqliteWorkResult last;
    Grants grants;

    explicit Store(char id = 'I', QString existing = {}, qsizetype capacity = 8)
        : path(existing.isEmpty() ? dir.filePath("grants") : existing),
          grants(std::string(1, id),
                 [this](auto work, auto done) {
                     ++admissions;
                     return writer.enqueue_work(
                         [this, work](auto ctx) {
                             auto result = work(ctx);
                             if (abnormal)
                                 throw std::runtime_error("after commit");
                             return result;
                         },
                         [this, done](auto r) {
                             last = r;
                             done(std::move(r));
                         });
                 },
                 {[this](auto &) { return now; },
                  [this](Bytes &out) {
                      out.fill(static_cast<unsigned char>(++sequence));
                      return entropy;
                  },
                  [this] { return crypto; }}) {
        open(capacity);
        if (!existing.isEmpty())
            return;
        auto result = settle<MigrationResult>([&](auto done) {
            require(detail::enqueue_fresh_store(writer, {}, done).error == StorageError::none,
                    "Fresh admitted");
        });
        require(result.report && result.work.transaction == Tx::committed, "Fresh committed");
        open(capacity);
        sql::run(writer, [&](auto ctx) {
            auto s = ctx.begin();
            (void)s.execute({"INSERT INTO subathon_account_installation VALUES(1,?,X'45',X'52')",
                             {QByteArray(1, id)}});
            s.commit();
            return QVariant(1);
        });
    }
    void open(qsizetype capacity = 8) {
        StorageLimits limits;
        limits.pending_batches = capacity;
        require(writer.open(path, limits) == StorageError::none, "Open disposable database");
    }
    void stop() {
        bool closed = false;
        require(writer.shutdown([&] { closed = true; }) == StorageError::none &&
                    QTest::qWaitFor([&] { return closed; }, 5000),
                "Drained");
    }
    auto image() {
        sql::Observer reader(path);
        return std::pair{reader.rows(grantsSql), reader.rows(auditSql)};
    }
    std::string issue(Projection p = T) {
        return settle<std::string>(
            [&](auto done) { grants.issue(p, [done](auto v) { done(std::string(v)); }); });
    }
    void seed(Projection p = T) {
        const auto expected = token(sequence + 1);
        require(issue(p) == expected, "Issue the entire canonical credential");
    }
    Presentation prepare(Projection p, const std::string &value) {
        auto prepared = grants.prepare(p, value);
        require(std::holds_alternative<Presentation>(prepared), "Prepare canonical input");
        return std::get<Presentation>(prepared);
    }
    Answer check(Projection p, const Presentation &saved) {
        return settle<Answer>([&](auto done) { grants.check(p, saved, done); });
    }
    Answer read(Projection p, int n) { return check(p, prepare(p, token(n))); }

    // #1649: one writer unit as the HTTP route makes it. Only a refusal rolls back.
    template <class V, class Body> V unit(Body body) {
        V out{};
        const auto done = settle<SqliteWorkResult>([&](auto reply) {
            require(writer.enqueue_work(
                        [&](auto ctx) {
                            auto s = ctx.begin();
                            out = body(ctx, s);
                            if (out == V{Change::unavailable})
                                s.rollback();
                            else
                                s.commit();
                            return QVariant(1);
                        },
                        reply) == StorageError::none,
                    "Admit the unit");
        });
        require(done.transaction ==
                    (out == V{Change::unavailable} ? Tx::rolled_back : Tx::committed),
                "The unit ends as the caller chose");
        return out;
    }
    std::optional<Link> link(Projection p = T) {
        std::optional<Link> out;
        (void)unit<Change>([&](auto &, auto &s) {
            out = grants.link(s, p);
            return Change::unchanged;
        });
        return out;
    }
    bool shows(State state, std::int64_t generation, std::optional<std::int64_t> utc,
               Projection p = T) {
        const auto seen = link(p);
        return seen && seen->state == state && seen->generation == generation &&
               seen->changed_utc_ms == utc;
    }
    // The raw bytes come from the scripted source, so token(sequence) is the new link.
    Change make(std::int64_t expected, Projection p = T) {
        Bytes raw{}, exact;
        const auto out = unit<Change>([&](auto &ctx, auto &s) {
            return grants.issue(ctx, s, {p, "A", "op", expected}, raw);
        });
        exact.fill(static_cast<unsigned char>(sequence));
        require(out != Change::written || raw == exact, "The caller receives the new raw bytes");
        return out;
    }
    Change revoke(std::int64_t expected, Projection p = T) {
        return unit<Change>(
            [&](auto &ctx, auto &s) { return grants.revoke(ctx, s, {p, "A", "op", expected}); });
    }
    auto actions() {
        return sql::Observer(path).rows(
            "SELECT category,operation_ref,actor_ref,target_ref,subject_ref,utc_ms FROM "
            "subathon_identity_security_audit ORDER BY ordinal");
    }
    auto all() { return std::pair{image(), actions()}; }
};

std::mutex guard;
QByteArray logBytes;
void capture(QtMsgType, const QMessageLogContext &, const QString &text) {
    std::lock_guard lock(guard);
    logBytes += text.toUtf8();
}

class OverlayGrants final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void G01() {
        sql::scenario([] {
            Store s;
            bool delivered = false, disclosed = false, exact = false;
            s.grants.issue(T, [&](auto value) {
                delivered = true;
                disclosed = !value.empty();
                exact = value == token(1) && s.last.transaction == Tx::committed &&
                        s.last.error == WorkError::none && s.last.value.has_value();
            });
            require(!disclosed, "No disclosure before durable completion");
            require(QTest::qWaitFor([&] { return delivered; }, 5000) && exact, "Committed T1");
            auto [rows, events] = s.image();
            require(rows == SqlRows{{QByteArray("I"), 1, 1, digest('I', 1, 1)}} &&
                        events == SqlRows{{QByteArray("I"), 1, 1, "local-console", "create", 1000}},
                    "One exact grant and one create event");
        });
    }
    void G02() {
        sql::scenario([] {
            Store s;
            s.seed();
            s.seed(P);
            const auto before = s.image();
            for (int i = 0; i < 2; ++i)
                require(s.read(T, 1) == yes && s.read(P, 2) == yes, "Both current");
            require(s.image() == before, "Polls never mutate");
        });
    }
    void G03() {
        sql::scenario([] {
            Store s, other('J');
            s.seed();
            s.seed(P);
            other.sequence = 2;
            other.seed();
            require(other.read(T, 3) == yes && s.read(T, 1) == yes && s.read(P, 2) == yes,
                    "Bound controls");
            require(s.read(T, 3) == no && s.read(P, 1) == no && s.read(T, 2) == no &&
                        s.check(P, s.prepare(T, token(1))) == no,
                    "No scope substitution");
            const auto a = s.prepare(T, token(1)), b = other.prepare(T, token(1)),
                       c = s.prepare(P, token(1));
            require(a.digest != b.digest && b.digest != c.digest && c.digest != a.digest,
                    "Independent installation and projection domains");
        });
    }
    void G04() {
        sql::scenario([] {
            Store s;
            s.seed();
            std::string account(64, 'a');
            const auto hash = std::get<AccountSessionDigest>(prepare_account_session(account));
            sql::run(s.writer, [&](auto ctx) {
                auto unit = ctx.begin();
                (void)unit.execute(
                    {"INSERT INTO subathon_accounts VALUES(X'49',X'41',1,X'42',X'52')", {}});
                (void)unit.execute({"INSERT INTO subathon_account_sessions VALUES"
                                    "(X'49',X'41',X'53',X'45',X'42',X'52',1,?,0,0,0,0,2000)",
                                    {QByteArray(reinterpret_cast<const char *>(hash.data()), 32)}});
                unit.commit();
                return QVariant(1);
            });
            const auto before = s.image();
            require(s.read(T, 1) == yes && s.read(P, 1) == no && s.read(T, 9) == no,
                    "Absent and unknown");
            for (const auto &text :
                 {account, std::string(26, 'A'), std::string("invite-") + account})
                require(std::get<Answer>(s.grants.prepare(T, text)) == no, "No other purpose");
            require(std::get<SessionFailure>(prepare_account_session(token(1))) ==
                            SessionFailure::resource_limit &&
                        s.image() == before,
                    "No account fallback");
        });
    }
    void G05() {
        sql::scenario([] {
            Store s;
            const auto good = token(171);
            (void)s.prepare(T, good);
            for (const auto &text :
                 {std::string{}, "ov2." + good.substr(4), good.substr(0, 67), good + "0",
                  good.substr(0, 67) + "A", good.substr(0, 67) + "g", good + "\n"})
                require(std::get<Answer>(s.grants.prepare(T, text)) == no,
                        "Reject whole malformed token");
            s.crypto = false;
            require(std::get<Answer>(s.grants.prepare(T, good)) == off && !s.admissions,
                    "Pure preparation, crypto failure");
        });
    }
    void G06() { replace(T, P); }
    void G07() { replace(P, T); }
    void G08() {
        sql::scenario([] {
            Store s;
            s.seed();
            auto saved = s.prepare(T, token(1));
            std::vector<int> order;
            s.grants.check(T, saved, [&](auto a) { order.push_back(a == yes ? 1 : 0); });
            s.grants.issue(T, [&](auto v) { order.push_back(v == token(2) ? 2 : 0); });
            require(s.check(T, saved) == no && order == std::vector<int>{1, 2},
                    "Check at FIFO execution");
        });
    }
    void G09() {
        sql::scenario([] {
            Store s;
            s.seed();
            auto saved = s.prepare(T, token(1));
            require(s.check(T, saved) == yes, "Observation starts");
            s.seed();
            require(s.check(T, saved) == no, "No stale permit after yield");
        });
    }
    void G10() {
        sql::scenario([] {
            Store s;
            s.seed();
            s.seed(P);
            s.seed();
            const auto before = s.image();
            s.stop();
            Store next('I', s.path);
            next.now = 31LL * 86400000;
            require(next.read(T, 3) == yes && next.read(P, 2) == yes && next.read(T, 1) == no &&
                        next.image() == before && next.sequence == 0,
                    "No expiry or restart output");
        });
    }

    void G11() {
        sql::scenario([] {
            Store s;
            s.seed();
            const auto saved = s.prepare(T, token(1));
            require(s.check(T, saved) == yes, "Known valid before refusal");
            auto rejected = [&](Grants &port) {
                int denied = 0, withheld = 0;
                port.check(T, saved, [&](auto a) { denied += a == off; });
                port.issue(T, [&](auto v) { withheld += v.empty(); });
                require(denied == 1 && withheld == 1, "Immediate admission refusal");
            };
            SqliteWriter unused;
            Grants unopened("I",
                            [&](auto body, auto done) { return unused.enqueue_work(body, done); },
                            {[](auto &) { return 1000; }});
            rejected(unopened);
            const auto before = s.image();
            s.stop();
            rejected(s.grants);
            Store next('I', s.path, 1);
            bool drained = false;
            require(next.writer.enqueue_work(
                        [](auto ctx) {
                            ctx.begin().commit();
                            return QVariant(1);
                        },
                        [&](auto r) { drained = r.transaction == Tx::committed; }) ==
                        StorageError::none,
                    "Fill one writer slot");
            rejected(next.grants);
            require(QTest::qWaitFor([&] { return drained; }) && next.image() == before,
                    "No effect");
            require(next.check(T, saved) == yes, "Current after drain");
            sql::corrupt(next.path, {"DROP TABLE subathon_overlay_grants"});
            require(next.check(T, saved) == off && next.issue().empty() &&
                        sql::Observer(next.path).rows(auditSql) == before.second,
                    "Failed read");
        });
    }
    void G12() {
        sql::scenario([] {
            for (const auto *damage :
                 {"DELETE FROM subathon_account_installation",
                  "UPDATE subathon_overlay_grants SET digest=zeroblob(31)",
                  "UPDATE subathon_overlay_grant_audit SET generation=2,operation='replace'",
                  "DELETE FROM subathon_overlay_grant_audit",
                  "DELETE FROM subathon_overlay_grants"}) {
                Store s;
                s.seed();
                require(s.read(T, 1) == yes, "Sound grant");
                sql::corrupt(s.path, {damage});
                const auto damaged = s.image();
                require(s.read(T, 1) == off && s.issue().empty() && damaged == s.image(),
                        "No repair or disclosure");
            }
            QTemporaryDir dir;
            Store blank('I', dir.filePath("blank"));
            require(blank.read(T, 1) == off && blank.issue().empty(), "Wrong catalog");
        });
    }
    void G13() {
        sql::scenario([] {
            Store s;
            s.seed();
            auto preserve = [&] {
                const auto before = s.image();
                require(s.issue().empty() && before == s.image(), "Refuse without mutation");
                s.crypto = s.entropy = true;
                s.now = 1000;
                require(s.read(T, 1) == yes, "Still current");
            };
            s.entropy = false;
            preserve();
            s.crypto = false;
            preserve();
            s.now.reset();
            preserve();
            sql::corrupt(s.path,
                         {"UPDATE subathon_overlay_grants SET generation=9223372036854775807",
                          "UPDATE subathon_overlay_grant_audit SET "
                          "generation=9223372036854775807,operation='replace'"});
            preserve();
        });
    }
    void G14() {
        sql::scenario([] {
            Store s;
            s.seed();
            const auto before = s.image();
            sql::corrupt(s.path,
                         {"CREATE TRIGGER fail_audit BEFORE INSERT ON subathon_overlay_grant_audit "
                          "BEGIN SELECT RAISE(ABORT,'audit'); END"});
            require(s.issue().empty() && s.last.transaction == Tx::rolled_back &&
                        s.last.error == WorkError::sql_failure && s.sequence == 2 &&
                        s.admissions == 2,
                    "One attempt, audit abort rolled back");
            require(before == s.image() && s.read(T, 1) == yes && s.read(T, 2) == no, "Old only");
        });
    }
    void G15() {
        sql::scenario([] {
            Store s;
            s.seed();
            auto saved = s.prepare(T, token(1));
            require(testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                        s.writer, testing::WorkControlFault::lose_next_commit_ack) ==
                        StorageError::none,
                    "Arm acknowledgment loss");
            int silent = 0;
            s.grants.issue(T, [&](auto v) {
                silent += v.empty() && s.last.transaction == Tx::outcome_unknown;
            });
            require(s.check(T, saved) == off, "Queued check unavailable");
            require(silent == 1, "One silent unknown outcome");
            require(s.admissions == 3, "No retry");
            require(s.writer.open(s.path) == StorageError::shutting_down, "Retired writer");
            SqliteWriter another;
            require(another.open(s.path) == StorageError::restart_required, "Path latched");
            QProcess child;
            child.start(QCoreApplication::applicationFilePath(), {"--observe", s.path});
            require(child.waitForFinished(15000) && child.exitStatus() == QProcess::NormalExit &&
                        child.exitCode() == 0,
                    "Post-commit loss observed in new process");
        });
    }
    void G16() {
        sql::scenario([] {
            Store s;
            s.seed();
            s.abnormal = true;
            require(s.issue().empty() && s.last.transaction == Tx::committed &&
                        s.last.error == WorkError::work_exception && s.admissions == 2,
                    "Silent committed error");
            s.abnormal = false;
            require(s.read(T, 1) == no && s.read(T, 2) == yes && s.image().second.size() == 2,
                    "Replacement stands");
        });
    }
    void G17() {
        sql::scenario([] {
            auto previous = qInstallMessageHandler(capture);
            const auto restore = qScopeGuard([&] { qInstallMessageHandler(previous); });
            Store s;
            s.seed();
            s.now = 2000;
            s.seed();
            s.entropy = false;
            require(s.read(T, 1) == no && s.issue().empty(), "Denied and failed");
            auto [rows, events] = s.image();
            require(rows == SqlRows{{QByteArray("I"), 1, 2, digest('I', 1, 2)}} &&
                        events ==
                            SqlRows{{QByteArray("I"), 1, 1, "local-console", "create", 1000},
                                    {QByteArray("I"), 1, 2, "local-console", "replace", 2000}},
                    "Exact durable fields");
            sql::Observer db(s.path);
            for (const auto &r : db.rows("SELECT name FROM sqlite_schema WHERE type='table' AND "
                                         "name LIKE 'subathon_%'"))
                for (const auto &record : db.rows("SELECT * FROM \"" + r.front().toString() + "\""))
                    for (const auto &cell : record)
                        for (int n : {1, 2, 3}) {
                            const auto data = cell.toByteArray();
                            const auto hash = digest('I', 1, n);
                            require(
                                !data.contains("ov1.") && !data.contains("#credential=") &&
                                    !data.contains(QByteArray(32, char(n)).toHex()) &&
                                    !data.contains(hash.toHex()) &&
                                    (!data.contains(hash) ||
                                     (n == 2 && r.front().toString() == "subathon_overlay_grants" &&
                                      data == hash)),
                                "No leak into other application fields");
                        }
            std::lock_guard lock(guard);
            for (int n : {1, 2, 3})
                require(!logBytes.contains("ov1.") && !logBytes.contains("#credential=") &&
                            !logBytes.contains(QByteArray(32, char(n)).toHex()) &&
                            !logBytes.contains(digest('I', 1, n).toHex()) &&
                            !logBytes.contains(digest('I', 1, n)),
                        "No diagnostic leak");
        });
    }

    // #1649, overlay-grants-v1 §§4 and 5.
    void X01() {
        sql::scenario([] {
            Store s;
            require(s.shows(State::none, 0, {}) && s.make(0) == Change::written, "First link");
            require(s.all() ==
                        std::pair{std::pair{SqlRows{{QByteArray("I"), 1, 1, digest('I', 1, 1)}},
                                            SqlRows{}},
                                  SqlRows{action("overlay_link_created", "1", 1000)}},
                    "One grant, one account row and no console row");
            require(s.read(T, 1) == yes && s.shows(State::active, 1, 1000) &&
                        s.shows(State::none, 0, {}, P),
                    "Current, and the other overlay untouched");
            s.now = 2000;
            require(s.make(1) == Change::written && s.read(T, 1) == no && s.read(T, 2) == yes &&
                        s.actions().back() == action("overlay_link_replaced", "2", 2000),
                    "Replacement");
        });
    }
    void X04() {
        sql::scenario([] {
            Store s;
            require(s.make(0) == Change::written, "Link");
            s.now = 2000;
            require(s.revoke(1) == Change::written && s.shows(State::revoked, 2, 2000) &&
                        s.image().first == SqlRows{{QByteArray("I"), 1, 2, QByteArray(32, '\0')}} &&
                        s.actions().back() == action("overlay_link_revoked", "2", 2000),
                    "Revoked");
            const auto before = s.all();
            require(s.revoke(2) == Change::unchanged && s.revoke(0, P) == Change::unchanged,
                    "Nothing to end");
            require(s.revoke(1) == Change::conflict && s.make(1) == Change::conflict &&
                        s.revoke(1, P) == Change::conflict && s.make(1, P) == Change::conflict,
                    "Another generation");
            require(s.all() == before, "Nothing written");
        });
    }
    void X05() {
        sql::scenario([] {
            Store s;
            require(s.make(0) == Change::written && s.revoke(1) == Change::written &&
                        s.make(2) == Change::written,
                    "Again over HTTP");
            require(s.actions().back() == action("overlay_link_created", "3", 1000) &&
                        s.read(T, 1) == no && s.read(T, 2) == yes,
                    "Created after a revoke");
            require(s.revoke(3) == Change::written && s.issue() == token(3),
                    "Again on the console");
            require(s.image().second ==
                            SqlRows{{QByteArray("I"), 1, 5, "local-console", "replace", 1000}} &&
                        s.shows(State::active, 5, 1000) && s.read(T, 2) == no &&
                        s.read(T, 3) == yes && s.actions().size() == 4,
                    "The console goes on by one");
            require(s.make(5) == Change::written && s.read(T, 3) == no && s.read(T, 4) == yes,
                    "A console link is replaced");
        });
    }
    void X16() {
        sql::scenario([] {
            const QString grant("UPDATE subathon_overlay_grants SET ");
            const QString account("UPDATE subathon_identity_security_audit SET ");
            // i, r: account issue and revoke. c: console issue.
            for (const auto &[steps, damage] :
                 std::initializer_list<std::pair<const char *, QString>>{
                     {"i", grant + "generation=7"},
                     {"i", account + "target_ref=CAST('progress' AS BLOB)"},
                     {"ir", account + "category='overlay_link_replaced' WHERE ordinal=2"},
                     {"c", "INSERT INTO subathon_identity_security_audit VALUES(X'49',1,"
                           "'overlay_link_replaced',X'01',X'41',CAST('timer' AS BLOB),X'32',1000)"},
                     {"i", "DELETE FROM subathon_overlay_grants"},
                     {"ir", grant + "digest=CAST(printf('%032d',1) AS BLOB)"},
                     {"irc", grant + "digest=zeroblob(32)"},
                     {"i", "INSERT INTO subathon_overlay_grant_audit VALUES(X'49',1,1,"
                           "'local-console','create',1000)"},
                     // 1649.2. The older row alone would be sound.
                     {"ii", account + "subject_ref=CAST('02' AS BLOB) WHERE ordinal=2;" + grant +
                                "generation=1"},
                     {"ii", account + "utc_ms='none' WHERE ordinal=2;" + grant + "generation=1"},
                     {"i", account + "subject_ref=CAST('01' AS BLOB)"}}) {
                Store s;
                std::int64_t at = 0;
                for (const char step : std::string_view(steps)) {
                    require(step == 'c'
                                ? !s.issue().empty()
                                : (step == 'i' ? s.make(at) : s.revoke(at)) == Change::written,
                            "Sound step");
                    ++at;
                }
                require(s.link() && s.link()->generation == at, "Sound store");
                sql::corrupt(s.path, damage.split(';'));
                const auto before = s.all();
                require(s.read(T, 1) == off && !s.link() && s.make(at) == Change::unavailable &&
                            s.revoke(at) == Change::unavailable && s.issue().empty(),
                        damage.toUtf8().constData());
                require(s.all() == before, "No repair");
            }
        });
    }
    void X17() {
        sql::scenario([] {
            Store s;
            require(s.make(0) == Change::written && s.read(T, 1) == yes, "Link");
            const auto old = s.prepare(T, token(1));
            require(s.revoke(1) == Change::written, "Revoked");
            require(s.check(T, old) == no && s.read(T, 0) == no && s.read(T, 9) == no &&
                        s.check(T, Presentation{T, Bytes{}}) == no,
                    "No presentation matches a revoked link");
        });
    }
    void refusals() {
        sql::scenario([] {
            Store s;
            require(s.make(0) == Change::written, "Link");
            const auto refused = [&](std::int64_t at, bool revokes = true) {
                const auto before = s.all();
                require(s.make(at) == Change::unavailable &&
                            (!revokes || s.revoke(at) == Change::unavailable) && s.all() == before,
                        "Refused without a change");
                s.crypto = s.entropy = true;
                s.now = 1000;
                require(s.read(T, 1) == yes, "Still current");
            };
            s.now.reset();
            refused(1);
            s.entropy = false;
            refused(1, false);
            s.crypto = false;
            refused(1, false);
            constexpr auto top = std::numeric_limits<std::int64_t>::max();
            const QString account("UPDATE subathon_identity_security_audit SET ");
            sql::corrupt(s.path, {account + "ordinal=9223372036854775807"});
            refused(1);
            sql::corrupt(s.path,
                         {account + "ordinal=1,subject_ref=CAST('9223372036854775807' AS BLOB)",
                          "UPDATE subathon_overlay_grants SET generation=9223372036854775807"});
            require(s.shows(State::active, top, 1000), "The highest generation is sound");
            refused(top);

            // 1649.3: a link can be ended without crypto and without random bytes.
            Store other;
            require(other.make(0) == Change::written && other.read(T, 1) == yes, "Link");
            other.crypto = other.entropy = false;
            require(other.revoke(1) == Change::written, "Revoked without crypto");
            other.crypto = true;
            require(other.read(T, 1) == no, "Ended");
        });
    }

  private:
    static void replace(Projection changed, Projection other) {
        sql::scenario([&] {
            Store s;
            s.seed(changed);
            s.seed(other);
            const auto before = s.image();
            s.now = 2000;
            s.seed(changed);
            auto [rows, events] = s.image();
            const auto i = int(changed) - 1, j = 1 - i;
            require(rows.size() == 2 && events.size() == 3 && rows[j] == before.first[j] &&
                        events[2 * j] == before.second[j] && events[i] == before.second[i] &&
                        rows[i] == SqlRow{QByteArray("I"), i + 1, 2, digest('I', i + 1, 3)} &&
                        events[i + 1] ==
                            SqlRow{QByteArray("I"), i + 1, 2, "local-console", "replace", 2000},
                    "Exact replacement and unchanged sibling");
            auto altered = token(3);
            altered.back() = '4';
            require(s.read(changed, 1) == no && s.read(changed, 3) == yes &&
                        s.read(other, 2) == yes &&
                        s.check(changed, s.prepare(changed, altered)) == no,
                    "Only current pair");
        });
    }
};
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc == 3 && app.arguments()[1] == "--observe") {
        try {
            Store next('I', app.arguments()[2]);
            return next.read(T, 1) == no && next.read(T, 2) == yes &&
                           next.image().second.size() == 2 && next.image().first.size() == 1 &&
                           next.sequence == 0
                       ? 0
                       : 1;
        } catch (...) {
            return 1;
        }
    }
    OverlayGrants suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "overlay_grants_tests.moc"
