// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/core/pause_policy.hpp>

namespace subathon::core {
namespace {
void validate_pending(const PauseState &state, const std::optional<std::int64_t> &pending,
                      PauseReason reason) {
    if (pending && (*pending < 0 || state.reasons.contains(reason))) {
        throw std::invalid_argument("Pending pause duration is negative or already active");
    }
}

void validate_state(const PauseState &state) {
    validate_pending(state, state.stream_offline_pending_ms, PauseReason::StreamOffline);
    validate_pending(state, state.client_disconnect_pending_ms,
                     PauseReason::DesignatedClientDisconnected);
    validate_pending(state, state.stream_unknown_pending_ms, PauseReason::StreamStatusUnknown);
    if (state.stream_unknown_pending_ms && !state.stream_unknown_notice) {
        throw std::invalid_argument("Pending unknown timeout requires an uncertainty notice");
    }
}

void validate_delay(std::int64_t delay, const std::optional<std::int64_t> &pending) {
    if (delay < 0 || (pending && *pending >= delay)) {
        throw std::invalid_argument("Invalid pause delay or expired pending duration");
    }
}

void clear_signal(PauseState &state, std::optional<std::int64_t> &pending, PauseReason reason) {
    state.reasons.erase(reason);
    pending.reset();
}

// Compare the remaining delay before addition so even signed64 maximum durations are safe.
void advance_signal(PauseState &state, std::optional<std::int64_t> &pending, PauseReason reason,
                    std::int64_t delay, std::int64_t elapsed) {
    if (state.reasons.contains(reason)) {
        return;
    }
    const auto accumulated = pending.value_or(0);
    if (elapsed >= delay - accumulated) {
        state.reasons.insert(reason);
        pending.reset();
    } else {
        pending = accumulated + elapsed;
    }
}
// The optional Unknown timeout with its pending value.
void validate_unknown_timeout(const PauseState &state, const PauseConfig &config) {
    if (config.stream_unknown_timeout_ms) {
        validate_delay(*config.stream_unknown_timeout_ms, state.stream_unknown_pending_ms);
    } else if (state.stream_unknown_pending_ms) {
        throw std::invalid_argument("Pending unknown timeout requires an enabled timeout");
    }
}

// Stream lane delays: the offline delay, then the optional Unknown timeout.
void validate_stream_delays(const PauseState &state, const PauseConfig &config) {
    validate_delay(config.stream_offline_delay_ms, state.stream_offline_pending_ms);
    validate_unknown_timeout(state, config);
}

void validate_elapsed(std::int64_t elapsed) {
    if (elapsed < 0) {
        throw std::invalid_argument("Observation elapsed duration must be nonnegative");
    }
}

// Stream branch shared by the combined reducer and the stream lane; inputs are validated.
void apply_stream(PauseState &proposal, const PauseConfig &config, StreamStatus status,
                  std::int64_t elapsed) {
    if (status == StreamStatus::Unknown) {
        proposal.stream_unknown_notice = true;
        proposal.stream_offline_pending_ms.reset();
        if (config.stream_unknown_timeout_ms) {
            advance_signal(proposal, proposal.stream_unknown_pending_ms,
                           PauseReason::StreamStatusUnknown, *config.stream_unknown_timeout_ms,
                           elapsed);
        }
    } else {
        proposal.stream_unknown_notice = false;
        clear_signal(proposal, proposal.stream_unknown_pending_ms,
                     PauseReason::StreamStatusUnknown);
        if (status == StreamStatus::Online) {
            clear_signal(proposal, proposal.stream_offline_pending_ms, PauseReason::StreamOffline);
        } else {
            advance_signal(proposal, proposal.stream_offline_pending_ms, PauseReason::StreamOffline,
                           config.stream_offline_delay_ms, elapsed);
        }
    }
}

// Client branch for a known connection fact, shared by the combined reducer and the lane.
void apply_known_client(PauseState &proposal, const PauseConfig &config, bool connected,
                        std::int64_t elapsed) {
    if (connected) {
        clear_signal(proposal, proposal.client_disconnect_pending_ms,
                     PauseReason::DesignatedClientDisconnected);
    } else {
        advance_signal(proposal, proposal.client_disconnect_pending_ms,
                       PauseReason::DesignatedClientDisconnected, config.client_disconnect_delay_ms,
                       elapsed);
    }
}
} // namespace

PauseState set_pause_reason(const PauseState &state, PauseReason reason, bool active) {
    validate_state(state);
    switch (reason) {
    case PauseReason::Manual:
    case PauseReason::Schedule:
    case PauseReason::RecoveryReview:
        break;
    default:
        throw std::invalid_argument("Only externally managed pause reasons can be set");
    }
    auto proposal = state;
    if (active) {
        proposal.reasons.insert(reason);
    } else {
        proposal.reasons.erase(reason);
    }
    return proposal;
}

PauseState observe_pause_signals(const PauseState &state, const PauseConfig &config,
                                 const PauseObservation &observation) {
    // The base order, which decides the diagnostic when several inputs are invalid
    // (V1133I-1): offline delay, client delay, Unknown timeout, then elapsed.
    validate_state(state);
    validate_delay(config.stream_offline_delay_ms, state.stream_offline_pending_ms);
    validate_delay(config.client_disconnect_delay_ms, state.client_disconnect_pending_ms);
    validate_unknown_timeout(state, config);
    validate_elapsed(observation.elapsed_ms);

    auto proposal = state;
    apply_stream(proposal, config, observation.stream_status, observation.elapsed_ms);
    apply_known_client(proposal, config, observation.designated_client_connected,
                       observation.elapsed_ms);
    return proposal;
}

PauseState observe_stream_signal(const PauseState &state, const PauseConfig &config,
                                 const StreamSignalObservation &observation) {
    validate_state(state);
    validate_stream_delays(state, config);
    switch (observation.stream_status) {
    case StreamStatus::Online:
    case StreamStatus::Offline:
    case StreamStatus::Unknown:
        break;
    default:
        throw std::invalid_argument("Unnamed stream status");
    }
    validate_elapsed(observation.elapsed_ms);

    auto proposal = state;
    apply_stream(proposal, config, observation.stream_status, observation.elapsed_ms);
    return proposal;
}

PauseState observe_client_signal(const PauseState &state, const PauseConfig &config,
                                 const ClientSignalObservation &observation) {
    // Validate everything before branching on connectivity (R1133T1-11).
    validate_state(state);
    validate_delay(config.client_disconnect_delay_ms, state.client_disconnect_pending_ms);
    switch (observation.connectivity) {
    case ClientConnectivity::Connected:
    case ClientConnectivity::Disconnected:
    case ClientConnectivity::Unknown:
        break;
    default:
        throw std::invalid_argument("Unnamed client connectivity");
    }
    validate_elapsed(observation.elapsed_ms);

    auto proposal = state;
    if (observation.connectivity == ClientConnectivity::Unknown) {
        // Unknown charges nothing and recovers nothing: drop the pending, keep the cause.
        proposal.client_disconnect_pending_ms.reset();
    } else {
        apply_known_client(proposal, config,
                           observation.connectivity == ClientConnectivity::Connected,
                           observation.elapsed_ms);
    }
    return proposal;
}

PauseState clear_pause_signal_pending(const PauseState &state, PauseSignalLane lane) {
    validate_state(state);
    auto proposal = state;
    switch (lane) {
    case PauseSignalLane::Stream:
        proposal.stream_offline_pending_ms.reset();
        proposal.stream_unknown_pending_ms.reset();
        break;
    case PauseSignalLane::Client:
        proposal.client_disconnect_pending_ms.reset();
        break;
    default:
        throw std::invalid_argument("Unnamed pause signal lane");
    }
    return proposal;
}

PauseState clear_pause_pending_at_restart(const PauseState &state) {
    validate_state(state);
    auto proposal = state;
    proposal.stream_offline_pending_ms.reset();
    proposal.client_disconnect_pending_ms.reset();
    proposal.stream_unknown_pending_ms.reset();
    return proposal;
}
} // namespace subathon::core
