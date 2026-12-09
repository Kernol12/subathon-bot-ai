// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/milestone_action_queue_model.hpp"

namespace subathon::desktop {

MilestoneActionQueueModel::MilestoneActionQueueModel(QObject *parent) : QObject(parent) {}

void MilestoneActionQueueModel::acceptSnapshot(const MilestoneTimelineSnapshot &sample) {
    if (view_ == sample)
        return;
    view_ = sample;
    emit changed();
}

std::optional<MilestoneTimelineSnapshot> MilestoneActionQueueModel::view() const { return view_; }

} // namespace subathon::desktop
