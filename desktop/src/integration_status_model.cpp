// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/integration_status_model.hpp"

namespace subathon::desktop {

IntegrationStatusModel::IntegrationStatusModel(QObject *parent) : QObject(parent) {}

void IntegrationStatusModel::acceptSnapshot(const IntegrationStatusSnapshot &snapshot) {
    view_ = snapshot;
    emit changed();
}

std::optional<IntegrationStatusSnapshot> IntegrationStatusModel::view() const { return view_; }

} // namespace subathon::desktop
