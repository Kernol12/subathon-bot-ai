// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Private same-session strict decoders shared by bundle and hold persistence.
#include "contribution_review_writer_access.hpp"
#include "sqlite_application_bundle_values.hpp"
#include "sqlite_contribution_reader_p.hpp"
#include "sqlite_financial_catalog.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_plan_reader_p.hpp"
#include "sqlite_selected_record_read.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <set>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_retained_context.hpp>
#include <tuple>
#include <utility>
namespace subathon::server {
namespace bundle_access {
struct ClockFollow;
using namespace sqlite_row_values;
using namespace core;
using Reason = SqliteBundleStorageReason;
using SD = SqliteBundleStageDisposition;
using CK = ApplicationComponentKind;
using AR = ApplicationArithmeticRole;
extern const QStringList app_head_columns;
extern const QStringList app_audit_columns;
extern const QStringList app_balances_columns;
extern const QStringList app_claims_columns;
extern const QStringList app_components_columns;
extern const QStringList app_contributions_columns;
extern const QStringList app_effects_columns;
extern const QStringList app_jobs_columns;
extern const QStringList app_operations_columns;
extern const QStringList app_results_columns;
extern const QStringList app_reversal_heads_columns;
extern const QStringList app_reversals_columns;
extern const QStringList app_states_columns;
extern const QStringList app_transitions_columns;
[[noreturn]] void map_work_failure(const SqliteWorkFailure &e);

// STORAGE-025 C1 entries of the bundle column lists; kinds come from their decoders.
struct OperationKeyEntries {
    guarded_sql::Ref scope, ref;
};
inline OperationKeyEntries operation_key_entries(guarded_sql::Projection &p) {
    return {p.ref("operation_scope"), p.ref("operation_ref")};
}
struct EnvelopeEntries {
    guarded_sql::Ref format_ref;
    guarded_sql::Value document;
};
inline EnvelopeEntries envelope_entries(guarded_sql::Projection &p, const QString &prefix = {}) {
    return {p.ref(prefix + "format_ref"), p.value(prefix + "document")};
}
struct StateEntries {
    guarded_sql::Ref token;
    EnvelopeEntries envelope;
    guarded_sql::Ref configuration_ref;
    guarded_sql::Scalar lifecycle, phase, main_remaining_ms, grace_remaining_ms,
        awaiting_confirmation, time_debt_ms, balance_count;
};
StateEntries state_entries(guarded_sql::Projection &p);
// `units` is absent from the selected metadata projection.
struct BalanceEntries {
    guarded_sql::Ref token;
    guarded_sql::Scalar kind;
    guarded_sql::Ref target_ref;
    std::optional<guarded_sql::Scalar> units;
};
BalanceEntries balance_entries(guarded_sql::Projection &p, bool units);
struct OperationEntries {
    OperationKeyEntries key;
    guarded_sql::Scalar operation_kind, subject_kind;
    guarded_sql::Id receipt_id, contribution_id;
    guarded_sql::Ref plan_ref;
    guarded_sql::Id plan_revision;
    guarded_sql::Ref head_token, before_token, after_token;
    guarded_sql::Value advance_explanation;
    EnvelopeEntries choices;
    guarded_sql::Ref reversal_ref;
};
OperationEntries operation_entries(guarded_sql::Projection &p);
struct EffectDetailEntries {
    guarded_sql::Component exact_numerator, exact_denominator;
    guarded_sql::Scalar requested_units;
    guarded_sql::Component residual_numerator, residual_denominator;
    guarded_sql::Scalar maximum_main_ms, deficit_policy, deficit_disposition;
    guarded_sql::Value application_explanation;
};
// The metadata projection stops after `unit`.
struct EffectEntries {
    OperationKeyEntries key;
    guarded_sql::Scalar request_ordinal;
    guarded_sql::Ref plan_ref;
    guarded_sql::Id plan_revision;
    guarded_sql::Scalar arithmetic_role, unit;
    std::optional<EffectDetailEntries> detail;
};
EffectEntries effect_entries(guarded_sql::Projection &p, bool full);
struct ReversalEntries {
    OperationKeyEntries key;
    guarded_sql::Scalar request_ordinal;
    guarded_sql::Ref original_scope, original_operation;
    guarded_sql::Scalar original_request_ordinal, original_component_kind, basis_position;
    guarded_sql::Component fraction_numerator, fraction_denominator, entitlement_numerator,
        entitlement_denominator, residual_numerator, residual_denominator;
    guarded_sql::Scalar previous_cumulative, cumulative, requested_increment, full_refund;
};
ReversalEntries reversal_entries(guarded_sql::Projection &p);
struct ReversalHeadEntries {
    guarded_sql::Ref original_scope, original_operation;
    guarded_sql::Scalar original_request_ordinal, original_component_kind, basis_position,
        cumulative;
    guarded_sql::Ref last_scope, last_operation;
    guarded_sql::Scalar last_request_ordinal;
};
ReversalHeadEntries reversal_head_entries(guarded_sql::Projection &p);

// One ephemeral decoder borrows the active caller unit. It never commits/adopts
// or provides destructor cleanup. Legacy failures roll back; selected reads leave
// local failure and transaction fate with the caller.
class Access : public sqlite_row_values::PlanReader<Access, Reason>,
               public sqlite_row_values::ContributionReader<Access, Reason> {
  public:
    SqliteWorkSession session_;
    SqliteBundleLimits limits_;
    bool wrote_{false};
    enum class ReadPolicy { legacy, selected };
    ReadPolicy policy_;
    bool review_history_{false};
    // Only enabled for composed reads without writes between consumers.
    bool immutable_reads_{false};
    std::optional<bool> terminal_catalog_;
    std::optional<ContributionReceipt> checked_receipt_;
    std::optional<std::pair<std::string, std::string>> checked_arrival_;
    std::optional<ApplicationStateSnapshot> preceding_review_state_;
    std::optional<std::string> checked_configuration_;

    Access(SqliteWorkSession s, SqliteBundleLimits l, ReadPolicy policy = ReadPolicy::legacy);
    bool selected() const;
    template <class F> auto guarded(F &&f) -> decltype(f()) {
        try {
            return f();
        } catch (const SqliteBundleStorageFailure &) {
            throw;
        } catch (const SqliteWorkFailure &) {
            throw;
        } catch (...) {
            if (wrote_)
                session_.rollback();
            throw;
        }
    }
    SqlRows execute(const SqlStatement &s);
    [[noreturn]] void fail(Reason reason);
    static std::uint64_t decode_id(const QByteArray &encoded) {
        return decode_plan_revision_uint64(encoded);
    }
    void resolve(const core::ReceiptArrival &arrival);
    static bool pending_anchor(core::ContributionId) { return false; }
    bool settlement_carriers() const {
        return sqlite_row_values::settlement_carriers(session_);
    }
    qsizetype plan_child_limit() const { return limits_.plan_items_per_vector; }
    static QByteArray receipt_key(core::ReceiptId receipt) {
        return encode_plan_revision_uint64(receipt.value);
    }
    std::optional<ContributionReceipt> original(core::ReceiptId receipt);
    std::optional<CapturedPlanRevision> selected_scalar(const std::string &ref,
                                                        std::uint64_t revision, const Header &h);
    // Bounded keyset pages audit old structural metadata only. They do not load
    // or certify historical child strings/ordinals/rationals or the bodies of unselected
    // snapshots, nor impose read caps. An exact `wanted` row is returned not hydrated.
    std::optional<CapturedPlanRevision> audit(const std::string &ref, const Header &h,
                                              std::uint64_t wanted);
    using Values = QList<QVariant>;
    guarded_sql::Projection projection() { return guarded_sql::Projection::triples(bounds()); }
    // A projection of reference columns only (C1 kind ref) and their entries.
    template <size_t N> struct RefProjection {
        guarded_sql::Projection projection;
        std::array<guarded_sql::Ref, N> entries;
    };
    template <size_t N> RefProjection<N> refs(const std::array<QString, N> &columns) {
        RefProjection<N> out{projection(), {}};
        for (size_t i = 0; i < N; ++i)
            out.entries[i] = out.projection.ref(columns[i]);
        return out;
    }
    std::optional<SqlRow> one(const QString &table, const guarded_sql::Projection &p,
                              const QString &where, Values values, bool required = false);
    static Values operation_values(const ApplicationOperationKey &k);
    static QString operation_where();
    void operation_key(const SqlRow &row, const OperationKeyEntries &e,
                       const ApplicationOperationKey &key_);
    // Selected reads use the same strict scalar decoder with caller-owned failure
    // policy instead of entering the rollback-owning public retained facade.
    std::optional<RetainedDocument> selected_retained(const RetainedKey &k);
    void config(const std::string &ref);
    void result_size(size_t items, size_t total_bytes);
    template <class F> void result_bytes(size_t items, F f) {
        if (items > size_t(limits_.result_items))
            fail(Reason::result_limit);
        try {
            bundle_detail::ByteCount n(size_t(limits_.owned_bytes));
            f(n);
        } catch (const SqliteBundleInputFailure &) {
            fail(Reason::result_limit);
        }
    }
    size_t add_result_items(size_t a, size_t b);
    size_t plan_items(const CapturedPlanRevision &p);
    // The original complete-record field walk is shared without changing any
    // old charge/order; a claim match adds its own one-byte discriminator later.
    static void record_bytes(bundle_detail::ByteCount &count, const RecordedApplicationBundle &v);
    struct Plan {
        CapturedPlanRevision selected;
        std::uint64_t head;
    };
    std::optional<Plan> plan(const ApplicationPlanKey &key_, bool current_only = false);
    ApplicationEnvelope envelope(const SqlRow &r, const EnvelopeEntries &e);
    ApplicationStateSnapshot state(const std::string &token, bool metadata = false);
    std::optional<ApplicationStateSnapshot> current();
    void write(std::vector<SqlStatement> prepared);
    void prepare_state(std::vector<SqlStatement> &out, const ApplicationStateSnapshot &s);
    SqliteBundleInitialDisposition initial(const ApplicationStateSnapshot &s);
    ApplicationBundleInputResult inputs(const ApplicationPlanKey &key_,
                                        ApplicationSubjectKind subject,
                                        const ApplicationStateSnapshot *preview_head = nullptr,
                                        detail::ReviewReadCost *review_plan_cost = nullptr);
    struct Fixed {
        RecordedApplicationBundle record;
        Plan source;
        std::array<qint64, 5> counts{};
    };
    // Only while one refund is recorded: its original, read and checked in this unit. No write
    // changes its rows, so each link of that refund uses it instead of another read. Progress is
    // never part of it. The acceptance owns it and takes it back.
    const Fixed *borrowed_original_{nullptr};
    std::optional<Fixed> fixed(const ApplicationOperationKey &k, bool metadata);
    terminal_partition::Mask partition(const Fixed &f);
    template <class F>
    qint64 ordinal_rows(const QString &table, const guarded_sql::Projection &p,
                        const OperationKeyEntries &key, guarded_sql::Scalar ordinal,
                        const QString &ordinal_column, const ApplicationOperationKey &k, F fn,
                        bool sparse = false);
    ApplicationEffect effect(const SqlRow &r, const EffectEntries &e, const ApplicationPlanKey &p);
    std::vector<ApplicationComponent> components(const ApplicationOperationKey &k,
                                                 ApplicationEffect &e,
                                                 const ApplicationStateSnapshot &before, bool full,
                                                 bool complete_state);
    void children(Fixed &f, std::optional<qint64> selected = {});
    static Values basis_values(const ApplicationOriginalComponent &o);
    static QString basis_where();
    ApplicationReversalOccurrence occurrence(const SqlRow &r, const ReversalEntries &e,
                                             const ApplicationOperationKey &k);
    void reversal_algebra(const ApplicationReversalOccurrence &o, std::int64_t actual);
    // The private selected closure validates the current head and its direct
    // terminal occurrence. Public basis/history reads retain their lifetime audit.
    ApplicationReversalProgress selected_progress(const ApplicationOriginalComponent &o,
                                                  std::int64_t actual);
    void selected_reversal_parent(const ApplicationReversalOccurrence &o, std::int64_t actual,
                                  const ApplicationReversalProgress &head);
    ApplicationReversalProgress progress(const ApplicationOriginalComponent &o,
                                         std::int64_t actual);
    ApplicationReversalBasisResult basis(const ApplicationOriginalComponent &o,
                                         bool account = true);
    ApplicationReversalBasisResult basis_from(const Fixed &f, const ApplicationOriginalComponent &o,
                                              bool account);
    // The basis of one link, from `checked` if that is its original, otherwise from a new read.
    ApplicationReversalBasisResult link_basis(const ApplicationOriginalComponent &o,
                                              const Fixed *checked);
    std::optional<bundle_detail::GroupedTimeEffect> grouped_time(const ApplicationOperationKey &k);
    bool financial_basis(const ApplicationOriginalComponent &original);
    void validate_stored_bundle(const PreparedApplicationBundle &prepared,
                                std::optional<bundle_detail::GroupedTimeEffect> grouped = {});
    std::optional<RecordedApplicationBundle> lookup(const ApplicationOperationKey &k);
    // Complete the owning read, optionally using a fully decoded original from
    // this read unit. Credit eligibility and lifetime progress are still read
    // and checked for the exact requested component.
    void complete_record(Fixed &f, const Fixed *checked_original = nullptr);
    std::optional<ApplicationOriginalClaimMatch>
    original_claim(const ApplicationOriginalClaimSelector &selector);
    bool head_relation(const ApplicationStateSnapshot &head, const ApplicationStateSnapshot &before,
                       const std::string &explanation);
    // On the routed heads (routed_successor: 22, 23, v24 and v25) the governed stage also
    // follows the checkpoint slot (sqlite_clock_follow_p.hpp). A non-null `caller_follow` stops
    // after the head CAS and hands the checked transition to the caller, which completes it in the
    // same unit: the acceptance-only owner variant, and the financial acceptance (#949 H2), whose
    // readback needs the refund row it writes after the stage.
    ApplicationBundleStageResult stage(const PreparedApplicationBundle &b, bool financial = false,
                                       std::optional<ClockFollow> *caller_follow = nullptr);
};
} // namespace bundle_access
} // namespace subathon::server
