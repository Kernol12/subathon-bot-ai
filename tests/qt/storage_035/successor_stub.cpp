// SPDX-License-Identifier: GPL-3.0-or-later
// Tests-stage stubs for the successor catalog seam (contract r5 §2), compiled only
// into the STORAGE-035 test runners. The implementation deletes this file. Each stub
// answers with a typed not-implemented value, so every row's red names its stub.
#include "sqlite_successor_catalog.hpp"

#include <stdexcept>

namespace subathon::server::detail {
namespace {
// Poisoned sentinel (943.7): no real or fixture list holds this ID.
constexpr SuccessorEntry sentinel{0, "stub-not-implemented", {}, {}, {}, {}};
const SuccessorCatalog stub_catalog{{&sentinel, 1}, {}};
constexpr MigrationAdmission stub_admission{StorageError::feature_not_implemented,
                                            MigrationReason::feature_not_implemented};
} // namespace

const SuccessorCatalog &sqlite_successor_catalog() noexcept { return stub_catalog; }

bool check_successor_literals(const SuccessorCatalog &) noexcept { return false; }

std::variant<CompiledSuccessorCatalog, MigrationReason>
compile_successor_catalog(const SuccessorCatalog &) {
    return MigrationReason::feature_not_implemented;
}

const std::variant<CompiledSuccessorCatalog, MigrationReason> &compiled_successor_catalog() {
    static const auto stub = compile_successor_catalog(stub_catalog);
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
