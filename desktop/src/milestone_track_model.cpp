// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/milestone_track_model.hpp"

namespace subathon::desktop {

MilestoneTrackModel::MilestoneTrackModel(QObject *parent) : QObject(parent) {}

void MilestoneTrackModel::acceptSnapshot(const MilestoneTrackSnapshot &) {}

std::optional<MilestoneTrackSnapshot> MilestoneTrackModel::view() const { return std::nullopt; }

} // namespace subathon::desktop
