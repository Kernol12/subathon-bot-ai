// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "connector_intake_owner_p.hpp"
#include <subathon/server/rule_intake_handover.hpp>

namespace subathon::server::connector_intake::owner {
// A keyed read for exact redelivery or host recovery, never a history sweep.
enum class Credit { absent, committed, inconsistent };
Credit credit_for(const SqliteWorkSession &, core::ReceiptId, const QByteArray &installation);
void run_live(const ChainPtr &, Item, rule_intake::Capture);
IntakeResult advance_rule(const SqliteWorkContext &, const IntakeOwner &);
} // namespace subathon::server::connector_intake::owner

namespace subathon::server::rule_intake {
// A receipt is globally unique within this installation, including across restarts.
inline std::string root(core::ReceiptId id) { return "rule-intake:" + std::to_string(id.value); }
inline std::string context(core::ReceiptId id) { return root(id) + "/arrival"; }
inline std::string plan(core::ReceiptId id) { return root(id) + "/plan"; }
} // namespace subathon::server::rule_intake
