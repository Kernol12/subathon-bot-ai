// SPDX-License-Identifier: GPL-3.0-or-later
// #1328 STORAGE-003b live clock runtime: one method per RT row of EXAMPLES.md. The clock runs on
// a real writer over the store rows' disposable v22 stores, with a scripted sampler, counting
// entropy and a manual scheduler; RT19 runs QtLiveScheduler on the event loop. Every expected
// value (timers, segments, SAS1 documents, slot rows, delays) is derived by hand from the table.
#include "../support/sqlite_account_sessions_fixture.hpp"
#include "live_clock.hpp"
#include "live_fixture.hpp"

#include <deque>

namespace storage_836 {
using L = core::TimerLifecycle;
using Ph = core::CountdownPhase;
using Unavailable = sd::LiveUnavailable;
using ClockResult = std::variant<sd::LiveCut, Unavailable>;

// Waits for one clock state that no store outcome reports (RT13).
inline constexpr int clock_wait_ms = 30'000;

// ---- Fakes ----
// A reading {m, u}: m the monotonic ms, u the UTC offset.
struct Sample {
    qint64 m{0}, u{0};
};
// Each sample() takes the next scripted reading; the last one repeats.
class Sampler final : public ReferenceClockSampler {
  public:
    explicit Sampler(Sample at) : script_{at} {}
    void at(qint64 m, qint64 u) { script_ = {{m, u}}; }
    void script(std::initializer_list<Sample> readings) { script_ = readings; }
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

// Records every arm; fire() runs the armed wake. "Armed d": the one arm since the last fire or
// mark is d and it is still armed. "Nothing armed": no wake is armed (cancelled or never armed).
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
    void mark() { arms_.clear(); }
    bool armed() const { return bool(wake_); }
    const std::vector<qint64> &arms() const { return arms_; }

  private:
    std::vector<qint64> arms_;
    std::function<void()> wake_;
};

// One server process: its writer on the store, the fakes and the clock. The configuration
// port answers F0's configuration K with `config`, and nullopt for any other ref.
struct Process {
    Process(const QString &path, Entropy &entropy, Sample at,
            std::optional<core::TimerConfig> config = storage_836::config(),
            StorageLimits limits = {})
        : sampler(at) {
        require(writer.open(path, limits) == StorageError::none,
                "The process writer opens the store");
        clock = std::make_unique<sd::LiveClock>(
            writer,
            sd::LiveClockPorts{sampler, entropy, scheduler,
                               [config](const std::string &ref) -> std::optional<sd::LiveConfig> {
                                   if (!config || ref != "K")
                                       return std::nullopt;
                                   return sd::LiveConfig{"K", *config};
                               }});
    }
    SqliteWriter writer;
    Sampler sampler;
    Scheduler scheduler;
    std::unique_ptr<sd::LiveClock> clock;
};

// ---- Works on the process writer ----
// One probe work: it runs after every earlier work and its completion (sqlite_writer.cpp:1625).
// False when the writer admits no more work.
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
// Lets the clock's works and the works their completions queue (at most three deep) finish.
inline void settle(Process &p) {
    for (int i = 0; i < 4 && probe(p); ++i) {
    }
}
inline SqlRows query(Process &p, const QString &sql, const QList<QVariant> &bindings = {}) {
    auto rows = std::make_shared<SqlRows>();
    const auto result = qt_test_support::run_work(
        p.writer,
        [rows, sql, bindings](SqliteWorkContext context) -> QVariant {
            const auto s = context.begin();
            *rows = s.execute({sql, bindings});
            s.rollback();
            return {};
        },
        s41::timeout_ms);
    // A body that rolls back and returns: rolled_back, not_committed
    // (writer-transactions-v1.md:173).
    require(result.transaction == TransactionOutcome::rolled_back &&
                result.error == WorkError::not_committed,
            "The inspection read succeeds");
    return *rows;
}
// Runs `body` inside one work on the process writer (a writer's unit, as #1121's owner).
inline void in_work(Process &p, const std::function<void(const SqliteWorkSession &)> &body) {
    const auto result = qt_test_support::run_work(
        p.writer,
        [body](SqliteWorkContext context) -> QVariant {
            const auto s = context.begin();
            body(s);
            s.rollback();
            return {};
        },
        s41::timeout_ms);
    require(result.transaction == TransactionOutcome::rolled_back &&
                result.error == WorkError::not_committed,
            "The unit's work runs");
}

inline s41::Slot slot(Process &p) {
    const auto r = query(p, "SELECT generation,revision,pending_revision,pending_ordinal,"
                            "base_token,configuration_ref,main_ms,grace_ms,document "
                            "FROM subathon_clock_checkpoint");
    require(r.size() == 1, "One slot row");
    const auto &x = r.front();
    return {x[0].toLongLong(), x[1].toLongLong(),  s41::opt(x[2]),
            s41::opt(x[3]),    x[4].toByteArray(), x[5].toByteArray(),
            x[6].toLongLong(), x[7].toLongLong(),  x[8].toByteArray()};
}
// The committed head as a snapshot: typed row, envelope and balances.
inline ApplicationStateSnapshot current(Process &p) {
    const auto heads = query(p, "SELECT token FROM subathon_app_head");
    require(heads.size() == 1, "One head");
    const auto token = heads.front()[0].toByteArray();
    const auto r = query(p,
                         "SELECT format_ref,document,configuration_ref,lifecycle,phase,"
                         "main_remaining_ms,grace_remaining_ms,awaiting_confirmation,time_debt_ms "
                         "FROM subathon_app_states WHERE token=?",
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

// ---- Expectations ----
inline void expect_slot(Process &p, qint64 generation, qint64 revision, qint64 main, qint64 grace,
                        const QByteArray &document, const QString &what) {
    const auto s = slot(p);
    require(s.generation == generation && s.revision == revision && s.main == main &&
                s.grace == grace && !s.pending_revision && !s.pending_ordinal,
            what + QString(": slot S(%1,%2) Main %3 Grace %4, expected S(%5,%6) Main %7 Grace %8")
                       .arg(s.generation)
                       .arg(s.revision)
                       .arg(s.main)
                       .arg(s.grace)
                       .arg(generation)
                       .arg(revision)
                       .arg(main)
                       .arg(grace));
    require(s.document == document, what + ": the slot document");
}
// The head moved from `basis` to a new token with exactly `timer` and `document`; returns it.
inline QByteArray expect_moved(Process &p, const QByteArray &basis, const QByteArray &document,
                               const core::TimerState &timer, const QString &what) {
    const auto h = current(p);
    const auto token = QByteArray::fromStdString(h.token);
    require(token != basis, what + ": the head moved");
    require(same(h, state(token, document, timer)),
            what + ": the new head's typed row and SAS1 document, got " + describe(h.timer));
    return token;
}
inline void expect_armed(Process &p, qint64 delay, const QString &what) {
    QStringList arms;
    for (const auto d : p.scheduler.arms())
        arms << QString::number(d);
    require(p.scheduler.armed() && p.scheduler.arms() == std::vector<qint64>{delay},
            what + QString(": armed %1, got arms [%2], armed %3")
                       .arg(delay)
                       .arg(arms.join(','))
                       .arg(p.scheduler.armed()));
}
inline void expect_unarmed(Process &p, const QString &what) {
    require(!p.scheduler.armed(), what + ": nothing armed");
}
inline QString name(const std::optional<Unavailable> &u) {
    return u ? QString::number(int(*u)) : QString("running");
}
inline void expect_unavailable(Process &p, Unavailable expected, const QString &what) {
    const auto u = p.clock->unavailable();
    require(u == expected,
            what + QString(": unavailable %1, got %2").arg(int(expected)).arg(name(u)));
}
inline void expect_refused(const ClockResult &r, Unavailable expected, const QString &what) {
    const auto *u = std::get_if<Unavailable>(&r);
    require(u && *u == expected, what + QString(": project gives %1, got %2")
                                            .arg(int(expected))
                                            .arg(u ? QString::number(int(*u)) : QString("a cut")));
}
inline void expect_cut(const ClockResult &r, const sd::LiveCut &expected, const QString &what) {
    const auto *c = std::get_if<sd::LiveCut>(&r);
    require(c != nullptr,
            what + QString(": a cut, got unavailable %1")
                       .arg(c ? QString() : QString::number(int(std::get<Unavailable>(r)))));
    require(c->head_token == expected.head_token && c->clock_lineage == expected.clock_lineage &&
                c->observation_ref == expected.observation_ref && c->utc_ms == expected.utc_ms,
            what + ": the cut's head, lineage, observation and UTC");
    require(same(c->segments, expected.segments),
            what + QString(": the cut's segments (%1 found)").arg(c->segments.size()));
    require(same(c->advanced, expected.advanced) && c->transitions == expected.transitions &&
                c->paused == expected.paused,
            what + ": the cut's timer, transitions and pause, got " + describe(c->advanced));
}

// ---- Steps ----
// A wake at (m, u): the scheduler fires and the clock's works settle.
inline void wake(Process &p, qint64 m, qint64 u) {
    p.sampler.at(m, u);
    p.scheduler.fire();
    settle(p);
}
// The clock's Manual pause on or off at the sampler's reading; the store outcome.
inline Live pause(Process &p, bool on) {
    auto out = std::make_shared<std::optional<Live>>();
    p.clock->set_manual_pause(on, [out](Live o) { out->emplace(std::move(o)); });
    require(QTest::qWaitFor([out] { return out->has_value(); }, s41::timeout_ms),
            "The pause completes");
    settle(p);
    return std::move(**out);
}
inline void expect_outcome(const Live &o, Write write, qint64 generation, qint64 revision,
                           const QString &what) {
    expect_write(o, write, what);
    require(o.generation == generation && o.revision == revision,
            what + QString(": S(%1,%2), got S(%3,%4)")
                       .arg(generation)
                       .arg(revision)
                       .arg(o.generation)
                       .arg(o.revision));
}

// R0: F0; process P1 at (0, 0); enter() commits the anchor (S22: head n0 = A's timer, segments
// [], S(2,2), document lineage E1, u 0, elapsed 0); armed 1,000. Returns n0's token.
inline QByteArray r0(Process &p, const QString &what) {
    p.clock->enter();
    settle(p);
    const auto n0 =
        expect_moved(p, "A", sas1("A", E(1), E(2), 0, {}, head_a), head_a, what + " R0 anchor");
    expect_slot(p, 2, 2, 10'000, 3'000, slot_doc(E(2), E(1), 0, 0), what + " R0");
    expect_armed(p, 1'000, what + " R0");
    require(!p.clock->unavailable(), what + " R0: the clock runs");
    return n0;
}

// ---- #312 command stage on the process writer (fixture.hpp Ports, with the row's clock) ----
class StagePorts final : public qt_test_support::ApplicationPortFake {
  public:
    explicit StagePorts(ApplicationClockObservation clock) : clock_(std::move(clock)) {}
    AccessDecision check(const ApplicationReferenceReadView &,
                         const OriginalApplicationCommand &) override {
        return ApplicationAccessAllowed{"H"};
    }
    bool disclose_application(const ApplicationReferenceReadView &,
                              const OriginalApplicationCommand &,
                              const RecordedApplicationBundle &) override {
        return true;
    }
    bool disclose_holds(const ApplicationReferenceReadView &, const OriginalApplicationCommand &,
                        const ApplicationHoldActiveSet &) override {
        return false;
    }
    PolicyResolution resolve(const ApplicationReferenceReadView &,
                             const OriginalApplicationCommand &, const ApplicationBundleInputs &,
                             const AccessDecision &) override {
        auto policy = w2::policy;
        policy.checked_state_token = clock_.checked_head_token; // w2::policy binds F0's A
        policy.timer_config = config();
        return policy;
    }
    ClockResolution observe(const ApplicationReferenceReadView &,
                            const OriginalApplicationCommand &, const ApplicationBundleInputs &,
                            const BoundApplicationPolicy &) override {
        return clock_;
    }
    ActionResolution prepare(const ApplicationReferenceReadView &,
                             const OriginalApplicationCommand &, const ApplicationBundleInputs &,
                             const BoundApplicationPolicy &,
                             const ApplicationCalculatedProposal &) override {
        return PreparedApplicationActions{{}, "no-jobs"};
    }
    ReferenceResolution issue(ApplicationReferencePurpose purpose,
                              const ApplicationReferenceBinding &binding) override {
        return IssuedApplicationReference{
            binding, purpose == ApplicationReferencePurpose::advanced_state ? "D" : "B"};
    }

  private:
    ApplicationClockObservation clock_;
};
// One #312 command S/Q (+137 ms Main) through the real service on the process writer, on head
// `basis`; it commits head B. `observation` is the clock observation the command carries, with
// lineage E1 and the one segment {at, at, 0}.
inline void stage_command(Process &p, const QByteArray &basis, const QByteArray &observation,
                          qint64 at, const QString &what) {
    StagePorts facts({str(E(1)), str(observation), "K", "P", str(basis), utc(at), {step(at, at)}});
    auto ports = facts.ports();
    OriginalApplicationService service(p.writer, ports);
    auto out = std::make_shared<std::optional<ApplicationServiceCompletion>>();
    // The command's exact preview names the current head (w2::command names F0's A).
    auto command = w2::command;
    command.preview_state_token = str(basis);
    auto work = service.make_work(
        command, [out](ApplicationServiceCompletion c) { out->emplace(std::move(c)); });
    require(p.writer.enqueue_work(std::move(work.body), std::move(work.completion)) ==
                StorageError::none,
            what + ": the writer admits the service work");
    require(QTest::qWaitFor([out] { return out->has_value(); }, w2::timeout_ms),
            what + ": the service work completes");
    const auto &c = **out;
    require(c.transaction == TransactionOutcome::committed && c.work_error == WorkError::none &&
                c.response && c.response->disposition == ApplicationServiceDisposition::applied,
            what + QString(": the #312 stage commits the applied command (transaction %1, error "
                           "%2, failure source %3, reason %4/%5, disposition %6)")
                       .arg(int(c.transaction))
                       .arg(int(c.work_error))
                       .arg(c.failure ? int(c.failure->source) : -1)
                       .arg(c.failure ? int(c.failure->reason.index()) : -1)
                       .arg(c.failure ? std::visit([](auto r) { return int(r); }, c.failure->reason)
                                      : -1)
                       .arg(c.response ? int(c.response->disposition) : -1));
}

// RT20's W1 as #1306 stages it after Start: F0's head A and slot with the Start's lineage and
// observation, head UTC 0, the W1 slot form 0.
inline void stage_w1(Process &p, const QByteArray &lineage, const QByteArray &observation) {
    auto slot = f0().slot;
    slot.clock = lineage;
    slot.observation = observation;
    const RetainedDocument configuration{{RetainedKind::configuration, "K"}, "configuration", {}};
    const auto head = state("A", sas1({}, lineage, observation, 0, {}, head_a), head_a);
    const sd::ClockInitialCheckpoint checkpoint{
        slot.installation,
        slot.timer,
        slot.lineage,
        {"S", "J"},
        1000,
        0,
        s41::initial_slot(slot),
        s41::root_document("S", "J", "A", "A", {0, 0, 1, 1})};
    const auto result = qt_test_support::run_work(
        p.writer,
        [&](SqliteWorkContext context) -> QVariant {
            const auto s = context.begin();
            const auto staged =
                sd::stage_clock_checkpoint_initial(s, configuration, head, checkpoint);
            const auto *d = std::get_if<SqliteBundleInitialDisposition>(&staged);
            require(d && *d == SqliteBundleInitialDisposition::inserted,
                    "W1 stages head A, the slot S(1, 1) and root (1, 0)");
            s.commit();
            return 1;
        },
        s41::timeout_ms);
    require(result.transaction == TransactionOutcome::committed, "W1 commits");
}

// R988-4 (TL G2, P10): a pause whose prerequisite resync (`reread` in LiveClock::State) fails
// completes exactly once and writes no pause. Setup as RT9: head B moved by the clock's
// observation E3, then project(B) adopts B (reread). `on` switches the configuration port.
inline QByteArray adopt(Process &p, Entropy &entropy, const std::shared_ptr<bool> &on) {
    p.clock = std::make_unique<sd::LiveClock>(
        p.writer, sd::LiveClockPorts{p.sampler, entropy, p.scheduler,
                                     [on](const std::string &ref) -> std::optional<sd::LiveConfig> {
                                         if (!*on || ref != "K")
                                             return std::nullopt;
                                         return sd::LiveConfig{"K", config()};
                                     }});
    const auto n0 = r0(p, "R988-4");
    p.sampler.at(400, 400);
    require(std::holds_alternative<sd::LiveCut>(p.clock->project(current(p))),
            "R988-4: project(n0) issues E3");
    stage_command(p, n0, E(3), 400, "R988-4 stage");
    const auto b = current(p);
    require(b.token == "B", "R988-4: head B");
    p.sampler.at(500, 500);
    require(std::holds_alternative<sd::LiveCut>(p.clock->project(b)),
            "R988-4: project(B) adopts B");
    return QByteArray::fromStdString(b.token);
}
// The pause's done calls, counted. A wait that expires is the row's own failure.
inline Live counted_pause(Process &p, bool on, const QString &what) {
    auto calls = std::make_shared<int>(0);
    auto out = std::make_shared<std::optional<Live>>();
    p.clock->set_manual_pause(on, [calls, out](Live o) {
        ++*calls;
        out->emplace(std::move(o));
    });
    const bool completed = QTest::qWaitFor([calls] { return *calls > 0; }, clock_wait_ms);
    settle(p);
    require(completed, what + ": the pause completes");
    require(*calls == 1, what + QString(": done runs exactly once, got %1").arg(*calls));
    require(out->has_value() && (*out)->transaction != TransactionOutcome::committed &&
                (*out)->write == Write::none,
            what + ": not committed, nothing written");
    return std::move(**out);
}

// #1690: the clock has to read its head again (inside a work reread() finds the writer busy and
// only notes it). Then two Manual requests come in one turn: the second one meets the waiting read
// of the first. Each is answered once, and the read sets the wake by the due rule (`due`, or none).
inline void two_pauses(Process &p, bool on, sd::LiveRefusal first, std::optional<qint64> due,
                       const QString &what) {
    bool read = true;
    in_work(p, [&](const SqliteWorkSession &) { read = p.clock->reread(); });
    require(!read && !p.clock->unavailable(), what + ": the read is only noted");
    p.scheduler.mark();
    auto a = std::make_shared<std::vector<Live>>(), b = std::make_shared<std::vector<Live>>();
    p.clock->set_manual_pause(on, [a](Live o) { a->push_back(std::move(o)); });
    p.clock->set_manual_pause(on, [b](Live o) { b->push_back(std::move(o)); });
    settle(p);
    require(a->size() == 1 && a->front().refused == first && a->front().write == Write::none,
            what + ": the first pause is answered once by the store");
    require(b->size() == 1 && b->front().error == WorkError::writer_unavailable &&
                b->front().refused == sd::LiveRefusal::none && b->front().write == Write::none,
            what + ": the second pause is refused once");
    if (due)
        return expect_armed(p, *due, what);
    const auto &arms = p.scheduler.arms();
    require(!p.scheduler.armed(),
            what + QString(": nothing armed, got %1").arg(arms.empty() ? -1 : arms.back()));
}

// ---- #1692: a failed read is tried again (RT24-RT38) ----
using account_sessions_fixture::Observer;
using Answers = std::shared_ptr<std::vector<Live>>;

// A row on R0 (refs E1 and E2), with the closure that a read must leave unchanged.
struct Rig {
    explicit Rig(const QString &what, std::optional<qint64> hard_end = {})
        : p(store.file().path(), entropy, {0, 0}, config(hard_end)), n0(r0(p, what)) {
        keep();
    }
    void keep() {
        head = current(p);
        before = closure(p);
    }
    s41::Store store{f0()};
    Entropy entropy;
    Process p;
    QByteArray n0;
    ApplicationStateSnapshot head;
    SqlRows before;
};
// B: another connection holds the write lock, so every BEGIN IMMEDIATE of the process is busy.
struct Lock {
    explicit Lock(const QString &path) : other(path) { (void)other.rows("BEGIN IMMEDIATE"); }
    ~Lock() { (void)other.rows("ROLLBACK"); }
    Observer other;
};
inline QVariant no_work(SqliteWorkContext) { return {}; }
// Q: empty works until the writer answers queue_full. None of them runs before the row waits.
class Full {
  public:
    explicit Full(Process &p) : p_(p) {
        auto e = StorageError::none;
        const auto count = [done = done_](SqliteWorkResult) { ++*done; };
        while ((e = p.writer.enqueue_work(no_work, count)) == StorageError::none)
            ++admitted_;
        require(e == StorageError::queue_full, "The writer's queue is full");
    }
    void drain() {
        require(QTest::qWaitFor([this] { return *done_ == admitted_; }, s41::timeout_ms),
                "The writer's queue drains");
        settle(p_);
    }

  private:
    Process &p_;
    int admitted_{0};
    std::shared_ptr<int> done_{std::make_shared<int>(0)};
};
// The clock has to read its head again (the writer is busy inside a work).
inline void mark_read(Process &p, const QString &what) {
    bool read = true;
    in_work(p, [&](const SqliteWorkSession &) { read = p.clock->reread(); });
    require(!read && !p.clock->unavailable(), what + ": the read is only noted");
    p.scheduler.mark();
}
// Runs after every earlier work; the store is locked for the process.
inline void expect_busy(Process &p, const QString &what) {
    const auto begin = [](SqliteWorkContext c) -> QVariant { return (void)c.begin(), QVariant(); };
    const auto r = qt_test_support::run_work(p.writer, begin, s41::timeout_ms);
    require(r.transaction == TransactionOutcome::not_started && r.error == WorkError::busy,
            what + ": the store is locked");
}
// The completion of this work takes the lock, ahead of the work queued behind it.
inline void lock_next(Process &p, const QString &path, std::unique_ptr<Lock> &lock) {
    (void)p.writer.enqueue_work(no_work, [&lock, path](SqliteWorkResult) {
        try {
            lock = std::make_unique<Lock>(path);
        } catch (const std::exception &) { // the row then misses the lock
        }
    });
}
inline Answers request(Process &p, bool on) {
    auto out = std::make_shared<std::vector<Live>>();
    p.clock->set_manual_pause(on, [out](Live o) { out->push_back(std::move(o)); });
    return out;
}
inline void expect_one_refusal(const Answers &a, const QString &what) {
    require(a->size() == 1 && a->front().error == WorkError::writer_unavailable &&
                a->front().transaction != TransactionOutcome::committed &&
                a->front().refused == sd::LiveRefusal::none && a->front().write == Write::none,
            what + QString(": one refused pause, %1 answers").arg(a->size()));
}
// Not even for a moment since the last mark or fire.
inline void expect_no_arm(Process &p, const QString &what) {
    require(p.scheduler.arms().empty() && !p.scheduler.armed(), what + ": nothing was armed");
}
// The clock runs on with its cut, and its one wake is set a cadence later.
inline void expect_retry(Process &p, const QString &what) {
    require(!p.clock->unavailable(),
            what + ": the clock runs on, got unavailable " + name(p.clock->unavailable()));
    expect_armed(p, 1'000, what);
}
// The cut from the anchor at `anchor`: E1's lineage, the n-th ref, one segment, Main `main`.
inline void expect_running(Rig &r, int n, qint64 anchor, qint64 at, qint64 main, bool paused,
                           const QString &what) {
    expect_cut(r.p.clock->project(r.head),
               {r.head.token,
                e(1),
                e(n),
                utc(at),
                {step(at - anchor, at, paused)},
                timer(L::Active, Ph::Main, main, 3'000),
                {},
                paused},
               what + " project");
}
// The wake at (at, at) reads and writes nothing; then the due rule: `due`, or no wake.
inline void reads_only(Rig &r, qint64 at, std::optional<qint64> due, const QString &what) {
    wake(r.p, at, at);
    require(!r.p.clock->unavailable() && closure(r.p) == r.before, what + ": it only reads");
    due ? expect_armed(r.p, *due, what) : expect_unarmed(r.p, what);
}
// A pause at (at, at) whose read meets the full queue, which then drains.
inline Answers refused_pause(Process &p, bool on, qint64 at, const QString &what) {
    mark_read(p, what);
    p.sampler.at(at, at);
    Full full(p);
    const auto answers = request(p, on);
    expect_one_refusal(answers, what);
    expect_retry(p, what);
    full.drain();
    return answers;
}
// RT29 and RT30: a heartbeat at 9,000; the reads at 10,000, 11,000 and 12,000 meet the full
// queue, the one at 13,000 succeeds.
inline void late_end(std::optional<qint64> hard_end, const core::TimerState &end,
                     const QString &what) {
    Rig r(what, hard_end);
    auto &p = r.p;
    wake(p, 9'000, 9'000);
    expect_slot(p, 3, 2, 1'000, 3'000, slot_doc(E(3), E(1), 9'000, 9'000), what + " heartbeat");
    r.keep();
    mark_read(p, what);
    Full full(p);
    for (const qint64 at : {10'000, 11'000, 12'000}) {
        p.sampler.at(at, at);
        p.scheduler.fire();
        expect_retry(p, what + QString(" at %1").arg(at));
    }
    full.drain();
    reads_only(r, 13'000, 0, what + " retry");
    wake(p, 13'000, 13'000);
    const auto document =
        sas1(r.n0, E(1), E(4), 13'000, {{9'000, 9'000, false}, {4'000, 13'000, false}}, end);
    (void)expect_moved(p, r.n0, document, end, what + " end");
    expect_slot(p, 4, 3, end.main_remaining_ms, end.grace_remaining_ms,
                slot_doc(E(4), E(1), 13'000, 0), what + " end");
    expect_unarmed(p, what + " end");
}
// Counts the clock's static warning while it lives.
struct StopWarnings {
    StopWarnings() {
        count = 0;
        previous = qInstallMessageHandler([](auto type, const auto &context, const QString &text) {
            if (type != QtWarningMsg || text != "clock.resync.stopped")
                return previous(type, context, text);
            ++count;
        });
    }
    ~StopWarnings() { qInstallMessageHandler(previous); }
    static inline int count{0};
    static inline QtMessageHandler previous{nullptr};
};

class Storage836RuntimeTests final : public QObject {
    Q_OBJECT

  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void rt01_late_service() {
        row([] {
            s41::Store store(f0());
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0});
            const auto n0 = r0(p, "RT1");
            p.sampler.script({{1'150, 1'150}, {1'170, 1'170}});
            p.scheduler.fire();
            settle(p);
            require(current(p).token == str(n0), "RT1: a heartbeat keeps head n0");
            expect_slot(p, 3, 2, 8'850, 3'000, slot_doc(E(3), E(1), 1'150, 1'150), "RT1");
            expect_armed(p, 980, "RT1 (due 2,150)");
        });
    }
    void rt02_no_catch_up() {
        row([] {
            s41::Store store(f0());
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0});
            const auto n0 = r0(p, "RT2");
            wake(p, 3'500, 3'500);
            // One heartbeat: S(2,2) -> S(3,2); a second store work would leave S(4,2).
            require(current(p).token == str(n0), "RT2: a heartbeat keeps head n0");
            expect_slot(p, 3, 2, 6'500, 3'000, slot_doc(E(3), E(1), 3'500, 3'500), "RT2");
            expect_armed(p, 1'000, "RT2");
        });
    }
    void rt03_paused() {
        row([] {
            for (const auto hard_end : {std::optional<qint64>{}, std::optional<qint64>{9'000}}) {
                const QString what = hard_end ? "RT3 with hard end" : "RT3";
                s41::Store store(f0());
                Entropy entropy;
                Process p(store.file().path(), entropy, {0, 0}, config(hard_end));
                const auto n0 = r0(p, what);
                p.scheduler.mark();
                p.sampler.at(3'000, 3'000);
                expect_outcome(pause(p, true), Write::semantic, 3, 3, what + " pause");
                const auto t = timer(L::Active, Ph::Main, 7'000, 3'000);
                const auto n1 =
                    expect_moved(p, n0, sas1(n0, E(1), E(3), 3'000, {{3'000, 3'000, false}}, t), t,
                                 what + " pause");
                expect_slot(p, 3, 3, 7'000, 3'000, slot_doc(E(3), E(1), 3'000, 0, manual_mask),
                            what + " pause");
                if (hard_end)
                    expect_armed(p, 6'000, what);
                else
                    expect_unarmed(p, what);
                p.sampler.at(4'000, 4'000);
                expect_cut(
                    p.clock->project(current(p)),
                    {str(n1), e(1), e(4), utc(4'000), {step(1'000, 4'000, true)}, t, {}, true},
                    what + " project");
            }
        });
    }
    void rt04_hard_end_wake() {
        row([] {
            s41::Store store(f0());
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0}, config(1'500));
            const auto n0 = r0(p, "RT4");
            wake(p, 1'000, 1'000);
            require(current(p).token == str(n0), "RT4: the heartbeat keeps head n0");
            expect_slot(p, 3, 2, 9'000, 3'000, slot_doc(E(3), E(1), 1'000, 1'000), "RT4 heartbeat");
            expect_armed(p, 500, "RT4 heartbeat");
            wake(p, 1'500, 1'500);
            const auto finished = timer(L::Finished, Ph::Main, 9'000, 3'000);
            (void)expect_moved(
                p, n0,
                sas1(n0, E(1), E(4), 1'500, {{1'000, 1'000, false}, {500, 1'500, false}}, finished),
                finished, "RT4 hard end");
            expect_slot(p, 4, 3, 9'000, 3'000, slot_doc(E(4), E(1), 1'500, 0), "RT4 hard end");
            expect_unarmed(p, "RT4 hard end");
        });
    }
    void rt05_review_pending() {
        row([] {
            s41::Store store(f0());
            x3(store);
            const auto before = store.seal();
            {
                Entropy entropy;
                Process p(store.file().path(), entropy, {0, 0});
                p.clock->enter();
                settle(p);
                expect_unavailable(p, Unavailable::review_pending, "RT5");
                expect_refused(p.clock->project(current(p)), Unavailable::review_pending, "RT5");
                expect_unarmed(p, "RT5");
            }
            require(before == store.seal(), "RT5: no write");
        });
    }
    void rt06_unqualified() {
        row([] {
            s41::Store store(f0());
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0});
            (void)r0(p, "RT6");
            wake(p, 1'000, 1'000);
            expect_slot(p, 3, 2, 9'000, 3'000, slot_doc(E(3), E(1), 1'000, 1'000), "RT6 heartbeat");
            const auto before = closure(p);
            wake(p, 900, 2'000);
            require(closure(p) == before, "RT6: no store work");
            expect_unavailable(p, Unavailable::unqualified, "RT6");
            expect_unarmed(p, "RT6");
            expect_refused(p.clock->project(current(p)), Unavailable::unqualified, "RT6");
        });
    }
    void rt07_entry_after_heartbeats() {
        row([] {
            s41::Store store(f0());
            s1(store);
            Entropy entropy;
            Process p(store.file().path(), entropy, {5, 60'000});
            const auto a = current(p);
            p.clock->enter();
            // A writer's work queued behind the entry read projects before the anchor that the
            // read's completion queues behind it is acknowledged.
            std::optional<ClockResult> before_ack;
            bool armed_before_ack = true;
            in_work(p, [&](const SqliteWorkSession &) {
                before_ack = p.clock->project(a);
                armed_before_ack = p.scheduler.armed();
            });
            require(before_ack.has_value(), "RT7: the projection ran");
            expect_refused(*before_ack, Unavailable::entering, "RT7 before the anchor");
            require(!armed_before_ack, "RT7 before the anchor: nothing armed");
            settle(p);
            const auto t = timer(L::Active, Ph::Main, 9'000, 3'000);
            (void)expect_moved(p, "A", sas1("A", E(1), E(2), 60'000, {{1'000, 1'000, false}}, t), t,
                               "RT7 anchor");
            expect_slot(p, 3, 2, 9'000, 3'000, slot_doc(E(2), E(1), 60'000, 0), "RT7 anchor");
            expect_armed(p, 1'000, "RT7");
        });
    }
    void rt08_entry_no_head() {
        row([] {
            EmptyStore store;
            const auto before = store.seal();
            {
                Entropy entropy;
                Process p(store.path(), entropy, {0, 0});
                p.clock->enter();
                settle(p);
                expect_unavailable(p, Unavailable::not_started, "RT8");
                expect_refused(p.clock->project(s41::snapshot_of(f0().head)),
                               Unavailable::not_started, "RT8");
                expect_unarmed(p, "RT8");
            }
            require(before == store.seal(), "RT8: no write");
        });
    }
    void rt09_journal_hit() {
        row([] {
            s41::Store store(f0());
            seed_sources(store);
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0}, config(), w2::service_writer_limits);
            const auto n0 = r0(p, "RT9");
            p.sampler.at(400, 400);
            expect_cut(p.clock->project(current(p)),
                       {str(n0),
                        e(1),
                        e(3),
                        utc(400),
                        {step(400, 400)},
                        timer(L::Active, Ph::Main, 9'600, 3'000),
                        {},
                        false},
                       "RT9 project");
            stage_command(p, n0, E(3), 400, "RT9 stage");
            const auto n1 = current(p);
            require(n1.token == "B" && same(n1.timer, timer(L::Active, Ph::Main, 9'737, 3'000)),
                    "RT9 stage: n1 Main 9,737");
            expect_slot(p, 3, 3, 9'737, 3'000, slot_doc(E(2), E(1), 0, 0), "RT9 stage");
            const auto before = closure(p);
            wake(p, 1'000, 1'000);
            require(closure(p) == before, "RT9 first wake: stale_head, no write");
            expect_armed(p, 400, "RT9 first wake (due 1,400)");
            wake(p, 1'400, 1'400);
            require(current(p).token == "B", "RT9: the heartbeat keeps head n1");
            expect_slot(p, 4, 3, 8'737, 3'000, slot_doc(E(5), E(1), 1'400, 1'000),
                        "RT9 second wake");
            expect_armed(p, 1'000, "RT9 second wake");
        });
    }
    void rt10_survive_a_restart() {
        row([] {
            s41::Store store(f0());
            Entropy entropy;
            QByteArray n0;
            SqlRows killed;
            {
                Process p1(store.file().path(), entropy, {0, 0});
                n0 = r0(p1, "RT10 P1");
                wake(p1, 1'000, 1'000);
                expect_slot(p1, 3, 2, 9'000, 3'000, slot_doc(E(3), E(1), 1'000, 1'000),
                            "RT10 heartbeat");
                p1.sampler.at(1'600, 1'600);
                killed = closure(p1);
            } // P1 is killed at m 1,600
            Process p2(store.file().path(), entropy, {0, 60'000});
            require(closure(p2) == killed, "RT10: the kill wrote nothing");
            p2.clock->enter();
            settle(p2);
            const auto t = timer(L::Active, Ph::Main, 9'000, 3'000);
            // P2's entropy continues: its lineage is E4 and its anchor observation E5.
            (void)expect_moved(p2, n0, sas1(n0, E(4), E(5), 60'000, {{1'000, 1'000, false}}, t), t,
                               "RT10 P2 anchor");
            expect_slot(p2, 4, 3, 9'000, 3'000, slot_doc(E(5), E(4), 60'000, 0), "RT10 P2 anchor");
            expect_armed(p2, 1'000, "RT10 P2");
        });
    }
    void rt11_ready_head() {
        row([] {
            auto spec = f0();
            spec.head.timer = timer(L::Ready, Ph::Main, 10'000, 3'000);
            s41::Store store(spec);
            const auto before = store.seal();
            {
                Entropy entropy;
                Process p(store.file().path(), entropy, {0, 0});
                p.clock->enter();
                settle(p);
                expect_unavailable(p, Unavailable::not_started, "RT11");
                expect_refused(p.clock->project(current(p)), Unavailable::not_started, "RT11");
                expect_unarmed(p, "RT11");
            }
            require(before == store.seal(), "RT11: no write");
        });
    }
    void rt12_finished_at_entry() {
        row([] {
            s41::Store store(f0());
            s11(store);
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 60'000});
            const auto o = QByteArray::fromStdString(current(p).token);
            p.clock->enter();
            settle(p);
            const auto finished = timer(L::Finished, Ph::Grace, 0, 0);
            const auto n = expect_moved(p, o, sas1(o, E(1), E(2), 60'000, {}, finished), finished,
                                        "RT12 anchor");
            expect_slot(p, 6, 4, 0, 0, slot_doc(E(2), E(1), 60'000, 0), "RT12 anchor");
            expect_unarmed(p, "RT12");
            p.sampler.at(10, 60'010);
            expect_cut(p.clock->project(current(p)),
                       {str(n), e(1), e(3), utc(60'010), {}, finished, {}, false}, "RT12 project");
        });
    }
    void rt13_lost_commit_acknowledgement() {
        row([] {
            s41::Store store(f0());
            Entropy entropy;
            QByteArray n0;
            {
                Process p(store.file().path(), entropy, {0, 0});
                n0 = r0(p, "RT13");
                require(
                    subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                        p.writer, Fault::lose_next_commit_ack) == StorageError::none,
                    "RT13: the lost-acknowledgement seam is installed");
                p.sampler.at(1'000, 1'000);
                p.scheduler.fire();
                require(
                    QTest::qWaitFor([&p] { return p.clock->unavailable() == Unavailable::stopped; },
                                    clock_wait_ms),
                    "RT13: the clock stops");
                settle(p);
                expect_unavailable(p, Unavailable::stopped, "RT13");
                expect_unarmed(p, "RT13");
                expect_refused(
                    p.clock->project(state(n0, sas1("A", E(1), E(2), 0, {}, head_a), head_a)),
                    Unavailable::stopped, "RT13");
            }
            store.restart();
            const auto s = store.slot();
            const bool is_new = s.generation == 3 && s.revision == 2 && s.main == 9'000 &&
                                s.document == slot_doc(E(3), E(1), 1'000, 1'000);
            const bool is_old = s.generation == 2 && s.revision == 2 && s.main == 10'000 &&
                                s.document == slot_doc(E(2), E(1), 0, 0);
            require((is_new || is_old) && s.grace == 3'000 && store.head_token() == n0,
                    "RT13: the reopened store is exactly S(3,2) Main 9,000 or S(2,2) Main 10,000");
        });
    }
    void rt14_resume() {
        row([] {
            s41::Store store(f0());
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0});
            const auto n0 = r0(p, "RT14");
            p.scheduler.mark();
            p.sampler.at(3'000, 3'000);
            expect_outcome(pause(p, true), Write::semantic, 3, 3, "RT14 (RT3) pause");
            const auto t = timer(L::Active, Ph::Main, 7'000, 3'000);
            const auto n1 =
                expect_moved(p, n0, sas1(n0, E(1), E(3), 3'000, {{3'000, 3'000, false}}, t), t,
                             "RT14 (RT3) pause");
            expect_unarmed(p, "RT14 (RT3)");
            p.sampler.at(4'000, 4'000);
            expect_cut(p.clock->project(current(p)),
                       {str(n1), e(1), e(4), utc(4'000), {step(1'000, 4'000, true)}, t, {}, true},
                       "RT14 (RT3) project");
            p.sampler.at(5'000, 8'000);
            expect_outcome(pause(p, false), Write::semantic, 4, 4, "RT14 resume");
            (void)expect_moved(p, n1, sas1(n1, E(1), E(5), 8'000, {{2'000, 8'000, true}}, t), t,
                               "RT14 resume");
            expect_slot(p, 4, 4, 7'000, 3'000, slot_doc(E(5), E(1), 8'000, 0), "RT14 resume");
            expect_armed(p, 1'000, "RT14");
        });
    }
    void rt15_rule_credit_clock_adapter() {
        row([] {
            s41::Store store(f0());
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0});
            const auto n0 = r0(p, "RT15");
            wake(p, 1'000, 1'000);
            expect_slot(p, 3, 2, 9'000, 3'000, slot_doc(E(3), E(1), 1'000, 1'000),
                        "RT15 heartbeat");
            sd::LiveRuleCreditClock adapter(*p.clock);
            const auto head = current(p);
            p.sampler.at(1'250, 1'250);
            std::optional<RuleCreditCut> cut;
            in_work(p, [&](const SqliteWorkSession &s) { cut = adapter.advance(s, head); });
            const auto t = timer(L::Active, Ph::Main, 8'750, 3'000);
            const auto advanced = state(
                n0, sas1(n0, E(1), E(4), 1'250, {{1'000, 1'000, false}, {250, 1'250, false}}, t),
                t);
            require(cut.has_value(), "RT15: advance(n0) answers");
            require(same(cut->advanced, advanced),
                    "RT15: advanced = n0 with Main 8,750 and its SAS1 (basis n0, lineage E1, "
                    "u 1,250, both segments, n0's policy ref), got " +
                        describe(cut->advanced.timer));
            require(cut->advance_explanation == "clock-observation-v1" &&
                        cut->transitions.empty() && !cut->paused,
                    "RT15: explanation clock-observation-v1, no transition, not paused");
            const auto foreign = state("Z", sas1("A", "K1", "Q", 0, {}, head_a), head_a);
            std::optional<RuleCreditCut> refused{RuleCreditCut{}};
            in_work(p, [&](const SqliteWorkSession &s) { refused = adapter.advance(s, foreign); });
            require(!refused, "RT15: a head not in the journal gives nullopt");
            expect_unavailable(p, Unavailable::reanchor_required, "RT15");
        });
    }
    void rt16_hard_end_wake_before_the_utc() {
        row([] {
            s41::Store store(f0());
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0}, config(1'500));
            const auto n0 = r0(p, "RT16");
            wake(p, 1'000, 1'000);
            expect_slot(p, 3, 2, 9'000, 3'000, slot_doc(E(3), E(1), 1'000, 1'000),
                        "RT16 heartbeat");
            expect_armed(p, 500, "RT16 heartbeat");
            const auto before = closure(p);
            wake(p, 1'500, 1'499);
            require(closure(p) == before, "RT16 early wake: no store work");
            expect_armed(p, 1, "RT16 early wake");
            wake(p, 1'501, 1'500);
            const auto finished = timer(L::Finished, Ph::Main, 9'000, 3'000);
            // The early wake wrote nothing, so the final checkpoint's observation is E4.
            (void)expect_moved(
                p, n0,
                sas1(n0, E(1), E(4), 1'500, {{1'000, 1'000, false}, {501, 1'500, false}}, finished),
                finished, "RT16 hard end");
            expect_slot(p, 4, 3, 9'000, 3'000, slot_doc(E(4), E(1), 1'500, 0), "RT16 hard end");
            expect_unarmed(p, "RT16 hard end");
        });
    }
    void rt17_foreign_head() {
        row([] {
            s41::Store store(f0());
            seed_sources(store);
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0}, config(), w2::service_writer_limits);
            const auto n0 = r0(p, "RT17");
            stage_command(p, n0, "N", 400, "RT17 stage");
            const auto n1 = current(p);
            require(n1.token == "B", "RT17 stage: n1");
            const auto before = closure(p);
            wake(p, 1'000, 1'000);
            require(closure(p) == before, "RT17 wake: stale_head, no write");
            expect_unavailable(p, Unavailable::reanchor_required, "RT17");
            expect_unarmed(p, "RT17");
            expect_refused(p.clock->project(n1), Unavailable::reanchor_required, "RT17");
        });
    }
    void rt18_configuration() {
        row([] {
            s41::Store store(f0());
            const auto before = store.seal();
            {
                Entropy entropy;
                Process p(store.file().path(), entropy, {0, 0}, std::nullopt);
                p.clock->enter();
                settle(p);
                expect_unavailable(p, Unavailable::configuration, "RT18");
                expect_unarmed(p, "RT18");
            }
            require(before == store.seal(), "RT18: no write");
        });
    }
    void rt19_qt_live_scheduler() {
        row([] {
            sd::QtLiveScheduler scheduler;
            int a = 0, b = 0, c = 0;
            scheduler.arm(50, [&a] { ++a; });
            scheduler.arm(0, [&b] { ++b; });
            require(QTest::qWaitFor([&b] { return b > 0; }, 1'000), "RT19: b runs");
            scheduler.arm(0, [&c] { ++c; });
            scheduler.cancel();
            QTest::qWait(100);
            require(
                a == 0 && b == 1 && c == 0,
                QString("RT19: b ran once, a and c never (a %1, b %2, c %3)").arg(a).arg(b).arg(c));
        });
    }
    void rt20_start() {
        row([] {
            EmptyStore store;
            Entropy entropy;
            Process p(store.path(), entropy, {0, 0});
            p.clock->enter();
            settle(p);
            const auto start = p.clock->issue_start();
            const auto *s = std::get_if<sd::LiveStartObservation>(&start);
            require(s && s->observation_ref == e(2) && s->clock_lineage == e(1) &&
                        s->utc_ms == utc(0),
                    "RT20: start observation E2, lineage E1, u 0");
            stage_w1(p, E(1), E(2));
            p.clock->started();
            settle(p);
            expect_armed(p, 1'000, "RT20 after the read");
            wake(p, 1'000, 1'000);
            require(current(p).token == "A", "RT20: the heartbeat keeps head A");
            expect_slot(p, 2, 1, 9'000, 3'000, slot_doc(E(3), E(1), 1'000, 1'000),
                        "RT20 heartbeat");
            expect_armed(p, 1'000, "RT20 heartbeat");
        });
    }
    void rt21_two_pauses_finished() {
        row([] {
            s41::Store store(f0());
            s11(store);
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 60'000});
            p.clock->enter();
            settle(p);
            const auto n = current(p);
            two_pauses(p, true, sd::LiveRefusal::finished, {}, "RT21");
            // The anchor took E1 and E2, the first pause E3.
            p.sampler.at(10, 60'010);
            expect_cut(p.clock->project(current(p)),
                       {n.token, e(1), e(4), utc(60'010), {}, n.timer, {}, false}, "RT21 project");
        });
    }
    void rt22_two_pauses_hard_end() {
        row([] {
            s41::Store store(f0());
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0}, config(1'900));
            const auto n0 = r0(p, "RT22");
            wake(p, 1'000, 1'000);
            p.sampler.at(1'800, 1'800);
            two_pauses(p, false, sd::LiveRefusal::unchanged, 100, "RT22");
            // The heartbeat took E3, the first pause E4.
            wake(p, 1'900, 1'900);
            const auto finished = timer(L::Finished, Ph::Main, 9'000, 3'000);
            (void)expect_moved(
                p, n0,
                sas1(n0, E(1), E(5), 1'900, {{1'000, 1'000, false}, {900, 1'900, false}}, finished),
                finished, "RT22 hard end");
            expect_slot(p, 4, 3, 9'000, 3'000, slot_doc(E(5), E(1), 1'900, 0), "RT22 hard end");
            expect_unarmed(p, "RT22 hard end");
        });
    }
    void rt23_two_pauses_paused() {
        for (const auto hard_end : {std::optional<qint64>{4'500}, std::optional<qint64>{}})
            row([&] {
                const QString what = hard_end ? "RT23 with hard end" : "RT23";
                s41::Store store(f0());
                Entropy entropy;
                Process p(store.file().path(), entropy, {0, 0}, config(hard_end));
                (void)r0(p, what);
                p.sampler.at(3'000, 3'000);
                expect_outcome(pause(p, true), Write::semantic, 3, 3, what + " pause");
                p.sampler.at(4'000, 4'000);
                const auto due = hard_end ? std::optional<qint64>{500} : std::nullopt;
                two_pauses(p, true, sd::LiveRefusal::unchanged, due, what);
            });
    }

    // ---- #280 (API-002) live-clock rows: TL G2 (http-api-timer-lifecycle-v1 l.194-201) ----
    // S2 (TL P05): RT12's Finished head; a Manual pause the store refuses as finished writes
    // nothing and latches nothing, and the clock keeps answering.
    void s2_finished_pause_keeps_the_clock() {
        row([] {
            s41::Store store(f0());
            s11(store);
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 60'000});
            p.clock->enter();
            settle(p);
            const auto n = current(p);
            require(n.timer.lifecycle == L::Finished, "S2: RT12's anchored Finished head");
            const auto before = closure(p);
            const auto o = pause(p, true);
            require(o.refused == sd::LiveRefusal::finished && o.write == Write::none,
                    "S2: the store refuses finished, nothing written");
            require(closure(p) == before, "S2: nothing written");
            require(!p.clock->unavailable(),
                    "S2: the clock keeps serving, got unavailable " + name(p.clock->unavailable()));
            // The anchor took E1 and E2, the pause's observation E3; the projection takes E4.
            p.sampler.at(10, 60'010);
            expect_cut(p.clock->project(current(p)),
                       {n.token, e(1), e(4), utc(60'010), {}, n.timer, {}, false}, "S2 project");
        });
    }
    void r988_4_resync_failing_otherwise() {
        row([] {
            s41::Store store(f0());
            seed_sources(store);
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 0}, config(), w2::service_writer_limits);
            const auto on = std::make_shared<bool>(true);
            const auto b = adopt(p, entropy, on);
            *on = false; // the resync finds no LiveConfig for B's configuration K
            const auto before = closure(p);
            (void)counted_pause(p, true, "R988-4 failed resync");
            require(closure(p) == before && current(p).token == str(b),
                    "R988-4 failed resync: no pause write");
        });
    }
    // ---- #1692: the clock reads again by itself ----
    void rt24_full_queue_at_pause() {
        row([] {
            Rig r("RT24");
            const auto answers = refused_pause(r.p, true, 1'000, "RT24");
            expect_running(r, 3, 0, 1'000, 9'000, false, "RT24");
            reads_only(r, 2'000, 0, "RT24 retry");
            wake(r.p, 2'000, 2'000);
            expect_slot(r.p, 3, 2, 8'000, 3'000, slot_doc(E(4), E(1), 2'000, 2'000),
                        "RT24 checkpoint");
            require(answers->size() == 1, "RT24: the refused pause does not come back");
        });
    }
    void rt25_busy_at_pause() {
        row([] {
            Rig r("RT25");
            auto &p = r.p;
            mark_read(p, "RT25");
            p.sampler.at(1'000, 1'000);
            Answers first;
            {
                Lock lock(r.store.file().path());
                first = request(p, true);
                expect_busy(p, "RT25");
                expect_one_refusal(first, "RT25");
                expect_retry(p, "RT25");
                expect_running(r, 3, 0, 1'000, 9'000, false, "RT25");
            }
            const auto second = request(p, false);
            expect_one_refusal(second, "RT25 second pause, at once");
            require(sd::LiveClockStore::read_now(p.writer).error == WorkError::not_committed,
                    "RT25: the second pause queues no read");
            settle(p);
            expect_retry(p, "RT25 second pause");
            reads_only(r, 2'000, 0, "RT25 retry");
            expect_outcome(pause(p, true), Write::semantic, 3, 3, "RT25 fresh pause");
            expect_slot(p, 3, 3, 8'000, 3'000, slot_doc(E(4), E(1), 2'000, 0, manual_mask),
                        "RT25 fresh pause");
            require(first->size() == 1 && second->size() == 1, "RT25: one answer each");
        });
    }
    void rt26_unserved_pause_on_a_finished_timer_data() {
        QTest::addColumn<bool>("busy");
        QTest::newRow("queue-full") << false;
        QTest::newRow("busy") << true;
    }
    void rt26_unserved_pause_on_a_finished_timer() {
        QFETCH(bool, busy);
        row([busy] {
            s41::Store store(f0());
            s11(store);
            Entropy entropy;
            Process p(store.file().path(), entropy, {0, 60'000});
            p.clock->enter();
            settle(p);
            const auto n = current(p);
            const auto before = closure(p);
            p.scheduler.mark();
            if (busy) {
                Lock lock(store.file().path());
                const auto answers = request(p, true);
                expect_busy(p, "RT26");
                require(answers->size() == 1 && answers->front().error == WorkError::busy &&
                            answers->front().transaction == TransactionOutcome::not_started,
                        "RT26: one busy answer");
            } else {
                Full full(p);
                expect_one_refusal(request(p, true), "RT26");
                full.drain();
            }
            expect_no_arm(p, "RT26");
            require(closure(p) == before, "RT26: no write");
            // The anchor took E1 and E2, the pause E3.
            p.sampler.at(10, 60'010);
            expect_cut(p.clock->project(n),
                       {n.token, e(1), e(4), utc(60'010), {}, n.timer, {}, false}, "RT26 project");
            require(pause(p, true).refused == sd::LiveRefusal::finished, "RT26: the next pause");
        });
    }
    void rt27_sixty_failures_stop() {
        row([] {
            Rig r("RT27");
            auto &p = r.p;
            StopWarnings warnings;
            const auto fire = [&p](qint64 failure) {
                p.sampler.at(failure * 1'000, failure * 1'000);
                p.scheduler.fire();
            };
            mark_read(p, "RT27");
            {
                Full full(p);
                fire(1);
                expect_retry(p, "RT27 failure 1, full");
                full.drain();
            }
            {
                Lock lock(r.store.file().path());
                fire(2);
                expect_busy(p, "RT27 failure 2");
                expect_retry(p, "RT27 failure 2, busy");
            }
            Full full(p);
            for (qint64 failure = 3; failure < 60; ++failure) {
                fire(failure);
                expect_retry(p, QString("RT27 failure %1").arg(failure));
            }
            require(warnings.count == 0, "RT27: no warning before failure 60");
            fire(60);
            expect_unavailable(p, Unavailable::stopped, "RT27 failure 60");
            expect_no_arm(p, "RT27 failure 60");
            expect_refused(p.clock->project(r.head), Unavailable::stopped, "RT27 failure 60");
            full.drain();
            expect_one_refusal(request(p, true), "RT27 pause after the stop");
            require(sd::LiveClockStore::read_now(p.writer).error == WorkError::not_committed,
                    "RT27: no read after the stop");
            expect_no_arm(p, "RT27 after the stop");
            require(warnings.count == 1, "RT27: clock.resync.stopped once");
            require(closure(p) == r.before, "RT27: no write");
        });
    }
    void rt28_success_sets_the_count_back() {
        row([] {
            Rig r("RT28");
            auto &p = r.p;
            p.sampler.at(3'000, 3'000);
            expect_outcome(pause(p, true), Write::semantic, 3, 3, "RT28 pause");
            r.keep();
            int refs = 3; // R0 took E1 and E2, the pause E3
            for (const qint64 from : {4, 64}) {
                const auto what = QString("RT28 from %1 s").arg(from);
                mark_read(p, what);
                Full full(p);
                p.sampler.at(from * 1'000, from * 1'000);
                const auto answers = request(p, false);
                expect_one_refusal(answers, what);
                expect_retry(p, what);
                for (auto s = from + 1; s <= from + 58; ++s) {
                    p.sampler.at(s * 1'000, s * 1'000);
                    p.scheduler.fire();
                    expect_retry(p, what + QString(", at %1 s").arg(s));
                }
                full.drain();
                const auto at = (from + 59) * 1'000;
                reads_only(r, at, {}, what + " success");
                require(answers->size() == 1, what + ": the refused resume does not come back");
                expect_running(r, ++refs, 3'000, at, 7'000, true, what);
            }
        });
    }
    void rt29_late_grace_expiry() {
        row([] { late_end({}, timer(L::Finished, Ph::Grace, 0, 0), "RT29"); });
    }
    void rt30_late_hard_end() {
        row([] { late_end(11'500, timer(L::Finished, Ph::Main, 1'000, 3'000), "RT30"); });
    }
    void rt31_full_queue_at_resume() {
        for (const auto hard_end : {std::optional<qint64>{4'500}, std::optional<qint64>{}})
            row([&] {
                const QString what = hard_end ? "RT31 with hard end" : "RT31";
                Rig r(what, hard_end);
                auto &p = r.p;
                p.sampler.at(3'000, 3'000);
                expect_outcome(pause(p, true), Write::semantic, 3, 3, what + " pause");
                r.keep();
                const auto answers = refused_pause(p, false, 4'000, what);
                expect_running(r, 4, 3'000, 4'000, 7'000, true, what);
                reads_only(r, 5'000, hard_end ? std::optional<qint64>{0} : std::nullopt,
                           what + " retry");
                require(answers->size() == 1, what + ": the refused resume does not come back");
                if (!hard_end)
                    return;
                wake(p, 5'000, 5'000);
                const auto n1 = QByteArray::fromStdString(r.head.token);
                const auto end = timer(L::Finished, Ph::Main, 7'000, 3'000);
                (void)expect_moved(p, n1, sas1(n1, E(1), E(5), 5'000, {{2'000, 5'000, true}}, end),
                                   end, what + " end");
                expect_slot(p, 4, 4, 7'000, 3'000, slot_doc(E(5), E(1), 5'000, 0, manual_mask),
                            what + " end");
                expect_unarmed(p, what + " end");
            });
    }
    void rt32_full_queue_at_start() {
        row([] {
            EmptyStore store;
            Entropy entropy;
            Process p(store.path(), entropy, {0, 0});
            p.clock->enter();
            settle(p);
            (void)p.clock->issue_start(); // E1 and E2, as RT20
            stage_w1(p, E(1), E(2));
            const auto before = closure(p);
            Full full(p);
            p.clock->started();
            expect_unavailable(p, Unavailable::entering, "RT32");
            expect_armed(p, 1'000, "RT32");
            full.drain();
            expect_refused(p.clock->project(current(p)), Unavailable::entering, "RT32");
            wake(p, 1'000, 1'000);
            expect_armed(p, 0, "RT32 retry");
            require(closure(p) == before, "RT32 retry: it only reads");
            wake(p, 1'000, 1'000);
            require(current(p).token == "A", "RT32: the heartbeat keeps head A");
            expect_slot(p, 2, 1, 9'000, 3'000, slot_doc(E(3), E(1), 1'000, 1'000),
                        "RT32 heartbeat");
        });
    }
    void rt33_busy_after_the_anchor() {
        row([] {
            s41::Store store(f0());
            s1(store);
            const auto path = store.file().path();
            Entropy entropy;
            Process p(path, entropy, {5, 60'000});
            const auto a = current(p);
            std::unique_ptr<Lock> lock;
            p.clock->enter();
            // This work runs behind the entry read, so lock_next is queued behind the anchor and
            // ahead of the read that the anchor's completion queues.
            (void)p.writer.enqueue_work(no_work,
                                        [&](SqliteWorkResult) { lock_next(p, path, lock); });
            require(QTest::qWaitFor([&] { return bool(lock); }, clock_wait_ms), "RT33: the lock");
            expect_busy(p, "RT33");
            expect_unavailable(p, Unavailable::entering, "RT33");
            expect_armed(p, 1'000, "RT33");
            expect_refused(p.clock->project(a), Unavailable::entering, "RT33");
            lock.reset();
            expect_slot(p, 3, 2, 9'000, 3'000, slot_doc(E(2), E(1), 60'000, 0), "RT33 anchor");
            const auto before = closure(p);
            wake(p, 1'005, 61'000);
            expect_armed(p, 0, "RT33 retry");
            require(closure(p) == before, "RT33 retry: no second anchor");
            wake(p, 1'005, 61'000);
            expect_slot(p, 4, 2, 8'000, 3'000, slot_doc(E(3), E(1), 61'000, 1'000),
                        "RT33 heartbeat");
        });
    }
    void rt34_destroyed_before_the_read() {
        row([] {
            Rig r("RT34");
            mark_read(r.p, "RT34");
            const auto answers = request(r.p, true);
            r.p.clock.reset();
            settle(r.p);
            expect_one_refusal(answers, "RT34");
            expect_no_arm(r.p, "RT34");
            require(closure(r.p) == r.before, "RT34: no write");
        });
    }
    void rt35_lost_rollback_acknowledgement() {
        row([] {
            Rig r("RT35");
            auto &p = r.p;
            mark_read(p, "RT35");
            require(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                        p.writer, Fault::lose_next_rollback_ack) == StorageError::none,
                    "RT35: the lost-acknowledgement seam is installed");
            StopWarnings warnings; // counted in RT27
            const auto answers = request(p, true);
            require(QTest::qWaitFor([&] { return !answers->empty(); }, clock_wait_ms),
                    "RT35: the pause completes");
            expect_unavailable(p, Unavailable::stopped, "RT35");
            settle(p);
            expect_one_refusal(answers, "RT35");
            expect_no_arm(p, "RT35");
            p.clock.reset();
            r.store.restart();
            expect_slot(r.store, 2, 2, 10'000, 3'000, "RT35 reopened");
            require(r.store.head_token() == r.n0, "RT35: the reopened store keeps head n0");
        });
    }
    void rt36_destroyed_while_retrying() {
        for (const bool fired : {false, true})
            row([fired] {
                const QString what = fired ? "RT36 retry fired" : "RT36 retry armed";
                Rig r(what);
                const auto answers = refused_pause(r.p, true, 1'000, what);
                r.p.sampler.at(2'000, 2'000);
                fired ? r.p.scheduler.fire() : r.p.scheduler.mark();
                r.p.clock.reset();
                settle(r.p);
                expect_no_arm(r.p, what);
                require(answers->size() == 1 && closure(r.p) == r.before,
                        what + ": one answer, no write");
            });
    }
    void rt37_busy_after_a_stale_checkpoint() {
        row([] {
            s41::Store store(f0());
            seed_sources(store);
            const auto path = store.file().path();
            Entropy entropy;
            Process p(path, entropy, {0, 0}, config(), w2::service_writer_limits);
            const auto n0 = r0(p, "RT37");
            p.sampler.at(400, 400);
            (void)p.clock->project(current(p)); // issues E3
            stage_command(p, n0, E(3), 400, "RT37 stage");
            const auto before = closure(p);
            std::unique_ptr<Lock> lock;
            p.sampler.at(1'000, 1'000);
            p.scheduler.fire();
            lock_next(p, path, lock); // behind the checkpoint, ahead of the read it causes
            require(QTest::qWaitFor([&] { return bool(lock); }, clock_wait_ms), "RT37: the lock");
            expect_busy(p, "RT37");
            expect_retry(p, "RT37");
            lock.reset();
            require(closure(p) == before, "RT37: no write");
            wake(p, 2'000, 2'000);
            expect_armed(p, 0, "RT37 retry (due 1,400)");
            wake(p, 2'000, 2'000);
            require(current(p).token == "B", "RT37: the heartbeat keeps head B");
            // The stale checkpoint took E4.
            expect_slot(p, 4, 3, 8'137, 3'000, slot_doc(E(5), E(1), 2'000, 1'600),
                        "RT37 heartbeat");
        });
    }
    void rt38_late_pause_keeps_the_retry() {
        row([] {
            Rig r("RT38");
            auto &p = r.p;
            p.sampler.at(500, 500);
            const auto on = request(p, true);
            require(!p.clock->reread(), "RT38: the read is only noted");
            Full full(p);
            p.sampler.at(1'000, 1'000);
            p.scheduler.fire();
            expect_retry(p, "RT38");
            full.drain();
            require(on->size() == 1, "RT38: the pause is answered once");
            expect_outcome(on->front(), Write::semantic, 3, 3, "RT38 pause");
            expect_retry(p, "RT38 after the pause");
            const auto t = timer(L::Active, Ph::Main, 9'500, 3'000);
            const auto n1 = expect_moved(
                p, r.n0, sas1(r.n0, E(1), E(3), 500, {{500, 500, false}}, t), t, "RT38 pause");
            r.keep();
            reads_only(r, 2'000, {}, "RT38 retry");
            expect_outcome(pause(p, false), Write::semantic, 4, 4, "RT38 resume");
            (void)expect_moved(p, n1, sas1(n1, E(1), E(4), 2'000, {{1'500, 2'000, true}}, t), t,
                               "RT38 resume");
        });
    }
};

} // namespace storage_836

QTEST_GUILESS_MAIN(storage_836::Storage836RuntimeTests)
#include "runtime_tests.moc"
