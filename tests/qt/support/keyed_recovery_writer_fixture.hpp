// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #1252: the testing friend of the keyed recovery admission (server/src/
// keyed_recovery_writer_access.hpp). Tests reach the private enqueue only through this class.
// Used by the #1252 suite and by its rows placed in the storage_035 executables (1252.14).
#include "keyed_recovery_writer_access.hpp"

#include <memory>
#include <utility>

namespace subathon::server::detail::testing {
class KeyedRecoveryWriterFixture final {
  public:
    static StorageError enqueue(SqliteWriter &writer, RecoveryWorkIncrement increment,
                                SqliteWriter::Work work, SqliteWriter::WorkCompletion completion) {
        return KeyedRecoveryWriterAccess::enqueue(writer, increment, std::move(work),
                                                  std::move(completion));
    }
};
} // namespace subathon::server::detail::testing

namespace keyed_recovery_fixture {
using namespace subathon::server;

// The case table's I = caps (header recovery_work_increment_caps), as the table's literal.
inline constexpr detail::RecoveryWorkIncrement caps{196, 27'459'668, 98, 27'459'668};

// Body and completion calls of a refused catalog-store probe (CW).
struct ProbeCalls {
    int body{0}, done{0};
};

// CW probe (A17, A23a, A24, A26): I = caps and a counted body that would run `Z`.
inline StorageError catalog_probe(SqliteWriter &writer, const std::shared_ptr<ProbeCalls> &calls) {
    return detail::testing::KeyedRecoveryWriterFixture::enqueue(
        writer, caps,
        [calls](SqliteWorkContext context) {
            ++calls->body;
            const auto session = context.begin();
            (void)session.execute({"SELECT 1 WHERE 0", {}});
            session.commit();
            return QVariant(1);
        },
        [calls](SqliteWorkResult) { ++calls->done; });
}

// Names the tests-stage stub in an admission failure message.
inline QString admission_note(StorageError error) {
    return error == StorageError::feature_not_implemented
               ? " (tests-stage stub: keyed recovery admission)"
               : "";
}
} // namespace keyed_recovery_fixture
