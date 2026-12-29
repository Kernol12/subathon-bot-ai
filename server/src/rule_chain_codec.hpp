// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-007 §3 documents (RULES-008 #1026): the rule-chain host's own canonical, lossless
// encodings of a capture (`_captures.document`) and of a unit's committed pass
// (`_units.pass_document`, format 0). Configurations use #944's RCF1 codec instead.
// Every decode is strict: exact framing, known tags and no trailing bytes, otherwise
// ChainDocumentFailure. Callers bound the stored size before decoding (§4 Reads).
#include <QByteArray>
#include <QByteArrayView>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <subathon/core/rate_snapshot.hpp>
#include <subathon/core/rule_actions.hpp>
#include <subathon/core/rule_definition.hpp>
#include <vector>

namespace subathon::server::rule_chain_state::codec {

class ChainDocumentFailure final : public std::runtime_error {
  public:
    ChainDocumentFailure() : std::runtime_error("Invalid rule-chain document") {}
};

// The captured facts of one event (§3.2), its rule authors and its modifier context. The
// event and configuration refs are the row's own columns. RCC1 holds these fields. RCC2 (#1577)
// adds the rates of a converted root, or those frozen for the comparison of a root in the file
// currency (#1957), as one framed RSV1, which also restores their reference. A child has none.
// RCC3 (#1967) has exactly the fields of RCC1. It says that the first credit was valued by hand,
// and that value stays in the plan of that credit.
struct CaptureDocument {
    core::RuleTriggerKind kind{core::RuleTriggerKind::cheer};
    std::vector<core::RuleCapturedFact> facts;
    std::vector<std::string> authors;
    std::vector<std::string> context_modifiers;
    std::optional<core::EffectiveRateSnapshot> arrival_rates = {};
    bool by_hand = false; // Only a payment without rates.
};

// A named suppression's stop: the chain's one cutoff, or the retained policy exceeding the
// profile. A cutoff stop is rebuilt from the chain's cutoff row when read.
struct SuppressionRecord {
    core::RuleActionKey action;
    bool policy_exceeds_profile = false;
};
// A unit's pass document (§3.1): the RuleCommittedPass and its named suppressions. The groups a
// source event staged are the group owner's (MilestonePort::staged, 1026.12 Q1026-GRP).
struct PassDocument {
    core::RuleCommittedPass pass;
    std::vector<SuppressionRecord> suppressions;
};

inline constexpr std::int64_t pass_format = 0;
inline constexpr QByteArrayView converted_magic{"RCC2"};
inline constexpr QByteArrayView by_hand_magic{"RCC3"};

[[nodiscard]] QByteArray encode_capture(const CaptureDocument &);
[[nodiscard]] CaptureDocument decode_capture(QByteArrayView);
[[nodiscard]] QByteArray encode_pass(const PassDocument &);
[[nodiscard]] PassDocument decode_pass(QByteArrayView);

} // namespace subathon::server::rule_chain_state::codec
