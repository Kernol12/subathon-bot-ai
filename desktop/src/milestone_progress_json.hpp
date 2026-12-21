// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/milestone_view_model.hpp"

#include <QLocale>

namespace subathon::desktop::milestone_json {

// One complete reply or no display. Inert for the tests commit.
inline std::optional<MilestoneDisplay> decode(const HttpReply &, const QLocale &) {
    return std::nullopt;
}

} // namespace subathon::desktop::milestone_json
