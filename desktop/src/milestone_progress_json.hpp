// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/milestone_view_model.hpp"

#include <QLocale>

namespace subathon::desktop::milestone_json {

QString signedPoints(qint64 value, const QLocale &locale);

// Validate an entire committed observation before supplying any display fields. With `details` it
// is the answer of that route, whose entries also have a name and a time.
std::optional<MilestoneDisplay> decode(const HttpReply &reply, const QLocale &locale,
                                       bool details = false);

} // namespace subathon::desktop::milestone_json
