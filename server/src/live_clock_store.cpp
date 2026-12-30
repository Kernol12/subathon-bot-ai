// SPDX-License-Identifier: GPL-3.0-or-later
// #836 STORAGE-003 live clock store: the contract is live_clock_store.hpp and
// tests/qt/storage_836/EXAMPLES.md. Every entry is one ordinary SqliteWriter work. Refusals the
// store decides roll back before any write; contradictions found after a write fail the unit
// through the writer's own sql_failure path (CatalogWriterAccess::refuse_closure).
#include "live_clock_store.hpp"

#include "clock_head_move_p.hpp"
#include "keyed_recovery_store.hpp"
#include "sqlite_clock_follow_p.hpp"

#include <QtEndian>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <subathon/core/pause_policy.hpp>
#include <subathon/core/timer_lifecycle.hpp>

namespace subathon::server::detail {
namespace {
namespace ba = bundle_access;
using clock_head::blob;
using clock_head::bytes;
using clock_head::Head;
using clock_head::is_blob;
using clock_head::sha256;
using clock_head::text;

constexpr qint64 max_counter = std::numeric_limits<qint64>::max();
constexpr std::size_t max_ref = 4096;
constexpr auto live_scope = "clock.live.v1";
constexpr auto live_purpose = "clock-live-state";

QVariant null_value() { return QVariant(QMetaType::fromType<qint64>()); }
QByteArray be64(qint64 v) {
    char b[8];
    qToBigEndian(v, b);
    return QByteArray(b, 8);
}
bool valid_ref(const std::string &ref) { return !ref.empty() && ref.size() <= max_ref; }

// ---- Work plumbing ----
// A store refusal decided inside the work: unwinds to the work's top, which rolls back.
struct Refused {};

struct LiveShared {
    struct Out {
        LiveOutcome live;
        bool head_moved{false}; // set by clock_head::move_head
    } out;
    std::optional<WorkError> error; // the store's own error for an explicit refusal
};

[[noreturn]] void refuse(LiveShared &st, LiveRefusal refusal) {
    st.out.live.refused = refusal;
    throw Refused{};
}
// clock_head::move_head's own refusals (N1 format or document, k4_limit), found by ADL: a head
// document that does not match its typed row is contradictory; an oversize one is result_limit.
[[noreturn]] void refuse(LiveShared &st, KeyedStep step, KeyedW6 = KeyedW6::none,
                         std::optional<WorkError> error = std::nullopt) {
    st.error = error;
    if (step == KeyedStep::k4_limit)
        throw Refused{};
    refuse(st, LiveRefusal::contradictory);
}
[[noreturn]] void fail_closure(const SqliteWorkSession &s, LiveShared &, KeyedStep) {
    CatalogWriterAccess::refuse_closure(s);
}

using Body = std::function<void(const SqliteWorkSession &, LiveShared &)>;

StorageError enqueue(SqliteWriter &writer, Body body, LiveClockStore::Done done) {
    auto shared = std::make_shared<LiveShared>();
    return writer.enqueue_work(
        [shared, body = std::move(body)](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            try {
                body(session, *shared);
            } catch (const Refused &) {
                session.rollback();
                return {};
            }
            session.commit();
            return 1;
        },
        [shared, done = std::move(done)](SqliteWorkResult result) {
            auto out = std::move(shared->out.live);
            out.transaction = result.transaction;
            out.error = shared->error ? *shared->error : result.error;
            // W6.2: nothing is published without a known commit.
            if (out.transaction != TransactionOutcome::committed) {
                out.write = LiveWrite::none;
                out.head.reset();
                out.generation = 0;
                out.revision = 0;
                out.transitions.clear();
            }
            done(std::move(out));
        });
}

// invalid_input: refused before any SQL, as the keyed store's S2 (no work is admitted).
bool refused_input(const LiveExpected &expected, const LiveConfig &config,
                   const LiveObservation &observation, LiveClockStore::Done &done) {
    if (valid_ref(expected.head_token) && valid_ref(config.configuration_ref) &&
        valid_ref(observation.observation_ref) && valid_ref(observation.clock_lineage) &&
        observation.elapsed_ms >= 0)
        return false;
    LiveOutcome out;
    out.refused = LiveRefusal::invalid_input;
    done(std::move(out));
    return true;
}

// ---- The checked cut ----
// The joined head/slot/root row of the follow (sqlite_clock_follow.cpp read_join).
ba::ClockSelect read_join() {
    return ba::clock_select(
        {"h.token",           "s.base_token",        "s.configuration_ref",
         "s.format_version",  "s.generation",        "s.revision",
         "s.root_ordinal",    "s.pending_revision",  "s.pending_ordinal",
         "s.main_ms",         "s.grace_ms",          "s.cadence_ms",
         "s.ledger_revision", "s.document",          "e.kind",
         "e.member_count",    "e.operation_scope",   "e.operation_ref",
         "e.base_token",      "e.configuration_ref", "e.document"},
        "rrrssssssssssdssrrrrd",
        "FROM subathon_clock_checkpoint s LEFT JOIN "
        "subathon_app_head h ON h.singleton=s.singleton AND length(h.token) BETWEEN 1 AND 4096 "
        "JOIN "
        "subathon_clock_evidence e ON e.revision=s.revision AND e.ordinal=s.root_ordinal "
        "WHERE s.singleton=1 LIMIT 2");
}
enum Join {
    j_head_token,
    j_slot_base,
    j_slot_configuration,
    j_slot_format,
    j_slot_generation,
    j_slot_revision,
    j_slot_root_ordinal,
    j_slot_pending_revision,
    j_slot_pending_ordinal,
    j_slot_main,
    j_slot_grace,
    j_slot_cadence,
    j_slot_ledger,
    j_slot_document,
    j_root_kind,
    j_root_members,
    j_root_scope,
    j_root_operation,
    j_root_base,
    j_root_configuration,
    j_root_document,
    j_columns
};

struct Cut {
    Head o;
    SqlRow before; // the joined row's main cells
    qint64 g{0}, r{0}, ledger{0};
    qint64 main{0}, grace{0}, cadence{0};
    bool pending{false};
    bool heartbeat{false}; // g > the root's counters[2]: a durable heartbeat since the root
    KeyedSlotDocument slot;
};

qint64 integer(const SqlRow &row, int column) { return row[column].toLongLong(); }

// The request a live write checks the cut against. The read (#1328 N1) checks none.
struct CutCheck {
    LiveShared &st;
    const LiveExpected &expected;
    const LiveConfig &config;
};

// The head's typed state row, then the joined slot/root row. With a check, stale requests
// refuse in the header's order; incoherent stored data fails the unit as sql_failure.
Cut read_cut(const SqliteWorkSession &s, const CutCheck *check) {
    const auto r0 = ba::clock_select(
        {"token", "format_ref", "configuration_ref", "lifecycle", "phase", "main_remaining_ms",
         "grace_remaining_ms", "awaiting_confirmation", "time_debt_ms", "balance_count"},
        "rrrsssssss",
        "FROM main.subathon_app_states WHERE token=(SELECT token FROM main.subathon_app_head "
        "WHERE singleton=1) LIMIT 2");
    const auto heads = s.execute(r0.statement);
    if (heads.size() != 1 || ba::main_width(heads.front(), r0) != 10)
        CatalogWriterAccess::refuse_closure(s);
    const auto &h = heads.front();
    for (int c = 0; c < 3; ++c)
        if (!is_blob(h, r0, c))
            CatalogWriterAccess::refuse_closure(s);
    for (int c = 3; c < 10; ++c)
        if (!ba::stored_as(h, r0.cells[c], "integer"))
            CatalogWriterAccess::refuse_closure(s);
    Cut cut;
    cut.o.token = blob(h, r0, 0);
    cut.o.format = blob(h, r0, 1);
    cut.o.configuration = blob(h, r0, 2);
    const auto lifecycle = integer(h, 3), phase = integer(h, 4), awaiting = integer(h, 7);
    if (lifecycle < 0 || lifecycle > 2 || phase < 0 || phase > 1 || awaiting < 0 || awaiting > 1)
        CatalogWriterAccess::refuse_closure(s);
    cut.o.timer = {core::TimerLifecycle(lifecycle), core::CountdownPhase(phase), integer(h, 5),
                   integer(h, 6), awaiting == 1};
    cut.o.debt = integer(h, 8);
    cut.o.balance_count = integer(h, 9);
    if (check && cut.o.token != bytes(check->expected.head_token))
        refuse(check->st, LiveRefusal::stale_head);

    const auto join = read_join();
    const auto rows = s.execute(join.statement);
    if (rows.size() != 1 || ba::main_width(rows.front(), join) != j_columns)
        CatalogWriterAccess::refuse_closure(s);
    const auto &row = rows.front();
    for (const int c :
         {j_slot_format, j_slot_generation, j_slot_revision, j_slot_root_ordinal, j_slot_main,
          j_slot_grace, j_slot_cadence, j_slot_ledger, j_root_kind, j_root_members})
        if (!ba::stored_as(row, join.cells[c], "integer"))
            CatalogWriterAccess::refuse_closure(s);
    for (const int c :
         {j_head_token, j_slot_base, j_slot_configuration, j_slot_document, j_root_scope,
          j_root_operation, j_root_base, j_root_configuration, j_root_document})
        if (!is_blob(row, join, c))
            CatalogWriterAccess::refuse_closure(s);
    cut.before = ba::main_cells(row, join);
    cut.g = integer(row, j_slot_generation);
    cut.r = integer(row, j_slot_revision);
    cut.ledger = integer(row, j_slot_ledger);
    cut.main = integer(row, j_slot_main);
    cut.grace = integer(row, j_slot_grace);
    cut.cadence = integer(row, j_slot_cadence);
    const auto &pr = row[j_slot_pending_revision];
    const auto &po = row[j_slot_pending_ordinal];
    if (pr.isNull() != po.isNull())
        CatalogWriterAccess::refuse_closure(s);
    cut.pending = !pr.isNull();
    // The root envelope (tag 0, length, tag 1, four refs, four counters): its counters[2] is
    // the generation the root moved the slot to, and counters[3] must be the slot revision.
    const auto root = row[j_root_document].toByteArray();
    if (root.size() < 38 || root.front() != 0 ||
        qFromBigEndian<quint32>(root.constData() + 1) != quint32(root.size() - 5))
        CatalogWriterAccess::refuse_closure(s);
    const auto root_next_generation = qFromBigEndian<qint64>(root.constData() + root.size() - 16);
    const auto root_next_revision = qFromBigEndian<qint64>(root.constData() + root.size() - 8);
    if (row[j_head_token].toByteArray() != cut.o.token ||
        row[j_slot_base].toByteArray() != cut.o.token ||
        row[j_slot_configuration].toByteArray() != cut.o.configuration ||
        integer(row, j_slot_format) != 1 || cut.g < 1 || cut.r < 1 || cut.r > cut.g ||
        integer(row, j_slot_root_ordinal) != 0 || integer(row, j_root_kind) != 0 ||
        row[j_root_base].toByteArray() != cut.o.token || root_next_revision != cut.r ||
        root_next_generation > cut.g)
        CatalogWriterAccess::refuse_closure(s);
    cut.heartbeat = cut.g > root_next_generation;
    if (check && cut.r != check->expected.revision)
        refuse(check->st, LiveRefusal::stale_revision);
    if (check && cut.o.configuration != bytes(check->config.configuration_ref))
        refuse(check->st, LiveRefusal::stale_configuration);
    const auto slot = decode_keyed_slot(row[j_slot_document].toByteArray());
    if (!slot)
        CatalogWriterAccess::refuse_closure(s);
    cut.slot = *slot;
    // C1a L4: the pending pair exists iff the slot pause has RecoveryReview.
    if (cut.pending != cut.slot.pause.reasons.contains(core::PauseReason::RecoveryReview))
        CatalogWriterAccess::refuse_closure(s);
    return cut;
}
Cut read_cut(const SqliteWorkSession &s, LiveShared &st, const LiveExpected &expected,
             const LiveConfig &config) {
    const CutCheck check{st, expected, config};
    return read_cut(s, &check);
}

// Counters: g, r < max - 1, else resource_limit before any write (as C1a A1).
void check_counters(const SqliteWorkSession &s, const Cut &cut) {
    if (cut.g >= max_counter - 1 || cut.r >= max_counter - 1)
        CatalogWriterAccess::refuse_limit(s);
}

// Core proposals reject incoherent inputs by throwing; a stored state that core rejects
// under the given configuration is contradictory.
core::TimerAdvance advance(LiveShared &st, const core::TimerState &state,
                           const core::TimerConfig &config, const core::TimerClockStep &step) {
    try {
        return core::advance_timer(state, config, step);
    } catch (const std::invalid_argument &) {
        refuse(st, LiveRefusal::contradictory);
    }
}

bool same_shape(const core::TimerState &a, const core::TimerState &b) {
    return a.lifecycle == b.lifecycle && a.phase == b.phase &&
           a.awaiting_confirmation == b.awaiting_confirmation;
}

// D17: the durable projection P and the heartbeat step it was advanced by.
struct Projection {
    core::TimerState p;
    std::optional<core::TimerClockStep> step;
    qint64 elapsed{0}; // the slot's durable elapsed since the anchor (0 without a heartbeat)
};
Projection project(LiveShared &st, const Cut &cut, const core::TimerConfig &config) {
    if (!cut.heartbeat) {
        if (cut.main != cut.o.timer.main_remaining_ms ||
            cut.grace != cut.o.timer.grace_remaining_ms)
            refuse(st, LiveRefusal::contradictory);
        return {cut.o.timer, std::nullopt, 0};
    }
    if (!cut.slot.utc_ms || !cut.slot.elapsed_ms)
        refuse(st, LiveRefusal::contradictory);
    const core::TimerClockStep step{*cut.slot.elapsed_ms, *cut.slot.utc_ms, false};
    const auto a = advance(st, cut.o.timer, config, step);
    if (!a.transitions.empty() || !same_shape(a.state, cut.o.timer) ||
        a.state.main_remaining_ms != cut.main || a.state.grace_remaining_ms != cut.grace)
        refuse(st, LiveRefusal::contradictory);
    return {a.state, step, step.elapsed_ms};
}

// The checks shared by checkpoint and Manual pause after the cut: review_pending, finished,
// stale_lineage, regressed, contradictory.
Projection live_checks(LiveShared &st, const Cut &cut, const LiveConfig &config,
                       const LiveObservation &observation) {
    if (cut.pending)
        refuse(st, LiveRefusal::review_pending);
    if (cut.o.timer.lifecycle == core::TimerLifecycle::Finished)
        refuse(st, LiveRefusal::finished);
    if (cut.slot.clock_lineage != observation.clock_lineage)
        refuse(st, LiveRefusal::stale_lineage);
    if (cut.heartbeat && cut.slot.elapsed_ms && observation.elapsed_ms < *cut.slot.elapsed_ms)
        refuse(st, LiveRefusal::regressed);
    return project(st, cut, config.config);
}

// The head's snapshot as committed: typed row, document and balances, read in the session.
ApplicationStateSnapshot read_snapshot(const SqliteWorkSession &s, const QByteArray &token) {
    const auto rows = s.execute(
        {"SELECT format_ref,document,configuration_ref,lifecycle,phase,main_remaining_ms,"
         "grace_remaining_ms,awaiting_confirmation,time_debt_ms FROM main.subathon_app_states "
         "WHERE token=? LIMIT 2",
         {token}});
    if (rows.size() != 1 || rows.front().size() != 9)
        CatalogWriterAccess::refuse_closure(s);
    const auto &x = rows.front();
    ApplicationStateSnapshot head;
    head.token = text(token);
    head.envelope = {text(x[0].toByteArray()), x[1].toByteArray()};
    head.configuration_ref = text(x[2].toByteArray());
    head.timer = {core::TimerLifecycle(x[3].toInt()), core::CountdownPhase(x[4].toInt()),
                  x[5].toLongLong(), x[6].toLongLong(), x[7].toLongLong() != 0};
    head.time_debt_ms = x[8].toLongLong();
    for (const auto &b : s.execute({"SELECT balance_kind,target_ref,units FROM "
                                    "main.subathon_app_balances WHERE token=? "
                                    "ORDER BY balance_kind,target_ref",
                                    {token}}))
        head.balances.push_back(
            {ApplicationBalanceKind(b[0].toInt()), text(b[1].toByteArray()), b[2].toLongLong()});
    return head;
}

// The joined row after the move must be exactly `expected` (L7-style readback).
void readback(const SqliteWorkSession &s, const SqlRow &expected) {
    const auto join = read_join();
    const auto rows = s.execute(join.statement);
    if (rows.size() != 1 || !ba::same_cells(rows.front(), join, expected))
        CatalogWriterAccess::refuse_closure(s);
}

using Hook = std::function<void(const SqliteWorkSession &)>;

// D2: S(g, r) -> S(g+1, r) with A's Main/Grace and the request's observation; no evidence row
// and no state row.
void write_heartbeat(const SqliteWorkSession &s, LiveShared &st, const Cut &cut,
                     const core::TimerState &a, const LiveObservation &observation,
                     const Hook &before_readback) {
    auto document = cut.slot;
    document.observation = observation.observation_ref;
    document.clock_lineage = observation.clock_lineage;
    document.utc_ms = observation.utc_ms;
    document.elapsed_ms = observation.elapsed_ms;
    document.qualified = true;
    const auto encoded = encode_keyed_slot(document);
    (void)s.execute(
        {"UPDATE main.subathon_clock_checkpoint SET generation=?,main_ms=?,grace_ms=?,document=? "
         "WHERE singleton=1 AND base_token=? AND configuration_ref=? AND generation=? AND "
         "revision=? AND root_ordinal=0 AND pending_revision IS NULL",
         {cut.g + 1, qint64(a.main_remaining_ms), qint64(a.grace_remaining_ms), encoded,
          cut.o.token, cut.o.configuration, cut.g, cut.r}});
    (void)ba::clock_changes(s);
    if (before_readback)
        before_readback(s);
    auto expected = cut.before;
    expected[j_slot_generation] = cut.g + 1;
    expected[j_slot_main] = qint64(a.main_remaining_ms);
    expected[j_slot_grace] = qint64(a.grace_remaining_ms);
    expected[j_slot_document] = encoded;
    readback(s, expected);
    st.out.live.write = LiveWrite::heartbeat;
    st.out.live.head = read_snapshot(s, cut.o.token);
    st.out.live.generation = cut.g + 1;
    st.out.live.revision = cut.r;
}

// D5, D6, D16: head move, root (r+1, 0) and slot CAS S(g, r) -> S(g+1, r+1).
struct Semantic {
    core::TimerState timer;
    std::vector<core::TimerTransition> transitions;
    std::vector<core::TimerClockStep> segments;
    core::PauseState pause;
    // #1588: absent for the clock's own writes, which keep the debt.
    const LiveEdit *edit{nullptr};
};
void write_semantic(const SqliteWorkSession &s, LiveShared &st, const Cut &cut,
                    const LiveObservation &observation, const Semantic &next,
                    const Hook &before_readback) {
    check_counters(s, cut);
    const auto lineage = bytes(observation.clock_lineage);
    const auto op =
        next.edit ? next.edit->operation
                  : ApplicationOperationKey{
                        live_scope, text(sha256(lineage + be64(cut.g) + be64(cut.r)).toHex())};
    ApplicationClockObservation clock;
    clock.clock_lineage_ref = observation.clock_lineage;
    clock.observation_ref = observation.observation_ref;
    clock.observed_utc_ms = observation.utc_ms;
    clock.segments = next.segments;
    const auto n =
        clock_head::move_head(s, st, cut.o, next.timer, next.edit ? next.edit->debt : cut.o.debt,
                              op, {}, clock, next.edit ? next.edit->purpose : live_purpose);

    const auto scope = bytes(op.operation_scope);
    const auto operation = bytes(op.operation_ref);
    const auto envelope =
        ba::clock_root_document(op, cut.o.token, n.token, cut.g, cut.r, cut.g + 1, cut.r + 1);
    const auto null = null_value();
    (void)s.execute({"INSERT INTO main.subathon_clock_evidence "
                     "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                     {cut.r + 1,
                      qint64(0),
                      qint64(0),
                      bytes(cut.slot.installation),
                      bytes(cut.slot.timer),
                      bytes(cut.slot.lineage),
                      n.token,
                      n.configuration,
                      cut.ledger,
                      scope,
                      operation,
                      null,
                      null,
                      null,
                      null,
                      qint64(1),
                      null,
                      null,
                      null,
                      qint64(1),
                      envelope}});
    (void)ba::clock_changes(s);

    auto document = cut.slot;
    document.observation = observation.observation_ref;
    document.clock_lineage = observation.clock_lineage;
    document.utc_ms = observation.utc_ms;
    document.elapsed_ms = 0;
    document.qualified = true;
    document.pause = next.pause;
    const auto encoded = encode_keyed_slot(document);
    (void)s.execute(
        {"UPDATE main.subathon_clock_checkpoint SET base_token=?,configuration_ref=?,"
         "generation=?,revision=?,main_ms=?,grace_ms=?,document=? WHERE singleton=1 AND "
         "base_token=? AND configuration_ref=? AND generation=? AND revision=? AND "
         "root_ordinal=0 AND pending_revision IS NULL",
         {n.token, n.configuration, cut.g + 1, cut.r + 1, qint64(next.timer.main_remaining_ms),
          qint64(next.timer.grace_remaining_ms), encoded, cut.o.token, cut.o.configuration, cut.g,
          cut.r}});
    (void)ba::clock_changes(s);
    if (before_readback)
        before_readback(s);
    auto expected = cut.before;
    expected[j_head_token] = n.token;
    expected[j_slot_base] = n.token;
    expected[j_slot_configuration] = n.configuration;
    expected[j_slot_generation] = cut.g + 1;
    expected[j_slot_revision] = cut.r + 1;
    expected[j_slot_main] = qint64(next.timer.main_remaining_ms);
    expected[j_slot_grace] = qint64(next.timer.grace_remaining_ms);
    expected[j_slot_document] = encoded;
    expected[j_root_kind] = qint64(0);
    expected[j_root_members] = qint64(1);
    expected[j_root_scope] = scope;
    expected[j_root_operation] = operation;
    expected[j_root_base] = n.token;
    expected[j_root_configuration] = n.configuration;
    expected[j_root_document] = envelope;
    readback(s, expected);
    st.out.live.write = LiveWrite::semantic;
    st.out.live.transitions = next.transitions;
    st.out.live.head = read_snapshot(s, n.token);
    st.out.live.generation = cut.g + 1;
    st.out.live.revision = cut.r + 1;
}

// The segments that reproduce n from o (D5): the heartbeat step when one exists, then `rest`.
std::vector<core::TimerClockStep> segments(const Projection &p,
                                           std::optional<core::TimerClockStep> rest) {
    std::vector<core::TimerClockStep> out;
    if (p.step)
        out.push_back(*p.step);
    if (rest)
        out.push_back(*rest);
    return out;
}

} // namespace

StorageError LiveClockStore::checkpoint(SqliteWriter &w, CheckpointRequest r, Done done) {
    return checkpoint(w, std::move(r), Seams{}, std::move(done));
}
StorageError LiveClockStore::set_manual_pause(SqliteWriter &w, PauseRequest r, Done done) {
    return set_manual_pause(w, std::move(r), Seams{}, std::move(done));
}
StorageError LiveClockStore::anchor(SqliteWriter &w, AnchorRequest r, Done done) {
    return anchor(w, std::move(r), Seams{}, std::move(done));
}

StorageError LiveClockStore::checkpoint(SqliteWriter &writer, CheckpointRequest request,
                                        Seams seams, Done done) {
    if (refused_input(request.expected, request.config, request.observation, done))
        return StorageError::none;
    return enqueue(
        writer,
        [request, seams](const SqliteWorkSession &s, LiveShared &st) {
            const auto cut = read_cut(s, st, request.expected, request.config);
            const auto p = live_checks(st, cut, request.config, request.observation);
            const bool paused = !cut.slot.pause.reasons.empty();
            st.out.live.paused = paused;
            const core::TimerClockStep rest{request.observation.elapsed_ms - p.elapsed,
                                            request.observation.utc_ms, paused};
            const auto a = advance(st, p.p, request.config.config, rest);
            if (a.transitions.empty() && paused)
                throw Refused{}; // none: nothing to write while paused
            if (a.transitions.empty() && same_shape(a.state, p.p)) {
                write_heartbeat(s, st, cut, a.state, request.observation, seams.before_readback);
                return;
            }
            write_semantic(s, st, cut, request.observation,
                           {a.state, a.transitions, segments(p, rest), cut.slot.pause},
                           seams.before_readback);
        },
        std::move(done));
}

StorageError LiveClockStore::set_manual_pause(SqliteWriter &writer, PauseRequest request,
                                              Seams seams, Done done) {
    if (refused_input(request.expected, request.config, request.observation, done))
        return StorageError::none;
    return enqueue(
        writer,
        [request, seams](const SqliteWorkSession &s, LiveShared &st) {
            const auto cut = read_cut(s, st, request.expected, request.config);
            const auto p = live_checks(st, cut, request.config, request.observation);
            if (cut.slot.pause.reasons.contains(core::PauseReason::Manual) == request.manual)
                refuse(st, LiveRefusal::unchanged);
            const bool paused = !cut.slot.pause.reasons.empty();
            const core::TimerClockStep rest{request.observation.elapsed_ms - p.elapsed,
                                            request.observation.utc_ms, paused};
            const auto a = advance(st, p.p, request.config.config, rest);
            write_semantic(
                s, st, cut, request.observation,
                {a.state, a.transitions, segments(p, rest),
                 core::set_pause_reason(cut.slot.pause, core::PauseReason::Manual, request.manual)},
                seams.before_readback);
        },
        std::move(done));
}

StorageError LiveClockStore::anchor(SqliteWriter &writer, AnchorRequest request, Seams seams,
                                    Done done) {
    if (refused_input(request.expected, request.config, request.observation, done))
        return StorageError::none;
    return enqueue(
        writer,
        [request, seams](const SqliteWorkSession &s, LiveShared &st) {
            const auto cut = read_cut(s, st, request.expected, request.config);
            if (request.policy != core::DowntimePolicy::Freeze)
                refuse(st, LiveRefusal::policy_unavailable);
            if (cut.pending)
                refuse(st, LiveRefusal::review_pending);
            const auto p = project(st, cut, request.config.config);
            const auto &o = request.observation;
            const auto op_ref =
                text(sha256(bytes(o.clock_lineage) + be64(cut.g) + be64(cut.r)).toHex());
            core::DowntimeRecoveryInput input;
            input.basis = {cut.slot.lineage, cut.slot.observation, request.config.configuration_ref,
                           op_ref};
            input.policy = core::DowntimePolicy::Freeze;
            input.timer = p.p;
            input.config = request.config.config;
            input.pause = cut.slot.pause;
            input.checkpoint.observation_ref = cut.slot.observation;
            if (cut.slot.utc_ms)
                input.checkpoint.utc = core::RecoveryUtcInstant{*cut.slot.utc_ms};
            input.restart = {o.observation_ref, core::RecoveryUtcInstant{o.utc_ms}};
            input.gap = core::RecoveryGapUnavailable::Unknown;
            // Schedules are cut to #1308: an empty coverage bound to this anchor.
            core::RecoveryScheduleCoverage coverage;
            coverage.facts_ref = op_ref;
            coverage.delivery_revision = request.config.configuration_ref;
            input.schedule = coverage;
            // Core takes a coverage only over ordered times. A slot saved ahead of this start (the
            // system time went back) claims none, unless it has schedule evidence (#2012).
            const auto &slot = cut.slot;
            if (slot.utc_ms && *slot.utc_ms > o.utc_ms && cut.ledger == 0 &&
                !slot.pause.reasons.contains(core::PauseReason::Schedule) &&
                !slot.frontier_utc_ms && !slot.coverage)
                input.schedule = core::RecoveryScheduleUnavailable::Coverage;
            const auto preview = core::preview_downtime_recovery(input);
            const auto *ready = std::get_if<core::DowntimeRecoveryPreview>(&preview);
            if (!ready)
                refuse(st, LiveRefusal::contradictory);
            const auto &f = ready->freeze;
            std::vector<core::TimerTransition> transitions;
            for (const auto &t : f.transitions)
                transitions.push_back(t.transition);
            std::optional<core::TimerClockStep> rest;
            if (!transitions.empty())
                rest = core::TimerClockStep{0, o.utc_ms, !cut.slot.pause.reasons.empty()};
            write_semantic(s, st, cut, o,
                           {f.timer, std::move(transitions), segments(p, rest),
                            core::clear_pause_pending_at_restart(f.pause)},
                           seams.before_readback);
        },
        std::move(done));
}

// Whether the store has neither a head nor a slot.
static bool empty_pair(const SqliteWorkSession &s) {
    const auto counts = s.execute({"SELECT (SELECT count(*) FROM main.subathon_app_head),"
                                   "(SELECT count(*) FROM main.subathon_clock_checkpoint)",
                                   {}});
    if (counts.size() != 1 || counts.front().size() != 2)
        CatalogWriterAccess::refuse_closure(s);
    return counts.front()[0].toLongLong() == 0 && counts.front()[1].toLongLong() == 0;
}

// #1328 (N1): the cut as stored, through the checked cut's selects without a request, and
// read_snapshot's.
static LiveStoredCut stored_cut(const SqliteWorkSession &s) {
    const auto c = read_cut(s, nullptr);
    LiveStoredCut stored;
    stored.head = read_snapshot(s, c.o.token);
    stored.generation = c.g;
    stored.revision = c.r;
    stored.cadence_ms = c.cadence;
    stored.clock_lineage = c.slot.clock_lineage;
    stored.timer_lineage = c.slot.lineage;
    if (c.heartbeat) {
        // A heartbeat the slot document cannot describe is incoherent stored data.
        if (!c.slot.utc_ms || !c.slot.elapsed_ms)
            CatalogWriterAccess::refuse_closure(s);
        stored.heartbeat = core::TimerClockStep{*c.slot.elapsed_ms, *c.slot.utc_ms, false};
    }
    stored.pause = c.slot.pause;
    stored.pending = c.pending;
    return stored;
}
// Its read-only work, absent when the store has neither a head nor a slot, and what its result
// says.
static auto stored_read() {
    auto cut = std::make_shared<std::optional<LiveStoredCut>>();
    return std::pair(
        [cut](SqliteWorkContext context) -> QVariant {
            const auto s = context.begin();
            if (!empty_pair(s))
                *cut = stored_cut(s);
            s.rollback(); // read-only: nothing is written
            return {};
        },
        [cut](const SqliteWorkResult &result) {
            LiveReadOutcome out;
            out.transaction = result.transaction;
            out.error = result.error;
            // The body's own rollback (writer-transactions-v1.md:173) is the read's success.
            if (result.transaction == TransactionOutcome::rolled_back &&
                result.error == WorkError::not_committed)
                out.cut = std::move(*cut);
            return out;
        });
}
StorageError LiveClockStore::read(SqliteWriter &writer, std::function<void(LiveReadOutcome)> done) {
    const auto [work, outcome] = stored_read();
    return writer.enqueue_work(
        work, [outcome = outcome, done = std::move(done)](const auto &r) { done(outcome(r)); });
}
LiveReadOutcome LiveClockStore::read_now(SqliteWriter &writer) {
    const auto [work, outcome] = stored_read();
    return outcome(writer.run_idle_owner_work(work));
}

bool LiveClockStore::sound(const SqliteWorkSession &s, const std::string &installation,
                           const std::string &timer_ref, const LiveConfig *config,
                           const std::vector<ApplicationBalance> &balances) {
    if (!config)
        return empty_pair(s);
    const auto cut = read_cut(s, nullptr);
    LiveShared st;
    try {
        const auto state = clock_head::read_sas1(s, st, cut.o);
        if (!std::ranges::equal(state.balances, balances, bundle_detail::same_balance))
            return false;
        (void)project(st, cut, config->config);
    } catch (const Refused &) {
        return false;
    }
    const auto root = ba::decode_root(cut.before[j_root_document].toByteArray());
    return cut.o.configuration == bytes(config->configuration_ref) &&
           cut.slot.installation == installation && cut.slot.timer == timer_ref && root &&
           root->scope == cut.before[j_root_scope].toByteArray() &&
           root->operation == cut.before[j_root_operation].toByteArray() &&
           root->after == cut.o.token && root->counters[3] == cut.r &&
           integer(cut.before, j_root_members) == 1 &&
           cut.before[j_root_configuration].toByteArray() == cut.o.configuration &&
           ba::root_identity_matches(s, cut.r, bytes(cut.slot.installation), bytes(cut.slot.timer),
                                     bytes(cut.slot.lineage));
}

std::optional<LiveSaved> LiveClockStore::saved(const SqliteWorkSession &s,
                                               const std::string &installation,
                                               const std::string &timer_ref,
                                               const LiveConfig &config) {
    if (empty_pair(s))
        return {};
    const auto cut = read_cut(s, nullptr);
    if (cut.pending ||
        !sound(s, installation, timer_ref, &config, read_snapshot(s, cut.o.token).balances))
        CatalogWriterAccess::refuse_closure(s);
    LiveShared st;
    const auto p = project(st, cut, config.config); // sound() has made both of them once
    const auto state = clock_head::read_sas1(s, st, cut.o);
    return LiveSaved{text(cut.o.token), p.p, cut.slot.pause,
                     p.step ? p.step->utc_now_ms : state.clock.observed_utc_ms};
}

std::optional<LiveStoredCut> LiveClockStore::editable(const SqliteWorkSession &s,
                                                      const std::string &installation,
                                                      const std::string &timer_ref,
                                                      const LiveConfig &config) {
    if (empty_pair(s))
        return {};
    auto cut = stored_cut(s);
    if (cut.pending || !sound(s, installation, timer_ref, &config, cut.head.balances))
        CatalogWriterAccess::refuse_closure(s);
    return cut;
}

bool LiveClockStore::stage(const SqliteWorkSession &s, const LiveStoredCut &expected,
                           const LiveConfig &config, const LiveObservation &observation,
                           const LiveEdit &edit) {
    LiveShared st;
    try {
        const auto cut = read_cut(s, st, {expected.head.token, expected.revision}, config);
        (void)live_checks(st, cut, config, observation);
        write_semantic(s, st, cut, observation,
                       {edit.timer, {}, edit.segments, cut.slot.pause, &edit}, {});
    } catch (const Refused &) {
        return false;
    }
    return true;
}

ApplicationStateSnapshot LiveClockStore::state(const SqliteWorkSession &s,
                                               const std::string &token) {
    return read_snapshot(s, bytes(token));
}

} // namespace subathon::server::detail
