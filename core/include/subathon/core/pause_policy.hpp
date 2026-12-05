// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>
#include <set>
#include <stdexcept>

namespace subathon::core {
enum class PauseReason {
    Manual,
    Schedule,
    StreamOffline,
    DesignatedClientDisconnected,
    RecoveryReview,
    StreamStatusUnknown
};
using PauseReasons = std::set<PauseReason>;
enum class StreamStatus { Online, Offline, Unknown };

struct PauseConfig {
    std::int64_t stream_offline_delay_ms{30'000};
    std::int64_t client_disconnect_delay_ms{30'000};
    std::optional<std::int64_t> stream_unknown_timeout_ms{};
};

// Pending durations never coexist with their own active reason. Empty reasons means
// this policy imposes no countdown pause; lifecycle and phase remain caller-owned.
struct PauseState {
    PauseReasons reasons{};
    std::optional<std::int64_t> stream_offline_pending_ms{};
    std::optional<std::int64_t> client_disconnect_pending_ms{};
    std::optional<std::int64_t> stream_unknown_pending_ms{};
    bool stream_unknown_notice{};
};

// One supplied, constant signal segment; elapsed_ms is monotonic duration, not UTC.
// Callers split at signal changes and must not retroactively pause an entire segment
// merely because its delay expires at the segment's end.
struct PauseObservation {
    std::int64_t elapsed_ms{};
    StreamStatus stream_status{StreamStatus::Unknown};
    bool designated_client_connected{};
};

class PausePolicyNotImplemented final : public std::logic_error {
  public:
    PausePolicyNotImplemented()
        : std::logic_error("Pause policy is intentionally unimplemented; review tests first") {}
};

// Pure proposals only. Manual/Schedule/RecoveryReview are the externally managed
// reasons accepted here; automatic signal reasons belong to observe_pause_signals.
[[nodiscard]] PauseState set_pause_reason(const PauseState &state, PauseReason reason, bool active);
[[nodiscard]] PauseState observe_pause_signals(const PauseState &state, const PauseConfig &config,
                                               const PauseObservation &observation);

// CORE-009 split lane reductions (STORAGE-003 r3 l.29-33). Each lane is applied only
// when its fact is qualified; a caller with no fact for a lane does not call it, which
// retains that lane's reasons and pending value unchanged. The combined entry above is
// preserved. For known client input, applying the stream and client reductions in either
// order to the same state, config and elapsed equals observe_pause_signals.
enum class PauseSignalLane { Stream, Client };

// Typed designated-client connectivity. Unknown is an admitted fact distinct from an
// absent fact and never collapses to connected or disconnected.
enum class ClientConnectivity { Connected, Disconnected, Unknown };

// One constant, qualified stream segment of nonnegative monotonic elapsed time.
struct StreamSignalObservation {
    std::int64_t elapsed_ms{};
    StreamStatus stream_status{StreamStatus::Unknown};
};

// One constant, qualified designated-client segment of nonnegative monotonic elapsed time.
struct ClientSignalObservation {
    std::int64_t elapsed_ms{};
    ClientConnectivity connectivity{ClientConnectivity::Unknown};
};

// Stream lane: owns StreamOffline, StreamStatusUnknown, both stream pending values and
// the Unknown notice, with the combined reducer's stream branch. Validates the whole
// state shape and only the stream delays. Never reads or changes client fields.
// Throws std::invalid_argument for invalid state, stream delays, enum or elapsed.
[[nodiscard]] PauseState observe_stream_signal(const PauseState &state, const PauseConfig &config,
                                               const StreamSignalObservation &observation);

// Client lane: owns DesignatedClientDisconnected and its pending value, with the
// combined reducer's client branch for Connected and Disconnected. Unknown charges no
// disconnect time, never adds a pause (even with a zero delay) and recovers nothing: it
// clears the client pending value and keeps an established DesignatedClientDisconnected
// reason. Sources (advisor 1133.1): the spec clears that reason only when the signal
// "recovers" (l.173); r3 "Unknown client connectivity cannot become a bool" (l.29-30);
// AGENTS.md "never turn unknown source fields into known values". Validates the whole
// state shape and only the client delay. Never reads or changes stream fields or notice.
// Throws std::invalid_argument for invalid state, client delay, enum or elapsed.
[[nodiscard]] PauseState observe_client_signal(const PauseState &state, const PauseConfig &config,
                                               const ClientSignalObservation &observation);

// Loss of continuity for one lane's source (r3 l.24-26): clears that lane's pending
// values only. Every reason, the other lane and the Unknown notice are kept.
// Throws std::invalid_argument for an invalid state shape or lane.
[[nodiscard]] PauseState clear_pause_signal_pending(const PauseState &state, PauseSignalLane lane);

// New process boundary (r3 l.19-21): clears all three pending values before the first
// restored live state. Every reason and the Unknown notice are kept.
// Throws std::invalid_argument for an invalid state shape.
[[nodiscard]] PauseState clear_pause_pending_at_restart(const PauseState &state);
} // namespace subathon::core
