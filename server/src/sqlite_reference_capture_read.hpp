// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <subathon/server/sqlite_reference_capture.hpp>

namespace subathon::server::reference_capture_read {

// The selected reader leaves transaction ownership and writer error mapping
// with the caller.
enum class Failure { invalid_data, resource_limit };
std::optional<ReferenceExecutionBinding> find_execution(SqliteWorkSession session,
                                                        ReferenceCaptureLimits limits,
                                                        const ReferenceCaptureKey &key);

bool same_rule(const ReferenceRule &a, const ReferenceRule &b);

} // namespace subathon::server::reference_capture_read
