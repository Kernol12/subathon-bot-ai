// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rule_simulation_inspector_model.hpp"

namespace subathon::desktop {

RuleSimulationInspectorModel::RuleSimulationInspectorModel(RuleSimulationSource &, QObject *parent)
    : QObject(parent) {}

void RuleSimulationInspectorModel::run(const RuleSimulationInput &) {}

std::optional<RuleSimulationReport> RuleSimulationInspectorModel::view() const {
    return std::nullopt;
}

} // namespace subathon::desktop
