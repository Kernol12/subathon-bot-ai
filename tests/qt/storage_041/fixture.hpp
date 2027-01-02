// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STORAGE-041 (#835) fixture for contract C1 (docs/contracts/storage-041-keyed-recovery-v1.md,
// C1a, and docs/contracts/storage-041-keyed-resolution-v1.md, C1b). A disposable store starts
// as release 1 on the domain list (#738, as session_018/fixture.hpp),
// its W1 initial unit stages head o, the slot S(1, 1) and root (1, 0), and the slot document is
// then set to the restart cut of the row. Every stored literal (SAS1 state, slot document,
// root envelope, framing) is encoded here field by field from the contract and fix2 l.49-52,
// never produced by the code under test. Expected values come from the contract tables.
#include "../storage_003/release_store.hpp"
#include "../storage_003/w2_w4_fixture.hpp"
#include "keyed_recovery_store.hpp"
#include "sqlite_clock_follow_p.hpp"

#include <QCryptographicHash>
#include <QTest>
#include <array>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>
#include <vector>

namespace subathon::server::detail::testing {
// The testing friend of KeyedRecoveryStore: its acceptance-only seams.
class KeyedRecoveryStoreFixture final {
  public:
    struct Hooks {
        std::function<void(const SqliteWorkSession &)> before_readback;
        std::function<void(const SqliteWorkSession &)> after_balances;
        std::function<void(core::RecoveryKeyedReviewResolution &)> resolution;
    };
    static StorageError admit_body(SqliteWriter &w, ApplicationOperationKey op, QByteArray body,
                                   const Hooks &h, KeyedRecoveryStore::Done done) {
        return KeyedRecoveryStore::admit_body(w, std::move(op), std::move(body), seams(h),
                                              std::move(done));
    }
    static StorageError restore(SqliteWriter &w, KeyedRestoreRequest r, const Hooks &h,
                                KeyedRecoveryStore::Done done) {
        return KeyedRecoveryStore::restore(w, std::move(r), seams(h), std::move(done));
    }
    static StorageError resume_wait(SqliteWriter &w, KeyedWaitRequest r, const Hooks &h,
                                    KeyedRecoveryStore::Done done) {
        return KeyedRecoveryStore::resume_wait(w, std::move(r), seams(h), std::move(done));
    }
    static StorageError resolve(SqliteWriter &w, KeyedResolveRequest r, const Hooks &h,
                                KeyedRecoveryStore::Done done) {
        return KeyedRecoveryStore::resolve(w, std::move(r), seams(h), std::move(done));
    }

  private:
    static KeyedRecoveryStore::Seams seams(const Hooks &h) {
        return {h.before_readback, h.after_balances, h.resolution};
    }
};
} // namespace subathon::server::detail::testing

namespace storage_041 {
using namespace subathon::server;
namespace core = subathon::core;
namespace sd = subathon::server::detail;
namespace s3 = storage_003_fixture;
namespace w2 = storage_003_w2_w4;
using qt_test_support::require;
using Hooks = sd::testing::KeyedRecoveryStoreFixture::Hooks;
using Outcome = sd::KeyedOutcome;
using Step = sd::KeyedStep;

inline constexpr qint64 max_counter = std::numeric_limits<qint64>::max();
inline constexpr int timeout_ms = 300'000;
// Generous limits for setup and inspection works only; every work under test opens its
// writer with the open() defaults (StorageLimits{}) unless the row says otherwise.
inline constexpr StorageLimits setup_limits{64, 8192, 65536, 67'108'864, 8192, 67'108'864};

// Runs one row; a failed check, or an exception from the code under test, fails the row.
template <class Body> void row(Body body) {
    try {
        body();
    } catch (const std::exception &error) {
        QTest::qFail(error.what(), __FILE__, __LINE__);
    }
}

// ---- Field encoders (fix2 l.51: big-endian, u32 lengths, 0/1 presence) ----
inline void be(QByteArray &out, quint64 value, int bytes) {
    for (int shift = (bytes - 1) * 8; shift >= 0; shift -= 8)
        out.append(char((value >> shift) & 0xff));
}
inline QByteArray be32(quint32 v) {
    QByteArray o;
    be(o, v, 4);
    return o;
}
inline QByteArray be64(qint64 v) {
    QByteArray o;
    be(o, quint64(v), 8);
    return o;
}
inline QByteArray ref(const QByteArray &bytes) { return be32(quint32(bytes.size())) + bytes; }
inline QByteArray opt64(const std::optional<qint64> &v) {
    return v ? QByteArray(1, '\1') + be64(*v) : QByteArray(1, '\0');
}
inline QByteArray sha256(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}
inline QByteArray filled(qsizetype size, char c) { return QByteArray(size, c); }
inline std::string str(const QByteArray &b) { return b.toStdString(); }

// C1a §4: an inline parent and a chunked parent header.
inline QByteArray inline_document(const QByteArray &body) {
    return QByteArray(1, '\0') + be32(quint32(body.size())) + body;
}
inline QByteArray chunked_document(quint32 total, quint32 count, const QByteArray &digest) {
    return QByteArray(1, '\1') + be32(total) + be32(count) + digest;
}
// A synthetic episode body of `size` bytes: form byte 01 (B1), then a repeating pattern.
inline QByteArray body_of(qsizetype size) {
    QByteArray body(size, '\0');
    body[0] = '\1';
    for (qsizetype i = 1; i < size; ++i)
        body[i] = char('a' + (i % 23));
    return body;
}

// #834 root envelope (sqlite_clock_follow.cpp:249, structural_fixture.hpp:61-67).
inline QByteArray root_document(const QByteArray &scope, const QByteArray &op,
                                const QByteArray &before, const QByteArray &after,
                                std::array<qint64, 4> counters) {
    QByteArray body(1, '\1');
    body += ref(scope) + ref(op) + ref(before) + ref(after);
    for (const auto c : counters)
        body += be64(c);
    return QByteArray(1, '\0') + be32(quint32(body.size())) + body;
}

// ---- SAS1 head state (application_state_codec_internal.hpp:7-34) ----
struct Balance {
    int kind{2};
    QByteArray target;
    qint64 units{0};
};
struct HeadSpec {
    QByteArray token{"A"};
    QByteArray configuration{"K"};
    std::optional<QByteArray> basis;
    QByteArray clock_lineage{"L"}, observation{"O"}, policy{"P"};
    core::TimerState timer{core::TimerLifecycle::Active, core::CountdownPhase::Main, 600'000,
                           120'000, false};
    qint64 debt{0};
    std::vector<Balance> balances;
};
inline QByteArray sas1(const HeadSpec &h) {
    QByteArray d("SAS1");
    d += ref(h.configuration);
    d += h.basis ? QByteArray(1, '\1') + ref(*h.basis) : QByteArray(1, '\0');
    d += ref(h.clock_lineage) + ref(h.observation) + be64(0) + be32(0) + ref(h.policy);
    d += char(h.timer.lifecycle);
    d += char(h.timer.phase);
    d += be64(h.timer.main_remaining_ms) + be64(h.timer.grace_remaining_ms);
    d += char(h.timer.awaiting_confirmation ? 1 : 0);
    d += be64(h.debt) + be32(quint32(h.balances.size()));
    for (const auto &b : h.balances)
        d += char(b.kind) + ref(b.target) + be64(b.units);
    return d;
}
inline ApplicationStateSnapshot snapshot_of(const HeadSpec &h) {
    ApplicationStateSnapshot s{
        str(h.token), {w2::state_format, sas1(h)}, str(h.configuration), h.timer, h.debt, {}};
    for (const auto &b : h.balances)
        s.balances.push_back({ApplicationBalanceKind(b.kind), str(b.target), b.units});
    return s;
}

// ---- Slot form 0 (fix2 l.52; C1b M1-M2) ----
struct SlotSpec {
    QByteArray installation{"I"}, timer{"T"}, lineage{"L"}, policy{"P"}, observation{"O"},
        clock{"C"}, provenance{"V"};
    std::optional<qint64> utc{8'000};
    std::optional<qint64> elapsed{0};
    bool qualified{true};
    quint8 mask{0};
    std::array<std::optional<qint64>, 3> pending{}; // offline, client, unknown
    bool notice{false};
    // stream: source, status, first observation; client: source, connected, first.
    std::optional<std::tuple<QByteArray, quint8, QByteArray>> stream;
    std::optional<std::tuple<QByteArray, quint8, QByteArray>> client;
    std::optional<qint64> frontier;
    std::optional<std::tuple<quint8, quint8, qint64>> coverage;
};
inline QByteArray slot_document(const SlotSpec &s) {
    QByteArray d(1, '\0');
    for (const auto *r : {&s.installation, &s.timer, &s.lineage, &s.policy, &s.observation,
                          &s.clock, &s.provenance})
        d += ref(*r);
    d += opt64(s.utc) + opt64(s.elapsed) + char(s.qualified ? 1 : 0) + char(s.mask);
    for (const auto &p : s.pending)
        d += opt64(p);
    d += char(s.notice ? 1 : 0);
    for (const auto *lane : {&s.stream, &s.client}) {
        if (*lane)
            d += QByteArray(1, '\1') + ref(std::get<0>(**lane)) + char(std::get<1>(**lane)) +
                 ref(std::get<2>(**lane));
        else
            d += QByteArray(1, '\0');
    }
    d += opt64(s.frontier);
    if (s.coverage)
        d += QByteArray(1, '\1') + char(std::get<0>(*s.coverage)) + char(std::get<1>(*s.coverage)) +
             be64(std::get<2>(*s.coverage));
    else
        d += QByteArray(1, '\0');
    d += QByteArray(1, '\0'); // deadline disposition: disabled (fix2 l.52 structural form)
    return d;
}
// W1's admitted initial slot: the same refs, UTC 0 and elapsed 0, everything else frozen.
inline QByteArray initial_slot(const SlotSpec &s) {
    SlotSpec initial = s;
    initial.utc = 0;
    initial.elapsed = 0;
    initial.qualified = true;
    initial.mask = 0;
    initial.pending = {};
    initial.notice = false;
    initial.stream.reset();
    initial.client.reset();
    initial.frontier.reset();
    initial.coverage.reset();
    return slot_document(initial);
}

inline const QByteArray scope_s{"S"};

// ---- Typed rows read back ----
struct Slot {
    qint64 generation{0}, revision{0};
    std::optional<qint64> pending_revision, pending_ordinal;
    QByteArray base, configuration;
    qint64 main{0}, grace{0};
    QByteArray document;
};
struct Evidence {
    qint64 revision{0}, ordinal{0}, kind{0};
    std::optional<qint64> member_count, link_revision, link_ordinal, page_no;
    qint64 length{0};
    QByteArray document; // empty when the row was read without its document
    QByteArray episode_ref, base, configuration, installation, timer, lineage, scope, op;
    qint64 ledger{0};
};
inline std::optional<qint64> opt(const QVariant &v) {
    return v.isNull() ? std::nullopt : std::optional<qint64>(v.toLongLong());
}

// ---- Restart facts (the caller part of RecoveryKeyedInput) ----
struct Facts {
    core::DowntimePolicy policy{core::DowntimePolicy::Review};
    core::TimerState timer{core::TimerLifecycle::Active, core::CountdownPhase::Main, 600'000,
                           120'000, false};
    core::TimerConfig config{core::TimerEndMode::Grace, 120'000, core::GraceReuse::Fresh,
                             std::nullopt};
    qint64 checkpoint{8'000};
    std::optional<qint64> restart{12'000};
    std::optional<core::RecoveryGapUnavailable> gap_unavailable;
    std::optional<core::RecoveryScheduleUnavailable> schedule_unavailable;
    qsizetype large_schedules{0}; // 4,096-byte schedule refs that make a chunked episode body
    std::optional<core::RecoveryKeyedUnavailable> declared;
    // 835.16 rows: #720 facts that would need a kind 3-6 row (C2, cut to #1308).
    std::optional<qint64> schedule_at;                 // schedule "A" at this local ms, 1 minute
    std::vector<core::ScheduleOccurrenceId> delivered; // schedule "A"'s delivered keys
    std::vector<core::RecoveryRetainedPause> retained;
    bool zone{false}; // a UTC zone covering three days either side of the gap
    std::size_t retained_keys{0};
};
// The store replaces basis, checkpoint, pause and the frontier/coverage facts (C1b R3, P1, P3,
// M1); these placeholders only make the struct complete.
inline std::shared_ptr<const sd::KeyedInputStorage> input_of(const Facts &f) {
    std::vector<core::RecoveryRecurringPause> schedules;
    std::vector<QByteArray> refs;
    for (qsizetype i = 0; i < f.large_schedules; ++i) {
        auto r = filled(4096, char('A' + i % 26));
        r[0] = char(i);
        r[1] = char(i >> 8);
        refs.push_back(r);
    }
    for (const auto &r : refs)
        schedules.push_back({str(r), core::RecurringSchedule{}, std::chrono::minutes{1}, {}});
    if (f.schedule_at)
        schedules.push_back({"A",
                             core::RecurringSchedule{std::chrono::milliseconds{*f.schedule_at}},
                             std::chrono::minutes{1}, f.delivered});
    std::optional<core::ScheduleZoneRules> zone;
    if (f.zone)
        zone = core::ScheduleZoneRules{-259'200'000, 259'200'000, 0, {}};
    core::RecoveryKeyedInput input;
    input.original.basis = {"placeholder", "placeholder", "placeholder", "placeholder"};
    input.original.policy = f.policy;
    input.original.timer = f.timer;
    input.original.config = f.config;
    input.original.checkpoint = {"O", core::RecoveryUtcInstant{f.checkpoint}};
    input.original.restart = {"R", f.restart ? std::optional{core::RecoveryUtcInstant{*f.restart}}
                                             : std::nullopt};
    if (f.gap_unavailable)
        input.original.gap = *f.gap_unavailable;
    else
        input.original.gap =
            core::RecoveryContinuousGap{"G", {f.checkpoint}, {f.restart.value_or(f.checkpoint)}};
    if (f.schedule_unavailable)
        input.original.schedule = *f.schedule_unavailable;
    else
        input.original.schedule = core::RecoveryScheduleCoverage{
            "F", "D", zone, std::span<const core::RecoveryRecurringPause>(schedules), f.retained};
    input.delivery = {"B", "E", f.retained_keys, std::nullopt, f.declared};
    return std::make_shared<const sd::KeyedInputStorage>(sd::KeyedInputStorage::copy(input));
}

// ---- The store ----
struct StoreSpec {
    HeadSpec head;
    SlotSpec slot;
    QByteArray scope{"S"}, seed_op{"J"};
};

class Store final {
  public:
    explicit Store(const StoreSpec &spec = {}) : spec_(spec) {
        s3::create_release(file_);
        const auto state = snapshot_of(spec.head);
        const RetainedDocument configuration{
            {RetainedKind::configuration, str(spec.head.configuration)}, "configuration", {}};
        const detail::ClockInitialCheckpoint checkpoint{
            spec.slot.installation,
            spec.slot.timer,
            spec.slot.lineage,
            {str(spec.scope), str(spec.seed_op)},
            1000,
            0,
            initial_slot(spec.slot),
            root_document(spec.scope, spec.seed_op, spec.head.token, spec.head.token,
                          {0, 0, 1, 1})};
        setup([&](const SqliteWorkSession &s) {
            const auto staged =
                detail::stage_clock_checkpoint_initial(s, configuration, state, checkpoint);
            const auto *d = std::get_if<SqliteBundleInitialDisposition>(&staged);
            require(d && *d == SqliteBundleInitialDisposition::inserted,
                    "W1 stages head o, the slot S(1, 1) and root (1, 0)");
        });
        set_slot(spec.slot);
        s3::expect_added(file_, seeded_rows());
    }

    // What W1 and set_slot stored, before the first operation of a row: the reviewed literals of W1
    // with the fields of the spec. The encoders give these literals for the plain head, slot, root.
    s3::Added seeded_rows() const {
        using s3::blob, s3::integer;
        const auto &[h, s, scope, op] = spec_;
        HeadSpec plain; // Active, in Main
        plain.timer.main_remaining_ms = 10'000, plain.timer.grace_remaining_ms = 0;
        require(sas1(plain) == w2::sas_a && initial_slot({}) == s3::slot_document &&
                    root_document("S", "J", "A", "A", {0, 0, 1, 1}) == s3::seed_root,
                "The encoders of this file against the reviewed literals");
        const auto token = blob(h.token), configuration = blob(h.configuration);
        const auto main = integer(h.timer.main_remaining_ms),
                   grace = integer(h.timer.grace_remaining_ms);
        auto added =
            s3::w1_rows({token, blob(w2::state_format.c_str()), blob(sas1(h)), configuration,
                         integer(int(h.timer.lifecycle)), integer(int(h.timer.phase)), main, grace,
                         integer(h.timer.awaiting_confirmation), integer(h.debt),
                         integer(qint64(h.balances.size()))});
        added.at("subathon_retained_configurations")[0][0] = configuration;
        added.at("subathon_app_head")[0][1] = token;
        auto &root = added.at("subathon_clock_evidence")[0],
             &slot = added.at("subathon_clock_checkpoint")[0];
        root = SqlRow{root[0],       root[1],         root[2], blob(s.installation),
                      blob(s.timer), blob(s.lineage), token,   configuration,
                      root[8],       blob(scope),     blob(op)} +
               root.sliced(11);
        root.last() = blob(root_document(scope, op, h.token, h.token, {0, 0, 1, 1}));
        slot = SqlRow{slot[0], token, configuration} + slot.sliced(3, 6) + SqlRow{main, grace} +
               slot.sliced(11);
        slot.last() = blob(slot_document(s));
        for (const auto &b : h.balances)
            added["subathon_app_balances"].append(
                SqlRow{token, integer(b.kind), blob(b.target), integer(b.units)});
        return added;
    }

    // A byte-for-byte copy of the stopped `source` store (an "old closure" kept aside).
    explicit Store(Store &source) : spec_(source.spec_) { source.file_.copy_to(file_); }

    const StoreSpec &spec() const { return spec_; }
    s3::DisposableFile &file() { return file_; }

    // One committed setup work with generous limits.
    void setup(const std::function<void(const SqliteWorkSession &)> &body) {
        SqliteWriter writer;
        require(writer.open(file_.path(), setup_limits) == StorageError::none,
                "Setup writer opens the store");
        const auto result = qt_test_support::run_work(
            writer,
            [&body](SqliteWorkContext context) -> QVariant {
                const auto session = context.begin();
                body(session);
                session.commit();
                return 1;
            },
            timeout_ms);
        require(result.transaction == TransactionOutcome::committed &&
                    result.error == WorkError::none,
                "The setup work commits");
    }
    void exec(const QString &sql, const QList<QVariant> &bindings = {}) {
        setup([&](const SqliteWorkSession &s) { (void)s.execute({sql, bindings}); });
    }
    SqlRows rows(const QString &sql, const QList<QVariant> &bindings = {}) {
        SqlRows out;
        setup([&](const SqliteWorkSession &s) { out = s.execute({sql, bindings}); });
        return out;
    }
    void set_slot(const SlotSpec &slot) {
        exec("UPDATE subathon_clock_checkpoint SET document=?", {slot_document(slot)});
    }
    void set_slot_document(const QByteArray &document) {
        exec("UPDATE subathon_clock_checkpoint SET document=?", {document});
    }

    Slot slot() {
        const auto r = rows("SELECT generation,revision,pending_revision,pending_ordinal,"
                            "base_token,configuration_ref,main_ms,grace_ms,document "
                            "FROM subathon_clock_checkpoint");
        require(r.size() == 1, "One slot row");
        const auto &x = r.front();
        return {x[0].toLongLong(), x[1].toLongLong(),  opt(x[2]),
                opt(x[3]),         x[4].toByteArray(), x[5].toByteArray(),
                x[6].toLongLong(), x[7].toLongLong(),  x[8].toByteArray()};
    }
    // Evidence rows in key order; `documents` false reads lengths only.
    std::vector<Evidence> evidence(bool documents = true) {
        const auto r = rows(
            QString("SELECT revision,ordinal,kind,member_count,link_revision,link_ordinal,page_no,"
                    "length(document),%1,episode_ref,base_token,configuration_ref,"
                    "installation_ref,timer_ref,lineage_ref,operation_scope,operation_ref,"
                    "ledger_revision FROM subathon_clock_evidence ORDER BY revision,ordinal")
                .arg(documents ? "document" : "NULL"));
        std::vector<Evidence> out;
        for (const auto &x : r)
            out.push_back({x[0].toLongLong(), x[1].toLongLong(), x[2].toLongLong(), opt(x[3]),
                           opt(x[4]), opt(x[5]), opt(x[6]), x[7].toLongLong(), x[8].toByteArray(),
                           x[9].toByteArray(), x[10].toByteArray(), x[11].toByteArray(),
                           x[12].toByteArray(), x[13].toByteArray(), x[14].toByteArray(),
                           x[15].toByteArray(), x[16].toByteArray(), x[17].toLongLong()});
        return out;
    }
    std::optional<Evidence> at(qint64 revision, qint64 ordinal, bool documents = true) {
        for (auto &e : evidence(documents))
            if (e.revision == revision && e.ordinal == ordinal)
                return e;
        return std::nullopt;
    }
    qsizetype evidence_count() {
        return rows("SELECT count(*) FROM subathon_clock_evidence").front()[0].toLongLong();
    }
    QByteArray head_token() {
        return rows("SELECT token FROM subathon_app_head").front()[0].toByteArray();
    }
    // token, format_ref, document, configuration_ref, lifecycle, phase, main, grace,
    // awaiting, debt, balance_count.
    SqlRow state(const QByteArray &token) {
        const auto r = rows("SELECT token,format_ref,document,configuration_ref,lifecycle,phase,"
                            "main_remaining_ms,grace_remaining_ms,awaiting_confirmation,"
                            "time_debt_ms,balance_count FROM subathon_app_states WHERE token=?",
                            {token});
        require(r.size() == 1, "One state row for the token");
        return r.front();
    }
    SqlRows balances(const QByteArray &token) {
        return rows("SELECT balance_kind,target_ref,units FROM subathon_app_balances WHERE "
                    "token=? ORDER BY balance_kind,target_ref",
                    {token});
    }
    QByteArray seal() const { return file_.seal(); }
    // A restart after an uncertain outcome continues on a complete copy of the stopped store.
    void restart() { file_.restart(); }

    // ---- Works under test ----
    template <class Enqueue>
    Outcome run(Enqueue enqueue, StorageLimits limits = {},
                std::optional<subathon::server::testing::WorkControlFault> fault = {}) {
        SqliteWriter writer;
        require(writer.open(file_.path(), limits) == StorageError::none,
                "The work's writer opens the store");
        if (fault)
            require(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                        writer, *fault) == StorageError::none,
                    "The lost-acknowledgement seam is installed");
        auto out = std::make_shared<std::optional<Outcome>>();
        const auto admitted = enqueue(writer, [out](Outcome o) { out->emplace(std::move(o)); });
        require(admitted == StorageError::none,
                QString("The keyed work is admitted (StorageError %1)").arg(int(admitted)));
        require(QTest::qWaitFor([out] { return out->has_value(); }, timeout_ms),
                "The keyed work completes");
        return std::move(**out);
    }
    Outcome restore(const Facts &facts, const ApplicationOperationKey &op = {"S", "R1"},
                    StorageLimits limits = {}, const Hooks &hooks = {},
                    std::optional<subathon::server::testing::WorkControlFault> fault = {}) {
        return run(
            [&](SqliteWriter &w, auto done) {
                return sd::testing::KeyedRecoveryStoreFixture::restore(w, {input_of(facts), op},
                                                                       hooks, std::move(done));
            },
            limits, fault);
    }
    Outcome admit_body(const QByteArray &body, StorageLimits limits = {}, const Hooks &hooks = {},
                       const ApplicationOperationKey &op = {"S", "W1"}) {
        return run(
            [&](SqliteWriter &w, auto done) {
                return sd::testing::KeyedRecoveryStoreFixture::admit_body(w, op, body, hooks,
                                                                          std::move(done));
            },
            limits);
    }
    Outcome resume_wait(const core::RecoveryKeyedReviewSnapshot &snapshot,
                        const ApplicationOperationKey &op = {"S", "W2"}) {
        return run([&](SqliteWriter &w, auto done) {
            return sd::testing::KeyedRecoveryStoreFixture::resume_wait(w, {snapshot, op}, {},
                                                                       std::move(done));
        });
    }
    Outcome resolve(const sd::KeyedResolveRequest &request, const Hooks &hooks = {},
                    StorageLimits limits = {}) {
        return run(
            [&](SqliteWriter &w, auto done) {
                return sd::testing::KeyedRecoveryStoreFixture::resolve(w, request, hooks,
                                                                       std::move(done));
            },
            limits);
    }

  private:
    StoreSpec spec_;
    s3::DisposableFile file_;
};

// ---- Outcome checks ----
inline QString name(Step s) { return QString::number(int(s)); }
inline void expect_committed(const Outcome &o, const QString &what) {
    require(o.transaction == TransactionOutcome::committed && o.error == WorkError::none &&
                o.refused == Step::none,
            what + QString(": committed (transaction %1, error %2, refused step %3)")
                       .arg(int(o.transaction))
                       .arg(int(o.error))
                       .arg(name(o.refused)));
}
// A refusal with no write: the step and the unchanged file.
inline void expect_refused(const Outcome &o, Step step, const QByteArray &before,
                           const QByteArray &after, const QString &what) {
    require(o.refused == step && o.transaction != TransactionOutcome::committed,
            what + QString(": refused at step %1 (got step %2, transaction %3, error %4)")
                       .arg(name(step))
                       .arg(name(o.refused))
                       .arg(int(o.transaction))
                       .arg(int(o.error)));
    require(before == after, what + ": the store file is unchanged");
}
// W6.6: blocked restore discloses nothing decoded and names the W6 rule.
inline void expect_blocked(const Outcome &o, Step step, sd::KeyedW6 rule, const QByteArray &before,
                           const QByteArray &after, const QString &what) {
    expect_refused(o, step, before, after, what);
    require(o.w6 == rule,
            what + QString(": names W6 rule %1 (got %2)").arg(int(rule)).arg(int(o.w6)));
    require(!o.episode && !o.review_hold && !o.resolution && !o.wait,
            what + ": nothing decoded is disclosed");
}

// The admission of an inline real episode on a fresh store: S(3, 3), pending (2, 1).
inline Outcome admit(Store &store, const Facts &facts = {},
                     const ApplicationOperationKey &op = {"S", "R1"}) {
    auto o = store.restore(facts, op);
    expect_committed(o, "The restore admits the Review episode");
    require(o.admitted && o.episode && o.review_hold, "A new episode with its Review hold");
    return o;
}

inline bool same_basis(const core::RecoveryBasis &a, const core::RecoveryBasis &b) {
    return a.timer_lineage == b.timer_lineage && a.checkpoint_ref == b.checkpoint_ref &&
           a.configuration_revision == b.configuration_revision &&
           a.facts_bundle_ref == b.facts_bundle_ref;
}

// The cut a K5 snapshot binds: i64 generation then i64 revision (C1b K5).
inline std::string cut(qint64 generation, qint64 revision) {
    return str(be64(generation) + be64(revision));
}

// A review snapshot bound to the stored state (C1b K5) and a resolution command of `choice`.
struct Review {
    core::RecoveryKeyedReviewSnapshot snapshot;
    core::RecoveryKeyedReviewCommand command;
    core::RecoveryKeyedReviewAccess access;
};
inline Review review_of(const sd::KeyedEpisode &episode, const HeadSpec &o,
                        const core::TimerConfig &config, qint64 generation, qint64 revision,
                        core::PauseState pause, core::RecoveryOfflineChoice choice,
                        std::optional<qint64> observed = 13'000) {
    const auto &basis = episode.input->input.original.basis;
    Review r;
    r.snapshot.review.episode_ref = str(episode.episode_ref);
    r.snapshot.review.timer_lineage = basis.timer_lineage;
    r.snapshot.review.facts_bundle_ref = basis.facts_bundle_ref;
    r.snapshot.review.current = {cut(generation, revision),
                                 {o.timer, o.debt, std::nullopt, config}};
    r.snapshot.review.pause = std::move(pause);
    r.snapshot.review.observed_at = {
        "N", observed ? std::optional{core::RecoveryUtcInstant{*observed}} : std::nullopt};
    r.snapshot.record = episode.record.ref;
    r.command.command = {"Q",
                         r.snapshot.review.episode_ref,
                         r.snapshot.review.current.revision,
                         basis.facts_bundle_ref,
                         choice,
                         std::nullopt,
                         std::nullopt};
    r.command.expected_record = episode.record.ref;
    r.access = core::RecoveryKeyedReviewAuthorization{
        {r.command.command, r.snapshot.review.current.revision, "N", "U", "P2", std::nullopt},
        episode.record.ref};
    return r;
}
inline sd::KeyedResolveRequest request_of(const Review &r,
                                          const ApplicationOperationKey &op = {"S", "X1"}) {
    return {r.snapshot, r.command, r.access, op};
}
// The slot pause after an admission of a slot whose pause was `before` (C1a A5: RecoveryReview
// set, pending cleared).
inline core::PauseState held_pause(core::PauseState before = {}) {
    before.reasons.insert(core::PauseReason::RecoveryReview);
    before.stream_offline_pending_ms.reset();
    before.client_disconnect_pending_ms.reset();
    before.stream_unknown_pending_ms.reset();
    return before;
}

// A merged head writer through main's #834 follow (sqlite_clock_follow.cpp, the #949 H1 form):
// state `next` (no balances) is inserted, the head moved by CAS, then main's follow appends its
// root, moves the slot and reads the closure back before COMMIT.
inline void follow_head_move(Store &store, const HeadSpec &next,
                             const ApplicationOperationKey &op) {
    store.setup([&](const SqliteWorkSession &s) {
        bundle_access::Access access(s, SqliteBundleLimits{});
        const auto head = access.current();
        require(head.has_value(), "The head is readable");
        const auto after = snapshot_of(next);
        const auto follow = bundle_access::clock_follow_basis(access, *head, op, after);
        require(follow.has_value(), "Main's follow accepts the checked cut");
        (void)s.execute(
            {"INSERT INTO main.subathon_app_states VALUES(?,?,?,?,?,?,?,?,?,?,?)",
             {next.token, QByteArray::fromStdString(w2::state_format), sas1(next),
              next.configuration, qint64(next.timer.lifecycle), qint64(next.timer.phase),
              qint64(next.timer.main_remaining_ms), qint64(next.timer.grace_remaining_ms),
              qint64(next.timer.awaiting_confirmation ? 1 : 0), qint64(next.debt), qint64(0)}});
        (void)s.execute({"UPDATE main.subathon_app_head SET token=? WHERE singleton=1 AND token=?",
                         {next.token, QByteArray::fromStdString(head->token)}});
        (void)bundle_access::clock_follow(access, *follow, [] { return true; });
    });
}

// A head with 1,024 balances whose SAS1 document is exactly 262,144 bytes (C1b X44, X45).
inline HeadSpec full_head(bool with_basis) {
    HeadSpec h;
    const auto max_ref = [](char c) { return filled(4096, c); };
    h.token = max_ref('t');
    h.configuration = max_ref('k');
    h.clock_lineage = max_ref('l');
    h.observation = max_ref('o');
    h.policy = max_ref('p');
    if (with_basis)
        h.basis = max_ref('b');
    // X44: 956 targets of 223 bytes and 68 of 222; X45 (no basis): 960 of 227 and 64 of 226.
    const int big = with_basis ? 956 : 960;
    const int big_size = with_basis ? 223 : 227;
    for (int i = 0; i < 1024; ++i) {
        auto target = filled(i < big ? big_size : big_size - 1, 'x');
        target[0] = char('a' + (i >> 8));
        target[1] = char(i & 0xff);
        target[2] = char('a' + (i % 26));
        h.balances.push_back({2, target, qint64(i + 1)});
    }
    std::sort(h.balances.begin(), h.balances.end(),
              [](const Balance &a, const Balance &b) { return a.target < b.target; });
    return h;
}

} // namespace storage_041
