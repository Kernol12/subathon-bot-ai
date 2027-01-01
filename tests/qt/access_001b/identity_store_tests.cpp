// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001b (#1401, Part 1): one row per line of the PR case table (scope 4318243b §3a, placed
// under advisor decision 1401.5, option B; Q3 of 1401.3 filled in). Expected values come from
// guarded-enrollment-recovery-v1.md (GE), identity-enrollment-v1.md (IE),
// identity-storage-v1.md (IS) and the rulings, never from the code.
// - Producer rows run the real SQL producers on a fresh store of release 1 made by the production
//   fresh-store entry, bound to the test's own writer session through auth::WriterSessionSeam,
//   as a stage body binds them (1401.5).
// - Host rows run the real API-013/014 host on the head-10 rig store with the real producers as
//   P6 and as every purpose's P7-P14; there they answer unavailable, below the v27 objects. P15 on
//   the host is the rig's simulated producer (GE G2): R12 is "simulated" for admission.
// Names, keys, refs and the P15 string are compared as whole tokens, with near-miss probes.
#include "../access_001a/v27_entry.hpp"
#include "../api_014/fixture.hpp"
#include "../session_016/v26_entry.hpp"
#include "../storage_035/format2/domain_advance.hpp"
#include "identity_enrollment.hpp"
#include "identity_store.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_successor_catalog.hpp"
#include "w1_heads.hpp"

#include <subathon/server/sqlite_permission_graph.hpp>
#include <subathon/server/testing/session_clock_host.hpp>

using namespace api014;
namespace id = subathon::server::identity;
namespace sd = subathon::server::detail;
namespace af = account_sessions_fixture;
namespace s3 = storage_003_fixture;
namespace domain = storage_035_domain;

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

// Test support: a fresh store of release 1 from the production fresh-store entry on an empty file
// (IS M3), reopened through the ordinary writer, with installation I and accounts A and N seeded in
// the shapes of tests/fixtures/sqlite_account_sessions_vectors.json. The name V27Store means the
// identity tables of step v27. Two other stores take the same seed (#738): `below`, version 21 of
// format 1 from the public runner, without these tables, and `first`, the version 1 that
// domain_advance.hpp builds for the program on the domain list.
constexpr StorageLimits profile{64, 4096, 65536, 1048576, 8192, 16777216}; // storage-003 setup
struct V27Store {
    enum Head { fresh, below, first, sealed_v26 };
    storage_003_fixture::DisposableFile file;
    QString path = file.path();
    std::unique_ptr<SqliteWriter> writer;
    explicit V27Store(Head head = fresh) {
        if (head == sealed_v26) {
            storage_035_fixture::build_empty_v22(file);
            storage_035_fixture::rebuild_v23(file);
            rates_015::build_v24(file);
            acct_012_v26::build_v25(file);
            access_001a_v27::build_v26(file);
            open();
            seed();
            return;
        }
        if (head == first)
            domain::build(file, 1);
        if (head != fresh) {
            open();
            if (head == below)
                v21(MigrationMode::advance);
            seed();
            return;
        }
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
        seed();
    }
    // The public runner takes the open writer to version 21, or finds exactly that version there,
    // with its history, the seeded accounts and none of the identity tables.
    void v21(MigrationMode mode) {
        const auto manifest = milestone_slot_interruption_repository_manifest();
        s3::verify_manifest(manifest, 21);
        const bool made = mode == MigrationMode::inspect;
        s3::expect_current(s3::migrate(*writer, s3::request(mode, manifest)), 21, made ? 0 : 21);
        af::Observer o(path);
        s3::expect_rows(o.rows(s3::select_history), s3::expected_history(21), "The v21 history");
        require(o.rows("SELECT CAST(account_ref AS TEXT) FROM subathon_accounts ORDER BY 1") ==
                        (made ? SqlRows{{"A"}, {"N"}} : SqlRows{}) &&
                    o.rows("SELECT 1 FROM sqlite_schema WHERE name GLOB 'subathon_identity_*'")
                        .isEmpty(),
                "The accounts of v21 and no identity table");
    }
    void seed() {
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

// ACCESS-001c (#1409, Part 2; advisor 1401.3, 1409.1): rows R13-R33 and R36p of its case table.
// Producer rows only, on the fresh store of release 1, bound to the test's own writer session
// (1401.5). Expected facts are IE O1-O5 values in the IE N5 encoding; outcomes and categories are
// whole tokens.
namespace {
using Control = auth::PortRead<auth::EnrollmentControl>;
using Rows = QList<QStringList>;
using subathon::server::PermissionGraphFailure;
using subathon::server::SqlitePermissionGraphUnit;
using subathon::server::StoredPermissionGraph;
namespace pcore = subathon::core;

// The outcome name of a port answer: a read failure, a write result, or "value".
template <class T> std::string token(const auth::PortRead<T> &r) {
    if (const auto *f = std::get_if<RF>(&r))
        return *f == RF::missing        ? "missing"
               : *f == RF::invalid_data ? "invalid_data"
               : *f == RF::unavailable  ? "unavailable"
                                        : "resource_limit";
    if constexpr (std::is_same_v<T, auth::PortWrite>) {
        const auto w = std::get<auth::PortWrite>(r).result;
        return w == LW::staged ? "staged" : w == LW::stale ? "stale" : "collision";
    }
    return "value";
}
// `got` equals `want` as a whole token; each near miss (suffix, upper case, one byte short,
// empty) differs, one assertion each.
void is(const std::string &got, const std::string &want, const std::string &what) {
    require(got == want, (what + ": expected '" + want + "', got '" + got + "'").c_str());
    auto upper = want;
    std::transform(upper.begin(), upper.end(), upper.begin(),
                   [](unsigned char c) { return char(std::toupper(c)); });
    const std::string probes[] = {want + "x", upper, want.substr(0, want.size() - !want.empty()),
                                  ""};
    for (const auto &probe : probes)
        if (probe != want)
            require(got != probe, (what + ": near miss '" + probe + "'").c_str());
}
// The five tables as whole text tokens; NULL reads as `NULL` (hex(NULL) is '', hence the CASE).
const QString t2_sql = "SELECT CAST(installation_ref AS TEXT),CAST(revision_ref AS TEXT),bootstrap,"
                       "CASE WHEN code_digest IS NULL THEN 'NULL' ELSE hex(code_digest) END,"
                       "coalesce(code_issued_utc_ms,'NULL'),"
                       "coalesce(code_expires_utc_ms,'NULL') FROM "
                       "main.subathon_identity_enrollment_control";
const QString t3_sql = "SELECT CAST(installation_ref AS TEXT),CAST(account_ref AS TEXT),generation,"
                       "CAST(revision_ref AS TEXT) FROM main.subathon_identity_recovery_sets "
                       "ORDER BY account_ref";
const QString t4_sql =
    "SELECT CAST(installation_ref AS TEXT),CAST(selector AS TEXT),CAST(account_ref AS TEXT),"
    "generation,CAST(verifier AS TEXT),status FROM main.subathon_identity_recovery_codes "
    "ORDER BY selector";
const QString t5_sql =
    "SELECT CAST(installation_ref AS TEXT),ordinal,category,CAST(operation_ref AS TEXT),"
    "coalesce(CAST(actor_ref AS TEXT),'NULL'),coalesce(CAST(target_ref AS TEXT),'NULL'),"
    "coalesce(CAST(subject_ref AS TEXT),'NULL'),utc_ms FROM "
    "main.subathon_identity_security_audit ORDER BY ordinal";
Rows text(const SqlRows &rows) {
    Rows out;
    for (const auto &row : rows) {
        QStringList r;
        for (const auto &v : row)
            r << v.toString();
        out << r;
    }
    return out;
}
Rows rows(V27Store &s, const QString &sql) { return text(af::Observer(s.path).rows(sql)); }
Rows rows(const SqliteWorkSession &s, const QString &sql) { return text(s.execute({sql, {}})); }
bool hex64(const QString &s) { return lower_hex64(s.toStdString()); }

std::shared_ptr<CurrentSessionClock> clock_at(std::int64_t utc) {
    auto c = std::make_shared<UtcSource>();
    c->now = utc;
    return c;
}
// One bound execution as a stage body runs it (GE G9, F4): `p` bound to the session and `clock`,
// revoked before COMMIT, or before the rollback when `commit` is false. `body` asserts nothing.
template <class F>
void stage(V27Store &s, id::SqlIdentityProducers &p, std::shared_ptr<CurrentSessionClock> clock,
           F body, bool commit = true) {
    const auto r = af::outcome(*s.writer, [&](SqliteWorkContext c) -> QVariant {
        const auto session = c.begin();
        af::Cleanup cleanup{session};
        {
            struct Revoke {
                id::SqlIdentityProducers &p;
                ~Revoke() { p.revoke(); }
            } revoke{p};
            p.bind(session, clock);
            body(session);
        }
        commit ? session.commit() : session.rollback();
        return 1;
    });
    // The writer settles a body's own rollback as {rolled_back, not_committed}.
    require(commit ? r.transaction == TransactionOutcome::committed && r.error == WorkError::none
                   : r.transaction == TransactionOutcome::rolled_back &&
                         r.error == WorkError::not_committed,
            "Setup: the execution ends as the stage asks");
}
// Setup by plain SQL or the permission store, independent of the producers under test.
void control(V27Store &s, std::string_view rev, int closed, std::optional<id::CurrentCode> c) {
    QList<QVariant> v{af::blob(I), af::blob(rev), closed, QVariant(), QVariant(), QVariant()};
    if (c)
        v = {af::blob(I),
             af::blob(rev),
             closed,
             QByteArray(reinterpret_cast<const char *>(c->digest.data()), 32),
             qint64(c->issued_utc_ms),
             qint64(c->expires_utc_ms)};
    s.sql("INSERT INTO main.subathon_identity_enrollment_control VALUES(?,?,?,?,?,?)", v);
}
void recovery_set(V27Store &s) { // T3 for account A
    s.sql("INSERT INTO main.subathon_identity_recovery_sets VALUES(?,?,1,?)",
          {af::blob(I), af::blob(A), af::blob("rev-set")});
}
// The permission head of owner A (no role), through the store's own bootstrap.
void head(V27Store &s) {
    bool staged = false;
    (void)af::run(*s.writer, [&](SqliteWorkContext c) -> QVariant {
        const auto session = c.begin();
        af::Cleanup cleanup{session};
        const auto trust = subathon::server::reference_permission_graph_trust();
        const pcore::PermissionEditableState g{
            pcore::PermissionFactsState::complete, {}, {{A, {}, {}}, {N, {}, {}}}};
        staged = SqlitePermissionGraphUnit(session, I, trust).bootstrap(A, g, g) ==
                 subathon::server::PermissionGraphWrite::staged;
        session.commit();
        return 1;
    });
    require(staged, "Setup: the permission head of owner A");
}
std::optional<subathon::server::PermissionGraphRead<StoredPermissionGraph>> load(V27Store &s) {
    id::SqlIdentityProducers unused;
    std::optional<subathon::server::PermissionGraphRead<StoredPermissionGraph>> out;
    stage(s, unused, nullptr, [&](const SqliteWorkSession &session) {
        const auto trust = subathon::server::reference_permission_graph_trust();
        out = SqlitePermissionGraphUnit(session, I, trust).load();
    });
    return out;
}

// IE C01/C03 codes: digests of readable synthetic bytes, not of real codes.
id::Digest filled(std::uint8_t b) {
    id::Digest d;
    d.fill(b);
    return d;
}
const id::Digest d1 = filled(0x11), d2 = filled(0x22);
const id::CurrentCode c1{d1, 1000, 901000}, c2{d2, 5000, 905000};
// A P8 image of I, and the P9 transitions as the host passes them: M4 issue (no target, no
// actor), M1 consume_and_close (installation and reserved account n filled, GE G9).
auth::EnrollmentControl image(std::string rev, bool owner, bool closed,
                              std::optional<id::CurrentCode> code) {
    return {I, std::move(rev), id::encode(id::ControlFacts{owner, closed, code})};
}
auth::ControlTransition issue(const id::CurrentCode &c) {
    return {I, "", "", id::encode(id::ControlChange{id::IssueCode{c}})};
}
auth::ControlTransition consume(const id::Digest &d) {
    return {I, N, "", id::encode(id::ControlChange{id::ConsumeAndClose{d}})};
}
auth::RecoveryControl recovery(bool present) {
    return {I, "", "", id::encode(id::RecoveryFacts{present})};
}
id::InitialSet eight() { // IE V4: eight codes, readable selectors and verifiers
    id::InitialSet set;
    for (int i = 0; i < 8; ++i)
        set.codes.push_back({"AAAAA" + std::to_string(i), "verifier-" + std::to_string(i)});
    return set;
}
auth::RecoveryTransition initial(const id::InitialSet &set) { return {I, N, "", id::encode(set)}; }
auth::AuditEvent audit(std::string category, std::string target = "") {
    return {I, std::move(target), "", "", "", "", std::move(category)};
}
const auth::InitialAccess owner_n{I, N, std::string(id::protected_owner)};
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
    // before the gate of the identity tables and any storage access; P7 refuses the same keys.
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
        });
    }
    // R04, host half: P6 through the head-10 host answers invalid_data unchanged.
    void R04_host_refused_selection() {
        scenario([] {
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
#ifdef SUBATHON_SUCCESSOR_OLD_LIST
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
            V27Store old(V27Store::sealed_v26);
            bool v26 = false, v27 = true;
            std::optional<Answer> read;
            std::optional<Write> write;
            old.bound(p, [&](const SqliteWorkSession &session) {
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
#else
    // R06 (1401.3; 1046.15 Q1 pattern): below the identity tables the producers answer unavailable
    // and run no SQL on them. Each store of v21 keeps its history, accounts and tables.
    static void below_release(V27Store &old, id::SqlIdentityProducers &p) {
        std::optional<Answer> read;
        std::optional<Write> write;
        bool release = true;
        old.bound(p, [&](const SqliteWorkSession &session) {
            release = sd::CatalogWriterAccess::verified_release(session) != nullptr;
            read = p.resolve(I, "fresh");
            write = p.compare_exchange_binding(std::nullopt, binding("other", A));
        });
        require(!release, "Setup: v21 is no release");
        require(failed(*read, RF::unavailable), "v21: P6 is unavailable");
        require(failed(*write, RF::unavailable), "v21: P7 is unavailable");
        old.v21(MigrationMode::inspect);
    }
    // One producer first on the release, then on v21, whose one writer stays open: the shipped
    // list refuses to reopen that store.
    void R06_release() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::optional<Answer> control_read;
            std::optional<Write> control_write;
            bool release = false;
            s.bound(p, [&](const SqliteWorkSession &session) {
                release = sd::CatalogWriterAccess::verified_release(session) != nullptr;
                control_read = p.resolve(I, "fresh");
                control_write = p.compare_exchange_binding(std::nullopt, binding("fresh", N));
            });
            require(release, "Control: the store is exactly release 1");
            require(failed(*control_read, RF::missing), "Control: release 1 P6 is missing");
            require(wrote(*control_write, LW::staged), "Control: release 1 P7 stages");
            V27Store old(V27Store::below);
            below_release(old, p);
        });
    }
    // The same on a reopened v21, and on the head-10 host with the producers bound.
    void R06_below_v27() {
        scenario([] {
            V27Store old(V27Store::below);
            old.stop();
            old.open();
            id::SqlIdentityProducers p;
            below_release(old, p);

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
#endif
#ifdef SUBATHON_SUCCESSOR_OLD_LIST
    // R20 (#1470, advisor 1470.2 point 4; plan R20/T20): the upgrade control. A v29 store with
    // one stored key takes the frozen custody step (one entry above the
    // head). At 30 the bound producers answer as at v27 (R01, R03), never unavailable as at v26
    // (R06): the stored key is found with its exact entry and a near-miss key is missing.
    void R20_upgraded_v30() {
        scenario([] {
            V27Store s(V27Store::sealed_v26);
            s.stop();
            api_882_v28::build_v27(s.file);
            twitch_963_v29::build_v28(s.file);
            session_016_v26::apply_step(s.file, std::array{twitch_963_v29::statement}, 29,
                                        twitch_963_v29::id, twitch_963_v29::digest);
            s.open();
            require(storage_035_fixture::head(*s.writer) == 29, "Setup: the store is at v29");
            s.key("streamer", A, "bind-a", "rev-a");
            s.stop();
            session_016_v26::apply_step(s.file, rule_intake_v30::statements, 30,
                                        rule_intake_v30::id, rule_intake_v30::digest);
            s.open();
            require(storage_035_fixture::head(*s.writer) == 30, "The reopened store is at v30");
            id::SqlIdentityProducers p;
            std::optional<Answer> found, near_miss;
            s.bound(p, [&](auto &) {
                found = p.resolve(I, "streamer");
                near_miss = p.resolve(I, "streamers");
            });
            require(entry(*found, A, "bind-a", "rev-a"), "v30: P6 finds the stored entry");
            require(failed(*near_miss, RF::missing), "v30: P6 answers missing for a near miss");
        });
    }
    // R14 v30 (#1470, 1470.4; 1470.2 pt 1; split 1470.12): at built v30 the v10 host
    // still refuses. One host start per process: the native profile installs once (1470.12).
    void R14_host_upgraded_v30() {
        scenario([] {
            const auto refuses = [](const QString &path, const char *what) {
                Rig r("fresh", [&](auto &o) {
                    o.store_path = path.toStdString();
                    o.writer_limits = profile;
                    o.writer_limits.pending_batches = 128;
                });
                r.start(false);
                r.refused_activation();
                const auto o = r.log->matching(hooks::EventKind::operation_refused);
                require(o.size() == 1 && o.front().refusal == host::Failure::unavailable, what);
            };
            V27Store s(V27Store::sealed_v26);
            s.stop();
            api_882_v28::build_v27(s.file);
            twitch_963_v29::build_v28(s.file);
            session_016_v26::apply_step(s.file, std::array{twitch_963_v29::statement}, 29,
                                        twitch_963_v29::id, twitch_963_v29::digest);
            s.open();
            s.stop();
            session_016_v26::apply_step(s.file, rule_intake_v30::statements, 30,
                                        rule_intake_v30::id, rule_intake_v30::digest);
            refuses(s.path, "At v30 host start is still operation_refused/unavailable");
        });
    }
    // R20 (#1470, advisor 1470.2 point 4; plan R20/T20): the upgrade control. A v29 store with
    // one stored key advances directly to v38 or takes the frozen steps to v37. At each the bound
    // producers answer as at v27 (R01, R03), never unavailable as at v26 (R06): the stored key is
    // found with its exact entry and a near-miss key is missing.
    void R20_upgraded_v37() { producerUpgrade(37); }
    void R20_upgraded_from_v29() { producerUpgrade(29); }

  private:
    void producerUpgrade(int from) {
        scenario([from] {
            V27Store s(V27Store::sealed_v26);
            s.stop();
            api_882_v28::build_v27(s.file);
            twitch_963_v29::build_v28(s.file);
            session_016_v26::apply_step(s.file, std::array{twitch_963_v29::statement}, 29,
                                        twitch_963_v29::id, twitch_963_v29::digest);
            s.open();
            require(storage_035_fixture::head(*s.writer) == 29, "Setup: the store is at v29");
            s.key("streamer", A, "bind-a", "rev-a");
            upgrade(s, from);
            s.open();
            require(storage_035_fixture::head(*s.writer) == (from == 29 ? 38 : from),
                    "Reopened at exact head");
            id::SqlIdentityProducers p;
            std::optional<Answer> found, near_miss;
            s.bound(p, [&](auto &) {
                found = p.resolve(I, "streamer");
                near_miss = p.resolve(I, "streamers");
            });
            require(entry(*found, A, "bind-a", "rev-a"), "P6 finds the stored entry");
            require(failed(*near_miss, RF::missing), "P6 answers missing for a near miss");
        });
    }
    // R14 (#1470, 1470.4; 1470.2 pt 1; split 1470.12): after the advance to 37 or 38 the v10 host
    // still refuses. One host start per process: the native profile installs once (1470.12).
  private slots:
    void R14_host_upgraded_v37() { hostUpgrade(37); }
    void R14_host_upgraded_from_v29() { hostUpgrade(29); }

  private:
    void hostUpgrade(int from) {
        scenario([from] {
            const auto refuses = [](const QString &path, const char *what) {
                Rig r("fresh", [&](auto &o) {
                    o.store_path = path.toStdString();
                    o.writer_limits = profile;
                    o.writer_limits.pending_batches = 128;
                });
                r.start(false);
                r.refused_activation();
                const auto o = r.log->matching(hooks::EventKind::operation_refused);
                require(o.size() == 1 && o.front().refusal == host::Failure::unavailable, what);
            };
            V27Store s(V27Store::sealed_v26);
            s.stop();
            api_882_v28::build_v27(s.file);
            twitch_963_v29::build_v28(s.file);
            session_016_v26::apply_step(s.file, std::array{twitch_963_v29::statement}, 29,
                                        twitch_963_v29::id, twitch_963_v29::digest);
            s.open();
            upgrade(s, from);
            refuses(s.path, "At upgraded head host start is still operation_refused/unavailable");
        });
    }
    // 29 advances the v29 store itself; 37 stays a frozen head.
    static void upgrade(V27Store &s, int from) {
        if (from == 29) {
            const auto advanced = storage_035_fixture::advance(*s.writer);
            s.stop();
            storage_003_fixture::expect_current(advanced, 38, 9);
            return;
        }
        s.stop();
        session_016_v26::apply_step(s.file, rule_intake_v30::statements, 30, rule_intake_v30::id,
                                    rule_intake_v30::digest);
        session_016_v26::apply_step(s.file, overlay_v31::statements, 31, overlay_v31::id,
                                    overlay_v31::digest);
        if (from >= 32)
            session_016_v26::apply_step(s.file, scene_v32::statements, 32, scene_v32::id,
                                        scene_v32::digest);
        if (from >= 33)
            session_016_v26::apply_step(s.file, history_v33::statements, 33, history_v33::id,
                                        history_v33::digest);
        if (from >= 34)
            session_016_v26::apply_step(s.file, rate_state_v34::statements, 34, rate_state_v34::id,
                                        rate_state_v34::digest);
        if (from >= 35)
            session_016_v26::apply_step(s.file, setup_sections_v35::statements, 35,
                                        setup_sections_v35::id, setup_sections_v35::digest);
        if (from >= 36)
            session_016_v26::apply_step(s.file, restore_review_v36::statements, 36,
                                        restore_review_v36::id, restore_review_v36::digest);
        if (from >= 37)
            session_016_v26::apply_step(s.file, timer_adjustments_v37::statements, 37,
                                        timer_adjustments_v37::id, timer_adjustments_v37::digest);
    }
  private slots:
    // R14 v29 (#1470, 1470.12 pt 2): the v10 host refuses a store at v29 (control).
    void R14_host_v29() {
        scenario([] {
            const auto refuses = [](const QString &path, const char *what) {
                Rig r("fresh", [&](auto &o) {
                    o.store_path = path.toStdString();
                    o.writer_limits = profile;
                    o.writer_limits.pending_batches = 128;
                });
                r.start(false);
                r.refused_activation();
                const auto o = r.log->matching(hooks::EventKind::operation_refused);
                require(o.size() == 1 && o.front().refusal == host::Failure::unavailable, what);
            };
            V27Store s(V27Store::sealed_v26);
            s.stop();
            api_882_v28::build_v27(s.file);
            twitch_963_v29::build_v28(s.file);
            session_016_v26::apply_step(s.file, std::array{twitch_963_v29::statement}, 29,
                                        twitch_963_v29::id, twitch_963_v29::digest);
            refuses(s.path, "Setup: at v29 host start is operation_refused/unavailable");
        });
    }
#else
    // R20 (#1470, advisor 1470.2 point 4; plan R20/T20): the upgrade control on the domain list
    // (#738). A store of release 1 with one stored key takes the next step, as the frozen statement
    // or by the real advance to 3. There the bound producers answer as before it (R01, R03), never
    // unavailable as at v21 (R06): the stored key is found with its exact entry and a near-miss key
    // is missing.
    void R20_upgraded_v30() { producerUpgrade(next, 2); }
    void R20_upgraded_staged() { producerUpgrade(staged, 2); }
    void R20_upgraded_direct() { producerUpgrade(direct, 3); }
    // R14 (#1470, 1470.4; 1470.2 pt 1; split 1470.12): the v10 host refuses release 1 (the control)
    // and still refuses after each step. One host start per process: the native profile installs
    // once (1470.12).
    void R14_host_v29() {
        hostRefuses([](V27Store &s) { s.stop(); }, 1);
    }
    void R14_host_upgraded_v30() { hostRefuses(next, 2); }
    void R14_host_upgraded_staged() { hostRefuses(staged, 2); }
    void R14_host_upgraded_direct() { hostRefuses(direct, 3); }

  private:
    // Each takes the populated store of release 1 from its open writer to a stopped later version.
    using Upgrade = void (*)(V27Store &);
    static void next(V27Store &s) {
        s.stop();
        domain::add_second(s.file);
    }
    // `next` with every earlier row and the whole version compared.
    static void staged(V27Store &s) {
        auto expected = domain::contents(s.path);
        next(s);
        expected.try_emplace("fixture_domain_a");
        require(domain::contents(s.path) == expected, "Every earlier row is kept");
        domain::require_version(s.path, 2);
    }
    static void direct(V27Store &s) {
        domain::advance(*s.writer, s.path, 1);
        s.stop();
    }

    static void producerUpgrade(Upgrade upgrade, int to) {
        scenario([&] {
            V27Store s(V27Store::first);
            require(storage_035_fixture::head(*s.writer) == 1, "Setup: the store is at release 1");
            s.key("streamer", A, "bind-a", "rev-a");
            upgrade(s);
            s.open();
            require(storage_035_fixture::head(*s.writer) == to, "Reopened at the exact version");
            id::SqlIdentityProducers p;
            std::optional<Answer> found, near_miss;
            s.bound(p, [&](auto &) {
                found = p.resolve(I, "streamer");
                near_miss = p.resolve(I, "streamers");
            });
            require(entry(*found, A, "bind-a", "rev-a"), "P6 finds the stored entry");
            require(failed(*near_miss, RF::missing), "P6 answers missing for a near miss");
        });
    }
    static void hostRefuses(Upgrade upgrade, int at) {
        scenario([&] {
            V27Store s(V27Store::first);
            upgrade(s);
            s3::expect_rows(af::Observer(s.path).rows(s3::select_history), domain::history(at),
                            "The store is at its version");
            Rig r("fresh", [&](auto &o) {
                o.store_path = s.path.toStdString();
                o.writer_limits = profile;
                o.writer_limits.pending_batches = 128;
            });
            r.start(false);
            r.refused_activation();
            const auto o = r.log->matching(hooks::EventKind::operation_refused);
            require(o.size() == 1 && o.front().refusal == host::Failure::unavailable,
                    "Host start is operation_refused/unavailable");
        });
    }

  private slots:
#endif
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

    // ---- ACCESS-001c (#1409): P8-P14 ----
    // R13 (IE O1, O3; 245.1 Q9): no head and no T2: no owner, open, no code, no T2 revision.
    void R13_p8_fresh() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::optional<Control> got;
            stage(s, p, nullptr, [&](auto &) { got = p.read_enrollment_control(I, ""); });
            const auto *c = std::get_if<auth::EnrollmentControl>(&*got);
            require(c != nullptr, ("R13: P8 answers facts, got " + token(*got)).c_str());
            is(c->installation_ref, I, "R13 installation");
            is(c->revision_ref, "", "R13 revision (no T2)");
            is(c->detail, id::encode(id::ControlFacts{false, false, std::nullopt}), "R13 facts");
        });
    }
    // R14 (IE O1, O2): a present head means owner exists, with T2 absent and with T2 open.
    void R14_p8_head_present() {
        scenario([] {
            V27Store s;
            head(s);
            id::SqlIdentityProducers p;
            std::optional<Control> absent, open;
            stage(s, p, nullptr, [&](auto &) { absent = p.read_enrollment_control(I, ""); });
            control(s, "rev-1", 0, c1);
            stage(s, p, nullptr, [&](auto &) { open = p.read_enrollment_control(I, ""); });
            const auto *a = std::get_if<auth::EnrollmentControl>(&*absent);
            const auto *o = std::get_if<auth::EnrollmentControl>(&*open);
            require(a && o, ("R14: P8 answers facts, got " + token(*absent)).c_str());
            is(a->revision_ref, "", "R14 T2 absent: revision");
            is(a->detail, id::encode(id::ControlFacts{true, false, std::nullopt}),
               "R14 T2 absent: owner exists");
            is(o->revision_ref, "rev-1", "R14 T2 open: revision");
            is(o->detail, id::encode(id::ControlFacts{true, false, c1}),
               "R14 T2 open: owner exists");
        });
    }
    // R15 (IE O1): no head but T2 closed: owner exists, closed, no code.
    void R15_p8_t2_closed() {
        scenario([] {
            V27Store s;
            control(s, "rev-c", 1, std::nullopt);
            id::SqlIdentityProducers p;
            std::optional<Control> got;
            stage(s, p, nullptr, [&](auto &) { got = p.read_enrollment_control(I, ""); });
            const auto *c = std::get_if<auth::EnrollmentControl>(&*got);
            require(c != nullptr, ("R15: P8 answers facts, got " + token(*got)).c_str());
            is(c->revision_ref, "rev-c", "R15 revision");
            is(c->detail, id::encode(id::ControlFacts{true, true, std::nullopt}), "R15 facts");
        });
    }
    // R16 (IE O1): an unreadable head is the typed failure, never "no owner", with T2 absent or
    // open.
    void R16_p8_read_failure() {
        scenario([] {
            V27Store s;
            s.sql("INSERT INTO main.subathon_permission_head VALUES(?,?,?,?)",
                  {af::blob(I), QByteArray("\0\0\0\0\0\0\0\1", 8), af::blob(A), QByteArray(1, 0)});
            const auto loaded = load(s);
            const auto *f = std::get_if<PermissionGraphFailure>(&*loaded);
            require(f && *f == PermissionGraphFailure::invalid_data,
                    "Setup: load() answers invalid_data");
            id::SqlIdentityProducers p;
            std::optional<Control> absent, open;
            stage(s, p, nullptr, [&](auto &) { absent = p.read_enrollment_control(I, ""); });
            control(s, "rev-1", 0, c1);
            stage(s, p, nullptr, [&](auto &) { open = p.read_enrollment_control(I, ""); });
            is(token(*absent), "invalid_data", "R16 T2 absent: P8");
            is(token(*open), "invalid_data", "R16 T2 open: P8");
        });
    }
#ifdef SUBATHON_SUCCESSOR_OLD_LIST
    // R16, the below-v27 rule of P8-P14 (1401.3; 1046.15 Q1): on the sealed v26 head each answers
    // unavailable and runs no SQL on the absent tables (the execution commits).
    void R16_below_v27() {
        scenario([] {
            V27Store old(V27Store::sealed_v26);
            id::SqlIdentityProducers p;
            bool v26 = false, v27 = true;
            std::vector<std::string> got;
            stage(old, p, clock_at(1000), [&](const SqliteWorkSession &session) {
                v26 = sd::CatalogWriterAccess::verified_v26(session);
                v27 = sd::CatalogWriterAccess::verified_v27(session);
                got = {
                    token(p.read_enrollment_control(I, "")),
                    token(p.compare_exchange_enrollment_control(
                        image("", false, false, std::nullopt), issue(c1))),
                    token(p.read_access(I, N, "")),
                    token(p.install_access({I, N, "0"}, owner_n)),
                    token(p.read_recovery_control(I, "")),
                    token(p.compare_exchange_recovery_control(recovery(false), initial(eight()))),
                    token(p.append_audit(audit("setup_code_issued")))};
            });
            require(v26 && !v27, "Setup: the store is the sealed v26 head");
            for (std::size_t i = 0; i < got.size(); ++i)
                is(got[i], "unavailable", "R16 v26: P" + std::to_string(8 + i));
        });
    }
#else
    // R16, the below-v27 rule of P8-P14 (1401.3; 1046.15 Q1): on a populated v21 each answers
    // unavailable and runs no SQL on the absent tables (the execution commits).
    void R16_below_v27() {
        scenario([] {
            V27Store old(V27Store::below);
            old.stop();
            old.open();
            id::SqlIdentityProducers p;
            bool release = true;
            std::vector<std::string> got;
            stage(old, p, clock_at(1000), [&](const SqliteWorkSession &session) {
                release = sd::CatalogWriterAccess::verified_release(session) != nullptr;
                got = {
                    token(p.read_enrollment_control(I, "")),
                    token(p.compare_exchange_enrollment_control(
                        image("", false, false, std::nullopt), issue(c1))),
                    token(p.read_access(I, N, "")),
                    token(p.install_access({I, N, "0"}, owner_n)),
                    token(p.read_recovery_control(I, "")),
                    token(p.compare_exchange_recovery_control(recovery(false), initial(eight()))),
                    token(p.append_audit(audit("setup_code_issued")))};
            });
            require(!release, "Setup: v21 is no release");
            for (std::size_t i = 0; i < got.size(); ++i)
                is(got[i], "unavailable", "R16 v21: P" + std::to_string(8 + i));
            old.v21(MigrationMode::inspect);
        });
    }
#endif
    // R17 (IE O3): P8 carries the current code exactly; its revision is T2's.
    void R17_p8_current_code() {
        scenario([] {
            V27Store s;
            control(s, "rev-1", 0, c1);
            id::SqlIdentityProducers p;
            std::optional<Control> got;
            stage(s, p, nullptr, [&](auto &) { got = p.read_enrollment_control(I, ""); });
            const auto *c = std::get_if<auth::EnrollmentControl>(&*got);
            require(c != nullptr, ("R17: P8 answers facts, got " + token(*got)).c_str());
            is(c->revision_ref, "rev-1", "R17 revision");
            is(c->detail, id::encode(id::ControlFacts{false, false, c1}), "R17 facts");
        });
    }
    // R18 (IE O4, C01 real): issue on absent T2 writes T2 open, {d1, 1000, 901000}, new revision.
    void R18_p9_issue() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::optional<Write> w;
            std::optional<Control> after;
            stage(s, p, nullptr, [&](auto &) {
                w = p.compare_exchange_enrollment_control(image("", false, false, std::nullopt),
                                                          issue(c1));
            });
            is(token(*w), "staged", "R18 P9 issue");
            const auto t2 = rows(s, t2_sql);
            require(t2.size() == 1 && t2[0].size() == 6 && hex64(t2[0][1]),
                    "R18: one T2 row with a 64-hex revision (IS D9)");
            require(t2[0] == QStringList{"I", t2[0][1], "0", QString(64, '1'), "1000", "901000"},
                    "R18: T2 open with c1");
            stage(s, p, nullptr, [&](auto &) { after = p.read_enrollment_control(I, ""); });
            const auto *c = std::get_if<auth::EnrollmentControl>(&*after);
            require(c != nullptr, "R18: P8 answers facts after the issue");
            is(c->revision_ref, t2[0][1].toStdString(), "R18 P8 revision is T2's");
            is(c->detail, id::encode(id::ControlFacts{false, false, c1}), "R18 P8 facts");
        });
    }
    // R19 (AUTH-08, IE C03): replacing c1 by c2 leaves only c2 {5000, 905000}, new revision.
    void R19_p9_replace() {
        scenario([] {
            V27Store s;
            control(s, "rev-1", 0, c1);
            id::SqlIdentityProducers p;
            std::optional<Write> w;
            stage(s, p, nullptr, [&](auto &) {
                w = p.compare_exchange_enrollment_control(image("rev-1", false, false, c1),
                                                          issue(c2));
            });
            is(token(*w), "staged", "R19 P9 replace");
            const auto t2 = rows(s, t2_sql);
            require(t2.size() == 1 && t2[0].size() == 6 && hex64(t2[0][1]),
                    "R19: one T2 row with a 64-hex revision (IS D9)");
            require(t2[0][1] != "rev-1", "R19: the revision is new");
            require(t2[0] == QStringList{"I", t2[0][1], "0", QString(64, '2'), "5000", "905000"},
                    "R19: only c2 remains");
        });
    }
    // R20 (GE P9): an image that is not current is stale for issue and consume, and writes
    // nothing; an unnamed transition or an unbound call is unavailable. One call per assertion.
    void R20_p9_stale_image() {
        scenario([] {
            V27Store s;
            control(s, "rev-1", 0, c1);
            const auto before = rows(s, t2_sql);
            id::SqlIdentityProducers p;
            std::vector<std::pair<std::string, std::string>> stale;
            std::string unnamed;
            stage(s, p, nullptr, [&](auto &) {
                const auto cx = [&](const auth::EnrollmentControl &e,
                                    const auth::ControlTransition &t) {
                    return token(p.compare_exchange_enrollment_control(e, t));
                };
                auto other_installation = image("rev-1", false, false, c1);
                other_installation.installation_ref = J;
                stale = {
                    {"issue, other revision", cx(image("rev-2", false, false, c1), issue(c2))},
                    {"consume, other revision", cx(image("rev-2", false, false, c1), consume(d1))},
                    {"issue, other code", cx(image("rev-1", false, false, c2), issue(c2))},
                    {"issue, other installation", cx(other_installation, issue(c2))}};
                unnamed = cx(image("rev-1", false, false, c1), {I, "", "", "issue=1000"});
            });
            const auto unbound = token(
                p.compare_exchange_enrollment_control(image("rev-1", false, false, c1), issue(c2)));
            for (const auto &[what, t] : stale)
                is(t, "stale", "R20 " + what);
            is(unnamed, "unavailable", "R20 unnamed transition");
            is(unbound, "unavailable", "R20 unbound");
            require(rows(s, t2_sql) == before, "R20: T2 unchanged");
        });
    }
    // R21 (GE P9 "while no owner"): with a head present, issue and consume collide against the
    // current image; an image from before the head is stale; nothing is written.
    void R21_p9_owner_exists() {
        scenario([] {
            V27Store s;
            head(s);
            control(s, "rev-1", 0, c1);
            const auto before = rows(s, t2_sql);
            id::SqlIdentityProducers p;
            std::string issued, consumed, old;
            stage(s, p, nullptr, [&](auto &) {
                const auto now = image("rev-1", true, false, c1);
                issued = token(p.compare_exchange_enrollment_control(now, issue(c2)));
                consumed = token(p.compare_exchange_enrollment_control(now, consume(d1)));
                old = token(p.compare_exchange_enrollment_control(image("rev-1", false, false, c1),
                                                                  issue(c2)));
            });
            const auto unbound = token(p.compare_exchange_enrollment_control(
                image("rev-1", true, false, c1), consume(d1)));
            is(issued, "collision", "R21 issue, owner exists");
            is(consumed, "collision", "R21 consume, owner exists");
            is(old, "stale", "R21 issue against an image without the owner");
            is(unbound, "unavailable", "R21 unbound");
            require(rows(s, t2_sql) == before, "R21: T2 unchanged");
        });
    }
    // R22 (IE T2, O4): consume_and_close against the exact image closes T2 with no code (single
    // use, bootstrap closure); P8 then answers owner exists, closed.
    void R22_consume_and_close() {
        scenario([] {
            V27Store s;
            control(s, "rev-1", 0, c1);
            id::SqlIdentityProducers p;
            std::optional<Write> w;
            std::optional<Control> after;
            stage(s, p, nullptr, [&](auto &) {
                w = p.compare_exchange_enrollment_control(image("rev-1", false, false, c1),
                                                          consume(d1));
            });
            is(token(*w), "staged", "R22 P9 consume_and_close");
            const auto t2 = rows(s, t2_sql);
            require(t2.size() == 1 && t2[0].size() == 6 && hex64(t2[0][1]) && t2[0][1] != "rev-1",
                    "R22: one T2 row with a new 64-hex revision (IS D9)");
            require(t2[0] == QStringList{"I", t2[0][1], "1", "NULL", "NULL", "NULL"},
                    "R22: T2 closed with no code");
            stage(s, p, nullptr, [&](auto &) { after = p.read_enrollment_control(I, ""); });
            const auto *c = std::get_if<auth::EnrollmentControl>(&*after);
            require(c != nullptr, "R22: P8 answers facts after the close");
            is(c->revision_ref, t2[0][1].toStdString(), "R22 P8 revision is T2's");
            is(c->detail, id::encode(id::ControlFacts{true, true, std::nullopt}), "R22 P8 facts");
        });
    }
    // R23 (IE E06 real): after the close, replaying c1 is stale against the old image and
    // collides against the closed one, as does an issue; P8 answers owner exists.
    void R23_replay_after_close() {
        scenario([] {
            V27Store s;
            control(s, "rev-1", 0, c1);
            id::SqlIdentityProducers p;
            std::optional<Write> first;
            stage(s, p, nullptr, [&](auto &) {
                first = p.compare_exchange_enrollment_control(image("rev-1", false, false, c1),
                                                              consume(d1));
            });
            is(token(*first), "staged", "R23 first consume");
            const auto before = rows(s, t2_sql);
            const auto closed =
                image(before.value(0).value(1).toStdString(), true, true, std::nullopt);
            std::string old, replay, issued;
            std::optional<Control> after;
            stage(s, p, nullptr, [&](auto &) {
                old = token(p.compare_exchange_enrollment_control(image("rev-1", false, false, c1),
                                                                  consume(d1)));
                replay = token(p.compare_exchange_enrollment_control(closed, consume(d1)));
                issued = token(p.compare_exchange_enrollment_control(closed, issue(c2)));
                after = p.read_enrollment_control(I, "");
            });
            const auto unbound = token(p.compare_exchange_enrollment_control(closed, consume(d1)));
            is(old, "stale", "R23 replay against the old image");
            is(replay, "collision", "R23 replay against the closed image");
            is(issued, "collision", "R23 issue against the closed image");
            is(unbound, "unavailable", "R23 unbound");
            require(rows(s, t2_sql) == before, "R23: T2 unchanged");
            const auto *c = std::get_if<auth::EnrollmentControl>(&*after);
            require(c != nullptr, "R23: P8 answers facts");
            is(c->detail, id::encode(id::ControlFacts{true, true, std::nullopt}),
               "R23 P8: owner exists");
        });
    }
    // R24 (245.1 Q8, IE E04 real): c1 presented after its replacement by c2 is stale against
    // the current image and the old one; an unnamed consume is unavailable; T2 unchanged.
    void R24_consume_replaced_code() {
        scenario([] {
            V27Store s;
            control(s, "rev-2", 0, c2);
            const auto before = rows(s, t2_sql);
            id::SqlIdentityProducers p;
            std::string current, old, unnamed;
            stage(s, p, nullptr, [&](auto &) {
                current = token(p.compare_exchange_enrollment_control(
                    image("rev-2", false, false, c2), consume(d1)));
                old = token(p.compare_exchange_enrollment_control(image("rev-1", false, false, c1),
                                                                  consume(d1)));
                unnamed = token(p.compare_exchange_enrollment_control(
                    image("rev-2", false, false, c2), {I, N, "", "consume=zz"}));
            });
            const auto unbound = token(p.compare_exchange_enrollment_control(
                image("rev-2", false, false, c2), consume(d2)));
            is(current, "stale", "R24 c1 against the current image");
            is(old, "stale", "R24 c1 against the old image");
            is(unnamed, "unavailable", "R24 unnamed consume");
            is(unbound, "unavailable", "R24 unbound");
            require(rows(s, t2_sql) == before, "R24: T2 unchanged");
        });
    }
    // R25 (IE E12 real, IS D2): after closure an issue or consume collides against the closed
    // image and is stale against an open one; T2 unchanged.
    void R25_issue_after_closure() {
        scenario([] {
            V27Store s;
            control(s, "rev-c", 1, std::nullopt);
            const auto before = rows(s, t2_sql);
            id::SqlIdentityProducers p;
            std::string issued, consumed, open;
            const auto closed = image("rev-c", true, true, std::nullopt);
            stage(s, p, nullptr, [&](auto &) {
                issued = token(p.compare_exchange_enrollment_control(closed, issue(c2)));
                consumed = token(p.compare_exchange_enrollment_control(closed, consume(d1)));
                open = token(p.compare_exchange_enrollment_control(
                    image("rev-c", false, false, std::nullopt), issue(c2)));
            });
            const auto unbound = token(p.compare_exchange_enrollment_control(closed, issue(c2)));
            is(issued, "collision", "R25 issue after closure");
            is(consumed, "collision", "R25 consume after closure");
            is(open, "stale", "R25 issue against an open image");
            is(unbound, "unavailable", "R25 unbound");
            require(rows(s, t2_sql) == before, "R25: T2 unchanged");
        });
    }
    // R26 (GE P10, ER37; 1401.3 Q1 (a)): with no head, P10 for n answers facts with the absence
    // witness {I, n, "0"}; an actor, an empty target or a present head: unavailable, no witness.
    void R26_p10_m1_witness() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::optional<auth::PortRead<auth::AccessFacts>> got;
            std::string actor, empty, present;
            stage(s, p, nullptr, [&](auto &) {
                got = p.read_access(I, N, "");
                actor = token(p.read_access(I, N, A));
                empty = token(p.read_access(I, "", ""));
            });
            const auto *f = std::get_if<auth::AccessFacts>(&*got);
            require(f != nullptr, ("R26: P10 answers facts, got " + token(*got)).c_str());
            require(f->absence.has_value(), "R26: the facts carry the absence witness");
            is(f->installation_ref, I, "R26 installation");
            is(f->target_account_ref, N, "R26 target");
            is(f->revision_ref, "0", "R26 revision");
            is(f->detail, "", "R26 detail");
            is(f->absence->installation_ref, I, "R26 witness installation");
            is(f->absence->account_ref, N, "R26 witness account");
            is(f->absence->revision_ref, "0", "R26 witness revision");
            head(s);
            stage(s, p, nullptr, [&](auto &) { present = token(p.read_access(I, N, "")); });
            is(present, "unavailable", "R26 head present: no witness");
            is(actor, "unavailable", "R26 an actor");
            is(empty, "unavailable", "R26 an empty target");
            is(token(p.read_access(I, N, "")), "unavailable", "R26 unbound");
        });
    }
    // R27 (IE O5, GE P11): P11 installs n as the protected owner with no role or entry; a repeat
    // collides; a witness for another account or revision is stale; another detail unavailable.
    void R27_p11_initial_owner() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            const auth::AccessAbsence witness{I, N, "0"};
            std::optional<Write> first;
            stage(s, p, nullptr, [&](auto &) { first = p.install_access(witness, owner_n); });
            is(token(*first), "staged", "R27 P11 initial owner");
            const auto loaded = load(s);
            const auto *g = std::get_if<StoredPermissionGraph>(&*loaded);
            require(g != nullptr, "R27: load() finds the head");
            require(g->owner.account == std::optional<std::string>(N), "R27: the owner is n");
            require(g->use.roles.empty() && g->grant.roles.empty(), "R27: no role in USE or GRANT");
            for (const auto *graph : {&g->use, &g->grant})
                for (const auto &a : graph->accounts)
                    require(a.assigned_roles.empty() && a.individual_entries.empty(),
                            "R27: no account holds a role or entry");
            std::string repeat, other, revision, detail;
            stage(s, p, nullptr, [&](auto &) {
                repeat = token(p.install_access(witness, owner_n));
                other = token(p.install_access({I, A, "0"}, owner_n));
                revision = token(p.install_access({I, N, "1"}, owner_n));
                detail = token(p.install_access(witness, {I, N, "owner"}));
            });
            is(repeat, "collision", "R27 repeat");
            is(other, "stale", "R27 witness for another account");
            is(revision, "stale", "R27 witness with another revision");
            is(detail, "unavailable", "R27 another detail");
            is(token(p.install_access(witness, owner_n)), "unavailable", "R27 unbound");
        });
    }
    // R28 (IE O5, GE P12): P12 answers whether the installation holds a set: none, then one.
    void R28_p12_initial() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::optional<auth::PortRead<auth::RecoveryControl>> none, some;
            stage(s, p, nullptr, [&](auto &) { none = p.read_recovery_control(I, ""); });
            recovery_set(s);
            stage(s, p, nullptr, [&](auto &) { some = p.read_recovery_control(I, ""); });
            const auto *a = std::get_if<auth::RecoveryControl>(&*none);
            const auto *b = std::get_if<auth::RecoveryControl>(&*some);
            require(a && b, ("R28: P12 answers facts, got " + token(*none)).c_str());
            is(a->installation_ref, I, "R28 installation");
            is(a->target_account_ref, "", "R28 target");
            is(a->revision_ref, "", "R28 revision");
            is(a->detail, id::encode(id::RecoveryFacts{false}), "R28 no set");
            is(b->detail, id::encode(id::RecoveryFacts{true}), "R28 set present");
        });
    }
    // R29 (IE O5, V4; GE P13): the initial set against absence writes T3 generation 1 and eight
    // live generation-1 T4 rows for n; P12 then answers set present.
    void R29_p13_initial_set() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::optional<Write> w;
            std::optional<auth::PortRead<auth::RecoveryControl>> after;
            stage(s, p, nullptr, [&](auto &) {
                w = p.compare_exchange_recovery_control(recovery(false), initial(eight()));
            });
            is(token(*w), "staged", "R29 P13 initial set");
            const auto t3 = rows(s, t3_sql);
            require(t3.size() == 1 && t3[0].size() == 4 && hex64(t3[0][3]),
                    "R29: one T3 row with a 64-hex revision (IS D9)");
            require(t3[0] == QStringList{"I", "N", "1", t3[0][3]}, "R29: T3 generation 1 for n");
            Rows want;
            for (int i = 0; i < 8; ++i)
                want << QStringList{"I", QString("AAAAA%1").arg(i),     "N",
                                    "1", QString("verifier-%1").arg(i), "0"};
            require(rows(s, t4_sql) == want, "R29: eight live T4 rows, generation 1");
            stage(s, p, nullptr, [&](auto &) { after = p.read_recovery_control(I, ""); });
            const auto *r = std::get_if<auth::RecoveryControl>(&*after);
            require(r != nullptr, "R29: P12 answers facts after the set");
            is(r->detail, id::encode(id::RecoveryFacts{true}), "R29 P12 set present");
        });
    }
    // R30 (IE V4, GE L6, P13): a selector used twice collides and stages no row; with a set
    // present the current image collides and an absent one is stale; seven codes, no target or
    // an actor is unavailable. One call per assertion.
    void R30_p13_selector_collision() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            auto twice = eight(), seven = eight();
            twice.codes[7].selector = twice.codes[0].selector;
            seven.codes.pop_back();
            std::string dup, short_set, no_target, actor, present, absent;
            const auto cx = [&](const auth::RecoveryControl &e, const auth::RecoveryTransition &t) {
                return token(p.compare_exchange_recovery_control(e, t));
            };
            stage(s, p, nullptr, [&](auto &) {
                dup = cx(recovery(false), initial(twice));
                short_set = cx(recovery(false), initial(seven));
                no_target = cx(recovery(false), {I, "", "", id::encode(eight())});
                actor = cx(recovery(false), {I, N, A, id::encode(eight())});
            });
            const auto unbound = cx(recovery(false), initial(eight()));
            is(dup, "collision", "R30 a selector used twice");
            is(short_set, "unavailable", "R30 seven codes");
            is(no_target, "unavailable", "R30 no target");
            is(actor, "unavailable", "R30 an actor");
            is(unbound, "unavailable", "R30 unbound");
            require(rows(s, t3_sql).isEmpty() && rows(s, t4_sql).isEmpty(), "R30: no T3 or T4 row");
            recovery_set(s);
            const auto t3 = rows(s, t3_sql);
            stage(s, p, nullptr, [&](auto &) {
                present = cx(recovery(true), initial(eight()));
                absent = cx(recovery(false), initial(eight()));
            });
            is(present, "collision", "R30 set present");
            is(absent, "stale", "R30 absent image with a set present");
            require(rows(s, t3_sql) == t3 && rows(s, t4_sql).isEmpty(), "R30: T3 and T4 unchanged");
        });
    }
    // R31 (IE T5, GE P14; 1401.3 Q2 (a)): each M4 issuance appends one setup_code_issued row
    // with no target: ordinal 1 at UTC 1000, then 2 at UTC 5000, each with its execution's own
    // operation reference; two appends of one execution share it.
    void R31_p14_setup_code_issued() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::optional<Write> first, second;
            stage(s, p, clock_at(1000), [&](auto &) {
                (void)p.compare_exchange_enrollment_control(image("", false, false, std::nullopt),
                                                            issue(c1));
                first = p.append_audit(audit("setup_code_issued"));
            });
            stage(s, p, clock_at(5000), [&](auto &) {
                const auto now = p.read_enrollment_control(I, "");
                if (const auto *c = std::get_if<auth::EnrollmentControl>(&now))
                    (void)p.compare_exchange_enrollment_control(*c, issue(c2));
                second = p.append_audit(audit("setup_code_issued"));
            });
            stage(s, p, clock_at(6000), [&](auto &) {
                (void)p.append_audit(audit("setup_code_issued"));
                (void)p.append_audit(audit("setup_code_issued"));
            });
            is(token(*first), "staged", "R31 first append");
            is(token(*second), "staged", "R31 second append");
            const auto t5 = rows(s, t5_sql);
            require(t5.size() == 4 && t5[0].size() == 8, "R31: four T5 rows");
            is(t5[0][2].toStdString(), "setup_code_issued", "R31 category");
            const auto op = [&](int i) { return t5[i][3]; };
            require(hex64(op(0)) && hex64(op(1)) && hex64(op(2)),
                    "R31: 64-hex operation references (IS D9)");
            require(op(0) != op(1) && op(1) != op(2) && op(0) != op(2),
                    "R31: one operation reference per execution");
            require(op(3) == op(2), "R31: the appends of one execution share it");
            const auto row = [&](int i, const char *utc) {
                return QStringList{
                    "I", QString::number(i + 1), "setup_code_issued", op(i), "NULL", "NULL", "NULL",
                    utc};
            };
            require(t5[0] == row(0, "1000"), "R31: ordinal 1 at UTC 1000, no target");
            require(t5[1] == row(1, "5000"), "R31: ordinal 2 at UTC 5000");
            require(t5[2] == row(2, "6000") && t5[3] == row(3, "6000"), "R31: ordinals 3 and 4");
        });
    }
    // R32 (IE T5, O5, E4; GE P14): after M4's issuance, M1's final producer calls (E, P, R, L on
    // the reads e, p, r) stage in one execution; its audit row is initial_owner_enrolled for n at
    // the next ordinal, with its own operation reference, at the stage UTC.
    void R32_p14_initial_owner_enrolled() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            stage(s, p, clock_at(1000), [&](auto &) {
                (void)p.compare_exchange_enrollment_control(image("", false, false, std::nullopt),
                                                            issue(c1));
                (void)p.append_audit(audit("setup_code_issued"));
            });
            std::vector<std::string> m1;
            stage(s, p, clock_at(899999), [&](auto &) {
                const auto e = p.read_enrollment_control(I, "");
                const auto a = p.read_access(I, N, "");
                const auto r = p.read_recovery_control(I, "");
                const auto *ec = std::get_if<auth::EnrollmentControl>(&e);
                const auto *pa = std::get_if<auth::AccessFacts>(&a);
                const auto *rc = std::get_if<auth::RecoveryControl>(&r);
                if (!ec || !pa || !pa->absence || !rc)
                    return;
                m1 = {token(p.compare_exchange_enrollment_control(*ec, consume(d1))),
                      token(p.install_access(*pa->absence, owner_n)),
                      token(p.compare_exchange_recovery_control(*rc, initial(eight()))),
                      token(p.append_audit(audit("initial_owner_enrolled", N)))};
            });
            require(m1.size() == 4, "R32: M1's reads e, p and r answer facts");
            for (const auto &t : m1)
                is(t, "staged", "R32 M1 final write");
            const auto t5 = rows(s, t5_sql);
            require(t5.size() == 2 && t5[1].size() == 8 && hex64(t5[1][3]) && t5[1][3] != t5[0][3],
                    "R32: a second row with its own 64-hex operation reference");
            is(t5[1][2].toStdString(), "initial_owner_enrolled", "R32 category");
            require(t5[1] == QStringList{"I", "2", "initial_owner_enrolled", t5[1][3], "NULL", "N",
                                         "NULL", "899999"},
                    "R32: target n, ordinal 2, UTC 899999");
        });
    }
    // R33 (GE P14, F4): a refused append stages no row, and the stage that staged P9 rolls back
    // whole. Refusals, one call each: an unnamed or empty category, a target shape the category
    // does not have, an owner or inviter reference, no stage clock, unbound.
    void R33_p14_failure() {
        scenario([] {
            V27Store s;
            id::SqlIdentityProducers p;
            std::optional<Write> control_append, issued, no_clock;
            stage(s, p, clock_at(1000),
                  [&](auto &) { control_append = p.append_audit(audit("setup_code_issued")); });
            is(token(*control_append), "staged", "R33 control: a named category stages");
            const auto t2_before = rows(s, t2_sql), t5_before = rows(s, t5_sql);
            std::vector<std::pair<std::string, std::string>> refused;
            Rows t5_inside;
            stage(
                s, p, clock_at(5000),
                [&](const SqliteWorkSession &session) {
                    issued = p.compare_exchange_enrollment_control(
                        image("", false, false, std::nullopt), issue(c1));
                    const auto ap = [&](const auth::AuditEvent &e) {
                        return token(p.append_audit(e));
                    };
                    refused = {
                        {"an unnamed category", ap(audit("code_issued"))},
                        {"an empty category", ap(audit(""))},
                        {"setup_code_issued with a target", ap(audit("setup_code_issued", N))},
                        {"initial_owner_enrolled without one", ap(audit("initial_owner_enrolled"))},
                        {"an owner reference", ap({I, "", "", "", A, "", "setup_code_issued"})},
                        {"an inviter reference", ap({I, "", "", "", "", A, "setup_code_issued"})}};
                    t5_inside = rows(session, t5_sql);
                },
                false); // F4: the refused append fails the stage; everything rolls back
            stage(s, p, nullptr,
                  [&](auto &) { no_clock = p.append_audit(audit("setup_code_issued")); });
            is(token(*issued), "staged", "R33 P9 staged before the refusals");
            for (const auto &[what, t] : refused)
                is(t, "unavailable", "R33 " + what);
            is(token(*no_clock), "unavailable", "R33 no stage clock");
            is(token(p.append_audit(audit("setup_code_issued"))), "unavailable", "R33 unbound");
            require(t5_inside == t5_before, "R33: the refused appends staged no row");
            require(rows(s, t2_sql) == t2_before && rows(s, t5_sql) == t5_before,
                    "R33: after the rollback T2 and T5 are as before");
        });
    }
    // R36p (GE G9, F4; 1409.1): one bound execution stages P9 issue and P14 append on its own
    // transaction. Positive control: both rows are visible there, whole. After the rollback T2
    // and T5 equal the pre-state, whole. R36h (the real host on a production-head store, F5
    // mismatch) is #1306's (1409.1).
    void R36p_same_transaction() {
        scenario([] {
            V27Store s;
            control(s, "rev-1", 0, c1);
            s.sql("INSERT INTO main.subathon_identity_security_audit "
                  "VALUES(?,1,'setup_code_issued',?,NULL,NULL,NULL,1000)",
                  {af::blob(I), af::blob("op-1")});
            const auto t2_before = rows(s, t2_sql), t5_before = rows(s, t5_sql);
            id::SqlIdentityProducers p;
            std::optional<Write> issued, audited;
            Rows t2_inside, t5_inside;
            stage(
                s, p, clock_at(5000),
                [&](const SqliteWorkSession &session) {
                    issued = p.compare_exchange_enrollment_control(image("rev-1", false, false, c1),
                                                                   issue(c2));
                    audited = p.append_audit(audit("setup_code_issued"));
                    t2_inside = rows(session, t2_sql);
                    t5_inside = rows(session, t5_sql);
                },
                false);
            is(token(*issued), "staged", "R36p P9 issue");
            is(token(*audited), "staged", "R36p P14 append");
            require(t2_inside.size() == 1 && t2_inside[0].size() == 6 && hex64(t2_inside[0][1]) &&
                        t2_inside[0][1] != "rev-1",
                    "R36p: the staged T2 row has a new 64-hex revision");
            require(t2_inside[0] ==
                        QStringList{"I", t2_inside[0][1], "0", QString(64, '2'), "5000", "905000"},
                    "R36p: the staged T2 row holds c2, open");
            require(t5_inside.size() == 2 && t5_inside[0] == t5_before.value(0) &&
                        t5_inside[1].size() == 8 && hex64(t5_inside[1][3]),
                    "R36p: one staged T5 row with a 64-hex operation reference");
            require(t5_inside[1] == QStringList{"I", "2", "setup_code_issued", t5_inside[1][3],
                                                "NULL", "NULL", "NULL", "5000"},
                    "R36p: the staged T5 row");
            require(rows(s, t2_sql) == t2_before, "R36p: T2 as before after the rollback");
            require(rows(s, t5_sql) == t5_before, "R36p: T5 as before after the rollback");
        });
    }
};
QTEST_GUILESS_MAIN(Access001bTests)
#include "identity_store_tests.moc"
