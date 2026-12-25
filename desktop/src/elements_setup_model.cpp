// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/elements_setup_model.hpp"

namespace subathon::desktop {

// Inert until the implementation: it reports nothing and sends nothing.
ElementsSetupModel::ElementsSetupModel(Clock &, std::function<Time()>) {}
ElementsSetupModel::~ElementsSetupModel() = default;
void ElementsSetupModel::bind(ConnectionModel &, LoginModel &, ElementsSetupTransport &) {}
void ElementsSetupModel::detach() {}
QString ElementsSetupModel::stateId() const { return {}; }
QStringList ElementsSetupModel::messageIds() const { return {}; }
bool ElementsSetupModel::enterable() const { return false; }
void ElementsSetupModel::enter() {}
void ElementsSetupModel::dismiss() {}
void ElementsSetupModel::save(QString) {}

} // namespace subathon::desktop
