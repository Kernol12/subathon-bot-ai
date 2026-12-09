// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/milestone_action_queue_model.hpp"

namespace subathon::desktop {

MilestoneActionQueueModel::MilestoneActionQueueModel(QObject *parent) : QObject(parent) {}

void MilestoneActionQueueModel::acceptSnapshot(const MilestoneTimelineSnapshot &) {}

std::optional<MilestoneTimelineSnapshot> MilestoneActionQueueModel::view() const {
    return std::nullopt;
}

} // namespace subathon::desktop
