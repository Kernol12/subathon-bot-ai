// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/milestone_view_model.hpp"

#include <QLocale>

namespace subathon::desktop::milestone_json {

QString signedPoints(qint64 value, const QLocale &locale);

// Validate an entire committed observation before supplying any display fields. With `details` it
// is the answer of that route, whose entries also have a name and a time.
std::optional<MilestoneDisplay> decode(const HttpReply &reply, const QLocale &locale,
                                       bool details = false, MilestoneSample *sample = nullptr);
// Writes the points of its display in this format.
void write(MilestoneSample &sample, const QLocale &locale);

// The settings (http-api-setup-milestones-v1), whole or not at all.
struct Saved {
    QString configuration, revision, track; // only compared
    bool editable = false;
    QStringList refs = {}, targets = {}, names = {}, micro = {}; // the last as the server spells it
    bool operator==(const Saved &) const = default;
};
std::optional<Saved> decodeSaved(const HttpReply &reply, const QLocale &locale);
bool isName(const QString &name); // as the server allows it

// What the answer to a save of a change of `base` proves: that these settings are in force, by
// configuration and revision, or why nothing was stored, a catalog ID, and at which member. If it
// proves nothing, all are empty.
struct Outcome {
    QString configuration = {}, revision = {}, problem = {}, place = {};
};
Outcome decodeOutcome(const HttpReply &reply, const Saved &base, bool removes);

} // namespace subathon::desktop::milestone_json
