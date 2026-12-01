// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// RATES-016 (#872 codec stage, #1017): the typed sync codecs of
// docs/contracts/rate-sync-codecs-v1.md (RSK1, RSO1, RSI1, RSD1) and the sync-side key probe.
// The v24 witness detail::rate_sync_relation lives in sqlite_successor_readers.hpp.
#include "sqlite_rate_override_codec.hpp"
#include "sqlite_successor_readers.hpp"

#include <subathon/server/sqlite_rate_overrides.hpp>

#include <QByteArray>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace subathon::server {
// The 872.36 tests-stage stub exception. No production code throws it; the reviewed
// rates_016 fixture still names it, so it stays until that fixture changes.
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
using namespace std::string_view_literals;

// §2 format IDs and §3 envelope caps, including the magic.
inline constexpr auto intent_format = "subathon.internal.rate-sync-intent.v1"sv;
inline constexpr auto decision_format = "subathon.internal.rate-sync-decision.v1"sv;
inline constexpr auto occurrence_format = "subathon.internal.rate-sync-occurrence.v1"sv;
inline constexpr std::size_t key_bytes = 256;
inline constexpr std::size_t occurrence_bytes = 784;
inline constexpr std::size_t intent_bytes = 206440;
inline constexpr std::size_t decision_bytes = 9773;
// Encoding malformed caller input (an empty required ref) refuses like other proposals.
inline constexpr auto invalid_input = RateStoreRefusal::invalid_proposal;

// RSK1 B(work_ref), work_ref 1-248 bytes (§3, Q1).
inline constexpr auto key_fields = [](auto &wire, auto &work_ref) { wire.bounded(work_ref, 248); };
// RSO1 B(decision) B(successor) B(observation) (§3).
inline constexpr auto occurrence_fields = [](auto &wire, auto &value) {
    wire.bounded(value.decision, 256);
    wire.bounded(value.successor, 256);
    wire.bounded(value.observation, 256);
};
// The refs RSI1 and RSD1 share (§3).
inline constexpr auto shared_fields = [](auto &wire, auto &value) {
    wire.bounded(value.installation, 4096);
    wire.bounded(value.operation_key, 256);
    wire.bounded(value.decision, 256);
    wire.bounded(value.base, 256);
    wire.bounded(value.successor, 256);
    wire.bounded(value.accepted_observation, 256);
};
// RSD1: the shared refs, the attempt evidence, at most 1,024 expired base override indices and
// the receipt UTC (§3, logic contract correction 01).
inline constexpr auto decision_fields = [](auto &wire, auto &value) {
    shared_fields(wire, value);
    wire.bounded(value.attempt_evidence, 256);
    wire.list(value.expired, 1024, [&](auto &index) { wire.index(index); });
    wire.instant(value.accepted_at_utc_ms);
};
// RSI1: the shared refs, then #727's Basis.
inline constexpr auto intent_fields = [](auto &wire, auto &value) {
    shared_fields(wire, value);
    rate_sql::basis_fields(wire, value);
};

// Encoders and decoders throw the §3 RateStoreRefusal class: resource_limit over an envelope
// cap, field limit or count limit; invalid_retained_data for any other malformed read.
inline QByteArray encode_key(std::string_view work_ref) {
    return rate_sql::encode("RSK1", key_bytes, work_ref, key_fields, invalid_input);
}
inline std::string decode_key(const QByteArray &key) {
    return rate_sql::decode<std::string>("RSK1", key_bytes, key, key_fields);
}
inline QByteArray encode_occurrence(const RateSyncOccurrence &value) {
    return rate_sql::encode("RSO1", occurrence_bytes, value, occurrence_fields, invalid_input);
}
inline RateSyncOccurrence decode_occurrence(const QByteArray &body) {
    return rate_sql::decode<RateSyncOccurrence>("RSO1", occurrence_bytes, body, occurrence_fields);
}
// Content no sync row could hold, refused at the codec boundary without the store (V016I-2):
// - base != successor and successor != "E" (§4 decode checks), in both envelopes;
// - the expired indices are strictly ascending (§3, correction 01) and address the base's RSV1
//   override vector, which holds at most 1,024 entries (§3, the RSV1 override limit);
// - the Basis follows #727 (§3: "Basis is #727's, unchanged"; V016I-4), see basis_possible.
// The record-versus-store agreement checks stay with the retained reader, including each selected
// observation's actual quote count.
inline bool shared_possible(const auto &value) {
    return value.base != value.successor && value.successor != "E";
}
inline bool expired_possible(const std::vector<std::uint32_t> &expired) {
    return std::ranges::adjacent_find(expired, std::greater_equal<>()) == expired.end() &&
           (expired.empty() || expired.back() < 1024);
}
// #727's Basis (sqlite-rate-overrides-v1.md:150-154): the observation refs are unique; an edge's
// zero-based index lies inside the observation vector; its quote ordinal is one-based in a quote
// vector of at most 4,096 entries (the ROB1 per-observation limit, rate-snapshots-v1.md:207).
inline bool basis_possible(const RateSyncIntent &value) {
    const auto &refs = value.observations;
    for (std::size_t i = 0; i < refs.size(); ++i)
        if (std::find(refs.begin() + static_cast<std::ptrdiff_t>(i) + 1, refs.end(), refs[i]) !=
            refs.end())
            return false;
    return std::ranges::all_of(value.edges, [&](const auto &edge) {
        return edge.observation_index < refs.size() && edge.quote_ordinal >= 1 &&
               edge.quote_ordinal <= 4096;
    });
}

// Encoders run the shared wire encoder first, so an envelope, field or count over its §3 limit
// keeps its resource_limit; impossible content then refuses as a proposal (I016A-3, V016I-2).
// The operation key decodes as RSK1 (§4). Its nested work_ref over 248 bytes is a field limit,
// which stays resource_limit (§3 "Limits and refusal classes", V016I-3); only malformed key
// syntax becomes the proposal refusal.
inline void require_sync_key(std::string_view key) {
    if (key.size() > key_bytes)
        return;
    try {
        (void)decode_key(rate_sql::blob(key));
    } catch (RateStoreRefusal why) {
        throw why == RateStoreRefusal::resource_limit ? why : invalid_input;
    }
}
inline QByteArray encode_intent(const RateSyncIntent &value) {
    auto bytes = rate_sql::encode("RSI1", intent_bytes, value, intent_fields, invalid_input);
    require_sync_key(value.operation_key);
    rate_sql::require(shared_possible(value) && basis_possible(value), invalid_input);
    return bytes;
}
inline RateSyncIntent decode_intent(const QByteArray &intent) {
    auto value = rate_sql::decode<RateSyncIntent>("RSI1", intent_bytes, intent, intent_fields);
    rate_sql::require(shared_possible(value) && basis_possible(value));
    return value;
}
inline QByteArray encode_decision(const RateSyncDecision &value) {
    auto bytes = rate_sql::encode("RSD1", decision_bytes, value, decision_fields, invalid_input);
    require_sync_key(value.operation_key);
    rate_sql::require(shared_possible(value) && expired_possible(value.expired), invalid_input);
    return bytes;
}
inline RateSyncDecision decode_decision(const QByteArray &decision) {
    auto value =
        rate_sql::decode<RateSyncDecision>("RSD1", decision_bytes, decision, decision_fields);
    rate_sql::require(shared_possible(value) && expired_possible(value.expired));
    return value;
}

// §5 (correction T1): the installation-scoped probe of RSK1(work_ref) inside the caller's
// writer unit. A found record is verified first: absent, sync or other_kind (a manual record,
// on which the owner re-mints), else the read refusal. An over-cap work_ref is resource_limit
// before any SQL. Defined in sqlite_rate_overrides.cpp.
[[nodiscard]] RateSyncKeyLookup sync_key_lookup(const SqliteWorkSession &session,
                                                std::string_view installation,
                                                std::string_view work_ref);
} // namespace rate_sync

} // namespace subathon::server
