// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/milestone_track_model.hpp"

namespace subathon::desktop {

MilestoneTrackModel::MilestoneTrackModel(QObject *parent) : QObject(parent) {}

// Keep the whole server observation, including the supplied progress strings.
void MilestoneTrackModel::acceptSnapshot(const MilestoneTrackSnapshot &sample) {
    if (view_ == sample)
        return;
    view_ = sample;
    emit changed();
}

std::optional<MilestoneTrackSnapshot> MilestoneTrackModel::view() const { return view_; }

} // namespace subathon::desktop
