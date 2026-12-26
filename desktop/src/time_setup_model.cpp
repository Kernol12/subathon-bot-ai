// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/time_setup_model.hpp"

namespace subathon::desktop {

// Only the surface for the tests so far: it reads nothing and knows nothing.
TimeSetupModel::TimeSetupModel(Clock &wake, std::function<Time()> now,
                               std::function<QTimeZone()> zone)
    : wake_(wake), now_(std::move(now)), zone_(std::move(zone)) {}
TimeSetupModel::~TimeSetupModel() = default;
void TimeSetupModel::setLanguageModel(LanguageModel &) {}
void TimeSetupModel::bind(ConnectionModel &, LoginModel &, TimeSetupTransport &) {}
void TimeSetupModel::detach() {}
void TimeSetupModel::enter() {}
QString TimeSetupModel::statusId() const { return {}; }
QVariantMap TimeSetupModel::display() const { return {}; }

} // namespace subathon::desktop
