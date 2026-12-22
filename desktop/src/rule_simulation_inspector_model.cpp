// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rule_simulation_inspector_model.hpp"

namespace subathon::desktop {

RuleSimulationInspectorModel::RuleSimulationInspectorModel(RuleSimulationSource &source,
                                                           QObject *parent)
    : QObject(parent), source_(source) {}

void RuleSimulationInspectorModel::run(const RuleSimulationInput &input) {
    view_ = source_.simulate(input);
    emit changed();
}

std::optional<RuleSimulationReport> RuleSimulationInspectorModel::view() const { return view_; }

} // namespace subathon::desktop
