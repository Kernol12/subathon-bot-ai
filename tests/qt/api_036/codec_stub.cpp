// SPDX-License-Identifier: GPL-3.0-or-later
// Tests-stage placeholder for the RCF1 codec, compiled only into the API-036
// runners. Encode and decode stop at a typed not-implemented throw; the limit,
// being noexcept, answers 0. The implementation stage replaces this file with
// server/src definitions and removes it from the test targets.
#include <stdexcept>
#include <subathon/server/arrival_rule_configuration.hpp>

namespace subathon::server {
namespace {
struct Api036NotImplemented final : std::logic_error {
    explicit Api036NotImplemented(const char *entry)
        : std::logic_error(std::string("API-036 tests-stage stub, not implemented: ") + entry) {}
};
} // namespace

qsizetype rule_configuration_document_limit() noexcept { return 0; }
RuleConfigurationCodecFailure::RuleConfigurationCodecFailure(
    RuleConfigurationCodecError code) noexcept
    : code_(code) {}
RuleConfigurationCodecError RuleConfigurationCodecFailure::code() const noexcept { return code_; }
const char *RuleConfigurationCodecFailure::what() const noexcept {
    return "RCF1 rule configuration codec refusal";
}
QByteArray encode_rule_configuration(const core::RuleConfiguration &) {
    throw Api036NotImplemented("encode_rule_configuration");
}
core::RuleConfiguration decode_rule_configuration(QByteArrayView) {
    throw Api036NotImplemented("decode_rule_configuration");
}
} // namespace subathon::server
