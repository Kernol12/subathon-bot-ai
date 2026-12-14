// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_clock_follow_p.hpp"

#include <QtEndian>
#include <limits>

namespace subathon::server::bundle_access {
namespace {

// The r5 joined witness: head token, the 13 slot columns after singleton and
// seven root columns. One row costs 21 eight-byte cells plus its payloads.
// STORAGE-025 C11 read_join (21 entries; h.token is also bounded by its JOIN
// predicate). The companions follow main's 21 cells and are excluded from every
// charge and from the witness rows.
ClockSelect read_join() {
    return clock_select(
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

// Joined-row positions.
enum Column {
    head_token,
    slot_base,
    slot_configuration,
    slot_format,
    slot_generation,
    slot_revision,
    slot_root_ordinal,
    slot_pending_revision,
    slot_pending_ordinal,
    slot_main,
    slot_grace,
    slot_cadence,
    slot_ledger,
    slot_document,
    root_kind,
    root_members,
    root_scope,
    root_operation,
    root_base,
    root_configuration,
    root_document,
    joined_columns
};

QVariant null_integer() { return QVariant(QMetaType::fromType<qint64>()); }

// Typed cell equality on a guarded row: `same_cells` (C4, C11), so a withheld value
// never matches and an expected NULL matches only typeof 'null' (presence :57-58).
bool same_row(const SqlRow &actual, const ClockSelect &select, const SqlRow &expected) {
    return same_cells(actual, select, expected);
}

// The typeof companion decides (C4; :71-74): a withheld BLOB is still a BLOB here,
// and its NULL value cell then fails the caller's own value check.
bool is_blob(const SqlRow &row, const ClockSelect &select, int column) {
    return stored_as(row, select.cells[column], "blob");
}
bool is_integer(const SqlRow &row, const ClockSelect &select, int column) {
    return stored_as(row, select.cells[column], "integer");
}
// The unguarded changes() witness keeps main's value check.
bool is_integer(const QVariant &value) { return !value.isNull() && detail::integer_value(value); }

bool take_ref(QByteArrayView &document, QByteArray &ref) {
    if (document.size() < 4)
        return false;
    const auto length = qFromBigEndian<quint32>(document.data());
    document = document.sliced(4);
    if (length == 0 || length > 4096 || length > quint32(document.size()))
        return false;
    ref = document.first(length).toByteArray();
    document = document.sliced(length);
    return true;
}

// The form-0 slot document starts with the installation, timer and lineage refs.
bool slot_identity(const QByteArray &slot, QByteArray &installation, QByteArray &timer,
                   QByteArray &lineage) {
    QByteArrayView document(slot);
    if (document.empty() || document.front() != 0)
        return false;
    document = document.sliced(1);
    return take_ref(document, installation) && take_ref(document, timer) &&
           take_ref(document, lineage);
}

struct RootBody {
    QByteArray scope, operation, before, after;
    qint64 counters[4]{};
};

// The frozen inline root envelope: tag 0, exact body length, body tag 1, four
// refs and four signed big-endian counters, with no trailing bytes.
std::optional<RootBody> decode_root(const QByteArray &root) {
    QByteArrayView document(root);
    if (document.size() < 6 || document.front() != 0)
        return std::nullopt;
    const auto length = qFromBigEndian<quint32>(document.data() + 1);
    document = document.sliced(5);
    if (length != quint32(document.size()) || document.front() != 1)
        return std::nullopt;
    document = document.sliced(1);
    RootBody body;
    for (auto *ref : {&body.scope, &body.operation, &body.before, &body.after})
        if (!take_ref(document, *ref))
            return std::nullopt;
    if (document.size() != 32)
        return std::nullopt;
    for (int i = 0; i < 4; ++i)
        body.counters[i] = qFromBigEndian<qint64>(document.data() + 8 * i);
    return body;
}

// #836 D3: the heartbeat step of a form-0 slot document, after its seven refs: the optional
// UTC, then the optional elapsed since the anchor. Absent when either is absent.
struct HeartbeatStep {
    qint64 elapsed{0};
    qint64 utc{0};
};
bool take_i64(QByteArrayView &document, qint64 &value) {
    if (document.size() < 8)
        return false;
    value = qFromBigEndian<qint64>(document.data());
    document = document.sliced(8);
    return true;
}
bool take_present(QByteArrayView &document, qint64 &value) {
    if (document.empty() || document.front() != 1)
        return false;
    document = document.sliced(1);
    return take_i64(document, value);
}
std::optional<HeartbeatStep> slot_heartbeat(const QByteArray &slot) {
    QByteArrayView document(slot);
    if (document.empty() || document.front() != 0)
        return std::nullopt;
    document = document.sliced(1);
    QByteArray ref;
    for (int i = 0; i < 7; ++i)
        if (!take_ref(document, ref))
            return std::nullopt;
    HeartbeatStep step;
    if (!take_present(document, step.utc) || !take_present(document, step.elapsed) ||
        step.elapsed < 0)
        return std::nullopt;
    return step;
}

// #836 836.1: the SAS1 after-state's basis and first clock segment (the application state
// grammar, application_state_codec_internal.hpp): magic, configuration, present basis, clock
// lineage, observation, observed UTC, then the segment count and the first segment.
constexpr std::string_view state_format = "subathon.internal.application-state.v1";
struct Sas1First {
    QByteArray basis;
    qint64 elapsed{0};
    qint64 utc{0};
    bool paused{false};
};
std::optional<Sas1First> sas1_first(const ApplicationEnvelope &envelope) {
    if (envelope.format_ref != state_format)
        return std::nullopt;
    QByteArrayView document(envelope.document);
    if (!document.startsWith("SAS1"))
        return std::nullopt;
    document = document.sliced(4);
    Sas1First first;
    QByteArray ref;
    qint64 observed = 0;
    if (!take_ref(document, ref) || document.empty() || document.front() != 1)
        return std::nullopt;
    document = document.sliced(1);
    if (!take_ref(document, first.basis) || !take_ref(document, ref) || !take_ref(document, ref) ||
        !take_i64(document, observed) || document.size() < 4)
        return std::nullopt;
    const auto count = qFromBigEndian<quint32>(document.data());
    document = document.sliced(4);
    if (count < 1 || !take_i64(document, first.elapsed) || !take_i64(document, first.utc) ||
        document.empty() || quint8(document.front()) > 1)
        return std::nullopt;
    first.paused = document.front() == 1;
    return first;
}

// #836 D3 with the 836.1 condition: the slot's projected Main/Grace are the head advanced by
// the slot's own heartbeat step, and the after-state starts from that same step.
bool heartbeat_form(const ApplicationStateSnapshot &head, const ApplicationStateSnapshot &next,
                    qint64 generation, qint64 root_next_generation, qint64 slot_main_ms,
                    qint64 slot_grace_ms, const QByteArray &slot_document) {
    const auto &o = head.timer;
    if (generation <= root_next_generation || o.lifecycle != core::TimerLifecycle::Active ||
        o.awaiting_confirmation)
        return false;
    const auto step = slot_heartbeat(slot_document);
    const auto first = sas1_first(next.envelope);
    if (!step || !first || first->basis != bytes(head.token) || first->paused ||
        first->elapsed != step->elapsed || first->utc != step->utc)
        return false;
    // Inside the phase the step counts the phase's remaining time down; reaching zero is a
    // transition, which only a semantic write may record.
    const auto e = step->elapsed;
    if (o.phase == core::CountdownPhase::Main)
        return slot_grace_ms == o.grace_remaining_ms && e < o.main_remaining_ms &&
               slot_main_ms == o.main_remaining_ms - e;
    return o.main_remaining_ms == 0 && slot_main_ms == 0 && e < o.grace_remaining_ms &&
           slot_grace_ms == o.grace_remaining_ms - e;
}

// Contradictory selected stored data fails closed as WorkError::sql_failure
// with whole-unit rollback (r5), through the writer's own failure path.
[[noreturn]] void refuse_unit(const SqliteWorkSession &session) {
    detail::CatalogWriterAccess::refuse_closure(session);
}

template <typename Integer> void append_big_endian(QByteArray &out, Integer value) {
    char encoded[sizeof(Integer)];
    qToBigEndian(value, encoded);
    out.append(encoded, sizeof(encoded));
}

bool same_effect(const ApplicationEffect &a, const ApplicationEffect &b) {
    if (a.components.size() != b.components.size())
        return false;
    for (size_t i = 0; i < a.components.size(); ++i) {
        const auto &x = a.components[i], &y = b.components[i];
        if (x.kind != y.kind || x.units != y.units || x.target_ref != y.target_ref)
            return false;
    }
    return a.request_ordinal == b.request_ordinal && a.arithmetic_role == b.arithmetic_role &&
           a.unit == b.unit && a.exact_requested_units == b.exact_requested_units &&
           a.requested_units == b.requested_units && a.rounding_residual == b.rounding_residual &&
           a.maximum_main_ms == b.maximum_main_ms && a.deficit_policy == b.deficit_policy &&
           a.deficit_disposition == b.deficit_disposition &&
           a.application_explanation == b.application_explanation;
}

bool same_job(const ApplicationJobIntent &a, const ApplicationJobIntent &b) {
    return a.job_ref == b.job_ref && a.source_request_ordinal == b.source_request_ordinal &&
           a.group_ref == b.group_ref && a.group_ordinal == b.group_ordinal &&
           bundle_detail::same_envelope(a.envelope, b.envelope);
}

bool same_reversal(const ApplicationReversalOccurrence &a, const ApplicationReversalLink &b) {
    return a.request_ordinal == b.request_ordinal &&
           bundle_detail::same_key(a.original.operation, b.original.operation) &&
           a.original.request_ordinal == b.original.request_ordinal &&
           a.original.component_kind == b.original.component_kind &&
           a.previous_cumulative == b.expected_prior_cumulative && a.cumulative == b.cumulative &&
           a.requested_increment == b.requested_increment &&
           a.cumulative_fraction == b.cumulative_fraction &&
           a.exact_entitlement == b.exact_entitlement &&
           a.rounding_residual == b.rounding_residual && a.full_refund == b.full_refund;
}

// The typed record read back in the same session is exactly the staged bundle
// over the checked head, including the contribution snapshot.
bool same_record(const RecordedApplicationBundle &r, const PreparedApplicationBundle &b,
                 const ApplicationStateSnapshot &head) {
    const auto &i = b.intent;
    if (i.contribution_id) {
        const auto &expected = *i.expected_contribution_state;
        const auto after = i.kind == ApplicationOperationKind::original
                               ? core::ContributionApplication::applied
                               : expected.conditions.application;
        if (!r.contribution || r.contribution->contribution_id != *i.contribution_id ||
            r.contribution->before != expected || r.contribution->application_after != after)
            return false;
    } else if (r.contribution) {
        return false;
    }
    return bundle_detail::same_intent(r.intent, i) &&
           bundle_detail::same_state(r.persisted_head, head) &&
           bundle_detail::same_state(r.advanced_before, b.advanced_before) &&
           bundle_detail::same_state(r.after, b.after) &&
           r.advance_explanation == b.advance_explanation &&
           std::equal(r.effects.begin(), r.effects.end(), b.effects.begin(), b.effects.end(),
                      same_effect) &&
           std::equal(r.jobs.begin(), r.jobs.end(), b.jobs.begin(), b.jobs.end(), same_job) &&
           r.transitions == b.transitions &&
           std::equal(r.reversals.begin(), r.reversals.end(), b.reversals.begin(),
                      b.reversals.end(), same_reversal) &&
           bundle_detail::same_envelope(r.result, b.result) &&
           r.audit.actor_ref == b.audit.actor_ref && r.audit.decision_ref == b.audit.decision_ref &&
           r.audit.reason == b.audit.reason &&
           bundle_detail::same_envelope(r.audit.envelope, b.audit.envelope);
}

// The kind-0 root at `revision`, read by its primary key, carries exactly the
// slot document's installation, timer and lineage.
bool root_identity_matches(const SqliteWorkSession &session, qint64 revision,
                           const QByteArray &installation, const QByteArray &timer,
                           const QByteArray &lineage) {
    const auto select = clock_select({"installation_ref", "timer_ref", "lineage_ref"}, "rrr",
                                     "FROM main.subathon_clock_evidence "
                                     "WHERE revision=? AND ordinal=0 AND kind=0 LIMIT 2",
                                     {revision});
    const auto rows = session.execute(select.statement);
    return rows.size() == 1 && main_width(rows.front(), select) == 3 &&
           is_blob(rows.front(), select, 0) && is_blob(rows.front(), select, 1) &&
           is_blob(rows.front(), select, 2) && rows.front()[0].toByteArray() == installation &&
           rows.front()[1].toByteArray() == timer && rows.front()[2].toByteArray() == lineage;
}

// The checkpoint closure applies on every routed successor head, the exact heads
// that routed_successor names (22, 23, RATES-015's v24 and RULES-007's v25). Any other governing
// head refuses rather than skipping it; legacy stores have no checkpoint and
// keep the shipped path.
bool governed_checkpoint(const SqliteWorkSession &session) {
    if (detail::routed_successor(session))
        return true;
    if (detail::CatalogWriterAccess::governing(session))
        refuse_unit(session);
    return false;
}

ClockWitness metered(const SqliteWorkSession &session, const SqlStatement &statement) {
    detail::ClockStatementLedger ledger{};
    auto rows = detail::CatalogWriterAccess::metered(session, statement, ledger);
    return {std::move(rows), ledger.result_bytes};
}
// The witness of a guarded read keeps main's cells only (C11 C5, L9); the caller
// checks the full rows, companions included, first.
ClockWitness main_witness(ClockWitness witness, const ClockSelect &select) {
    for (auto &row : witness.rows)
        row = main_cells(row, select);
    return witness;
}

} // namespace

QByteArray clock_root_document(const ApplicationOperationKey &operation, const QByteArray &before,
                               const QByteArray &after, qint64 generation, qint64 revision,
                               qint64 next_generation, qint64 next_revision) {
    const auto scope = bytes(operation.operation_scope);
    const auto ref = bytes(operation.operation_ref);
    QByteArray body(1, '\1');
    for (const QByteArrayView part : {QByteArrayView(scope), QByteArrayView(ref),
                                      QByteArrayView(before), QByteArrayView(after)}) {
        append_big_endian(body, static_cast<quint32>(part.size()));
        body.append(part.data(), part.size());
    }
    for (const qint64 counter : {generation, revision, next_generation, next_revision})
        append_big_endian(body, counter);
    QByteArray root(1, '\0');
    append_big_endian(root, static_cast<quint32>(body.size()));
    root.append(body);
    return root;
}

std::optional<ClockFollow> clock_follow_basis(Access &access, const ApplicationStateSnapshot &head,
                                              const PreparedApplicationBundle &bundle) {
    return clock_follow_basis(access, head, bundle.intent.operation, bundle.after);
}

std::optional<ClockFollow> clock_follow_basis(Access &access, const ApplicationStateSnapshot &head,
                                              const ApplicationOperationKey &operation,
                                              const ApplicationStateSnapshot &next,
                                              ClockFollowForm form) {
    if (!governed_checkpoint(access.session_))
        return std::nullopt;
    const auto join = read_join();
    const auto selected = metered(access.session_, join.statement).rows;
    if (selected.isEmpty()) {
        // No joined cut: a slotless store keeps the shipped path, but a slot
        // whose root is missing refuses before any write.
        if (!access.session_.execute({"SELECT 1 FROM main.subathon_clock_checkpoint LIMIT 1", {}})
                 .isEmpty())
            refuse_unit(access.session_);
        return std::nullopt;
    }
    const auto token = bytes(head.token);
    const auto configuration = bytes(head.configuration_ref);
    const auto &row = selected.front();
    if (selected.size() != 1 || main_width(row, join) != joined_columns)
        refuse_unit(access.session_);
    for (const int column :
         {slot_format, slot_generation, slot_revision, slot_root_ordinal, slot_main, slot_grace,
          slot_cadence, slot_ledger, root_kind, root_members})
        if (!is_integer(row, join, column))
            refuse_unit(access.session_);
    for (const int column : {head_token, slot_base, slot_configuration, slot_document, root_scope,
                             root_operation, root_base, root_configuration, root_document})
        if (!is_blob(row, join, column))
            refuse_unit(access.session_);
    const auto generation = row[slot_generation].toLongLong();
    const auto revision = row[slot_revision].toLongLong();
    QByteArray installation, timer, lineage;
    const auto root = decode_root(row[root_document].toByteArray());
    // #836 D3: a slot Main/Grace other than the head's is accepted only in heartbeat form.
    const auto slot_main_ms = row[slot_main].toLongLong();
    const auto slot_grace_ms = row[slot_grace].toLongLong();
    const bool slot_is_head = slot_main_ms == head.timer.main_remaining_ms &&
                              slot_grace_ms == head.timer.grace_remaining_ms;
    const bool projection =
        slot_is_head || (form == ClockFollowForm::successor && root &&
                         heartbeat_form(head, next, generation, root->counters[2], slot_main_ms,
                                        slot_grace_ms, row[slot_document].toByteArray()));
    // The slot, its root and the head must be one coherent checked cut.
    if (row[head_token] != token || row[slot_base] != token ||
        row[slot_configuration] != configuration || row[slot_format].toLongLong() != 1 ||
        generation < 1 || revision < 1 || revision > generation ||
        row[slot_root_ordinal].toLongLong() != 0 || !projection ||
        row[slot_cadence].toLongLong() <= 0 || row[slot_ledger].toLongLong() < 0 ||
        !slot_identity(row[slot_document].toByteArray(), installation, timer, lineage) ||
        row[root_kind].toLongLong() != 0 || row[root_members].toLongLong() != 1 ||
        row[root_base] != token || row[root_configuration] != configuration || !root ||
        root->scope != row[root_scope].toByteArray() ||
        root->operation != row[root_operation].toByteArray() || root->after != token ||
        root->counters[3] != revision)
        refuse_unit(access.session_);
    // r5 correction 03: the stage has no typed installation, timer or lineage,
    // so the checked slot document binds them. The selected root must echo it.
    if (!root_identity_matches(access.session_, revision, installation, timer, lineage))
        refuse_unit(access.session_);
    if (generation == std::numeric_limits<qint64>::max() ||
        revision == std::numeric_limits<qint64>::max())
        detail::CatalogWriterAccess::refuse_limit(access.session_);

    const auto after = bytes(next.token);
    const auto after_configuration = bytes(next.configuration_ref);
    const auto document = clock_root_document(operation, token, after, generation, revision,
                                              generation + 1, revision + 1);
    const auto null = null_integer();
    ClockFollow follow;
    follow.head = head;
    follow.before = main_cells(row, join); // main's cells; the readback reads typeof afresh
    follow.root = {revision + 1,
                   qint64(0),
                   qint64(0),
                   installation,
                   timer,
                   lineage,
                   after,
                   after_configuration,
                   row[slot_ledger].toLongLong(),
                   bytes(operation.operation_scope),
                   bytes(operation.operation_ref),
                   null,
                   null,
                   null,
                   null,
                   qint64(1),
                   null,
                   null,
                   null,
                   qint64(1),
                   document};
    follow.cas = {"UPDATE main.subathon_clock_checkpoint SET base_token=?,configuration_ref=?,"
                  "generation=?,revision=?,main_ms=?,grace_ms=? WHERE singleton=1 AND "
                  "base_token=? AND configuration_ref=? AND generation=? AND revision=? AND "
                  "root_ordinal=0",
                  {after, after_configuration, generation + 1, revision + 1,
                   qint64(next.timer.main_remaining_ms), qint64(next.timer.grace_remaining_ms),
                   token, configuration, generation, revision}};
    // The readback keeps cadence, ledger, pending pair and slot document.
    follow.after = follow.before;
    follow.after[head_token] = after;
    follow.after[slot_base] = after;
    follow.after[slot_configuration] = after_configuration;
    follow.after[slot_generation] = generation + 1;
    follow.after[slot_revision] = revision + 1;
    follow.after[slot_main] = qint64(next.timer.main_remaining_ms);
    follow.after[slot_grace] = qint64(next.timer.grace_remaining_ms);
    follow.after[root_scope] = bytes(operation.operation_scope);
    follow.after[root_operation] = bytes(operation.operation_ref);
    follow.after[root_base] = after;
    follow.after[root_configuration] = after_configuration;
    follow.after[root_document] = document;
    return follow;
}

ClockWitness clock_changes(const SqliteWorkSession &session) {
    auto witness = metered(session, {"SELECT changes()", {}});
    const auto &rows = witness.rows;
    if (rows.size() != 1 || rows.front().size() != 1 || !is_integer(rows.front().front()) ||
        rows.front().front().toLongLong() != 1)
        detail::CatalogWriterAccess::refuse_closure(session);
    return witness;
}

void clock_append_root(const SqliteWorkSession &session, const ClockFollow &follow) {
    (void)session.execute({"INSERT INTO main.subathon_clock_evidence "
                           "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                           follow.root});
}

void clock_move_slot(const SqliteWorkSession &session, const ClockFollow &follow) {
    (void)session.execute(follow.cas);
}

ClockWitness clock_joined(const SqliteWorkSession &session) {
    const auto join = read_join();
    return main_witness(metered(session, join.statement), join);
}

namespace {
// The joined head/slot/root row read back in the session must be the follow's after-cut.
ClockWitness joined_readback(Access &access, const ClockFollow &follow) {
    const auto join = read_join();
    auto joined = metered(access.session_, join.statement);
    if (joined.rows.size() != 1 || !same_row(joined.rows.front(), join, follow.after))
        refuse_unit(access.session_);
    return main_witness(std::move(joined), join);
}

// Root append and slot CAS after the caller's checked head witness.
void move_cut(Access &access, const ClockFollow &follow, ClockWitness &root_changes,
              ClockWitness &slot_changes) {
    clock_append_root(access.session_, follow);
    root_changes = clock_changes(access.session_);
    clock_move_slot(access.session_, follow);
    slot_changes = clock_changes(access.session_);
}
} // namespace

ClockReadback clock_readback(Access &access, const ClockFollow &follow,
                             const PreparedApplicationBundle &bundle) {
    auto joined = joined_readback(access, follow);
    auto record = access.lookup(bundle.intent.operation);
    if (!record)
        refuse_unit(access.session_);
    if (!same_record(*record, bundle, follow.head))
        refuse_unit(access.session_);
    return {std::move(joined), std::move(*record)};
}

ClockFollowWitness clock_follow(Access &access, const ClockFollow &follow,
                                const PreparedApplicationBundle &bundle) {
    return clock_follow(access, follow, bundle, clock_changes(access.session_));
}

ClockFollowWitness clock_follow(Access &access, const ClockFollow &follow,
                                const PreparedApplicationBundle &bundle,
                                ClockWitness head_changes) {
    ClockFollowWitness witness;
    witness.head_changes = std::move(head_changes);
    move_cut(access, follow, witness.root_changes, witness.slot_changes);
    witness.readback = clock_readback(access, follow, bundle);
    return witness;
}

ClockWitness clock_follow(Access &access, const ClockFollow &follow,
                          const std::function<bool()> &own_record) {
    (void)clock_changes(access.session_);
    ClockWitness root_changes, slot_changes;
    move_cut(access, follow, root_changes, slot_changes);
    auto joined = joined_readback(access, follow);
    if (!own_record())
        refuse_unit(access.session_);
    return joined;
}

void clock_closure_fence(const SqliteWorkSession &session, const SqliteBundleLimits &limits,
                         const RecordedApplicationBundle &record,
                         const std::optional<std::string> &installation) {
    clock_closure_fence(session, limits, record.intent.operation, record.persisted_head,
                        record.after, installation);
}

void clock_closure_fence(const SqliteWorkSession &session, const SqliteBundleLimits &limits,
                         const ApplicationOperationKey &operation,
                         const ApplicationStateSnapshot &persisted,
                         const ApplicationStateSnapshot &next,
                         const std::optional<std::string> &installation) {
    if (!governed_checkpoint(session))
        return;
    const auto scope = bytes(operation.operation_scope);
    const auto ref = bytes(operation.operation_ref);
    const auto before = bytes(persisted.token);
    const auto after = bytes(next.token);
    // The record's own root, by key, ordered and bounded: a second row is
    // a truncated or duplicated selection and refuses.
    // C11 :429, as select_root (21 entries).
    const auto own_select =
        clock_select({"revision",        "ordinal",         "kind",          "installation_ref",
                      "timer_ref",       "lineage_ref",     "base_token",    "configuration_ref",
                      "ledger_revision", "operation_scope", "operation_ref", "episode_ref",
                      "schedule_id",     "nominal_ms",      "fold_run",      "member_count",
                      "link_revision",   "link_ordinal",    "page_no",       "format_version",
                      "document"},
                     "sssrrrrrsrrrrsssssssd",
                     "FROM main.subathon_clock_evidence WHERE kind=0 AND "
                     "operation_scope=? AND operation_ref=? ORDER BY revision,ordinal LIMIT 2",
                     {scope, ref});
    const auto own = session.execute(own_select.statement);
    if (own.size() > 1)
        refuse_unit(session);
    if (own.isEmpty()) {
        // On a slotted store the initial checkpoint needs a blank basis, so every
        // #312 record has its own root. Once a slot or any kind-0 root exists, a
        // missing own root is contradiction, not pre-checkpoint history.
        const auto slotted = session.execute(
            {"SELECT 1 WHERE EXISTS(SELECT 1 FROM main.subathon_clock_checkpoint) OR "
             "EXISTS(SELECT 1 FROM main.subathon_clock_evidence WHERE kind=0)",
             {}});
        if (!slotted.isEmpty())
            refuse_unit(session);
        return;
    }
    if (main_width(own.front(), own_select) != 21 || !is_blob(own.front(), own_select, 20))
        refuse_unit(session);
    // r5 correction 03: the own root's installation, timer and lineage equal the
    // slot document's, and the installation also equals the work's typed one.
    const auto slot_select = clock_select(
        {"document"}, "d", "FROM main.subathon_clock_checkpoint WHERE singleton=1 LIMIT 2");
    const auto slot_rows = session.execute(slot_select.statement); // C11 :454
    QByteArray slot_installation, slot_timer, slot_lineage;
    if (slot_rows.size() != 1 || main_width(slot_rows.front(), slot_select) != 1 ||
        !is_blob(slot_rows.front(), slot_select, 0) ||
        !slot_identity(slot_rows.front().front().toByteArray(), slot_installation, slot_timer,
                       slot_lineage) ||
        (installation && slot_installation != bytes(*installation)) ||
        own.front()[3] != slot_installation || own.front()[4] != slot_timer ||
        own.front()[5] != slot_lineage)
        refuse_unit(session);
    const auto body = decode_root(own.front()[20].toByteArray());
    if (!body)
        refuse_unit(session);
    const auto &row = own.front();
    const auto revision = body->counters[3];
    const auto null = null_integer();
    const auto bounded = [&](int column) {
        // Type, then the stored length from the companion (C4): a withheld reference
        // is out of bounds, as main's fetched oversized value was.
        return is_blob(row, own_select, column) &&
               stored_bytes(row, own_select.cells[column]) <= limits.reference_bytes;
    };
    if (body->scope != scope || body->operation != ref || body->before != before ||
        body->after != after || body->counters[0] == std::numeric_limits<qint64>::max() ||
        body->counters[1] == std::numeric_limits<qint64>::max() ||
        body->counters[2] != body->counters[0] + 1 || body->counters[3] != body->counters[1] + 1 ||
        !bounded(3) || !bounded(4) || !bounded(5) || !is_integer(row, own_select, 8) ||
        !same_row(row, own_select, {revision, qint64(0), qint64(0), row[3],
                                    row[4],   row[5],    after,     bytes(next.configuration_ref),
                                    row[8],   scope,     ref,       null,
                                    null,     null,      null,      qint64(1),
                                    null,     null,      null,      qint64(1),
                                    row[20]}))
        refuse_unit(session);
}

} // namespace subathon::server::bundle_access
