// SPDX-License-Identifier: GPL-3.0-or-later
// #318 STORAGE-003 (G834-1): the Start checkpoint stage, one method per ST row of EXAMPLES.md.
// Z0 is a fresh store at the routed head 25, made by the production #1304 fresh-store entry on a
// new disposable file (storage_035 X01/X03; advisor 318.2). The clock runs on a real writer with
// the runtime rows' fakes (a scripted sampler, counting entropy, a manual scheduler), copied here
// so no shared fixture changes. Every expected value (token, SAS1, slot and root rows, timers,
// delays) is encoded field by field from the table and the grammars, never by the code under test.
#include "clock_start_checkpoint.hpp"
#include "live_fixture.hpp"
#include "sqlite_successor_catalog.hpp"

#include <deque>

namespace storage_836 {
using L = core::TimerLifecycle;
using Ph = core::CountdownPhase;
using Unavailable = sd::LiveUnavailable;
using Result = sd::TimerStartStageResult;
using Staged = std::variant<Result, WorkError>;

// ---- Fakes (runtime_tests.cpp) ----
// A reading {m, u}: m the monotonic ms, u the UTC offset.
struct Sample {
    qint64 m{0}, u{0};
};
// Each sample() takes the next scripted reading; the last one repeats.
class Sampler final : public ReferenceClockSampler {
  public:
    explicit Sampler(Sample at) : script_{at} {}
    void at(qint64 m, qint64 u) { script_ = {{m, u}}; }
    ReferenceClockSampleResult sample() override {
        const auto s = script_.front();
        if (script_.size() > 1)
            script_.pop_front();
        return ReferenceClockSample{s.m, utc(s.u)};
    }

  private:
    std::deque<Sample> script_;
};
// The n-th read gives 32 bytes of value n, so the clock's ref is E(n).
class Entropy final : public ReferenceEntropy {
  public:
    ReferenceEntropyRead read32() override {
        ReferenceEntropyRead r;
        r.bytes.fill(std::uint8_t(++reads_));
        r.received = 32;
        r.error = ReferenceEntropyError::none;
        return r;
    }

  private:
    int reads_{0};
};
// E(n): the ref of the n-th entropy read, its bytes as 64 lowercase hex characters.
inline QByteArray E(int n) { return QByteArray(32, char(n)).toHex(); }
inline std::string e(int n) { return str(E(n)); }

// Records every arm; fire() runs the armed wake. "Armed d": the one arm since the last fire is d
// and it is still armed.
class Scheduler final : public sd::LiveScheduler {
  public:
    void arm(std::int64_t delay_ms, std::function<void()> wake) override {
        arms_.push_back(delay_ms);
        wake_ = std::move(wake);
    }
    void cancel() override { wake_ = nullptr; }
    void fire() {
        require(bool(wake_), "A wake is armed");
        auto wake = std::move(wake_);
        wake_ = nullptr;
        arms_.clear();
        wake();
    }
    bool armed() const { return bool(wake_); }
    const std::vector<qint64> &arms() const { return arms_; }

  private:
    std::vector<qint64> arms_;
    std::function<void()> wake_;
};

// One server process: its writer on the store, the fakes and the clock. The configuration port
// answers K with F0's configuration, and nullopt for any other ref.
struct Process {
    Process(const QString &path, Entropy &entropy, Sample at) : sampler(at) {
        require(writer.open(path, StorageLimits{}) == StorageError::none,
                "The process writer opens the store");
        clock = std::make_unique<sd::LiveClock>(
            writer, sd::LiveClockPorts{sampler, entropy, scheduler,
                                       [](const std::string &ref) -> std::optional<sd::LiveConfig> {
                                           if (ref != "K")
                                               return std::nullopt;
                                           return sd::LiveConfig{"K", config()};
                                       }});
    }
    SqliteWriter writer;
    Sampler sampler;
    Scheduler scheduler;
    std::unique_ptr<sd::LiveClock> clock;
};

// ---- Works on the process writer (runtime_tests.cpp) ----
// One probe work: it runs after every earlier work and its completion. False when the writer
// admits no more work.
inline bool probe(Process &p) {
    auto done = std::make_shared<bool>(false);
    if (p.writer.enqueue_work(
            [](SqliteWorkContext context) -> QVariant {
                context.begin().rollback();
                return {};
            },
            [done](SqliteWorkResult) { *done = true; }) != StorageError::none)
        return false;
    require(QTest::qWaitFor([done] { return *done; }, s41::timeout_ms), "The probe completes");
    return true;
}
// Lets the clock's works and the works their completions queue finish.
inline void settle(Process &p) {
    for (int i = 0; i < 4 && probe(p); ++i) {
    }
}
inline SqlRows query(SqliteWriter &writer, const QString &sql,
                     const QList<QVariant> &bindings = {}) {
    auto rows = std::make_shared<SqlRows>();
    const auto result = qt_test_support::run_work(
        writer,
        [rows, sql, bindings](SqliteWorkContext context) -> QVariant {
            const auto s = context.begin();
            *rows = s.execute({sql, bindings});
            s.rollback();
            return {};
        },
        s41::timeout_ms);
    require(result.transaction == TransactionOutcome::rolled_back &&
                result.error == WorkError::not_committed,
            "The inspection read succeeds");
    return *rows;
}
inline SqlRows query(Process &p, const QString &sql, const QList<QVariant> &bindings = {}) {
    return query(p.writer, sql, bindings);
}
// The committed head as a snapshot: typed row, envelope and balances.
inline ApplicationStateSnapshot current(Process &p) {
    const auto heads = query(p, "SELECT token FROM subathon_app_head");
    require(heads.size() == 1, "One head");
    const auto token = heads.front()[0].toByteArray();
    const auto r = query(p,
                         "SELECT format_ref,document,configuration_ref,lifecycle,phase,"
                         "main_remaining_ms,grace_remaining_ms,awaiting_confirmation,"
                         "time_debt_ms FROM subathon_app_states WHERE token=?",
                         {token});
    require(r.size() == 1, "One state row for the head");
    const auto &x = r.front();
    ApplicationStateSnapshot s{str(token),
                               {str(x[0].toByteArray()), x[1].toByteArray()},
                               str(x[2].toByteArray()),
                               {L(x[3].toInt()), Ph(x[4].toInt()), x[5].toLongLong(),
                                x[6].toLongLong(), x[7].toLongLong() != 0},
                               x[8].toLongLong(),
                               {}};
    for (const auto &b : query(p,
                               "SELECT balance_kind,target_ref,units FROM subathon_app_balances "
                               "WHERE token=? ORDER BY balance_kind,target_ref",
                               {token}))
        s.balances.push_back(
            {ApplicationBalanceKind(b[0].toInt()), str(b[1].toByteArray()), b[2].toLongLong()});
    return s;
}
// Every row a live work may write: head, state and evidence counts, and the whole slot row.
inline SqlRows closure(Process &p) {
    return query(p,
                 "SELECT (SELECT token FROM subathon_app_head),"
                 "(SELECT count(*) FROM subathon_app_states),"
                 "(SELECT count(*) FROM subathon_app_balances),"
                 "(SELECT count(*) FROM subathon_clock_evidence),* FROM subathon_clock_checkpoint");
}

// ---- Z0 ----
// An empty store at the routed head N = 29: the production fresh-store entry on a new disposable
// file; it commits and closes its writer.
class Z0 final {
  public:
    Z0() {
        SqliteWriter writer;
        require(writer.open(file_.path(), s3::setup_profile) == StorageError::none,
                "Z0: the writer opens the new disposable path");
        s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                               return sd::enqueue_fresh_store(writer, {}, std::move(done));
                           }),
                           29, 29);
    }
    QString path() const { return file_.path(); }
    QByteArray seal() const { return file_.seal(); }

  private:
    s3::DisposableFile file_;
};

// ---- The table's values ----
// A0 with the issued observation, configuration document {configuration, K} "configuration",
// policy ref P and the row's balances.
inline sd::TimerStartStage a0(const sd::LiveStartObservation &observation,
                              std::vector<ApplicationBalance> balances = {}) {
    return {{"I", "T", "L", {"S", "J"}, "K", head_a, utc(0)},
            observation,
            {{RetainedKind::configuration, "K"}, "configuration", std::nullopt},
            "P",
            std::move(balances)};
}
// D6: "timer-start-" + hex SHA-256 of the operation document of {S, J}: version 1, then each
// ref as a big-endian i64 length and its bytes.
inline QByteArray start_token() {
    QByteArray document = s41::be64(1);
    for (const QByteArray &r : {QByteArray("S"), QByteArray("J")})
        document += s41::be64(r.size()) + r;
    return "timer-start-" + s41::sha256(document).toHex();
}
// ST1's SAS1: K, no basis, E1, E2, u 0, no segments, P, Active Main 10,000 Grace 3,000, not
// awaiting, debt 0, then the balances (kind byte, target ref, i64 units).
inline QByteArray start_sas1(const std::vector<ApplicationBalance> &balances) {
    QByteArray d("SAS1");
    d += s41::ref("K") + QByteArray(1, '\0') + s41::ref(E(1)) + s41::ref(E(2)) + s41::be64(utc(0)) +
         s41::be32(0) + s41::ref("P");
    d += char(L::Active);
    d += char(Ph::Main);
    d += s41::be64(10'000) + s41::be64(3'000) + QByteArray(1, '\0');
    d += s41::be64(0) + s41::be32(quint32(balances.size()));
    for (const auto &b : balances)
        d += char(b.kind) + s41::ref(QByteArray::fromStdString(b.target_ref)) + s41::be64(b.units);
    return d;
}
// The form-0 slot document: I, T, L, P, the observation, the clock lineage, "timer-start".
inline s41::SlotSpec start_slot(const QByteArray &observation, const QByteArray &clock) {
    s41::SlotSpec s;
    s.installation = "I";
    s.timer = "T";
    s.lineage = "L";
    s.policy = "P";
    s.observation = observation;
    s.clock = clock;
    s.provenance = "timer-start";
    return s;
}
// The slot document after a live write at UTC offset `at` with `elapsed`, no pause.
inline QByteArray live_slot(const QByteArray &observation, const QByteArray &clock, qint64 at,
                            qint64 elapsed) {
    auto s = start_slot(observation, clock);
    s.utc = utc(at);
    s.elapsed = elapsed;
    return s41::slot_document(s);
}

// ---- Checks ----
// Cells as text: NULL, an integer, or the hex of a reference or document.
inline QStringList cells(const SqlRow &row) {
    QStringList out;
    for (const auto &v : row) {
        if (v.isNull())
            out << "NULL";
        else if (v.typeId() == QMetaType::QByteArray || v.typeId() == QMetaType::QString)
            out << "x'" + QString::fromLatin1(v.toByteArray().toHex()) + "'";
        else
            out << QString::number(v.toLongLong());
    }
    return out;
}
inline void expect_rows(const SqlRows &rows, const SqlRows &expected, const QString &what) {
    QStringList got, want;
    for (const auto &r : rows)
        got << cells(r).join(',');
    for (const auto &r : expected)
        want << cells(r).join(',');
    require(got == want,
            what + QString(":\n got  [%1]\n want [%2]").arg(got.join("; "), want.join("; ")));
}
inline QString name(const Staged &r) {
    if (const auto *v = std::get_if<Result>(&r))
        return QString("result %1").arg(int(*v));
    return QString("WorkError %1").arg(int(std::get<WorkError>(r)));
}
inline void expect_result(const Staged &r, Result expected, const QString &what) {
    const auto *v = std::get_if<Result>(&r);
    require(v && *v == expected,
            what + QString(": result %1, got %2").arg(int(expected)).arg(name(r)));
}
inline void expect_armed(Process &p, qint64 delay, const QString &what) {
    require(p.scheduler.armed() && p.scheduler.arms() == std::vector<qint64>{delay},
            what + QString(": armed %1").arg(delay));
}
inline void expect_running(Process &p, const QString &what) {
    const auto u = p.clock->unavailable();
    require(!u, what + QString(": unavailable() is empty, got %1").arg(u ? int(*u) : -1));
}
// The slot S(g, r) with Main, Grace and the whole document.
inline void expect_slot(Process &p, qint64 generation, qint64 revision, qint64 main, qint64 grace,
                        const QByteArray &document, const QString &what) {
    const auto r = query(p, "SELECT generation,revision,pending_revision,pending_ordinal,main_ms,"
                            "grace_ms,document FROM subathon_clock_checkpoint");
    require(r.size() == 1, what + ": one slot row");
    expect_rows(r, {{generation, revision, QVariant(), QVariant(), main, grace, document}},
                what + ": slot S(g,r), no pending, Main, Grace and document");
}
// The head moved from `basis` to a new token with exactly `timer` and SAS1 `document`.
inline void expect_moved(Process &p, const QByteArray &basis, const QByteArray &document,
                         const core::TimerState &timer, const QString &what) {
    const auto h = current(p);
    const auto token = QByteArray::fromStdString(h.token);
    require(token != basis, what + ": the head moved");
    require(same(h, state(token, document, timer)),
            what + ": the new head's typed row and SAS1 document, got " + describe(h.timer));
}

// ---- Steps ----
// One work on `writer` that runs the stage and then commits whatever it answered, so any row a
// refused stage wrote would reach the file.
inline Staged stage(SqliteWriter &writer, const sd::TimerStartStage &input) {
    auto out = std::make_shared<std::optional<Staged>>();
    const auto result = qt_test_support::run_work(
        writer,
        [&input, out](SqliteWorkContext context) -> QVariant {
            const auto s = context.begin();
            out->emplace(sd::stage_timer_start(s, input));
            s.commit();
            return 1;
        },
        s41::timeout_ms);
    require(result.transaction == TransactionOutcome::committed &&
                result.error == WorkError::none && out->has_value(),
            QString("The stage's work commits (transaction %1, error %2)")
                .arg(int(result.transaction))
                .arg(int(result.error)));
    return **out;
}
// Z0's normal entry (not_started), then issue_start() at (0, 0): observation E2, lineage E1, u 0.
inline sd::LiveStartObservation issue(Process &p, const QString &what) {
    p.clock->enter();
    settle(p);
    const auto u = p.clock->unavailable();
    require(u == Unavailable::not_started, what + ": not_started before the Start");
    const auto start = p.clock->issue_start();
    const auto *s = std::get_if<sd::LiveStartObservation>(&start);
    require(s && s->observation_ref == e(2) && s->clock_lineage == e(1) && s->utc_ms == utc(0),
            what + ": start observation E2, lineage E1, u 0");
    return *s;
}
// ST1's Start: A0 with the issued observation, staged and committed.
inline sd::LiveStartObservation start(Process &p, const QString &what,
                                      std::vector<ApplicationBalance> balances = {}) {
    const auto o = issue(p, what);
    expect_result(stage(p.writer, a0(o, std::move(balances))), Result::staged, what);
    return o;
}
// ST1's whole store: head, state, slot, root and the retained configuration.
inline void expect_started(Process &p, const std::vector<ApplicationBalance> &balances,
                           const QString &what) {
    const auto token = start_token();
    expect_rows(query(p, "SELECT singleton,token FROM subathon_app_head"), {{1, token}},
                what + ": the head");
    expect_rows(query(p, "SELECT count(*) FROM subathon_app_states"), {{1}},
                what + ": one state row");
    const ApplicationStateSnapshot expected{
        str(token), {w2::state_format, start_sas1(balances)}, "K", head_a, 0, balances};
    require(same(current(p), expected),
            what + ": the head's typed row, SAS1 document and balances");
    expect_rows(query(p, "SELECT singleton,base_token,configuration_ref,format_version,generation,"
                         "revision,root_ordinal,pending_revision,pending_ordinal,main_ms,grace_ms,"
                         "cadence_ms,ledger_revision,document FROM subathon_clock_checkpoint"),
                {{1, token, QByteArray("K"), 1, 1, 1, 0, QVariant(), QVariant(), 10'000, 3'000,
                  1'000, 0, s41::initial_slot(start_slot(E(2), E(1)))}},
                what + ": the slot S(1,1)");
    expect_rows(
        query(p, "SELECT revision,ordinal,kind,installation_ref,timer_ref,lineage_ref,base_token,"
                 "configuration_ref,ledger_revision,operation_scope,operation_ref,episode_ref,"
                 "schedule_id,nominal_ms,fold_run,member_count,link_revision,link_ordinal,"
                 "page_no,format_version,document FROM subathon_clock_evidence"),
        {{1,
          0,
          0,
          QByteArray("I"),
          QByteArray("T"),
          QByteArray("L"),
          token,
          QByteArray("K"),
          0,
          QByteArray("S"),
          QByteArray("J"),
          QVariant(),
          QVariant(),
          QVariant(),
          QVariant(),
          1,
          QVariant(),
          QVariant(),
          QVariant(),
          1,
          s41::root_document("S", "J", token, token, {0, 0, 1, 1})}},
        what + ": the root (1,0)");
    expect_rows(query(p, "SELECT reference,document FROM subathon_retained_configurations"),
                {{QByteArray("K"), QByteArray("configuration")}},
                what + ": the retained configuration K");
}
// A row that answers `expected` on Z0 and leaves the store file unchanged.
template <class Change>
void expect_refused_on_z0(Change change, Result expected, const QString &what) {
    Z0 store;
    const auto before = store.seal();
    {
        Entropy entropy;
        Process p(store.path(), entropy, {0, 0});
        auto input = a0(issue(p, what));
        change(input);
        expect_result(stage(p.writer, input), expected, what);
    }
    require(store.seal() == before, what + ": no write (the store file is unchanged)");
}

class Storage836StartTests final : public QObject {
    Q_OBJECT

  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void st01_staged() {
        row([] {
            Z0 store;
            Entropy entropy;
            Process p(store.path(), entropy, {0, 0});
            (void)start(p, "ST1");
            expect_started(p, {}, "ST1");
        });
    }
    void st02_balance_seed() {
        row([] {
            Z0 store;
            Entropy entropy;
            Process p(store.path(), entropy, {0, 0});
            const std::vector<ApplicationBalance> seed{{ApplicationBalanceKind::score, "R0", 0}};
            (void)start(p, "ST2", seed);
            expect_started(p, seed, "ST2");
        });
    }
    void st03_clock_adopts_the_head() {
        row([] {
            Z0 store;
            Entropy entropy;
            Process p(store.path(), entropy, {0, 0});
            (void)start(p, "ST3");
            const auto before = closure(p);
            p.clock->started();
            settle(p);
            require(closure(p) == before, "ST3: started() writes nothing");
            expect_armed(p, 1'000, "ST3 after the read");
            p.sampler.at(1'000, 1'000);
            p.scheduler.fire();
            settle(p);
            require(QByteArray::fromStdString(current(p).token) == start_token(),
                    "ST3: the heartbeat keeps the Start head");
            expect_slot(p, 2, 1, 9'000, 3'000, live_slot(E(3), E(1), 1'000, 1'000),
                        "ST3 heartbeat");
            expect_running(p, "ST3");
        });
    }
    void st04_survive_a_restart() {
        row([] {
            Z0 store;
            Entropy entropy;
            SqlRows killed;
            {
                Process p1(store.path(), entropy, {0, 0});
                (void)start(p1, "ST4");
                p1.clock->started();
                settle(p1);
                p1.sampler.at(1'000, 1'000);
                p1.scheduler.fire();
                settle(p1);
                expect_slot(p1, 2, 1, 9'000, 3'000, live_slot(E(3), E(1), 1'000, 1'000),
                            "ST4 heartbeat");
                p1.sampler.at(1'600, 1'600);
                killed = closure(p1);
            } // P1 is killed at m 1,600
            Process p2(store.path(), entropy, {0, 60'000});
            require(closure(p2) == killed, "ST4: the kill wrote nothing");
            p2.clock->enter();
            settle(p2);
            const auto t = timer(L::Active, Ph::Main, 9'000, 3'000);
            // P2's entropy continues: its lineage is E4 and its anchor observation E5.
            expect_moved(p2, start_token(),
                         sas1(start_token(), E(4), E(5), 60'000, {{1'000, 1'000, false}}, t), t,
                         "ST4 P2 anchor");
            expect_slot(p2, 3, 2, 9'000, 3'000, live_slot(E(5), E(4), 60'000, 0), "ST4 P2 anchor");
            expect_armed(p2, 1'000, "ST4 P2");
        });
    }
    void st05_restart_before_the_first_heartbeat() {
        row([] {
            Z0 store;
            Entropy entropy;
            SqlRows killed;
            {
                Process p1(store.path(), entropy, {0, 0});
                (void)start(p1, "ST5");
                p1.clock->started();
                settle(p1);
                p1.sampler.at(400, 400);
                killed = closure(p1);
            } // P1 is killed at m 400
            Process p2(store.path(), entropy, {0, 60'000});
            require(closure(p2) == killed, "ST5: the kill wrote nothing");
            p2.clock->enter();
            settle(p2);
            // P2's entropy continues: its lineage is E3 and its anchor observation E4.
            expect_moved(p2, start_token(), sas1(start_token(), E(3), E(4), 60'000, {}, head_a),
                         head_a, "ST5 P2 anchor");
            expect_slot(p2, 2, 2, 10'000, 3'000, live_slot(E(4), E(3), 60'000, 0), "ST5 P2 anchor");
            expect_armed(p2, 1'000, "ST5 P2");
        });
    }
    void st06_observation_mismatch() {
        row([] {
            expect_refused_on_z0([](sd::TimerStartStage &s) { s.observation.utc_ms = utc(1); },
                                 Result::observation_mismatch, "ST6");
        });
    }
    void st07_invalid_input_configuration() {
        row([] {
            expect_refused_on_z0(
                [](sd::TimerStartStage &s) { s.configuration.key.reference = "K2"; },
                Result::invalid_input, "ST7");
        });
    }
    void st08_invalid_input_ready_head() {
        row([] {
            expect_refused_on_z0(
                [](sd::TimerStartStage &s) {
                    s.admitted.timer_state = timer(L::Ready, Ph::Main, 10'000, 3'000);
                },
                Result::invalid_input, "ST8");
        });
    }
    void st09_invalid_input_policy_ref() {
        row([] {
            expect_refused_on_z0([](sd::TimerStartStage &s) { s.policy_revision_ref = ""; },
                                 Result::invalid_input, "ST9");
        });
    }
    void st10_second_stage_on_the_started_store() {
        row([] {
            Z0 store;
            sd::LiveStartObservation o;
            {
                Entropy entropy;
                Process p(store.path(), entropy, {0, 0});
                o = start(p, "ST10");
            }
            const auto before = store.seal();
            {
                SqliteWriter writer;
                require(writer.open(store.path(), StorageLimits{}) == StorageError::none,
                        "ST10: the writer opens the started store");
                expect_result(stage(writer, a0(o)), Result::store_refused, "ST10 same observation");
                auto e3 = o;
                e3.observation_ref = e(3);
                require(e3.utc_ms == utc(0), "ST10: E3 carries A0's UTC u 0");
                expect_result(stage(writer, a0(e3)), Result::store_refused, "ST10 observation E3");
            }
            require(store.seal() == before, "ST10: the store bytes are unchanged");
        });
    }
    void st11_retained_configuration_refused() {
        row([] {
            Z0 store;
            {
                // One configuration row R as retain_server_file leaves it: {configuration, R},
                // its rules document, no configuration link.
                SqliteWriter writer;
                require(writer.open(store.path(), StorageLimits{}) == StorageError::none,
                        "ST11: the retention writer opens Z0");
                const auto result = qt_test_support::run_work(
                    writer,
                    [](SqliteWorkContext context) -> QVariant {
                        const auto s = context.begin();
                        require(SqliteRetainedContextStore(s).retain(
                                    {{RetainedKind::configuration, "R"},
                                     "configuration",
                                     std::nullopt}) == RetainDisposition::inserted,
                                "ST11: R is retained");
                        s.commit();
                        return 1;
                    },
                    s41::timeout_ms);
                require(result.transaction == TransactionOutcome::committed,
                        "ST11: the retention commits");
            }
            const auto before = store.seal();
            {
                Entropy entropy;
                Process p(store.path(), entropy, {0, 0});
                expect_result(stage(p.writer, a0(issue(p, "ST11"))), Result::store_refused, "ST11");
            }
            require(store.seal() == before, "ST11: no write (the store file seal is unchanged)");
        });
    }
};

} // namespace storage_836

QTEST_GUILESS_MAIN(storage_836::Storage836StartTests)
#include "start_tests.moc"
