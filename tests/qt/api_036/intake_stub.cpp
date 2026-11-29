// SPDX-License-Identifier: GPL-3.0-or-later
// Tests-stage placeholder for the resolver and the arrival-check helper, compiled
// only into the API-036 intake runner. Each stops at a typed not-implemented
// throw. The implementation stage replaces this file with server/src definitions
// and removes it from the test target.
#include "sqlite_connector_intake_private.hpp"
#include <stdexcept>
#include <subathon/server/arrival_rule_configuration.hpp>

namespace subathon::server {
namespace {
struct Api036NotImplemented final : std::logic_error {
    explicit Api036NotImplemented(const char *entry)
        : std::logic_error(std::string("API-036 tests-stage stub, not implemented: ") + entry) {}
};
} // namespace

ArrivalRuleConfiguration resolve_arrival_rule_configuration(const SqliteWorkSession &,
                                                            core::ReceiptId) {
    throw Api036NotImplemented("resolve_arrival_rule_configuration");
}
bool connector_intake::detail::exact_closure_fits(const SqliteWorkSession &, const Scope &,
                                                  const QByteArray &) {
    throw Api036NotImplemented("exact_closure_fits");
}
} // namespace subathon::server
