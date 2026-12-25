// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/twitch_setup_model.hpp"

namespace subathon::desktop {

TwitchSetupModel::TwitchSetupModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {}
TwitchSetupModel::~TwitchSetupModel() = default;
void TwitchSetupModel::bind(ConnectionModel &, LoginModel &, TwitchSetupTransport &) {}
void TwitchSetupModel::detach() {}
QString TwitchSetupModel::stateId() const { return {}; }
QStringList TwitchSetupModel::messageIds() const { return {}; }
bool TwitchSetupModel::replaces() const { return false; }
void TwitchSetupModel::enter() {}
void TwitchSetupModel::dismiss() {}
void TwitchSetupModel::save(QString, QString) {}

} // namespace subathon::desktop
