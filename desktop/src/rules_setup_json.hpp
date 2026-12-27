// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "guided_setup_json.hpp"
#include "subathon/desktop/negotiate_client.hpp"

#include <QJsonObject>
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
    QJsonObject wire; // as read, which only a change of the rule sends back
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

// What the server says the rules do with a number of Bits (§5). A place is an index into the rules.
struct Effect { // of one change
    bool time = false, limited = false;
    qint64 requested = 0, applied = 0;
};
struct Decision {
    QString nameId;
    int blocker = -1;
    QList<Effect> effects;
};
// Why the server would not save a change (§6.3), and where.
struct Refusal {
    QString nameId;
    int rule = -1;  // an index into the rules, or -1 for all of them
    int action = 0; // of this rule, from 1, or 0
};
struct Trial {
    QString revision;               // of the saved rules, for a change
    QString configuration, version; // what its save must give the settings and the rule
    std::optional<Refusal> refusal; // of a change, and then nothing else
    QString reason;                 // why there are no figures, a catalog ID
    std::optional<guided::Trial> totals;
    std::optional<QList<Decision>> decisions; // one for each rule, unless none were selected
    QList<QList<int>> ties;
};

// The whole outcome of a trial of `bits` with `rules`, or the catalog ID that says why there is
// none: "rules.changed" if it belongs to other settings.
struct Attempt {
    std::optional<Trial> trial;
    QString problem;
};
Attempt tryOut(const HttpReply &reply, const Rules &rules, const QString &bits);

// `rule` with these changes instead of its own. One without a target leaves it to the server
// (§6.1).
Rule withChanges(Rule rule, const QList<Change> &changes);
// What a person types as the time or the points of a change, as the server spells it, or the
// catalog ID of what is wrong with it.
struct Amount {
    QString fixed, problem;
};
Amount typedAmount(bool time, const QString &text);

// The request that tries `rules` with the one at `place` switched on or off, or with `amended` in
// its place (§6.1), or the catalog ID that says why it cannot be sent. `authorization` and `host`
// only count for its size.
struct Request {
    QByteArray body;
    QString problem;
};
Request switchRequest(const Rules &rules, int place, const QString &bits,
                      const QByteArray &authorization, const QByteArray &host = {},
                      const std::optional<Rule> &amended = {});
// The same as tryOut for the answer to it.
Attempt trySwitched(const HttpReply &reply, const Rules &rules, int place, const QString &bits,
                    const std::optional<Rule> &amended = {});

// The request that saves the change of which `accepted` is the trial (§7.1), as switchRequest.
Request saveRequest(const Rules &rules, int place, const Trial &accepted, const QString &operation,
                    const QByteArray &authorization, const QByteArray &host = {},
                    const std::optional<Rule> &amended = {});
// What the answer to it says: why the server did not save it as the trial, or only a catalog ID,
// which is "time.saved" for nothing but the whole answer that this trial lets expect.
Attempt trySaved(const HttpReply &reply, const Rules &rules, int place, const Trial &accepted,
                 const std::optional<Rule> &amended = {});

// As the model gives it.
QVariantMap display(const Trial &trial, const QLocale &locale);

// nameId, amount and unitId. A whole number that fits 64 bits is a time or points and needs no
// unit; every other spelling stays exactly as it is and has one.
QVariantMap display(const Change &change, const QLocale &locale);
QString amountText(const Change &change, const QLocale &locale); // with its unit

// For each line path, person and parts, each with one of id, text (the owner's own) or value.
QVariantList display(const QList<Line> &condition, const QLocale &locale);

} // namespace subathon::desktop::rules_json
