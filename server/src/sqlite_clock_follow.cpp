// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_clock_follow_p.hpp"

#include <QtEndian>
#include <limits>

namespace subathon::server::bundle_access {
namespace {

// The r5 joined witness: head token, the 13 slot columns after singleton and
// seven root columns. One row costs 21 eight-byte cells plus its payloads.
const QString read_join =
    "SELECT h.token,s.base_token,s.configuration_ref,s.format_version,s.generation,s.revision,"
    "s.root_ordinal,s.pending_revision,s.pending_ordinal,s.main_ms,s.grace_ms,s.cadence_ms,"
    "s.ledger_revision,s.document,e.kind,e.member_count,e.operation_scope,e.operation_ref,"
    "e.base_token,e.configuration_ref,e.document FROM subathon_clock_checkpoint s LEFT JOIN "
    "subathon_app_head h ON h.singleton=s.singleton AND length(h.token) BETWEEN 1 AND 4096 JOIN "
    "subathon_clock_evidence e ON e.revision=s.revision AND e.ordinal=s.root_ordinal "
    "WHERE s.singleton=1 LIMIT 2";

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

// Typed cell equality: an expected integer accepts only an SQLite integer and
// an expected NULL only NULL; every other value compares type and bytes.
bool same_row(const SqlRow &actual, const SqlRow &expected) {
    if (actual.size() != expected.size())
        return false;
    for (qsizetype i = 0; i < expected.size(); ++i) {
        const auto &have = actual[i];
        const auto &want = expected[i];
        if (want.isNull()) {
            if (!have.isNull())
                return false;
        } else if (want.metaType().id() == QMetaType::LongLong) {
            if (have.isNull() || !detail::integer_value(have) ||
                have.toLongLong() != want.toLongLong())
                return false;
        } else if (have.metaType() != want.metaType() || have != want) {
            return false;
        }
    }
    return true;
}

bool is_blob(const QVariant &value) {
    return !value.isNull() && value.metaType().id() == QMetaType::QByteArray;
}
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
    const auto rows = session.execute(
        {"SELECT installation_ref,timer_ref,lineage_ref FROM main.subathon_clock_evidence "
         "WHERE revision=? AND ordinal=0 AND kind=0 LIMIT 2",
         {revision}});
    return rows.size() == 1 && rows.front().size() == 3 && is_blob(rows.front()[0]) &&
           is_blob(rows.front()[1]) && is_blob(rows.front()[2]) &&
           rows.front()[0].toByteArray() == installation &&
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
    if (!governed_checkpoint(access.session_))
        return std::nullopt;
    const auto selected = metered(access.session_, {read_join, {}}).rows;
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
    if (selected.size() != 1 || row.size() != joined_columns)
        refuse_unit(access.session_);
    for (const int column :
         {slot_format, slot_generation, slot_revision, slot_root_ordinal, slot_main, slot_grace,
          slot_cadence, slot_ledger, root_kind, root_members})
        if (!is_integer(row[column]))
            refuse_unit(access.session_);
    for (const int column : {head_token, slot_base, slot_configuration, slot_document, root_scope,
                             root_operation, root_base, root_configuration, root_document})
        if (!is_blob(row[column]))
            refuse_unit(access.session_);
    const auto generation = row[slot_generation].toLongLong();
    const auto revision = row[slot_revision].toLongLong();
    QByteArray installation, timer, lineage;
    const auto root = decode_root(row[root_document].toByteArray());
    // The slot, its root and the head must be one coherent checked cut.
    if (row[head_token] != token || row[slot_base] != token ||
        row[slot_configuration] != configuration || row[slot_format].toLongLong() != 1 ||
        generation < 1 || revision < 1 || revision > generation ||
        row[slot_root_ordinal].toLongLong() != 0 ||
        row[slot_main].toLongLong() != head.timer.main_remaining_ms ||
        row[slot_grace].toLongLong() != head.timer.grace_remaining_ms ||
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

    const auto &operation = bundle.intent.operation;
    const auto after = bytes(bundle.after.token);
    const auto after_configuration = bytes(bundle.after.configuration_ref);
    const auto document = clock_root_document(operation, token, after, generation, revision,
                                              generation + 1, revision + 1);
    const auto null = null_integer();
    ClockFollow follow;
    follow.head = head;
    follow.before = row;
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
                   qint64(bundle.after.timer.main_remaining_ms),
                   qint64(bundle.after.timer.grace_remaining_ms), token, configuration, generation,
                   revision}};
    // The readback keeps cadence, ledger, pending pair and slot document.
    follow.after = row;
    follow.after[head_token] = after;
    follow.after[slot_base] = after;
    follow.after[slot_configuration] = after_configuration;
    follow.after[slot_generation] = generation + 1;
    follow.after[slot_revision] = revision + 1;
    follow.after[slot_main] = qint64(bundle.after.timer.main_remaining_ms);
    follow.after[slot_grace] = qint64(bundle.after.timer.grace_remaining_ms);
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
    return metered(session, {read_join, {}});
}

ClockReadback clock_readback(Access &access, const ClockFollow &follow,
                             const PreparedApplicationBundle &bundle) {
    auto joined = clock_joined(access.session_);
    if (joined.rows.size() != 1 || !same_row(joined.rows.front(), follow.after))
        refuse_unit(access.session_);
    auto record = access.lookup(bundle.intent.operation);
    if (!record)
        refuse_unit(access.session_);
    if (!same_record(*record, bundle, follow.head))
        refuse_unit(access.session_);
    return {std::move(joined), std::move(*record)};
}

ClockFollowWitness clock_follow(Access &access, const ClockFollow &follow,
                                const PreparedApplicationBundle &bundle) {
    ClockFollowWitness witness;
    witness.head_changes = clock_changes(access.session_);
    clock_append_root(access.session_, follow);
    witness.root_changes = clock_changes(access.session_);
    clock_move_slot(access.session_, follow);
    witness.slot_changes = clock_changes(access.session_);
    witness.readback = clock_readback(access, follow, bundle);
    return witness;
}

void clock_closure_fence(const SqliteWorkSession &session, const SqliteBundleLimits &limits,
                         const RecordedApplicationBundle &record,
                         const std::optional<std::string> &installation) {
    if (!governed_checkpoint(session))
        return;
    const auto &operation = record.intent.operation;
    const auto scope = bytes(operation.operation_scope);
    const auto ref = bytes(operation.operation_ref);
    const auto before = bytes(record.persisted_head.token);
    const auto after = bytes(record.after.token);
    // The record's own root, by key, ordered and bounded: a second row is
    // a truncated or duplicated selection and refuses.
    const auto own = session.execute(
        {"SELECT revision,ordinal,kind,installation_ref,timer_ref,lineage_ref,base_token,"
         "configuration_ref,ledger_revision,operation_scope,operation_ref,episode_ref,"
         "schedule_id,nominal_ms,fold_run,member_count,link_revision,link_ordinal,page_no,"
         "format_version,document FROM main.subathon_clock_evidence WHERE kind=0 AND "
         "operation_scope=? AND operation_ref=? ORDER BY revision,ordinal LIMIT 2",
         {scope, ref}});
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
    if (own.front().size() != 21 || !is_blob(own.front()[20]))
        refuse_unit(session);
    // r5 correction 03: the own root's installation, timer and lineage equal the
    // slot document's, and the installation also equals the work's typed one.
    const auto slot_rows = session.execute(
        {"SELECT document FROM main.subathon_clock_checkpoint WHERE singleton=1 LIMIT 2", {}});
    QByteArray slot_installation, slot_timer, slot_lineage;
    if (slot_rows.size() != 1 || slot_rows.front().size() != 1 ||
        !is_blob(slot_rows.front().front()) ||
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
        return is_blob(row[column]) && row[column].toByteArray().size() <= limits.reference_bytes;
    };
    if (body->scope != scope || body->operation != ref || body->before != before ||
        body->after != after || body->counters[0] == std::numeric_limits<qint64>::max() ||
        body->counters[1] == std::numeric_limits<qint64>::max() ||
        body->counters[2] != body->counters[0] + 1 || body->counters[3] != body->counters[1] + 1 ||
        !bounded(3) || !bounded(4) || !bounded(5) || !is_integer(row[8]) ||
        !same_row(row, {revision, qint64(0), qint64(0), row[3],
                        row[4],   row[5],    after,     bytes(record.after.configuration_ref),
                        row[8],   scope,     ref,       null,
                        null,     null,      null,      qint64(1),
                        null,     null,      null,      qint64(1),
                        row[20]}))
        refuse_unit(session);
}

} // namespace subathon::server::bundle_access
