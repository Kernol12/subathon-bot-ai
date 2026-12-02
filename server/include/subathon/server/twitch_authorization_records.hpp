// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWA1 codec for the three #270 record values (docs/contracts/twitch-authorization-records-v1.md,
// contract r11). The bytes are the plaintext before #270 encryption.
#include <cstdint>
#include <span>
#include <string>
#include <subathon/server/twitch_authorization.hpp>
#include <variant>

namespace subathon::server::twitch {
// Grant state and reason tags as stored.
enum class GrantRecordState : std::uint8_t {
    absent = 1,
    active = 2,
    reauthorization_required = 3,
    refresh_in_flight = 4
};
enum class RecordReason : std::uint8_t {
    none = 0,
    rejected = 1,
    application_changed = 2,
    refresh_uncertain = 3
};

// Kind 01; the only accepted application state in this revision is 01 validated.
struct ApplicationRecord {
    std::string client_id;
    SecretBytes client_secret;
};

// Kind 03; the role must match the slot.
struct GrantRecord {
    GrantRole role{GrantRole::broadcaster};
    GrantRecordState state{GrantRecordState::absent};
    RecordReason reason{RecordReason::none};
    std::uint64_t generation{0};
    std::string client_id;
    std::string user_id;
    std::string login;
    SecretBytes access_token;
    SecretBytes refresh_token;
    std::uint64_t expires_utc_ms{0};
    ScopeSet scopes;
};

// Every decoding refusal; the service maps it to credential_unreadable.
struct RecordUnreadable {};
using DecodedRecord = std::variant<ApplicationRecord, GrantRecord, RecordUnreadable>;

// Accepts exactly the contract layouts for that slot.
[[nodiscard]] DecodedRecord decode_record(Slot slot, std::span<const unsigned char> bytes);
// Canonical encoding (records contract "Decoding": decode(encode(r)) == r). A record that breaks
// the layout bounds or the grant rules encodes as no bytes, which decoding refuses.
[[nodiscard]] SecretBytes encode_record(const ApplicationRecord &record);
[[nodiscard]] SecretBytes encode_record(const GrantRecord &record);
} // namespace subathon::server::twitch
