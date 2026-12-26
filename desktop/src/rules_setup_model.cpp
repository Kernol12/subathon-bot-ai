// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rules_setup_model.hpp"

// #1784, first commit: declarations that link and do nothing.
namespace subathon::desktop {

RulesSetupModel::RulesSetupModel(Clock &, std::function<Time()>) {}
RulesSetupModel::~RulesSetupModel() = default;
void RulesSetupModel::setLanguageModel(LanguageModel &) {}
void RulesSetupModel::bind(ConnectionModel &, LoginModel &, RulesSetupTransport &) {}
void RulesSetupModel::detach() {}
QString RulesSetupModel::statusId() const { return {}; }
QVariantList RulesSetupModel::rules() const { return {}; }
int RulesSetupModel::selected() const { return -1; }
void RulesSetupModel::enter() {}
void RulesSetupModel::leave() {}
void RulesSetupModel::select(int) {}

} // namespace subathon::desktop
