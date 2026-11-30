// SPDX-License-Identifier: GPL-3.0-or-later
// Tests-stage placeholder compiled only into the API-006 test runners (#776/#944 seam
// precedent). Each owner entry accepts and later completes on the owner thread with the
// typed not_implemented result. The implementation stage replaces this file with
// server/src definitions and removes it from the test targets.
#include <subathon/server/connector_intake_start.hpp>

#include <QTimer>

namespace subathon::server::connector_intake {
namespace {
StorageError not_implemented(IntakeCompletion completion) {
    QTimer::singleShot(0, [completion = std::move(completion)] {
        completion({StorageError::none, std::nullopt, IntakeResult{}});
    });
    return StorageError::none;
}
} // namespace

StorageError submit(IntakeOwner &, ActivateRequest, IntakeCompletion completion) {
    return not_implemented(std::move(completion));
}

StorageError submit(IntakeOwner &, Selection, Command, IntakeCompletion completion) {
    return not_implemented(std::move(completion));
}
} // namespace subathon::server::connector_intake
