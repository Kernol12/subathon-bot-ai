// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "guided_setup_json.hpp"
#include "subathon/desktop/negotiate_client.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QTimeZone>
#include <QVariantMap>

namespace subathon::desktop::rules_json {

struct Change { // as the server spells it
    QString ref, version, unit, target, fixed;
    bool operator==(const Change &) const = default;
};

// A piece of a line: a word of this program by its catalog ID, or what the server says.
struct Part {
    enum Kind { Word, Text, Plain, Time, Points, Money } kind;
    QString value;
    bool operator==(const Part &) const = default;
};
struct Line {     // of a condition, read from its root
    QString path; // the place among groups, "1.2.1", or empty for a comparison alone
    QList<Part> parts;
    bool person = false; // a comparison, then three names each with its text
    QString fact = {};   // the field or the state compared, as the server spells it, or "actor"
    // "all", "any" or "not" if it is no comparison, and its index in the condition as sent.
    QString group = {};
    int node = 0;
    bool operator==(const Line &) const = default;
};
struct Trigger {
    QString kind, nameId; // as the server spells it, and its name in the catalog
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
// What an answer without settings says, a catalog ID. Without the server's own code it says
// nothing, except for a 403, which comes without its body.
QString refusal(const HttpReply &reply);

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
    int rule = -1;   // an index into the changed rules, or -1 for all of them
    int action = 0;  // of this rule, from 1, or 0
    int trigger = 0; // as the action
    // Of a condition, which is the one for all events or that of the trigger: the path of its line
    // and the name of what is wrong there.
    bool common = false;
    QString path, entryId;
    // The rule that `rule` may not exclude any more, unless -1: by its index in the changed rules,
    // or in the saved ones if it was removed.
    int target = -1;
    QString targetName;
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
// `rule` with these triggers instead of its own, as the server spells them.
Rule withTriggers(Rule rule, const QJsonArray &triggers);
// A kind of trigger that this server receives, and the catalog's name of the first field of a
// condition that its events do not have, if there is one.
struct Choice {
    QString kind, nameId, fieldId;
};
// All that `trigger` could be instead, or what a new one can be. None if its own kind is not
// received.
QList<Choice> choices(const Trigger &trigger = {});
// One way to arrange a branch of a condition, a comparison or a group with all below it: "wrap_all"
// or "wrap_not", "use_all" or "use_any" instead of the other, "ungroup", "remove_not", "move_up",
// "move_down", or "into/" with the node of the group that gets it at its end, whose place and name
// follow. `to` is the new place, or the first and the last one of a group that is gone.
struct Arrangement {
    QString word, path = {}, kindId = {}, to = {};
    bool operator==(const Arrangement &) const = default;
};
// One condition that is added, changed, removed or arranged.
struct Condition {
    int tree, node; // the trigger or -1 for all events, and the index there or -1 if it is empty
    bool add;       // beside or below that one, or else instead of it
    QString path;   // that it has or gets, "1" for one alone
    // As the server spells them, "actor" for a person, a number or a text as typed. None for a
    // removal. The value of an arrival is empty while its inputs are wrong.
    QString field = {}, op = {}, value = {};
    // Only for a removal: the condition as it was, below each group that would be empty without it.
    // Or for an arrangement the line of the branch.
    QList<Line> gone = {};
    bool empty = false; // the empty text was chosen, and is not only what is typed so far
    // What two inputs hold: the parts of a person or a tip as the server names them, or the "date"
    // and the "clock" of an arrival in `zone`. One that was never entered is not there, and what is
    // wrong with an edited one of an arrival or a tip is in `problems`.
    QMap<QString, QString> parts = {}, problems = {};
    QTimeZone zone = QTimeZone::UTC;
    bool arranges = false; // in one of these ways, the chosen one or -1
    QList<Arrangement> ways = {};
    int way = -1;
    QString limitId = {}; // why another way is not there, a catalog ID
    bool isFinal() const { return arranges ? way >= 0 : !gone.isEmpty(); }
    bool operator==(const Condition &) const = default;
};
// What can begin at this place of `rule`, with all that a changed condition has.
std::optional<Condition> conditionAt(const Rule &rule, int tree, int node, bool add,
                                     const QTimeZone &zone = QTimeZone::UTC);
// All ways to arrange what is there, of any kind, where a field is offered.
std::optional<Condition> arrangementAt(const Rule &rule, int tree, int node);
// The removal of the condition there, whatever it compares, but not of a group.
std::optional<Condition> removalAt(const Rule &rule, int tree, int node);
// It with another "field", which clears the rest, "comparison", "value", an input of `parts`, or
// with the "empty" text, "true", or in one of its ways to "arrange" it. Nothing if it cannot have
// that or has it already. An amount is typed as in `locale`, and a new one starts with this
// currency.
std::optional<Condition> edited(const Rule &rule, Condition condition, const QString &entry,
                                const QString &value, const QLocale &locale,
                                const QString &currency);
// What is wrong with a text that is not empty, a catalog ID.
QString textProblem(const QString &text);
// `rule` with it, or without what goes. Nothing while it is not complete or wrong, or leaves the
// rule as it is.
std::optional<Rule> withCondition(Rule rule, const Condition &condition);
// `word` with the first number from 1 that is not `taken`, as the server spells a reference.
QString freeReference(const QByteArray &word, const QStringList &taken);
// The first reference of "action/1", "action/2" and so on that no action of `rule` has.
QString newAction(const Rule &rule);
// What a person types as the time or the points of a change, as the server spells it, or the
// catalog ID of what is wrong with it.
struct Amount {
    QString fixed, problem;
};
Amount typedAmount(bool time, const QString &text);

// Whether this is a priority as the server spells it.
bool isPriority(const QString &text);

// One change of the rules (§6.1). An index alone switches the rule there on or off.
struct Edit {
    enum Kind { Switch, Replace, New, Move, Remove } kind = Switch;
    int index;                     // of the saved rule, or the one that a new rule gets
    int to = -1;                   // the index that a moved rule gets
    std::optional<Rule> rule = {}; // the new one, or the one that replaces the saved one
    Edit(int at) : index(at) {}
    Edit(Kind what, int at, int target = -1, std::optional<Rule> made = {})
        : kind(what), index(at), to(target), rule(std::move(made)) {}
    bool operator==(const Edit &) const = default;
};
// A rule for Edit::New, off and with the first free reference of "rule/1", "rule/2" and so on: a
// copy of the one at `source`, or without one a rule that matches every cheer and does nothing.
Rule addedRule(const Rules &rules, int source = -1);
// The first free reference of a group of "group/1", "group/2" and so on.
QString newGroup(const Rules &rules);
// The rules with this change, and their groups and exclusions as the wire of each says. An excluded
// rule that is no longer there has the index -1.
Rules proposed(Rules rules, const Edit &edit);

// The request that tries `rules` with this change, `live` for the running event, or the catalog ID
// that says why it cannot be sent. `authorization` and `host` only count for its size.
struct Request {
    QByteArray body;
    QString problem;
};
// `request` for this path, unless it is empty or the server would not read all of it.
Request sized(const QJsonObject &request, QByteArrayView path, const QByteArray &authorization,
              const QByteArray &host);
Request switchRequest(const Rules &rules, const Edit &edit, const QString &bits,
                      const QByteArray &authorization, const QByteArray &host = {},
                      bool live = false);
// The same as tryOut for the answer to it.
Attempt trySwitched(const HttpReply &reply, const Rules &rules, const Edit &edit,
                    const QString &bits);

// The request that saves the change of which `accepted` is the trial (§7.1), as switchRequest.
Request saveRequest(const Rules &rules, const Edit &edit, const Trial &accepted,
                    const QString &operation, const QByteArray &authorization,
                    const QByteArray &host = {}, bool live = false);
// What the answer to it says: why the server did not save it as the trial, or only a catalog ID,
// which is "time.saved" for nothing but the whole answer that this trial lets expect.
Attempt trySaved(const HttpReply &reply, const Rules &rules, const Edit &edit,
                 const Trial &accepted);

// As the model gives it.
QVariantMap display(const Trial &trial, const QLocale &locale);

// nameId, amount and unitId. A whole number that fits 64 bits is a time or points and needs no
// unit; every other spelling stays exactly as it is and has one.
QVariantMap display(const Change &change, const QLocale &locale);
QString amountText(const Change &change, const QLocale &locale); // with its unit

// All conditions of `rule` and what is entered, as RulesSetupModel::draft has them.
QVariantMap display(const Rule &rule, const std::optional<Condition> &condition, bool done,
                    const QLocale &locale, const std::optional<QLocale> &format);

// For each line path, person and parts, each with one of id, text (the owner's own) or value.
// What is only read follows `format` instead, if one is chosen. Money only then has another sign.
QVariantList display(const QList<Line> &condition, const QLocale &locale,
                     const std::optional<QLocale> &format);

} // namespace subathon::desktop::rules_json
