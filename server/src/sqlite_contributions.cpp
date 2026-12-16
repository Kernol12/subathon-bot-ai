// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_contribution_reader_p.hpp"
#include <QStringList>
#include <QThread>
#include <algorithm>
#include <array>
#include <limits>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_receipts.hpp>
#include <subathon/server/sqlite_retained_context.hpp>
#include <utility>

namespace subathon::server {
namespace {
using namespace sqlite_row_values;
// Exact approved migration3 literals. Earlier factories retain immutable prefixes1/2.
const std::array<QString, 4> migration_sql = {
    "CREATE TABLE subathon_contribution_allocator(singleton INTEGER PRIMARY KEY CHECK(typeof(si"
    "ngleton)='integer' AND singleton=1), last_allocated BLOB CHECK(last_allocated IS NULL OR ("
    "typeof(last_allocated)='blob' AND length(last_allocated)=8)))",
    "CREATE TABLE subathon_contributions(contribution_id BLOB NOT NULL PRIMARY KEY CHECK(typeof"
    "(contribution_id)='blob' AND length(contribution_id)=8), original_receipt_id BLOB NOT NULL"
    " UNIQUE CHECK(typeof(original_receipt_id)='blob' AND length(original_receipt_id)=8 AND ori"
    "ginal_receipt_id<>X'0000000000000000') REFERENCES subathon_receipts(receipt_id), activity_"
    "provider BLOB, activity_source_account BLOB, activity_namespace BLOB, activity_id BLOB CHE"
    "CK((activity_provider IS NULL AND activity_source_account IS NULL AND activity_namespace I"
    "S NULL AND activity_id IS NULL) OR (typeof(activity_provider)='blob' AND length(activity_p"
    "rovider)>0 AND typeof(activity_source_account)='blob' AND length(activity_source_account)>"
    "0 AND typeof(activity_namespace)='blob' AND length(activity_namespace)>0 AND typeof(activi"
    "ty_id)='blob' AND length(activity_id)>0)), payment_evidence INTEGER NOT NULL CHECK(typeof("
    "payment_evidence)='integer' AND payment_evidence IN (0,1,2,3)), monetary INTEGER NOT NULL "
    "CHECK(typeof(monetary)='integer' AND monetary IN (0,1)), original_decimal BLOB, currency B"
    "LOB CHECK((original_decimal IS NULL AND currency IS NULL) OR (typeof(original_decimal)='bl"
    "ob' AND typeof(currency)='blob')), resolution_ref BLOB CHECK(resolution_ref IS NULL OR typ"
    "eof(resolution_ref)='blob'), missing_rate INTEGER NOT NULL CHECK(typeof(missing_rate)='int"
    "eger' AND missing_rate IN (0,1)), review INTEGER NOT NULL CHECK(typeof(review)='integer' A"
    "ND review IN (0,1,2,3)), evidence_policy INTEGER NOT NULL CHECK(typeof(evidence_policy)='i"
    "nteger' AND evidence_policy IN (0,1,2)), policy_ref BLOB NOT NULL CHECK(typeof(policy_ref)"
    "='blob'), decision_choice INTEGER, decision_ref BLOB, decision_actor_ref BLOB CHECK((decis"
    "ion_choice IS NULL AND decision_ref IS NULL AND decision_actor_ref IS NULL) OR (typeof(dec"
    "ision_choice)='integer' AND decision_choice IN (0,1) AND typeof(decision_ref)='blob' AND t"
    "ypeof(decision_actor_ref)='blob')), application INTEGER NOT NULL CHECK(typeof(application)"
    "='integer' AND application IN (0,1)), reversal INTEGER NOT NULL CHECK(typeof(reversal)='in"
    "teger' AND reversal IN (0,1,2)), settlement INTEGER NOT NULL CHECK(typeof(settlement)='int"
    "eger' AND settlement IN (0,1)), UNIQUE(activity_provider,activity_source_account,activity_"
    "namespace,activity_id))",
    "CREATE TABLE subathon_contribution_observations(receipt_id BLOB NOT NULL PRIMARY KEY CHECK"
    "(typeof(receipt_id)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000') R"
    "EFERENCES subathon_receipts(receipt_id), contribution_id BLOB CHECK(contribution_id IS NUL"
    "L OR (typeof(contribution_id)='blob' AND length(contribution_id)=8)) REFERENCES subathon_c"
    "ontributions(contribution_id), kind INTEGER NOT NULL CHECK(typeof(kind)='integer' AND kind"
    " IN (0,1)), evidence INTEGER NOT NULL CHECK(typeof(evidence)='integer' AND evidence IN (0,"
    "1,2,3)), activity_provider BLOB, activity_source_account BLOB, activity_namespace BLOB, ac"
    "tivity_id BLOB, verification_ref BLOB CHECK((activity_provider IS NULL AND activity_source"
    "_account IS NULL AND activity_namespace IS NULL AND activity_id IS NULL AND verification_r"
    "ef IS NULL) OR (typeof(activity_provider)='blob' AND length(activity_provider)>0 AND typeo"
    "f(activity_source_account)='blob' AND length(activity_source_account)>0 AND typeof(activit"
    "y_namespace)='blob' AND length(activity_namespace)>0 AND typeof(activity_id)='blob' AND le"
    "ngth(activity_id)>0 AND typeof(verification_ref)='blob' AND length(verification_ref)>0)), "
    "support_monetary INTEGER, support_original_decimal BLOB, support_currency BLOB, support_re"
    "solution_ref BLOB, support_missing_rate INTEGER, support_review INTEGER, support_evidence_"
    "policy INTEGER, support_policy_ref BLOB, support_decision_choice INTEGER, support_decision"
    "_ref BLOB, support_decision_actor_ref BLOB, support_application INTEGER, support_reversal "
    "INTEGER, support_settlement INTEGER, CHECK((kind=0 AND typeof(support_monetary)='integer' "
    "AND support_monetary IN (0,1) AND typeof(support_missing_rate)='integer' AND support_missi"
    "ng_rate IN (0,1) AND typeof(support_review)='integer' AND support_review IN (0,1,2,3) AND "
    "typeof(support_evidence_policy)='integer' AND support_evidence_policy IN (0,1,2) AND typeo"
    "f(support_application)='integer' AND support_application IN (0,1) AND typeof(support_rever"
    "sal)='integer' AND support_reversal IN (0,1,2) AND typeof(support_settlement)='integer' AN"
    "D support_settlement IN (0,1) AND ((support_original_decimal IS NULL AND support_currency "
    "IS NULL) OR (typeof(support_original_decimal)='blob' AND typeof(support_currency)='blob'))"
    " AND (support_resolution_ref IS NULL OR typeof(support_resolution_ref)='blob') AND typeof("
    "support_policy_ref)='blob' AND ((support_decision_choice IS NULL AND support_decision_ref "
    "IS NULL AND support_decision_actor_ref IS NULL) OR (typeof(support_decision_choice)='integ"
    "er' AND support_decision_choice IN (0,1) AND typeof(support_decision_ref)='blob' AND typeo"
    "f(support_decision_actor_ref)='blob'))) OR (kind=1 AND evidence=2 AND (support_monetary IS"
    " NULL AND support_original_decimal IS NULL AND support_currency IS NULL AND support_resolu"
    "tion_ref IS NULL AND support_missing_rate IS NULL AND support_review IS NULL AND support_e"
    "vidence_policy IS NULL AND support_policy_ref IS NULL AND support_decision_choice IS NULL "
    "AND support_decision_ref IS NULL AND support_decision_actor_ref IS NULL AND support_applic"
    "ation IS NULL AND support_reversal IS NULL AND support_settlement IS NULL))))",
    "INSERT INTO subathon_contribution_allocator(singleton,last_allocated) VALUES (1,NULL)",
};
[[noreturn]] void invalid(SqliteContributionInputError error) {
    throw SqliteContributionInputFailure(error);
}
void validate_options(SqliteContributionLimits limits) {
    if (limits.reference_bytes <= 0 || limits.value_bytes <= 0 ||
        limits.unresolved_per_lookup <= 0 ||
        std::uintmax_t(limits.unresolved_per_lookup) >=
            std::uintmax_t(std::numeric_limits<qsizetype>::max()) ||
        std::uintmax_t(limits.unresolved_per_lookup) >=
            std::uintmax_t(std::numeric_limits<qint64>::max()) ||
        std::uintmax_t(limits.unresolved_per_lookup) >=
            std::vector<ContributionEvidenceRecord>{}.max_size())
        invalid(SqliteContributionInputError::invalid_options);
}
bool valid_activity(const VerifiedActivityIdentity &key, SqliteContributionLimits limits) {
    return bounded(key.origin.provider, limits.reference_bytes, true) &&
           bounded(key.origin.source_account, limits.reference_bytes, true) &&
           bounded(key.identifier_namespace, limits.reference_bytes, true) &&
           bounded(key.opaque_id, limits.reference_bytes, true);
}
void validate_activity(const VerifiedActivityIdentity &key, SqliteContributionLimits limits) {
    if (!valid_activity(key, limits))
        invalid(SqliteContributionInputError::invalid_activity);
}
void validate_receipt_id(core::ReceiptId id) {
    if (id.value == 0)
        invalid(SqliteContributionInputError::invalid_receipt_id);
}
void validate_receipt(const ContributionReceipt &receipt, SqliteContributionLimits limits) {
    validate_receipt_id(receipt.id);
    if (!valid_receipt_fields(receipt, limits.reference_bytes, limits.value_bytes))
        invalid(SqliteContributionInputError::invalid_receipt);
}

template <class Enum> bool enum_in(Enum value, int maximum) {
    return int(value) >= 0 && int(value) <= maximum;
}
void validate_conditions(const core::ContributionConditions &c, SqliteContributionLimits limits) {
    if (!valid_conditions(c, limits.reference_bytes, limits.value_bytes))
        invalid(SqliteContributionInputError::invalid_state);
}

void validate_state(const core::ContributionState &state, SqliteContributionLimits limits) {
    if (!enum_in(state.payment_evidence, 3))
        invalid(SqliteContributionInputError::invalid_state);
    validate_conditions(state.conditions, limits);
}
void validate_observation(const ContributionObservation &o, SqliteContributionLimits limits) {
    validate_receipt(o.receipt, limits);
    if (!enum_in(o.kind, 1) || !enum_in(o.evidence, 3) ||
        (o.kind == ContributionObservationKind::support && !o.support_conditions) ||
        (o.kind == ContributionObservationKind::confirmation &&
         (o.support_conditions || o.evidence != core::PaymentEvidence::confirmed)))
        invalid(SqliteContributionInputError::invalid_observation);
    if (o.verified_activity &&
        (!valid_activity(o.verified_activity->identity, limits) ||
         o.verified_activity->identity.origin != o.receipt.identity.origin ||
         !bounded(o.verified_activity->verification_ref, limits.reference_bytes, true)))
        invalid(SqliteContributionInputError::invalid_activity);
    if (o.support_conditions)
        validate_conditions(*o.support_conditions, limits);
}
QList<QVariant> activity_values(const std::optional<VerifiedActivityIdentity> &key) {
    if (!key)
        return {QVariant{}, QVariant{}, QVariant{}, QVariant{}};
    return {bytes(key->origin.provider), bytes(key->origin.source_account),
            bytes(key->identifier_namespace), bytes(key->opaque_id)};
}
void check_owner(QThread *owner) {
    if (QThread::currentThread() != owner)
        throw SqliteWorkFailure(WorkError::wrong_thread);
}
[[noreturn]] void map_work_failure(const SqliteWorkFailure &failure) {
    switch (failure.error()) {
    case WorkError::busy:
        throw SqliteContributionStorageFailure(SqliteContributionStorageReason::busy);
    case WorkError::sql_failure:
        throw SqliteContributionStorageFailure(SqliteContributionStorageReason::sql_failure);
    case WorkError::resource_limit:
        throw SqliteContributionStorageFailure(SqliteContributionStorageReason::resource_limit);
    case WorkError::result_limit:
        throw SqliteContributionStorageFailure(SqliteContributionStorageReason::result_limit);
    default:
        throw;
    }
}

class SqliteContributionTransaction final
    : public ContributionTransaction,
      private RowReader<SqliteContributionTransaction, SqliteContributionStorageReason>,
      private ContributionReader<SqliteContributionTransaction, SqliteContributionStorageReason> {
    friend RowReader<SqliteContributionTransaction, SqliteContributionStorageReason>;
    friend ContributionReader<SqliteContributionTransaction, SqliteContributionStorageReason>;
  public:
    SqliteContributionTransaction(SqliteContributionLimits limits, QThread *owner)
        : limits_(limits), owner_(owner) {}
    ~SqliteContributionTransaction() override {
        if (owns_session_)
            (void)session_.cleanup();
    }
    void adopt(SqliteWorkSession session) noexcept {
        session_ = std::move(session);
        owns_session_ = true;
    }
    std::optional<ContributionEvidenceRecord> find_receipt(core::ReceiptId receipt) override {
        validate_receipt_id(receipt);
        check_owner(owner_);
        return guarded([&] { return observation(receipt, true); });
    }
    std::optional<ContributionRecord> find_activity(const VerifiedActivityIdentity &key) override {
        validate_activity(key, limits_);
        check_owner(owner_);
        return guarded([&] {
            auto result = contribution("activity_provider=? AND activity_source_account=? AND "
                                       "activity_namespace=? AND activity_id=?",
                                       activity_values(key));
            if (result && result->activity_identity != std::optional<VerifiedActivityIdentity>(key))
                fail(SqliteContributionStorageReason::invalid_stored_data);
            return result;
        });
    }
    std::vector<ContributionEvidenceRecord>
    unresolved_activity(const VerifiedActivityIdentity &key) override {
        validate_activity(key, limits_);
        check_owner(owner_);
        return guarded([&] {
            auto bindings = activity_values(key);
            bindings.append(qint64(limits_.unresolved_per_lookup + 1));
            auto [p, e] = observation_projection();
            const auto rows = execute(p.select(
                "FROM main.subathon_contribution_observations WHERE activity_provider=? AND "
                "activity_source_account=? AND activity_namespace=? AND activity_id=? AND "
                "contribution_id IS NULL ORDER BY receipt_id LIMIT ?",
                std::move(bindings)));
            if (rows.size() > limits_.unresolved_per_lookup)
                fail(SqliteContributionStorageReason::result_limit);
            std::vector<ContributionEvidenceRecord> result;
            result.reserve(size_t(rows.size()));
            std::optional<std::uint64_t> previous;
            for (const auto &row : rows) {
                auto record = read_observation(row, e);
                if (record.contribution_id || !record.observation.verified_activity ||
                    record.observation.verified_activity->identity != key ||
                    (previous && record.observation.receipt.id.value <= *previous))
                    fail(SqliteContributionStorageReason::invalid_stored_data);
                previous = record.observation.receipt.id.value;
                result.push_back(std::move(record));
            }
            return result;
        });
    }
    core::ContributionId create(const ContributionReceipt &support,
                                const std::optional<VerifiedActivityIdentity> &key,
                                const core::ContributionState &state) override {
        validate_receipt(support, limits_);
        if (key && (!valid_activity(*key, limits_) || key->origin != support.identity.origin))
            invalid(SqliteContributionInputError::invalid_activity);
        validate_state(state, limits_);
        check_owner(owner_);
        const auto &admission = state.conditions.settlement_admission;
        require_settlement_carrier(session_, admission);
        return guarded([&] {
            require_receipt(support);
            const core::ContributionId candidate{next_id()};
            if (pending_.size() == pending_.max_size())
                throw std::length_error("Too many pending contribution anchors");
            pending_.reserve(pending_.size() + 1);
            const auto encoded = encode_contribution_id(candidate);
            QList<QVariant> values{encoded, encode_receipt_uint64(support.id.value)};
            values.append(activity_values(key));
            values.append(int(state.payment_evidence));
            values.append(condition_values(state.conditions));
            const auto insert =
                insertion("subathon_contributions", contribution_columns(), std::move(values));
            const SqlStatement update{"UPDATE main.subathon_contribution_allocator SET "
                                      "last_allocated=? WHERE singleton=1",
                                      {encoded}};
            wrote_ = true;
            (void)execute(insert);
            (void)execute(update);
            if (!default_settlement(admission))
                (void)execute(settlement_insertion("subathon_contribution_settlements",
                                                   {"contribution_id"}, {encoded}, admission));
            pending_.push_back(candidate.value);
            return candidate;
        });
    }
    void append_observation(const ContributionEvidenceRecord &record) override {
        validate_observation(record.observation, limits_);
        check_owner(owner_);
        const auto &support = record.observation.support_conditions;
        const auto admission = support ? support->settlement_admission : core::SettlementAdmission{};
        require_settlement_carrier(session_, admission);
        guarded([&] {
            require_receipt(record.observation.receipt);
            if (record.contribution_id) {
                auto target = contribution_by_id(*record.contribution_id);
                if (!target)
                    fail(SqliteContributionStorageReason::missing_contribution);
                if (!compatible(record.observation, *target))
                    fail(SqliteContributionStorageReason::association_conflict);
            }
            const auto &o = record.observation;
            QList<QVariant> values{encode_receipt_uint64(o.receipt.id.value),
                                   record.contribution_id
                                       ? QVariant(encode_contribution_id(*record.contribution_id))
                                       : QVariant{},
                                   int(o.kind), int(o.evidence)};
            values.append(activity_values(
                o.verified_activity
                    ? std::optional<VerifiedActivityIdentity>(o.verified_activity->identity)
                    : std::nullopt));
            values.append(o.verified_activity
                              ? QVariant(bytes(o.verified_activity->verification_ref))
                              : QVariant{});
            if (o.support_conditions)
                values.append(condition_values(*o.support_conditions));
            else
                for (qsizetype i = 0; i < condition_columns.size(); ++i)
                    values.append(QVariant{});
            const auto insert = insertion("subathon_contribution_observations",
                                          observation_columns(), std::move(values));
            wrote_ = true;
            (void)execute(insert);
            if (!default_settlement(admission))
                (void)execute(settlement_insertion("subathon_observation_settlements",
                                                   {"receipt_id"},
                                                   {encode_receipt_uint64(o.receipt.id.value)},
                                                   admission));
        });
    }
    void link_observation(core::ReceiptId receipt, core::ContributionId target_id) override {
        validate_receipt_id(receipt);
        check_owner(owner_);
        guarded([&] {
            auto old = observation(receipt, true);
            if (!old)
                fail(SqliteContributionStorageReason::missing_observation);
            auto target = contribution_by_id(target_id);
            if (!target)
                fail(SqliteContributionStorageReason::missing_contribution);
            if ((old->contribution_id && *old->contribution_id != target_id) ||
                !compatible(old->observation, *target))
                fail(SqliteContributionStorageReason::association_conflict);
            if (old->contribution_id)
                return;
            const SqlStatement update{
                "UPDATE main.subathon_contribution_observations SET contribution_id=? WHERE "
                "receipt_id=?",
                {encode_contribution_id(target_id), encode_receipt_uint64(receipt.value)}};
            wrote_ = true;
            (void)execute(update);
        });
    }
    void update_state(core::ContributionId id, const core::ContributionState &state) override {
        validate_state(state, limits_);
        check_owner(owner_);
        const auto &admission = state.conditions.settlement_admission;
        require_settlement_carrier(session_, admission);
        guarded([&] {
            const auto current = contribution_by_id(id);
            if (!current)
                fail(SqliteContributionStorageReason::missing_contribution);
            QStringList set{"payment_evidence=?"};
            for (const auto &column : condition_columns)
                set.append(column + "=?");
            QList<QVariant> values{int(state.payment_evidence)};
            values.append(condition_values(state.conditions));
            values.append(encode_contribution_id(id));
            const SqlStatement update{"UPDATE main.subathon_contributions SET " + set.join(',') +
                                          " WHERE contribution_id=?",
                                      std::move(values)};
            wrote_ = true;
            (void)execute(update);
            // C1046-L: only a changed admission touches the side row.
            const auto &stored = current->state.conditions.settlement_admission;
            if (stored == admission)
                return;
            const auto key = encode_contribution_id(id);
            if (!default_settlement(stored))
                (void)execute({"DELETE FROM main.subathon_contribution_settlements WHERE "
                               "contribution_id=?",
                               {key}});
            if (!default_settlement(admission))
                (void)execute(settlement_insertion("subathon_contribution_settlements",
                                                   {"contribution_id"}, {key}, admission));
        });
    }
    void commit() override {
        check_owner(owner_);
        guarded([&] {
            for (const auto value : pending_) {
                const auto record =
                    contribution("contribution_id=?", {encode_contribution_id({value})}, false);
                if (!record ||
                    !anchor_matches(*record, observation(record->original_receipt_id, false)))
                    fail(SqliteContributionStorageReason::incomplete_contribution);
            }
            try {
                session_.commit();
            } catch (const SqliteWorkFailure &e) {
                map_work_failure(e);
            }
            pending_.clear();
        });
    }

  private:
    SqliteWorkSession session_;
    const SqliteContributionLimits limits_;
    QThread *const owner_;
    bool owns_session_{false}, wrote_{false};
    std::vector<std::uint64_t> pending_;
    void cleanup() {
        const auto error = session_.cleanup();
        if (error != WorkError::none)
            throw SqliteWorkFailure(error);
        pending_.clear();
    }
    [[noreturn]] void fail(SqliteContributionStorageReason reason) {
        // Every local refusal follows a successful active-session query. Real
        // rollback, rather than inactive cleanup, preserves capability truth.
        session_.rollback();
        pending_.clear();
        throw SqliteContributionStorageFailure(reason);
    }
    template <class Operation> auto guarded(Operation &&operation) -> decltype(operation()) {
        try {
            return operation();
        } catch (const SqliteWorkFailure &) {
            throw;
        } catch (const SqliteContributionStorageFailure &) {
            throw;
        } catch (...) {
            if (wrote_)
                cleanup();
            throw;
        }
    }
    SqlRows execute(const SqlStatement &statement) {
        try {
            return session_.execute(statement);
        } catch (const SqliteWorkFailure &e) {
            map_work_failure(e);
        }
    }
    bool settlement_carriers() const {
        return sqlite_row_values::settlement_carriers(session_);
    }
    bool pending_anchor(core::ContributionId id) const {
        return pending(id.value);
    }
    bool pending(std::uint64_t value) const {
        return std::find(pending_.begin(), pending_.end(), value) != pending_.end();
    }
    static QByteArray receipt_key(core::ReceiptId receipt) {
        return encode_receipt_uint64(receipt.value);
    }
    std::optional<ContributionReceipt> original(core::ReceiptId receipt) {
        return read_original(receipt);
    }
    static std::uint64_t decode_id(const QByteArray &encoded) {
        return decode_contribution_id(encoded).value;
    }
    void resolve(const core::ReceiptArrival &arrival) {
        try {
            if (!arrival_refs_exist(session_, arrival, limits_.reference_bytes, limits_.value_bytes))
                fail(SqliteContributionStorageReason::invalid_stored_data);
        } catch (const RetentionFailure &e) {
            // The retained primitive already established rollback; do not replace
            // its outcome with a second control operation on the closed unit.
            if (e.error() == RetentionError::invalid_stored_data)
                throw SqliteContributionStorageFailure(
                    SqliteContributionStorageReason::invalid_stored_data);
            if (e.error() == RetentionError::result_limit)
                throw SqliteContributionStorageFailure(
                    SqliteContributionStorageReason::result_limit);
            throw;
        } catch (const SqliteWorkFailure &e) {
            map_work_failure(e);
        }
    }
    void require_receipt(const ContributionReceipt &supplied) {
        const auto stored = original(supplied.id);
        if (!stored)
            fail(SqliteContributionStorageReason::missing_receipt);
        if (*stored != supplied)
            fail(SqliteContributionStorageReason::receipt_mismatch);
    }
    std::uint64_t next_id() {
        auto allocator = guarded_sql::Projection::triples(bounds());
        const auto singleton = allocator.scalar("singleton");
        const auto last_allocated = allocator.id("last_allocated");
        const auto rows = execute(allocator.select("FROM main.subathon_contribution_allocator"));
        if (rows.size() != 1)
            fail(SqliteContributionStorageReason::invalid_stored_data);
        shape(rows.front(), 2);
        if (integer(rows.front(), singleton) != 1)
            fail(SqliteContributionStorageReason::invalid_stored_data);
        const bool absent = null(rows.front(), last_allocated);
        const auto last = absent ? std::uint64_t(0) : id(rows.front(), last_allocated);
        auto top = guarded_sql::Projection::triples(bounds());
        const auto contribution_id = top.id("contribution_id");
        const auto greatest = execute(
            top.select("FROM main.subathon_contributions ORDER BY contribution_id DESC LIMIT 1"));
        if (greatest.size() > 1 || absent != greatest.isEmpty())
            fail(SqliteContributionStorageReason::invalid_stored_data);
        if (!greatest.isEmpty()) {
            shape(greatest.front(), 1);
            if (id(greatest.front(), contribution_id) != last)
                fail(SqliteContributionStorageReason::invalid_stored_data);
        }
        if (!absent && last == std::numeric_limits<std::uint64_t>::max())
            fail(SqliteContributionStorageReason::allocator_exhausted);
        return absent ? 0 : last + 1;
    }
};
} // namespace
QByteArray encode_contribution_id(core::ContributionId id) {
    return encode_receipt_uint64(id.value);
}
core::ContributionId decode_contribution_id(const QByteArray &encoded) {
    if (encoded.isNull() || encoded.size() != 8)
        invalid(SqliteContributionInputError::invalid_codec);
    std::uint64_t value = 0;
    for (const auto byte : encoded)
        value = (value << 8) | static_cast<unsigned char>(byte);
    return {value};
}
MigrationManifest contribution_repository_manifest() {
    auto manifest = receipt_repository_manifest();
    MigrationStep step;
    step.version = 3;
    step.id = "contribution-evidence-v1";
    for (const auto &sql : migration_sql)
        step.sql.append(sql);
    step.expected_schema = manifest.steps.back().expected_schema;
    const QStringList tables{"subathon_contribution_allocator", "subathon_contributions",
                             "subathon_contribution_observations"};
    for (qsizetype i = 0; i < 3; ++i)
        step.expected_schema.append({"table", tables[i], tables[i], migration_sql[size_t(i)]});
    step.expected_schema.append({"index", "sqlite_autoindex_subathon_contribution_observations_1",
                                 "subathon_contribution_observations", std::nullopt});
    for (int i = 1; i <= 3; ++i)
        step.expected_schema.append(
            {"index", "sqlite_autoindex_subathon_contributions_" + QString::number(i),
             "subathon_contributions", std::nullopt});
    std::sort(step.expected_schema.begin(), step.expected_schema.end(),
              [](const auto &a, const auto &b) {
                  return a.type < b.type || (a.type == b.type && a.name < b.name);
              });
    manifest.steps.append(std::move(step));
    manifest.supported_starting_versions = {0, 1, 2, 3};
    return manifest;
}
SqliteContributionRepository::SqliteContributionRepository(SqliteWorkContext context,
                                                           SqliteContributionLimits limits)
    : capability_(std::move(context)), construction_thread_(QThread::currentThread()),
      limits_(limits) {}
SqliteContributionRepository::SqliteContributionRepository(AdoptActiveContributionSessionTag,
                                                           SqliteWorkSession session,
                                                           SqliteContributionLimits limits)
    : capability_(std::move(session)), construction_thread_(QThread::currentThread()),
      limits_(limits) {}
std::unique_ptr<ContributionTransaction> SqliteContributionRepository::begin() {
    validate_options(limits_);
    check_owner(construction_thread_);
    if (begun_)
        invalid(SqliteContributionInputError::already_begun);
    auto transaction =
        std::make_unique<SqliteContributionTransaction>(limits_, construction_thread_);
    if (const auto *context = std::get_if<SqliteWorkContext>(&capability_)) {
        begun_ = true;
        try {
            transaction->adopt(context->begin());
        } catch (const SqliteWorkFailure &e) {
            map_work_failure(e);
        }
    } else {
        transaction->adopt(std::get<SqliteWorkSession>(capability_));
        begun_ = true;
    }
    return transaction;
}
} // namespace subathon::server
