// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <QByteArrayView>
#include <exception>
#include <optional>
#include <subathon/core/receipt.hpp>
#include <subathon/core/rule_definition.hpp>
#include <subathon/server/sqlite_writer.hpp>

namespace subathon::server {
// API-036 revision 5 (#944). RCF1 records the validated RuleConfiguration that
// was in force when an input arrived, as its retained configuration document.
// The limit is min(item_limit, page term); on main item_limit binds (32,768 B) and
// the page term gives 43,004 B. A static_assert pins the value at 32,768.
[[nodiscard]] qsizetype rule_configuration_document_limit() noexcept;

enum class RuleConfigurationCodecError { resource_limit, invalid_document };
class RuleConfigurationCodecFailure final : public std::exception {
  public:
    explicit RuleConfigurationCodecFailure(RuleConfigurationCodecError) noexcept;
    [[nodiscard]] RuleConfigurationCodecError code() const noexcept;
    [[nodiscard]] const char *what() const noexcept override;

  private:
    RuleConfigurationCodecError code_;
};

// Canonical and lossless: decode(encode(c)).data() equals c.data() in every field,
// variant, order and spelling. Over the limit: resource_limit, nothing returned.
// std::bad_alloc propagates.
[[nodiscard]] QByteArray encode_rule_configuration(const core::RuleConfiguration &);
// Strict: magic RCF1, exact framing, canonical bytes, no trailing data, at most the
// limit; then validate_rule_configuration. Every refusal, including a
// RuleDefinitionFailure, is invalid_document. std::bad_alloc propagates.
[[nodiscard]] core::RuleConfiguration decode_rule_configuration(QByteArrayView);

enum class ArrivalRuleConfigurationStatus {
    resolved,       // valid RCF1 bound to the receipt's original configuration_ref
    not_recorded,   // the retained document is not RCF1: held as C27
    missing_receipt // no receipt with this ID
};
struct ArrivalRuleConfiguration {
    ArrivalRuleConfigurationStatus status;
    std::optional<core::RuleConfiguration> configuration; // present only when resolved
};
// Read-only in the caller's session; uses the receipt's original arrival. Stored RCF1
// that is invalid, over the limit or bound to another ref, a missing retained row, or a
// wrongly typed retained row: RetentionFailure(invalid_stored_data) after a known
// rollback. A malformed receipt row: SqliteReceiptStorageFailure(invalid_stored_data)
// after a known rollback (944.17). SqliteWorkFailure, SqliteReceiptStorageFailure and
// std::bad_alloc pass through.
[[nodiscard]] ArrivalRuleConfiguration resolve_arrival_rule_configuration(const SqliteWorkSession &,
                                                                          core::ReceiptId);
} // namespace subathon::server
