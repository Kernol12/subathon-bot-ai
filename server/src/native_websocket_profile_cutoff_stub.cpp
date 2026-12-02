// SPDX-License-Identifier: GPL-3.0-or-later
// #1023 tests stage: fail-closed stubs for the host cutoff seam
// (native-websocket-boundary-v1-corrections.md §C0). Kept apart from the
// digest-pinned native_websocket_profile.cpp; the implementation replaces them.
// Unimplemented never equals a contract result, so no row can pass on a stub.
#include <subathon/server/native_websocket_profile.hpp>

namespace subathon::server::native_ws {
Result<Attached> Profile::attach_observer(const Connection &,
                                          std::shared_ptr<ConnectionObserver>) noexcept {
    return Unimplemented{};
}
Result<Admitted> Profile::try_admit(const Connection &, MessageKind,
                                    std::span<const std::byte>) noexcept {
    return Unimplemented{};
}
Result<WriteRequested> Profile::request_write(const Connection &) noexcept {
    return Unimplemented{};
}
} // namespace subathon::server::native_ws
