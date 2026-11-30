// SPDX-License-Identifier: GPL-3.0-or-later
// Tests-stage stubs for the successor seam (contract r5 §2), compiled only into the STORAGE-035
// runners and deleted by the implementation. Each answers not-implemented and names its stub.
// The leaf's two literal functions are in successor_entries_stub.cpp (943.5).
#include "sqlite_successor_catalog.hpp"

#include <stdexcept>

namespace subathon::server::detail {
namespace {
constexpr MigrationAdmission stub_admission{StorageError::feature_not_implemented,
                                            MigrationReason::feature_not_implemented};
} // namespace

std::variant<CompiledSuccessorCatalog, MigrationReason>
compile_successor_catalog(const SuccessorCatalog &) {
    return MigrationReason::feature_not_implemented;
}

const std::variant<CompiledSuccessorCatalog, MigrationReason> &compiled_successor_catalog() {
    static const auto stub = compile_successor_catalog(sqlite_successor_catalog());
    return stub;
}

MigrationAdmission enqueue_successor_advance(SqliteWriter &, V23Cancellation,
                                             SqliteMigrationRunner::Completion) {
    return stub_admission;
}

MigrationAdmission SuccessorAdvanceAccess::enqueue(SqliteWriter &, V23Cancellation,
                                                   SqliteMigrationRunner::Completion,
                                                   std::function<void(SuccessorMeterReading)>,
                                                   std::function<void()>) {
    return stub_admission;
}

std::array<qsizetype, 5> SuccessorAdvanceAccess::recognition_charge(const SqliteWriter &) {
    throw std::logic_error("not implemented: SuccessorAdvanceAccess::recognition_charge stub");
}

} // namespace subathon::server::detail
