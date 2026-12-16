// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001b (#1401, Part 1): one row per line of the PR case table (scope 4318243b §3a, placed
// under advisor decision 1401.5, option B; Q3 of 1401.3 filled in). Expected values come from
// guarded-enrollment-recovery-v1.md (GE), identity-enrollment-v1.md (IE),
// identity-storage-v1.md (IS) and the rulings, never from the code.
// - Producer rows run the real SQL producers on a fresh v27 store made by the production
//   fresh-store entry, bound to the test's own writer session through auth::WriterSessionSeam,
//   as a stage body binds them (1401.5).
// - Host rows run the real API-013/014 host on the head-10 rig store with the real producers as
//   P6 and as every purpose's P7-P14; there they answer unavailable through the v27 gate. P15 on
//   the host is the rig's simulated producer (GE G2): R12 is "simulated" for admission.
// Names, keys, refs and the P15 string are compared as whole tokens, with near-miss probes.
#include "../api_014/fixture.hpp"
#include "identity_enrollment.hpp"
#include "identity_store.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_successor_catalog.hpp"

#include <subathon/server/testing/session_clock_host.hpp>

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>

using namespace api014;
namespace id = subathon::server::identity;
namespace sd = subathon::server::detail;
namespace af = account_sessions_fixture;

namespace {
using Answer = auth::DirectoryAnswer;
using Write = auth::PortRead<auth::PortWrite>;
const std::string I = "I", J = "J", A = "A", N = "N";
// IE E07a-c names that U1 refuses (R04): too short, bad first byte, non-ASCII, too long, empty.
const std::vector<std::string> refused_names{"ab", ".abc",
                                             "\xC3\x84"
                                             "bc",
                                             std::string(33, 'a'), ""};

template <class V> bool failed(const V &v, RF f) {
    const auto *x = std::get_if<RF>(&v);
    return x && *x == f;
}
bool wrote(const Write &w, LW r) {
    const auto *x = std::get_if<auth::PortWrite>(&w);
    return x && x->result == r;
}
bool entry(const Answer &a, std::string_view account, std::string_view binding,
           std::string_view revision) {
    const auto *e = std::get_if<auth::DirectoryEntry>(&a);
    return e && e->account_ref == account && e->binding_ref == binding &&
           e->revision_ref == revision;
}
// IS D7/D8: exactly 64 characters, each `0`-`9` or `a`-`f`.
bool lower_hex64(std::string_view s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}
// P7's replacement as the host fills it for M1 (GE G9): revision and detail left empty.
auth::BindingFacts binding(std::string_view key, std::string_view account) {
    return {I, std::string(key), std::string(account), "", ""};
}

// Test support (v27 store): the production fresh-store entry on an empty file (IS M3), reopened
// through the ordinary writer, with installation I and accounts A and N seeded in the shapes of
// tests/fixtures/sqlite_account_sessions_vectors.json.
constexpr StorageLimits profile{64, 4096, 65536, 1048576, 8192, 16777216}; // storage-003 setup
struct V27Store {
    QTemporaryDir dir;
    QString path = dir.filePath("identity.sqlite");
    std::unique_ptr<SqliteWriter> writer;
    V27Store() {
        require(dir.isValid(), "Disposable store");
        open();
        const auto done = std::make_shared<std::optional<MigrationResult>>();
        const auto a = sd::enqueue_fresh_store(*writer, {},
                                               [done](MigrationResult m) { *done = std::move(m); });
        require(a.error == StorageError::none && a.reason == MigrationReason::none,
                "Fresh-store admission");
        require(QTest::qWaitFor([done] { return done->has_value(); }, wait_ms),
                "The fresh-store entry completes");
        require((*done)->work.transaction == TransactionOutcome::committed &&
                    (*done)->reason == MigrationReason::none,
                "The fresh-store entry commits");
        open(); // FS9: the committed entry closed the writer
        sql("INSERT INTO main.subathon_account_installation VALUES(1,X'49',X'45',X'4a')", {});
        sql("INSERT INTO main.subathon_accounts VALUES(X'49',X'41',1,X'46',X'4b')", {});
        sql("INSERT INTO main.subathon_accounts VALUES(X'49',X'4e',1,X'46',X'4b')", {});
    }
    ~V27Store() { stop(); }
    void open() {
        if (!writer)
            writer = std::make_unique<SqliteWriter>();
        require(writer->open(path, profile) == StorageError::none,
                "The ordinary writer opens the store");
    }
    void stop() {
        if (!writer)
            return;
        bool done = false;
        if (writer->shutdown([&] { done = true; }) == StorageError::none)
            (void)QTest::qWaitFor([&] { return done; }, wait_ms);
        writer.reset();
    }
    void sql(const QString &statement, QList<QVariant> values) {
        (void)af::run(*writer, [&](SqliteWorkContext c) -> QVariant {
            const auto s = c.begin();
            af::Cleanup cleanup{s};
            (void)s.execute({statement, values});
            s.commit();
            return 1;
        });
    }
    // One T1 row under I (setup by plain SQL, independent of P7).
    void key(std::string_view k, std::string_view account, std::string_view b, std::string_view r) {
        sql("INSERT INTO main.subathon_identity_directory VALUES(?,?,1,?,?,?)",
            {af::blob(I), af::blob(k), af::blob(account), af::blob(b), af::blob(r)});
    }
    // T1 as whole tokens: installation, key, normalization, account, binding, revision.
    QList<QStringList> directory() const {
        af::Observer o(path);
        QList<QStringList> out;
        for (const auto &row :
             o.rows("SELECT CAST(installation_ref AS TEXT),CAST(username_key AS TEXT),"
                    "normalization,CAST(account_ref AS TEXT),CAST(binding_ref AS TEXT),"
                    "CAST(revision_ref AS TEXT) FROM subathon_identity_directory "
                    "ORDER BY username_key")) {
            QStringList r;
            for (const auto &v : row)
                r << v.toString();
            out << r;
        }
        return out;
    }
    // One committed transaction with `p` bound to its session through the seam and revoked
    // before COMMIT, also on a throw, as a stage body does. `body` runs on the writer.
    template <class F> void bound(id::SqlIdentityProducers &p, F body) {
        (void)af::run(*writer, [&](SqliteWorkContext c) -> QVariant {
            const auto s = c.begin();
            af::Cleanup cleanup{s};
            {
                struct Revoke {
                    id::SqlIdentityProducers &p;
                    ~Revoke() { p.revoke(); }
                } revoke{p};
                p.bind(s, nullptr);
                body(s);
            }
            s.commit();
            return 1;
        });
    }
    // R06: a v26 store, made from this one on the stopped file by removing what the v27 step
    // adds (IS M5: the five tables and history row 27); R06 checks the witnesses itself.
    void to_v26() {
        stop();
        const auto name = QUuid::createUuid().toString();
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(path);
            require(db.open(), "Open the stopped store");
            {
                QSqlQuery q(db);
                for (const char *s : {"DROP TABLE subathon_identity_recovery_codes",
                                      "DROP TABLE subathon_identity_recovery_sets",
                                      "DROP TABLE subathon_identity_security_audit",
                                      "DROP TABLE subathon_identity_enrollment_control",
                                      "DROP TABLE subathon_identity_directory",
                                      "DELETE FROM subathon_migration_history WHERE version=27"})
                    require(q.exec(s), "Remove one object of the v27 step");
            }
            db.close();
        }
        QSqlDatabase::removeDatabase(name);
        open();
    }
};

// The trusted UTC behind the stage-body clock (GE G8), as access-001's.
struct UtcSource final : CurrentSessionClock {
    std::atomic<std::int64_t> now{1000};
    SessionClockResolution sample_current() override { return SessionClockSample{now.load()}; }
};
std::optional<std::int64_t> utc(CurrentSessionClock &c) {
    const auto s = c.sample_current();
    const auto *x = std::get_if<SessionClockSample>(&s);
    return x ? std::optional(x->now_utc_ms) : std::nullopt;
}
// The head-10 host with the real producers as P6 (AuthPorts::directory) and as every purpose's
// P7-P14, otherwise as GuardedRig::start_guarded() composes it. `bound_at_f5` records, at each
// F5 read_installation, whether the producers were still bound.
struct SqlHost {
    std::shared_ptr<UtcSource> source = std::make_shared<UtcSource>();
    GuardedRig r;
    std::unique_ptr<subathon::server::session_clock::HostClock> clock =
        subathon::server::session_clock::testing::HostClockAccess::create(*r.instance, source);
    std::shared_ptr<id::SqlIdentityProducers> sql = std::make_shared<id::SqlIdentityProducers>();
    std::vector<bool> bound_at_f5;
    void start(std::string username) {
        r.input.username = std::move(username);
        r.start();
        r.at(1000);
        auth::AuthPorts ap{{}, sql};
        ap.dispatchers[auth::AuthPurpose::sign_in] = r.consumer;
        auth::GuardedPorts gp;
        for (const auto &p : purposes) {
            gp.dispatchers[p.id] = r.guarded;
            gp.producers[p.id] = sql;
        }
        gp.candidate_keys = r.keys;
        r.auth_host =
            std::make_unique<auth::AuthHost>(*r.instance, *r.policy, std::move(ap), std::move(gp));
        AuthAccess::register_simulated_producer(*r.auth_host, [this](const auto &) {
            return std::optional<auth::testing::SimulatedInput>{{r.selection, r.password}};
        });
        AuthAccess::register_simulated_budget(*r.auth_host, [this] { return r.edge; });
        GuardedAccess::register_simulated_input(*r.auth_host, [this](const auto &) {
            return std::optional<auth::testing::SimulatedGuardedInput>{r.input};
        });
        GuardedAccess::observe_storage(*r.auth_host, [this](const auto &c) {
            if (c.operation == "read_installation")
                bound_at_f5.push_back(sql->bound());
        });
    }
    auth::AuthRequestHandle m1(const host::PeerLease &p) {
        auto q = r.admit(p, purpose("initial_owner"));
        require(q.status().state == auth::RequestState::live, "The M1 original is admitted");
        return q;
    }
};
} // namespace

class Access001bTests : public QObject {
    Q_OBJECT

  private slots:
    // R01 (GE P6, IE T1): a stored key answers its exact entry.
    void R01_found() {
        scenario([] {
            V27Store s;
            s.key("streamer", A, "bind-a", "rev-a");
            id::SqlIdentityProducers p;
            std::optional<Answer> got;
            s.bound(p, [&](auto &) { got = p.resolve(I, "streamer"); });
            const auto *e = std::get_if<auth::DirectoryEntry>(&*got);
            require(e != nullptr, "P6: the stored key is found");
            require(e->account_ref == A, "The entry names account A");
            require(e->binding_ref == "bind-a", "The entry carries binding bind-a");
            require(e->revision_ref == "rev-a", "The entry carries revision rev-a");
            for (const char *probe : {"bind-ax", "BIND-A", ""})
                require(e->binding_ref != probe, "Binding near miss differs");
            for (const char *probe : {"rev-ax", "REV-A", ""})
                require(e->revision_ref != probe, "Revision near miss differs");
            for (const char *probe : {"AA", "a", ""})
                require(e->account_ref != probe, "Account near miss differs");
        });
    }
    // R02 (IE U2): inputs that fold to the stored key resolve to the same entry. The M1 half of
    // this row moved to #1306 (advisor 1401.5).
    void R02_fold() {
        scenario([] {
            V27Store s;
            s.key("streamer", A, "bind-a", "rev-a");
            id::SqlIdentityProducers p;
            std::optional<Answer> upper, capital;
            s.bound(p, [&](auto &) {
                capital = p.resolve(I, "Streamer");
                upper = p.resolve(I, "STREAMER");
            });
            require(entry(*capital, A, "bind-a", "rev-a"), "`Streamer` folds to `streamer`");
            require(entry(*upper, A, "bind-a", "rev-a"), "`STREAMER` folds to `streamer`");
        });
    }
    // R03 (GE P6, ER06): a key that is not stored is healthy absence.
    void R03_absent() {
        scenario([] {
            V27Store s;
            s.key("streamer", A, "bind-a", "rev-a");
            id::SqlIdentityProducers p;
            std::vector<Answer> got;
            s.bound(p, [&](auto &) {
                for (const char *k : {"streamers", "streame", "streamer."})
                    got.push_back(p.resolve(I, k));
            });
            for (const auto &a : got)
                require(failed(a, RF::missing), "A near-miss key is missing");
        });
    }
    // R04 (IE U1, U5, U6; 1401.3 Q3): a selection U1 refuses is invalid_data, never missing,
    // before the v27 gate and any storage access; P7 refuses the same keys. Host half: P6 through
    // the head-10 host answers invalid_data unchanged.
    void R04_refused_selection() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::vector<Answer> reads;
            std::vector<Write> writes;
            s.bound(p, [&](auto &) {
                for (const auto &name : refused_names) {
                    reads.push_back(p.resolve(I, name));
                    writes.push_back(p.compare_exchange_binding(std::nullopt, binding(name, N)));
                }
            });
            for (const auto &a : reads) {
                require(failed(a, RF::invalid_data), "P6: a U1 refusal is invalid_data");
                require(!failed(a, RF::missing), "P6: a U1 refusal is never missing");
            }
            for (const auto &w : writes)
                require(failed(w, RF::invalid_data), "P7: a U1 refusal is invalid_data");
            require(s.directory().isEmpty(), "P7 wrote nothing");
            // Inert twin: bound to a default session, on which any storage access throws.
            id::SqlIdentityProducers inert;
            inert.bind(SqliteWorkSession{}, nullptr);
            for (const auto &name : refused_names) {
                require(failed(inert.resolve(I, name), RF::invalid_data),
                        "P6 refuses before any storage access");
                require(failed(inert.compare_exchange_binding(std::nullopt, binding(name, N)),
                               RF::invalid_data),
                        "P7 refuses before any storage access");
            }
            bool threw = false;
            try {
                (void)inert.resolve(I, "streamer");
            } catch (const SqliteWorkFailure &) {
                threw = true;
            }
            require(threw, "An accepted name reaches the session: the gate follows U1");
            inert.revoke();

            SqlHost h;
            h.start("ab");
            auto peer = h.r.peer();
            auto q = h.m1(peer);
            const auto &v = h.r.run(
                q, GuardedStage::select_enrollment,
                [&](auth::EnrollmentExecution &x, auto) {
                    const auto d = x.read_original_binding();
                    const auto *a = std::get_if<Answer>(&d);
                    require(a && failed(*a, RF::invalid_data),
                            "Host: P6 answers invalid_data unchanged");
                    return std::optional{reply("env")};
                },
                "M1 selection with a refused username");
            committed(v, "The stage commits: no SQL on the absent T1");
        });
    }
    // R05 (IE §2): keys are installation-scoped.
    void R05_installation_scope() {
        scenario([] {
            V27Store s;
            s.key("streamer", A, "bind-a", "rev-a");
            id::SqlIdentityProducers p;
            std::optional<Answer> got;
            s.bound(p, [&](auto &) { got = p.resolve(J, "streamer"); });
            require(failed(*got, RF::missing), "The key under I is missing under J");
        });
    }
    // R06 (1401.3; 1046.15 Q1 pattern): below v27 the producers answer unavailable and run no
    // SQL on the absent tables. Host half: the same on the head-10 host, producers bound.
    void R06_below_v27() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::optional<Answer> control_read;
            std::optional<Write> control_write;
            s.bound(p, [&](auto &) {
                control_read = p.resolve(I, "fresh");
                control_write = p.compare_exchange_binding(std::nullopt, binding("fresh", N));
            });
            require(failed(*control_read, RF::missing), "Control: v27 P6 is missing");
            require(wrote(*control_write, LW::staged), "Control: v27 P7 stages");
            s.to_v26();
            bool v26 = false, v27 = true;
            std::optional<Answer> read;
            std::optional<Write> write;
            s.bound(p, [&](const SqliteWorkSession &session) {
                v26 = sd::CatalogWriterAccess::verified_v26(session);
                v27 = sd::CatalogWriterAccess::verified_v27(session);
                read = p.resolve(I, "fresh");
                write = p.compare_exchange_binding(std::nullopt, binding("other", A));
            });
            require(v26 && !v27, "Setup: the store is the sealed v26 head");
            require(failed(*read, RF::unavailable), "v26: P6 is unavailable");
            require(failed(*write, RF::unavailable), "v26: P7 is unavailable");

            SqlHost h;
            h.start("streamer");
            auto peer = h.r.peer();
            auto q = h.m1(peer);
            const auto &v = h.r.run(
                q, GuardedStage::select_enrollment,
                [&](auth::EnrollmentExecution &x, auto) {
                    require(h.sql->bound(), "Host: the producers are bound in the stage");
                    const auto d = x.read_original_binding();
                    const auto *a = std::get_if<Answer>(&d);
                    require(a && failed(*a, RF::unavailable), "Host head 10: P6 is unavailable");
                    return std::optional{reply("env")};
                },
                "M1 selection on the head-10 store");
            committed(v, "The stage commits: no SQL on the absent T1");
        });
    }
    // R07 (GE G11): unbound producers answer unavailable before any access.
    void R07_unbound() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            require(failed(p.resolve(I, "streamer"), RF::unavailable), "Unbound P6");
            require(failed(p.compare_exchange_binding(std::nullopt, binding("streamer", N)),
                           RF::unavailable),
                    "Unbound P7");
            require(failed(p.read_enrollment_control(I, ""), RF::unavailable), "Unbound P8");
            std::optional<Answer> control;
            s.bound(p, [&](auto &) { control = p.resolve(I, "streamer"); });
            require(failed(*control, RF::missing), "Control: bound P6 reads T1");
            require(failed(p.resolve(I, "streamer"), RF::unavailable), "Revoked P6");
        });
    }
    // R08 (GE P7, IE U2, IS D8): P7 inserts on proven absence the folded key, normalization 1
    // and generated refs; P6 then finds them.
    void R08_insert_on_absence() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::optional<Write> w;
            s.bound(p, [&](auto &) {
                w = p.compare_exchange_binding(std::nullopt, binding("Streamer", N));
            });
            require(wrote(*w, LW::staged), "P7 stages on absence");
            const auto t1 = s.directory();
            require(t1.size() == 1, "T1 holds one row");
            const auto &row = t1.front();
            require(row.size() == 6 && row[0] == "I" && row[1] == "streamer" && row[2] == "1" &&
                        row[3] == "N",
                    "T1: installation I, key `streamer`, normalization 1, account N");
            for (const char *probe : {"Streamer", "streamerx", ""})
                require(row[1] != probe, "Key near miss differs");
            for (const char *probe : {"0", "2", ""})
                require(row[2] != probe, "Normalization near miss differs");
            const auto b = row[4].toStdString(), r = row[5].toStdString();
            require(lower_hex64(b) && lower_hex64(r), "IS D8: 64 lowercase hex characters each");
            require(b != r, "IS D8: drawn separately");
            std::optional<Answer> got;
            s.bound(p, [&](auto &) { got = p.resolve(I, "streamer"); });
            require(entry(*got, N, b, r), "P6 finds the inserted entry");
        });
    }
    // R09 (GE P7, IE E08, T1): a key bound meanwhile is a collision; an expected image (no
    // rebinding transition) is unavailable; neither writes.
    void R09_key_bound() {
        scenario([] {
            V27Store s;
            s.key("streamer", A, "bind-a", "rev-a");
            const auto before = s.directory();
            id::SqlIdentityProducers p;
            std::optional<Write> lower, upper, rebind;
            s.bound(p, [&](auto &) {
                lower = p.compare_exchange_binding(std::nullopt, binding("streamer", N));
                upper = p.compare_exchange_binding(std::nullopt, binding("STREAMER", N));
                rebind = p.compare_exchange_binding(
                    auth::BindingFacts{I, "streamer", A, "rev-a", ""}, binding("streamer", N));
            });
            require(wrote(*lower, LW::collision), "Key present: collision");
            require(wrote(*upper, LW::collision), "Folded key present: collision");
            require(failed(*rebind, RF::unavailable), "An expected image is unavailable");
            require(s.directory() == before, "T1 unchanged");
        });
    }
    // R10 (IS D1): an account that already has a key is a collision; a consumer revision or
    // detail is unavailable; neither writes.
    void R10_account_keyed() {
        scenario([] {
            V27Store s;
            s.key("other", N, "bind-n", "rev-n");
            const auto before = s.directory();
            id::SqlIdentityProducers p;
            std::optional<Write> keyed, revision, detail;
            s.bound(p, [&](auto &) {
                keyed = p.compare_exchange_binding(std::nullopt, binding("streamer", N));
                revision = p.compare_exchange_binding(std::nullopt,
                                                      auth::BindingFacts{I, "fresh", A, "r", ""});
                detail = p.compare_exchange_binding(std::nullopt,
                                                    auth::BindingFacts{I, "fresh", A, "", "d"});
            });
            require(wrote(*keyed, LW::collision), "Account keyed: collision");
            require(failed(*revision, RF::unavailable), "A consumer revision is unavailable");
            require(failed(*detail, RF::unavailable), "A consumer detail is unavailable");
            require(s.directory() == before, "T1 unchanged");
        });
    }
    // R11 (1387.1 S2, 1401.3 Q4, GE P15, Z2, IS D7): two draws, no session.
    void R11_candidate_format() {
        scenario([] {
            const std::string pattern = "0123456789abcdef0123456789abcdef"
                                        "0123456789abcdef0123456789abcdef";
            require(lower_hex64(pattern), "Comparator accepts 64 lowercase hex");
            require(!lower_hex64(pattern.substr(1)), "Probe: 63 characters");
            require(!lower_hex64(pattern + "0"), "Probe: 65 characters");
            require(!lower_hex64("A" + pattern.substr(1)), "Probe: upper-case hex");
            require(!lower_hex64("g" + pattern.substr(1)), "Probe: a non-hex letter");
            require(!lower_hex64(""), "Probe: empty");
            const auto keys = id::random_candidate_keys();
            require(dynamic_cast<auth::WriterSessionSeam *>(keys.get()) == nullptr,
                    "P15 has no session to bind");
            const auto draw = [&] {
                const auto r = keys->next_candidate_account_key();
                const auto *read = std::get_if<auth::PortRead<auth::CandidateAccountKey>>(&r);
                const auto *k = read ? std::get_if<auth::CandidateAccountKey>(read) : nullptr;
                require(k != nullptr, "P15 yields a candidate");
                return k->account_ref;
            };
            const auto first = draw(), second = draw();
            require(lower_hex64(first) && lower_hex64(second), "IS D7: 64 lowercase hex");
            require(first.size() <= 256, "Within the 256-byte account bound");
            require(first != second, "Two draws differ");
        });
    }
    // R12 (GE P15, ER37): a candidate naming existing account A ends the original at P3's
    // insert; A is never adopted and nothing commits. Admission uses the simulated P15.
    void R12_candidate_collision() {
        scenario([] {
            SqlHost h;
            h.r.keys->keys = {A};
            h.start("streamer");
            auto peer = h.r.peer();
            auto q = h.m1(peer);
            committed(h.r.run(q, GuardedStage::select_enrollment, {}, "Selection"), "Selection");
            bool was_bound = false;
            std::optional<auth::AuthResult<LifecycleWriteResult>> insert;
            const auto &v = h.r.run(
                q, GuardedStage::commit_enrollment,
                [&](auth::EnrollmentExecution &x, auto) {
                    was_bound = h.sql->bound();
                    insert = x.insert_bound_account(unkeyed_account());
                    return std::optional{reply("env")};
                },
                "Final stage");
            require(was_bound, "The producers were bound in the final stage");
            const auto *lw = std::get_if<LifecycleWriteResult>(&*insert);
            require(lw && *lw == LW::collision, "P3 answers collision");
            not_committed(v, "Nothing commits");
            ended_unavailable(q, "The original ends");
            require(h.r.accounts() == seeded_accounts && h.r.credentials() == seeded_credentials,
                    "A is never adopted or changed");
        });
    }
    // R34 (GE G9, G11; 1401.3 Q2): both stage bodies bind the producers to their session and
    // stage clock before execute.
    void R34_bind() {
        scenario([] {
            SqlHost h;
            h.start("streamer");
            require(!h.sql->bound(), "Unbound before any stage");
            bool bound13 = false;
            std::optional<std::int64_t> utc13, consumer13;
            h.r.consumer->body = [&](auth::AuthExecution &x, auth::StageView) {
                bound13 = h.sql->bound();
                utc13 = h.sql->stage_utc();
                consumer13 = utc(*x.clock());
                return std::optional{reply("env")};
            };
            auto p13 = h.r.peer();
            auto q13 = h.r.AuthRig::admit(p13);
            (void)ok(q13.try_stage(StageKind::initial_read, payload("a")), "API-013 stage");
            h.r.wait([&] { return h.r.consumer->settled.size() == 1; }, "API-013 stage settles");
            require(bound13, "API-013: bound inside execute");
            require(utc13 == std::optional<std::int64_t>(1000), "API-013: stage UTC 1000");
            require(utc13 == consumer13, "API-013: the consumer's clock");
            q13.cancel();
            h.r.wait([&] { return q13.status().state != auth::RequestState::live; },
                     "API-013 original ends");

            bool bound14 = false;
            std::optional<std::int64_t> utc14, consumer14;
            auto p14 = h.r.peer();
            auto q14 = h.m1(p14);
            committed(h.r.run(
                          q14, GuardedStage::select_enrollment,
                          [&](auth::EnrollmentExecution &x, auto) {
                              bound14 = h.sql->bound();
                              utc14 = h.sql->stage_utc();
                              consumer14 = utc(*x.clock());
                              return std::optional{reply("env")};
                          },
                          "API-014 stage"),
                      "API-014 stage commits");
            require(bound14, "API-014: bound inside execute");
            require(utc14 == std::optional<std::int64_t>(1000), "API-014: stage UTC 1000");
            require(utc14 == consumer14, "API-014: the consumer's clock");
        });
    }
    // R35 (GE G9, F5; 1387.1 S1): the binding is revoked before F5 and COMMIT, also when the
    // consumer body throws; a later call is unavailable.
    void R35_revoke() {
        scenario([] {
            SqlHost h;
            h.start("streamer");
            bool was_bound = false;
            auto peer = h.r.peer();
            auto q = h.m1(peer);
            committed(h.r.run(
                          q, GuardedStage::select_enrollment,
                          [&](auth::EnrollmentExecution &, auto) {
                              was_bound = h.sql->bound();
                              return std::optional{reply("env")};
                          },
                          "Selection"),
                      "Selection commits");
            require(was_bound, "Control: bound inside execute");
            require(h.bound_at_f5 == std::vector<bool>{false}, "Unbound at F5's read");
            require(!h.sql->bound() && !h.sql->stage_utc(), "Unbound after the stage");
            require(failed(h.sql->resolve(I, "streamer"), RF::unavailable), "A later P6 call");
            bool reached = false;
            const auto &v = h.r.run(
                q, GuardedStage::commit_enrollment,
                [&](auth::EnrollmentExecution &, auto) -> std::optional<host::OwnedReply> {
                    reached = h.sql->bound();
                    throw std::runtime_error("synthetic consumer failure");
                },
                "Throwing final stage");
            require(reached, "Control: bound before the throw");
            not_committed(v, "The throwing stage commits nothing");
            require(!h.sql->bound(), "Unbound after the throw");
        });
    }
};
QTEST_GUILESS_MAIN(Access001bTests)
#include "identity_store_tests.moc"
