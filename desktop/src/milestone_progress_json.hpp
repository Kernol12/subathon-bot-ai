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

// The settings (http-api-setup-milestones-v1), whole or not at all.
struct Saved {
    QString configuration, revision, track; // only compared
    bool editable = false;
    QStringList refs = {}, targets = {}, names = {};
    bool operator==(const Saved &) const = default;
};
std::optional<Saved> decodeSaved(const HttpReply &reply, const QLocale &locale);

} // namespace subathon::desktop::milestone_json
