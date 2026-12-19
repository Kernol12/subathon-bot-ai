// SPDX-License-Identifier: GPL-3.0-or-later
#include "session_lifecycle_p.hpp"

namespace subathon::server {
SessionLifecyclePreparationFailure::SessionLifecyclePreparationFailure(StorageError code)
    : std::runtime_error("Session preparation failed"), code_(code) {}
StorageError SessionLifecyclePreparationFailure::code() const noexcept { return code_; }

SessionLifecycleInputFailure::SessionLifecycleInputFailure(LifecycleFailure code)
    : std::runtime_error("Session input refused"), code_(code) {}
LifecycleFailure SessionLifecycleInputFailure::code() const noexcept { return code_; }

struct SessionLifecyclePreparedWork::Impl {};
SessionLifecyclePreparedWork::SessionLifecyclePreparedWork(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
SessionLifecyclePreparedWork::SessionLifecyclePreparedWork(
    SessionLifecyclePreparedWork &&) noexcept = default;
SessionLifecyclePreparedWork &
SessionLifecyclePreparedWork::operator=(SessionLifecyclePreparedWork &&) noexcept = default;
SessionLifecyclePreparedWork::~SessionLifecyclePreparedWork() = default;

SessionLifecycleService::SessionLifecycleService(SessionLifecyclePorts &ports,
                                                 SessionLifecycleLimits limits)
    : ports_(ports), limits_(limits) {}

// SESSION-002 baseline. No admission, execution, completion or publication.
SessionLifecyclePreparedWork SessionLifecycleService::make_work(const SessionLifecycleCommand &,
                                                                SessionCredentialEmitter *,
                                                                Completion) const {
    throw SessionLifecycleInputFailure(LifecycleFailure::unavailable);
}
std::pair<SqliteWriter::Work, SqliteWriter::WorkCompletion>
SessionLifecyclePorts::take_work(SessionLifecyclePreparedWork) {
    return {};
}
} // namespace subathon::server
