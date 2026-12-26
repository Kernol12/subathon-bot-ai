// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/negotiate_client.hpp"

#include <QLocale>
#include <QVariantMap>

namespace subathon::desktop::rules_json {

// What a rule adds or takes away, as the server spells it.
struct Change {
    QString ref, version, unit, target, fixed;
    bool operator==(const Change &) const = default;
};

struct Rule {
    QString ref, version, name, description, priority;
    bool enabled = false;
    int group = 0;       // numbered from 1 by the first rule of each, 0 for none
    QList<int> excludes; // indices into the rules
    QList<Change> changes;
    bool operator==(const Rule &) const = default;
};

struct Rules {
    QString configuration; // only compared
    QList<Rule> definitions;
    bool operator==(const Rules &) const = default;
};

// All rules of a reply, or the catalog ID that says why there are none. Never a part of them. What
// makes a rule apply is not looked into.
struct Reading {
    std::optional<Rules> rules;
    QString problem;
};
Reading decode(const HttpReply &reply);

// nameId, amount and unitId. A whole number that fits 64 bits is a time or points and needs no
// unit; every other spelling stays exactly as it is and has one.
QVariantMap display(const Change &change, const QLocale &locale);

} // namespace subathon::desktop::rules_json
