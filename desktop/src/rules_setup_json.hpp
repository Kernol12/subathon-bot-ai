// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/negotiate_client.hpp"

#include <QLocale>
#include <QVariantMap>

namespace subathon::desktop::rules_json {

struct Change { // as the server spells it
    QString ref, version, unit, target, fixed;
    bool operator==(const Change &) const = default;
};

// A piece of a line: a word of this program by its catalog ID, or what the server says.
struct Part {
    enum Kind { Word, Text, Plain, Time, Points } kind;
    QString value;
    bool operator==(const Part &) const = default;
};
struct Line {     // of a condition, read from its root
    QString path; // the place among groups, "1.2.1", or empty for a comparison alone
    QList<Part> parts;
    bool person = false; // a comparison, then three names each with its text
    bool operator==(const Line &) const = default;
};
struct Trigger {
    QString nameId;
    QList<Line> condition;
    bool operator==(const Trigger &) const = default;
};

struct Rule {
    QString ref, version, name, description, priority;
    bool enabled = false;
    int group = 0;       // numbered from 1 by the first rule of each, 0 for none
    QList<int> excludes; // indices into the rules
    QList<Line> common;
    QList<Trigger> triggers;
    QList<Change> changes;
    bool operator==(const Rule &) const = default;
};

struct Rules {
    QString configuration; // only compared
    QList<Rule> definitions;
    bool operator==(const Rules &) const = default;
};

// All rules of a reply with their conditions, or the catalog ID that says why there are none. Never
// a part of them. Whether a condition makes sense for its event is left to the server.
struct Reading {
    std::optional<Rules> rules;
    QString problem;
};
Reading decode(const HttpReply &reply);

// nameId, amount and unitId. A whole number that fits 64 bits is a time or points and needs no
// unit; every other spelling stays exactly as it is and has one.
QVariantMap display(const Change &change, const QLocale &locale);

// For each line path, person and parts, each with one of id, text (the owner's own) or value.
QVariantList display(const QList<Line> &condition, const QLocale &locale);

} // namespace subathon::desktop::rules_json
