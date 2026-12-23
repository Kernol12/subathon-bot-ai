// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rate_status_model.hpp"

namespace subathon::desktop {

RateStatusModel::RateStatusModel(QObject *parent) : QObject(parent) {}

void RateStatusModel::acceptSnapshot(const RateStatusSnapshot &snapshot) {
    view_ = snapshot;
    emit changed();
}

std::optional<RateStatusSnapshot> RateStatusModel::view() const { return view_; }

} // namespace subathon::desktop
