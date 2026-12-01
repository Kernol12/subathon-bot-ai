// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// RATES-016 (#872 codec stage, #1017): declarations of docs/contracts/rate-sync-codecs-v1.md
// for its tests stage. Every body is an explicit stub that throws RateSyncCodecNotImplemented
// (advisor 872.36); the implementation stage replaces each stub in its own diff. No production
// source includes this header in the tests stage.
#include <subathon/server/sqlite_rate_overrides.hpp>

#include <QByteArray>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace subathon::server {
class RateSyncCodecNotImplemented final : public std::logic_error {
  public:
    RateSyncCodecNotImplemented()
        : std::logic_error("RATES-016 sync codec intentionally unimplemented") {}
};

// RSO1 B(decision) B(successor) B(observation) (§3).
struct RateSyncOccurrence {
    std::string decision, successor, observation;
};
// RSI1: the shared refs, then #727's Basis (§3).
struct RateSyncIntent {
    std::string installation, operation_key, decision, base, successor, accepted_observation;
    std::string policy;
    std::vector<std::string> observations;
    std::vector<RateSourceEdge> edges;
};
// RSD1: the shared refs, the attempt evidence, the expired base override indices and the
// receipt UTC (§3, logic contract correction 01).
struct RateSyncDecision {
    std::string installation, operation_key, decision, base, successor, accepted_observation,
        attempt_evidence;
    std::vector<std::uint32_t> expired;
    std::optional<std::int64_t> accepted_at_utc_ms;
};
// §5: the outcomes of the sync-side key probe; a read refusal is returned as its class.
enum class RateSyncKeyOutcome { absent, sync, other_kind };
using RateSyncKeyLookup = std::variant<RateSyncKeyOutcome, RateStoreRefusal>;

namespace rate_sync {
[[noreturn]] inline void unimplemented() { throw RateSyncCodecNotImplemented(); }

// Encoders and decoders throw the §3 RateStoreRefusal class: resource_limit over an envelope
// cap, field limit or count limit; invalid_retained_data for any other malformed read.
inline QByteArray encode_key(std::string_view /*work_ref*/) { unimplemented(); }
inline std::string decode_key(const QByteArray &) { unimplemented(); }
inline QByteArray encode_occurrence(const RateSyncOccurrence &) { unimplemented(); }
inline RateSyncOccurrence decode_occurrence(const QByteArray &) { unimplemented(); }
inline QByteArray encode_intent(const RateSyncIntent &) { unimplemented(); }
inline RateSyncIntent decode_intent(const QByteArray &) { unimplemented(); }
inline QByteArray encode_decision(const RateSyncDecision &) { unimplemented(); }
inline RateSyncDecision decode_decision(const QByteArray &) { unimplemented(); }

// §5: the installation-scoped probe of RSK1(work_ref) inside the caller's writer unit. An
// over-cap work_ref is resource_limit before any SQL.
inline RateSyncKeyLookup sync_key_lookup(const SqliteWorkSession &,
                                         std::string_view /*installation*/,
                                         std::string_view /*work_ref*/) {
    unimplemented();
}
} // namespace rate_sync

namespace detail {
// §4: true exactly on a verified v24 store (CatalogWriterAccess::verified_v24); no SQL.
inline bool rate_sync_relation(const SqliteWorkSession &) { rate_sync::unimplemented(); }
} // namespace detail
} // namespace subathon::server
