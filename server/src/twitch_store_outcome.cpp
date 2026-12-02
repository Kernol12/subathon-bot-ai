// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 (#333): the GrantStore's reading of writer results, by the "Writer outcomes" table
// of docs/contracts/twitch-authorization-state-v1.md §3 and the clarifications C333-WB,
// C333-ADM and C333-FENCE. A completion or refusal that no row names is writer_terminal
// (fail closed; an unknown writer value never becomes a known recoverable one).
#include <subathon/server/detail/twitch_store_outcome.hpp>

namespace subathon::server::twitch::detail {
namespace {
constexpr StoreOutcome terminal{StageResult::writer_terminal, LoadFailure::writer_terminal, true};
// Nothing landed and the writer stays usable: the unit may be re-staged later.
constexpr StoreOutcome never_began{StageResult::not_started, LoadFailure::load_failed, false};
constexpr StoreOutcome clean_rollback{StageResult::rolled_back, LoadFailure::load_failed, false};
// The writer is closed: nothing landed, and the service is store-unavailable until restart.
constexpr StoreOutcome writer_closed{StageResult::writer_unavailable,
                                     LoadFailure::writer_unavailable, true};

// A clean commit with a named logical result; an unnamed value is the full terminal outcome
// (a load must not treat it as permission to return records).
StoreOutcome logical_result(UnitLogical logical) {
    switch (logical) {
    case UnitLogical::committed:
        return {StageResult::committed, std::nullopt, false};
    case UnitLogical::stale:
        return {StageResult::stale, std::nullopt, false};
    case UnitLogical::denied:
        return {StageResult::denied, std::nullopt, false};
    }
    return terminal;
}
} // namespace

StoreOutcome classify_completion(const SqliteWorkResult &completion,
                                 UnitLogical logical) noexcept {
    switch (completion.transaction) {
    case TransactionOutcome::committed:
        // Only a clean commit carries the unit's own result; a load returns its records.
        if (completion.error == WorkError::none)
            return logical_result(logical);
        return terminal; // work_exception, protocol errors and anything unnamed
    case TransactionOutcome::not_started:
        switch (completion.error) {
        case WorkError::busy:
        case WorkError::work_exception: // thrown before BEGIN
        case WorkError::missing_transaction:
        case WorkError::sql_failure: // C333-WB: a failing non-busy BEGIN
        case WorkError::result_limit:
            return never_began;
        case WorkError::writer_unavailable: // queued behind fail-closed work (V333-40)
            return writer_closed;
        default:
            return terminal;
        }
    case TransactionOutcome::rolled_back:
        switch (completion.error) {
        case WorkError::not_committed:
        case WorkError::uncommitted:
        case WorkError::sql_failure: // statement, constraint or budget errors
        case WorkError::resource_limit:
        case WorkError::result_limit:
        case WorkError::invalid_statement:
        case WorkError::busy: // a statement lock failure or a commit error (sqlite-writer-v1 l.98)
            return clean_rollback;
        default:
            return terminal; // work_exception, protocol errors and anything unnamed
        }
    case TransactionOutcome::outcome_unknown:
        return terminal;
    }
    return terminal;
}

StoreOutcome classify_admission_refusal(StorageError refusal) noexcept {
    switch (refusal) {
    case StorageError::queue_full: // C333-ADM: backpressure on a healthy writer
    case StorageError::busy:       // C333-FENCE: a successor or v23 rebuild fence
        return never_began;
    case StorageError::not_open: // C333-ADM
        return writer_closed;
    default:
        // shutting_down, wrong_thread and invalid_work (C333-ADM), and every value that
        // neither C333-ADM nor C333-FENCE names (C333-FENCE).
        return terminal;
    }
}
} // namespace subathon::server::twitch::detail
