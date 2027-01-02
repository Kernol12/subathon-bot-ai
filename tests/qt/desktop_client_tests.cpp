// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001A (#1154): desktop client models under Qt Test, against the in-process fake server.
// The handshake is simulated only; no live connection is made or claimed.
//
// Oracles: docs/contracts/http-api-v1.md §1, §3, §4, §6, §7 (A01-A09) and the reference-http-v1
// §1-§2 rules it imports; the committed examples in schemas/http/api-v1/examples/; the #410
// design-note classification table (only a valid negotiated 200 is Connected); specification
// §12; the committed catalog localization/messages.json. Never the implementation.
//
// clang-format off
// Examples table: one test row each; every classify row is one call with one input.
// Row                    Input                                  Expected
// request/*              required [] or [example.unregistered.  one POST to exactly /api/v1/negotiate,
//                        v1]                                    body == negotiate-minimum.json or
//                                                               negotiate-unknown-capability.json
// connected-empty        200 negotiated-empty.json (A01)        Connected, caps []
// connected-unknown-cap  200 negotiated-unknown-capability.json Connected, caps [] (unknown ignored)
//                        (A07)
// connected-registered   200 [api.timer-editorial.v1] (§6)      Connected, that capability
// connected-header-case  header name content-type               Connected (names case-insensitive)
// connected-64-capabilities 64 unique ids (bound 0..64, §3)       Connected, only the known one kept
// connected-escaped-version "api\u002ev1" (reference §2 escapes) Connected
// incompatible-version   409 failure-incompatible-version.json  Incompatible/NoMutualVersion,
//                        + upgrade header (A03, A05, A06)       code incompatible_version
// unsupported-capability 422 failure-unsupported-capability.    Incompatible/RequiredCapability-
//                        json + upgrade header (A04)            Missing, code unsupported_capability
// not-found              404 failure-not-found.json (A08)       Incompatible/RouteNotServed
// status-*               400 403 405 (A09) 406 413 415 431 500; Incompatible/UnrecognizedResponse
//                        204 206 302 304                        (only 404 is RouteNotServed)
// 409-upgrade-name-lower-case  x-subathon-upgrade              Incompatible/NoMutualVersion
// 409-* / 422-*          no upgrade header; near-miss header    Incompatible/UnrecognizedResponse
//                        name or value; conflict; wrong code
// malformed-200/*        one defect: version token near-miss,   Incompatible/UnrecognizedResponse
//                        null, missing/extra/duplicate member,
//                        capability shape or identifier, 65
//                        entries, not JSON, trailing data, BOM,
//                        failure body, media type, media type
//                        with a parameter
// unavailable            503 failure-unavailable.json           Offline, code unavailable
// transport-failure      no response                            Offline
// 503-outcome-unknown,   503 with another or no body            Incompatible/UnrecognizedResponse
// 503-empty-body
// model*                 ConnectionModel transitions            as connection_model.hpp states
// modelAutoRetry*        RetryPolicy {1000 ms, 2} and           Offline; at the interval Reconnecting;
//                        {250 ms, 3}, FakeClock                 exactly maxAttempts POSTs, then
//                                                               Offline; success resets the count
// modelRefusesUnbounded  maxAttempts <= 0 or interval <= 0      std::invalid_argument, no POST
// modelFailClosedPerState one invalid 200 from each state       Offline or Incompatible
// defaultRetryPolicy     default_retry_policy()                 {2000 ms, 15} (owner answer Z)
// qtimerClock*           QTimerClock, 50 ms, real event loop    fires once; a later call replaces;
//                                                               cancel prevents firing
// modelQTimerClockRetry  {50 ms, 1}, QTimerClock, no response   Offline, Reconnecting at the POST,
//                                                               one more POST, Offline, no more
// appearance-*           choice x system light/dark             default System; System follows the
//                                                               system; changes apply immediately
// language-*             detected/saved/explicit language       saved wins, else detected, else en;
//                                                               live Connected/Verbunden and
//                                                               Disconnected/Nicht verbunden
// L1-L6 (#501)           preferences file x choice              only an explicit choice is saved
// S7-S8 (#2045)          preferences file x failed save         a failure is told, and only then
//
// Readings. Note §2 gives a bounded retry count and an injected clock but no values; the tests
// pass synthetic policies.
// 1. The "bounded retry count" belongs to the row "Offline, then Reconnecting with bounded
//    retries": it covers automatic reconnects only. An explicit retry() is one request per user
//    action, does not count toward it, and after exhaustion starts a fresh cycle (1154.3).
// 2. A non-positive interval is refused: it would collapse bounded retries into a burst (1154.3).
// 3. Fixed interval per attempt, no backoff; any backoff is a design-note change (1154.2).
// 4. retry() from Offline cancels the pending automatic attempt, as connection_model.hpp states.
// Open, deferred to #412: retry() while an automatic attempt is in flight (two POSTs at once).
// 5. QTimerClock rows wait with QTRY_* up to kGenerousMs and check "did not fire" only after
//    kQuietMs (10 intervals); no row depends on scheduler jitter (1154.6).
// clang-format on
#include "../../desktop/src/rules_setup_json.hpp"
#include "desktop_client_fake_server.hpp"
#include "desktop_guided_setup_fixture.hpp"
#include "desktop_milestone_view_fixture.hpp"
#include "desktop_overlay_links_fixture.hpp"
#include "desktop_rules_setup_fixture.hpp"
#include "desktop_sign_out_fixture.hpp"
#include "desktop_time_setup_fixture.hpp"

#include "subathon/desktop/appearance_model.hpp"
#include "subathon/desktop/connection_model.hpp"
#include "subathon/desktop/language_model.hpp"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMetaProperty>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <stdexcept>

using namespace subathon::desktop;
using namespace subathon::desktop::test;
using Appearance = AppearanceModel::Appearance;

namespace {

constexpr int kNoReason = -1;
constexpr int kTransportFailure = 0; // status column value for "no response"
const QByteArray kUpgrade = "X-Subathon-Upgrade: compatible-client-or-server";
const QString kUnchecked = QStringLiteral("*");

int asInt(ConnectionState state) { return static_cast<int>(state); }
int asInt(IncompatibleReason reason) { return static_cast<int>(reason); }

// A 200 negotiate body with one defect; `members` is the inside of the JSON object.
QByteArray object200(const char *members) { return QByteArray("{") + members + "}"; }

// A 200 listing `count` unique valid identifiers; the last one is api.timer-editorial.v1.
QByteArray capabilities200(int count) {
    QByteArray list;
    for (int i = 1; i < count; ++i)
        list += "\"example.cap" + QByteArray::number(i) + ".v1\",";
    return R"({"selected_version":"api.v1","capabilities":[)" + list +
           "\"api.timer-editorial.v1\"]}";
}

std::chrono::milliseconds ms(int value) { return std::chrono::milliseconds(value); }
RetryPolicy policy(int intervalMs, int attempts) { return {ms(intervalMs), attempts}; }

// Two synthetic policies, so a hard-coded interval or attempt count fails one of them.
void addPolicyRows() {
    QTest::addColumn<int>("intervalMs");
    QTest::addColumn<int>("attempts");
    QTest::newRow("policy-1000ms-2") << 1000 << 2;
    QTest::newRow("policy-250ms-3") << 250 << 3;
    QTest::newRow("policy-1ms-1") << 1 << 1; // the smallest accepted policy
}

QList<ConnectionState> recorded(const QSignalSpy &spy) {
    QList<ConnectionState> states;
    for (const QList<QVariant> &args : spy)
        states.append(args.at(0).value<ConnectionState>());
    return states;
}

constexpr int kTimerMs = 50;      // QTimerClock rows: a short synthetic interval
constexpr int kQuietMs = 500;     // "did not fire" waits 10 intervals
constexpr int kGenerousMs = 5000; // upper bound for "fired"

const QByteArray kNearMissVersion = R"({"selected_version":"reference.v1","capabilities":[]})";

bool seedFile(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}

QByteArray fileBytes(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

// Inspect the bytes while the model is alive, independently of Qt's settings cache.
QByteArray savedValue(const QByteArray &bytes, const QByteArray &key) {
    for (const auto &line : bytes.split('\n')) {
        const auto parts = line.split('=');
        if (parts.size() == 2 && parts.first().trimmed() == key)
            return parts.last().trimmed();
    }
    return {};
}

// #501: the language, the appearance and the other key that the file holds now.
QByteArrayList savedKeys(const QString &path) {
    const auto bytes = fileBytes(path);
    return {savedValue(bytes, "language"), savedValue(bytes, "appearance"),
            savedValue(bytes, "other")};
}

// #501, F1-F4: a preferences file with the format of numbers and dates beside the other keys, and
// what TimeRig::at says for the contract's example "G end" with the hard end in these words.
QByteArray formatSeed(const QByteArray &language, const QByteArray &format) {
    return "[General]\nlanguage=" + language + "\nformatLocale=" + format +
           "\nappearance=dark\nother=keep\n";
}
QString timeEndAs(const QString &moment) {
    return "offered | 1:00 | 2027-03-15 | 19:00 | " + moment + " | true | 0:02 | false | true";
}

// #501, M1-M6: chooses a format by its name, as the window does. Says whether a property of the
// model that tells of changes has it now.
bool chooseFormat(LanguageModel &language, const QString &name) {
    const auto *meta = language.metaObject();
    const auto choice = meta->property(meta->indexOfProperty("formatChoice"));
    return language.setProperty("formatChoice", name) && choice.hasNotifySignal() &&
           choice.read(&language) == name;
}

// #1762: a first read on its way, and what TimeRig::at says for the contract's examples G and N.
const QString kTimeOpen = "in, 1, offered | time.loading";
const QString kTimeG = "offered | 1:00 | true | 0:02 | false | true";
const QString kTimeN = "offered | 0:00:01 | 0:00:01.500 | true | 0:00:07 | true | true";
// #1763: the same for D and for G after the first Start, the limits of D as typed over G, and the
// members of the save of them.
const QString kTimeD = "offered | 0:00:01 | 0:00:01.500 | true | 0:02 | false | true";
const QString kTimeLocked = "offered | 1:00 | true | 0:02 | false | false";
const QString kTyped = "[0:00:01][0:00:01.500]";
const QString kSaveD = "1000 1500 null grace 120000 fresh 0";

// #1784: all that a reply of the rules says, one line for each rule, or why it says nothing.
QStringList rulesIn(const HttpReply &reply) {
    const auto read = rules_json::decode(reply);
    if (!read.rules)
        return {"none: " + read.problem};
    QStringList said{read.rules->configuration + read.problem};
    for (const auto &rule : read.rules->definitions) {
        QStringList excludes,
            parts{rule.ref + '@' + rule.version, rule.name,     rule.description,
                  rule.enabled ? "on" : "off",   rule.priority, QString::number(rule.group)};
        for (const int index : rule.excludes)
            excludes << '#' + QString::number(index + 1);
        parts << excludes.join(' ');
        for (const auto &c : rule.changes)
            parts << QStringList{c.ref + '@' + c.version, c.unit, c.target, c.fixed}.join(' ');
        said << parts.join(" | ");
    }
    return said;
}
const QString kConfiguration =
    "7365727665722d66696c652f322f32616665323333393838316633653830303031323337383066333232313738646"
    "566316433393063356165363765363537306637643832346530616462633135";
const QStringList kRulesG{
    kConfiguration, "737562@31 | Subscription or cheer | One minute per qualifying event | on | 0 "
                    "| 0 |  | 616464@31 milliseconds 6d61696e 60000"};
// Signed in with the offer and no read, then one read as soon as the page is entered.
const QString kRulesOpen = "in, 0, offered / 1, offered | time.loading";
const QString kShownG = "offered | [Subscription or cheer]";
const QString kShownPair = "offered | [Alpha] | Beta";

// #1785: when the selected rule applies, line by line: what every event needs, then each event
// after a "*" and what it needs. Text of the owner stands in brackets here, since the quotation
// marks are the window's.
QString whenOf(const RulesSetupModel &model) {
    const auto rule = model.rules().value(model.selected()).toMap();
    if (!rule.contains("common") || !rule.contains("triggers"))
        return "no word about it";
    const auto word = [](const QVariant &id) { return qtTrId(id.toByteArray().constData()); };
    const auto lines = [&word](const QVariant &condition) {
        QStringList said;
        for (const auto &entry : condition.toList()) {
            const auto line = entry.toMap();
            QStringList words{line["path"].toString()};
            for (const auto &part : line["parts"].toList()) {
                const auto map = part.toMap();
                words << (map.contains("id")     ? word(map["id"])
                          : map.contains("text") ? '[' + map["text"].toString() + ']'
                                                 : map["value"].toString());
            }
            words.removeAll("");
            said << words.join(' ');
        }
        return said;
    };
    auto said = lines(rule["common"]);
    for (const auto &entry : rule["triggers"].toList()) {
        const auto trigger = entry.toMap();
        said << "* " + word(trigger["nameId"]) << lines(trigger["condition"]);
    }
    return said.join(" | ");
}

// #418: all that is shown of a trial: the totals, a line for each rule with its changes, and the
// ties.
QStringList trialOf(const QVariantMap &trial, const QStringList &names) {
    const auto word = [](const QVariant &id) { return qtTrId(id.toByteArray().constData()); };
    const auto title = [&names](const QVariant &index) {
        return QString::number(index.toInt() + 1) + ". " + names.value(index.toInt());
    };
    QStringList said;
    if (const auto totals = trial["totals"].toMap(); !totals.isEmpty()) {
        QStringList figures;
        for (const char *key : {"bits", "matched", "change", "after", "score"})
            figures << totals[key].toString();
        said << (figures << word(totals["limited"])).join(' ');
    }
    const auto rules = trial["rules"].toList();
    for (int i = 0; i < rules.size(); ++i) {
        const auto rule = rules[i].toMap();
        QString line = title(i) + ": " + word(rule["nameId"]);
        if (rule["blocker"].toInt() >= 0)
            line += ' ' + title(rule["blocker"]);
        for (const auto &entry : rule["changes"].toList()) {
            const auto change = entry.toMap();
            line += ", " + word(change["nameId"]) + ' ' + change["requested"].toString() + " > " +
                    change["applied"].toString();
            if (change.contains("limitedId"))
                line += ' ' + word(change["limitedId"]);
        }
        said << line;
    }
    if (!trial.isEmpty() && !trial.contains("rules"))
        said << "no selection";
    for (const auto &tie : trial["ties"].toList()) {
        QStringList equal;
        for (const auto &index : tie.toList())
            equal << title(index);
        said << equal.join(" = ");
    }
    return said;
}
// The page, the input, what is said of the trial, and its outcome.
QString tryAt(const RulesRig &r) {
    QStringList names;
    for (const auto &rule : r.model.rules())
        names << rule.toMap()["name"].toString();
    return r.at() + " / " + r.model.bits() + " / " + r.model.trialId() + " / " +
           trialOf(r.model.trial(), names).join(" | ");
}
// Types `bits` and sends them. Says why there is no trial on its way, or nothing.
QString attempt(RulesRig &r, const QString &bits = "100") {
    const auto sent = r.tries;
    r.model.edit(bits);
    if (r.model.bits() != bits)
        return "the input is not there";
    r.model.submit();
    return r.tries == sent + QStringList{bits} && r.tryPending && r.model.trying() &&
                   r.model.trialId() == u"guided.running"
               ? QString()
               : "no trial is out";
}
// The same with G on the page for the first time.
QString firstAttempt(RulesRig &r) {
    return r.begin() != kRulesOpen || r.next(rulesReply("G")) != kShownG ? "no rules" : attempt(r);
}
const QString kOutG = "100 1 +0:01:00 1:01:00 0 No | 1. Subscription or cheer: Selected, Time "
                      "+0:01:00 > +0:01:00 No";
const QString kTriedG = kShownG + " / 100 /  / " + kOutG;

// #1826: the same as tryAt, with the switched rule and what can be done with it, and why the server
// would not save it.
QString draftAt(const DraftRig &r) {
    const auto draft = r.model.draft(), refusal = r.model.trial()["refusal"].toMap();
    auto said = tryAt(r).split(" / ");
    said.insert(1, draft.isEmpty() ? "saved"
                                   : QString::number(draft["index"].toInt() + 1) + ". " +
                                         draft["name"].toString() +
                                         (draft["enabled"].toBool() ? " on" : " off") +
                                         (draft["ready"].toBool()    ? ""
                                          : draft["frozen"].toBool() ? " frozen"
                                                                     : " waiting"));
    if (!refusal.isEmpty())
        said << qtTrId(refusal["nameId"].toByteArray().constData()) +
                    QString(" @%1.%2").arg(refusal["rule"].toInt()).arg(refusal["action"].toInt());
    return said.join(" / ");
}
// Signs in before the first Start with these rules, or G, and switches the first one. Says why it
// cannot, or nothing.
QString staged(DraftRig &r, const HttpReply &rules = rulesReply("G"),
               const HttpReply &time = timeReply("G")) {
    if (r.begin() != kRulesOpen || !r.timeAnswer(time) || !r.rulesAnswer(rules) ||
        !r.model.statusId().isEmpty())
        return "no rules";
    if (!r.model.canSwitch())
        return "no switch";
    r.model.switchRule();
    return r.model.draft()["ready"].toBool() ? QString() : "no draft";
}
// Types 100 Bits and tries the switched rule. Says why nothing is on its way, or nothing. `all`
// and `allTries` were sent by then, of a change and of the rules.
QString sendDraft(DraftRig &r, int all = 1, int allTries = 0) {
    const auto sent = r.drafts.size(), tries = r.tries.size();
    r.model.edit("100");
    r.model.submit();
    return r.drafts.size() == sent + 1 && r.tries.size() == tries && r.drafts.size() == all &&
                   r.tries.size() == allTries && r.draftPending && r.rulesValid &&
                   r.model.trying() && r.model.trialId() == u"guided.running"
               ? QString()
               : "no draft is out";
}
QString firstDraft(DraftRig &r) {
    const auto why = staged(r);
    return why.isEmpty() ? sendDraft(r) : why;
}
const QString kOffG = kShownG + " / 1. Subscription or cheer off", kSavedG = kShownG + " / saved";
const QString kTriedOff = kOffG + " / 100 /  / 100 0 0:00:00 1:00:00 0 No | 1. Subscription or "
                                  "cheer: Off";
// #1827: the same as draftAt, then what is said of the save, or that the draft can be saved.
QString saveAt(const DraftRig &r) {
    return draftAt(r) + " // " + r.model.saveId() + (r.model.canSave() ? "[Save]" : "");
}
// Saves the accepted switch. Says why no save is on its way, or nothing. `all` were sent by then.
QString sendSave(DraftRig &r, int all = 1) {
    if (!r.model.canSave())
        return "nothing to save";
    r.model.save();
    return r.saves.size() == all && r.savePending && r.rulesValid && !r.model.canSave() &&
                   r.model.saveId() == u"time.saving"
               ? QString()
               : "no save is out";
}
QString firstSave(DraftRig &r) {
    const auto why = firstDraft(r);
    if (!why.isEmpty())
        return why;
    return r.draftAnswer(draftReply("G off")) ? sendSave(r) : "no answer";
}

// #1837: as staged(), but opens the amounts of the first rule, or the choice of its first action.
QString opened(DraftRig &r, const QString &rules) {
    if (r.begin() != kRulesOpen || !r.notStarted() || !r.rulesAnswer(rulesReply(rules)) ||
        !r.model.canSwitch())
        return "no rules";
    r.model.editAmounts();
    const auto draft = r.model.draft();
    return draft["ready"].toBool() && draft["enabled"].toBool() && draft.contains("amounts")
               ? QString()
               : "no amounts";
}
// Opens Empty and types its first action, a "time" or "points".
QString firstAction(DraftRig &r, const QString &word, const QString &text) {
    const auto why = opened(r, "Empty");
    r.model.chooseAction(word == u"time");
    r.model.editAmount(0, text);
    return why;
}
// The same, tried with 100 Bits and accepted.
QString firstAccepted(DraftRig &r, const QString &word, const QString &text,
                      const QString &answer) {
    auto why = firstAction(r, word, text);
    if (why.isEmpty())
        why = sendDraft(r);
    return !why.isEmpty() || r.draftAnswer(draftReply(answer)) ? why : "no answer";
}
// Every amount as it is typed, and what is wrong with it.
QString typedAt(const DraftRig &r) {
    QStringList said;
    for (const auto &entry : r.model.draft()["amounts"].toList()) {
        const auto amount = entry.toMap();
        said << amount["nameId"].toString() + ' ' + amount["text"].toString();
        if (const auto problem = amount["problemId"].toString(); !problem.isEmpty())
            said.last() += " ! " + problem;
    }
    return said.join(" | ");
}
// The rule in a request, byte for byte.
QString ruleIn(const QByteArray &body) {
    return QJsonDocument::fromJson(body)["definition"].toString();
}
const QString kAlphaOn = "offered | [Alpha] / 1. Alpha on";
const QString kPairOn = kShownPair + " / 1. Alpha on";
const QString kMilliseconds = "milliseconds", kMicroPoints = "micro_points";
// The first action that Empty gets, as it is sent.
QJsonObject emptyWith(const QString &unit, const QString &fixed) {
    return draftWith(rulesReply("Empty"), {actionOf("616374696f6e2f31", unit, fixed)});
}
// Pair with these amounts instead of its own.
QJsonObject pairWith(const QString &time, const QString &points) {
    return draftWith(rulesReply("Pair"), {actionOf("616464", kMilliseconds, time, "6d61696e"),
                                          actionOf("63", kMicroPoints, points, "70")});
}

// #1723 K8: while a request is out, a second sign-in is accepted; then the request gets a 401.
void denyLate(TimerRig &r, SignOutPeer &peer, TimerTransport::Completion &out, QByteArray &bearer) {
    r.login.bindSignOut(peer);
    r.server.loginReplies = {loginAgain()};
    QVERIFY(out);
    QCOMPARE(r.login.renew(QString(8, 'p')), LoginModel::Renewal::Renewed);
    bearer = bearerAgain();
    std::exchange(out, {})(reply(401, {}));
    QCOMPARE(r.login.state(), LoginModel::State::SignedIn);
    QCOMPARE(peer.signOuts, 0);
}

// #1838: the list or the texts of one rule changed. The same as saveAt, with the outcome by the
// names that the change leads to; about the draft also what it is, its texts and these names.
QString orderAt(const DraftRig &r) {
    const auto draft = r.model.draft(), refusal = r.model.trial()["refusal"].toMap();
    const auto names = draft["names"].toStringList();
    auto said = draftAt(r).split(" / ");
    said[4] = trialOf(r.model.trial(), names).join(" | ");
    if (!draft.isEmpty())
        said[1] = draft["changeId"].toString() + ' ' + said[1];
    if (draft.contains("to"))
        said[1] += " > " + QString::number(draft["to"].toInt() + 1);
    for (const auto &text : draft["texts"].toList())
        said[1] += " [" + text.toMap()["text"].toString() + ']';
    for (int i = 0; i < names.size(); ++i)
        said[1] += QString(" #%1 ").arg(i + 1) + names[i];
    if (refusal.contains("target"))
        said.last() += QString(" > %1. ").arg(refusal["target"].toInt() + 1) +
                       refusal["targetName"].toString();
    return said.join(" / ") + " // " + r.model.saveId() + (r.model.canSave() ? "[Save]" : "");
}
// Begins `what` on the rule at `index`. Says that it cannot, or nothing.
QString begun(DraftRig &r, const QString &what, int index = 0) {
    r.model.select(index);
    r.model.beginChange(what);
    return r.model.draft()["changeId"] == what ? QString() : "no draft";
}
// The same as the first thing after signing in before the first Start with these rules.
QString first(DraftRig &r, const HttpReply &rules, const QString &what, int index = 0) {
    return r.begin() == kRulesOpen && r.notStarted() && r.rulesAnswer(rules) ? begun(r, what, index)
                                                                             : "no rules";
}
// A change of `rules` as it is sent, all but the Bits or what only a save has.
QJsonObject orderOf(const HttpReply &rules, const QString &kind, int index, QJsonObject rule = {}) {
    const auto settings = QJsonDocument::fromJson(rules.body)["configuration_ref"];
    QJsonObject change{
        {"configuration_ref", settings}, {"kind", kind}, {"index", QString::number(index)}};
    if (rule.isEmpty())
        return change;
    QJsonArray actions;
    for (const QJsonValue action : rule["actions"].toArray())
        actions << QJsonObject{{"action_ref", action["action_ref"]}, {"delta", action["delta"]}};
    rule["actions"] = actions;
    rule.remove("version_ref");
    change["definition"] = rule;
    return change;
}
// Such a request with the rule read from its text, if it has one.
QJsonObject orderIn(const QByteArray &body) {
    const auto sent = QJsonDocument::fromJson(body).object();
    return sent.contains("definition") ? draftIn(body) : sent;
}
// Tries `change` as sendDraft does and answers with `body`. Says what went wrong, or nothing.
QString triedAs(DraftRig &r, QJsonObject change, const QByteArray &body, int all = 1,
                int tries = 0) {
    if (const auto why = sendDraft(r, all, tries); !why.isEmpty())
        return why;
    change["bits"] = "100";
    if (orderIn(r.drafts.last()) != change)
        return r.drafts.last();
    return r.draftAnswer(reply(200, body)) ? QString() : "no answer";
}
// Saves what was accepted: the ID, if it is `change` with the rule byte for byte as it was tried.
QString savedOf(DraftRig &r, QJsonObject change, int all = 1) {
    static const QRegularExpression hex(QRegularExpression::anchoredPattern("[0-9a-f]{32}"));
    if (const auto why = sendSave(r, all); !why.isEmpty())
        return why;
    auto sent = orderIn(r.saves.last());
    const auto id = sent.take("operation_id").toString();
    change["expected_revision"] = "0";
    const bool same = sent == change && ruleIn(r.saves.last()) == ruleIn(r.drafts.last());
    return same && hex.match(id).hasMatch() ? id : "another save";
}
// The same, confirmed with `settings` and with `rules` as the answer to the new read. Says how the
// page stands then.
QString stored(DraftRig &r, const QJsonObject &change, const QByteArray &settings,
               const QJsonArray &rules) {
    if (const auto id = savedOf(r, change); id.size() != 32)
        return id;
    const auto body = savedBody(settings);
    if (!r.saveAnswer(reply(200, change["kind"] == "remove" ? unversioned(body) : body)) ||
        orderAt(r) != u"offered | time.loading / saved / 100 /  /  // time.saved")
        return "not confirmed";
    return r.rulesAnswer(rulesOf(settings, rules)) ? orderAt(r) : "no read";
}
const QString kStored = " / saved / 100 /  /  // time.saved";
const QString kRule1 = "72756c652f31", kCat = QChar(0x732B); // "rule/1"
// An inserted rule as a read gives it after its save, and the trial with it alone.
QJsonObject newRule(const QString &name, const QString &ref = kRule1) {
    auto rule = QJsonDocument::fromJson(
                    R"({"description":"","enabled":false,"priority":"0","exclusive_group_ref":null,
                        "excluded_rule_refs":[],"common_condition":[],
                        "triggers":[{"kind":"cheer","condition":[]}],"actions":[]})")
                    .object();
    rule["rule_ref"] = ref;
    rule["name"] = name;
    return stamped(rule);
}
QByteArray idle(const QByteArray &settings, const QByteArray &rules) {
    return acceptedBody(tried(settings, "100", {}, "0 0 3600000 0 false", '[' + rules + ']'));
}
const QByteArray kNewOff = decided("72756c652f31", "disabled");
const QByteArray kMinute = effect("616464", "milliseconds", "60000", "60000");
// O8: a copy of Alpha in Pair, tried with 100 Bits.
const QString kCopied =
    QStringLiteral("offered | [Alpha] | Beta / rules.duplicate 2. Alpha off [Alpha] "
                   "[<b>A</b>\ne\u0301] #1 Alpha #2 Alpha #3 Beta / 100");
// #1944: the rules changed while the event runs. Rows LM1-LM6 are M1-M6 of the brief's table.
const QString kLive = "api.live-rules.v1", kClock = "api.timer-lifecycle.v1";
struct LiveRig : DraftRig {
    SignOutPeer leaving;
    explicit LiveRig(const QStringList &offers = {kTime, kClock, kLive}) : DraftRig(offers) {
        login.bindSignOut(leaving);
        model.bind(connection, login, *this, &time, &guide, &timer);
    }
    // Answers the next read of the timer, which starts at the latest one second later.
    bool clock(const TransportResult &sample) {
        if (!wire.pending)
            wake.advance(ms(1000));
        return wire.read(sample);
    }
    // Negotiates anew with these names, at once.
    void offer(const QStringList &names) {
        server.replies = {negotiatedWith(QStringList{"api.login.v1", kTime, kClock} + names)};
        connection.transportLost();
    }
    // Opens the page while the event runs as in `sample`. Says why there are no rules, or nothing.
    QString open(const HttpReply &sample = active(), const HttpReply &rules = rulesReply("G")) {
        return begin() == kRulesOpen && clock(sample) && rulesAnswer(rules) ? QString()
                                                                            : "no rules";
    }
};
QJsonObject liveOf(QJsonObject change) {
    change["scope"] = "live";
    return change;
}
QJsonObject liveOfG() { return liveOf(draftIn(draftOfG())); }
// Switches the rule of G off and tries that for the running event. Says what went wrong, or
// nothing.
QString liveTry(LiveRig &r, int all = 1, int tries = 0) {
    if (!r.model.canSwitch())
        return "no switch";
    r.model.switchRule();
    if (const auto why = sendDraft(r, all, tries); !why.isEmpty())
        return why;
    return draftIn(r.drafts.last()) == liveOfG() && r.drafts.last().count(R"("scope")") == 1
               ? QString()
               : "another request";
}
QString liveDraft(LiveRig &r) {
    const auto why = r.open();
    return why.isEmpty() ? liveTry(r) : why;
}
// The same accepted from `revision` on, and its save: the ID, or what went wrong.
QString liveSave(LiveRig &r, int all = 1, const QByteArray &revision = "0") {
    const auto body =
        changed(draftReply("G off").body, R"("revision":"0")", R"("revision":")" + revision + '"');
    if (!r.draftAnswer(reply(200, body)))
        return "no answer";
    if (const auto why = sendSave(r, all); !why.isEmpty())
        return why;
    const auto id = ruleSaveId(r.saves.last(), liveOfG(), revision);
    return id.isEmpty() ? "another save" : id;
}
// What is said of a trial or a save that was refused: the code with the place, or the notice.
QString refusedAt(const LiveRig &r, const QString &notice) {
    const auto refusal = r.model.trial()["refusal"].toMap();
    return refusal.isEmpty()
               ? notice
               : refusal["nameId"].toString() +
                     QString(" %1.%2").arg(refusal["rule"].toInt()).arg(refusal["action"].toInt());
}
// The name, the description, the state and the number of changes of the rule at `index`, as the
// list gives them. A field that is not there is "none" or -1.
QVariantList listedAt(const DraftRig &r, int index) {
    const auto rule = r.model.rules().value(index).toMap();
    return {rule.value("name", "none"), rule.value("description", "none"),
            rule.value("enabled", "none"),
            rule.contains("changes") ? int(rule["changes"].toList().size()) : -1};
}

// #1839: the priority, the groups and the exclusions of one rule.
const QString kSelection = "rules.edit_selection";
// What the draft offers: the priority as typed and what is wrong with it, the groups with the
// chosen one in brackets, and the other rules with the excluded ones in brackets.
QString choicesAt(const DraftRig &r) {
    const auto draft = r.model.draft(), priority = draft["priority"].toMap();
    const auto listed = [](const QVariant &entries) {
        QStringList said;
        for (const auto &entry : entries.toList()) {
            const auto one = entry.toMap();
            const auto rule =
                QString::number(one["index"].toInt() + 1) + ". " + one["name"].toString();
            const auto text = one.contains("nameId")  ? one["nameId"].toString()
                              : one.contains("group") ? one["group"].toString() + " · " + rule
                                                      : rule;
            said << (one["on"].toBool() ? '[' + text + ']' : text);
        }
        return said.join(", ");
    };
    const auto problem = priority["problemId"].toString();
    return priority["text"].toString() + (problem.isEmpty() ? "" : " ! " + problem) + " / " +
           listed(draft["groups"]) + " / " + listed(draft["others"]);
}
// The priority, the group and the exclusions of every rule on the page.
QString ranksOf(const RulesRig &r) {
    QStringList said;
    for (const auto &entry : r.model.rules()) {
        const auto rule = entry.toMap();
        QStringList excluded;
        for (const auto &index : rule["excludes"].toList())
            excluded << index.toString();
        said << rule["priority"].toString() + ' ' + rule["group"].toString() + " [" +
                    excluded.join(' ') + ']';
    }
    return said.join(" | ");
}
// Alpha and Beta of T without a group, and with these members.
HttpReply apart(const QString &settings, QList<Member> members = {}) {
    return rulesWithMembers(
        rulesReply("T"), settings,
        QList<Member>{{0, "exclusive_group_ref", {}}, {1, "exclusive_group_ref", {}}} + members);
}
// The rule at `index` with these members, as a request has it.
QJsonObject ruleWith(const HttpReply &rules, int index, QList<Member> members) {
    for (auto &member : members)
        member.index = index;
    return listOf(rulesWithMembers(rules, "00", members))[index].toObject();
}
// Tries this rule at `index` with the outcome `trial`. Says what the page says of it, or what
// went wrong.
QString judged(DraftRig &r, const HttpReply &rules, int index, const QJsonObject &rule,
               const QByteArray &trial, int all = 1, int tries = 0) {
    const auto why =
        triedAs(r, orderOf(rules, "replace", index, rule), acceptedBody(trial), all, tries);
    return why.isEmpty() ? orderAt(r).section(" / ", 2) : why;
}
// Saves it. Says which rules are there then and how they rank.
QString kept(DraftRig &r, const HttpReply &rules, int index, const QJsonObject &rule,
             const QByteArray &settings) {
    auto list = listOf(rules);
    list[index] = stamped(rule);
    const auto said = stored(r, orderOf(rules, "replace", index, rule), settings, list);
    return said.endsWith(kStored) ? said.chopped(kStored.size()) + " / " + ranksOf(r) : said;
}
// What is said of a duel, up to how the other rule is blocked.
const QString kJudged = "100 /  / ", kToSave = " // [Save]";
const QString kMinuteRuns = "Selected, Time +0:01:00 > +0:01:00 No";
const QString kMomentRuns = "Selected, Time +0:00:00.017 > +0:00:00.017 No";
const QString kAlphaWins = kJudged + "100 1 +0:01:00 1:01:00 0 No | 1. Alpha: " + kMinuteRuns;
const QString kBetaWins = kJudged + "100 1 +0:00:00.017 1:00:00.017 0 No | 1. Alpha: ";
const QString kBothRun = kJudged +
                         "100 2 +0:01:00.017 1:01:00.017 0 No | 1. Alpha: " + kMinuteRuns +
                         " | 2. Beta: " + kMomentRuns + kToSave;
const QByteArray kTie = R"([["61","62"]])";
const QString kTied = " | 1. Alpha = 2. Beta";
const QString kRankText = "The excluded rule must rank lower.";
// Every edit and every send, none of which may do anything.
void pushAll(DraftRig &r) {
    r.model.editPriority("7");
    r.model.chooseGroup(0);
    r.model.chooseGroup(1);
    r.model.exclude(0, true);
    r.model.exclude(1, true);
    r.model.edit("99");
    r.model.submit();
    r.model.save();
}

// #1891: the list of the actions of Alpha changed. Rows AL1-AL17 are A1-A17 of the brief's table.
const QString kListTime = "page.time -0.40 ms";
const QString kListPoints = "rules.points 1.20e+03 millionths of a point";
const QString kPairOpen = kListTime + " | " + kListPoints + " / open";
const QString kSoloOpen = "page.time +0:01:00 / open";
const QString kPairSaved = kShownPair + " / saved / 100 /  /  // time.saved / ";
const QString kSoloSaved = "offered | [Alpha] / saved / 100 /  /  // time.saved / ";
const QString kStoredTime = "page.time -0.40 rules.ms";
const QString kStoredPoints = "rules.points 1.20e+03 rules.millionths";
const QByteArray kMinuteAlone = effect("616464", "milliseconds", "60000", "60000");
// Only Alpha with its minute, and that action.
HttpReply solo() { return rulesOf("71", {ruleLike("61", "Alpha")}); }
QJsonObject soloMinute() { return actionOf("616464", kMilliseconds, "60000", "6d61696e"); }
// The amounts, then whether their list can be changed, or how it is: what was done, the old and the
// new number, and that of the only amount to edit. All are from 1, or 0 for none.
QString listAt(const DraftRig &r) {
    const auto list = r.model.draft()["list"].toMap();
    const auto what = list["changeId"].toString();
    return typedAt(r) + (list["open"].toBool() ? " / open" : " / closed") +
           (what.isEmpty() ? QString()
                           : QString(" %1 %2 > %3 [%4]")
                                 .arg(what)
                                 .arg(list["from"].toInt())
                                 .arg(list["to"].toInt())
                                 .arg(list["editable"].toInt() + 1));
}
// Every edit, every send and another subject, none of which may do anything.
void pushList(DraftRig &r) {
    r.model.appendAction(true);
    r.model.switchUnit(0);
    r.model.removeAction(0);
    r.model.moveAction(0, 1);
    for (int i = 0; i < 3; ++i)
        r.model.editAmount(i, "9");
    r.model.editAmounts();
    r.model.switchRule();
    r.model.edit("99");
    r.model.submit();
    r.model.save();
}
// Opens the amounts of Alpha before the first Start. Says why it cannot, or nothing.
QString openedList(DraftRig &r, const HttpReply &rules) {
    if (r.begin() != kRulesOpen || !r.notStarted() || !r.rulesAnswer(rules))
        return "no rules";
    r.model.editAmounts();
    return r.model.draft()["ready"].toBool() ? QString() : "no amounts";
}
// The same after a trial of the saved rules, which says `said` until then.
QString openedTried(DraftRig &r, const HttpReply &rules, const QString &time,
                    const QByteArray &trial, const QString &said) {
    if (r.begin() != kRulesOpen || !r.timeAnswer(timeReply(time)) || !r.rulesAnswer(rules))
        return "no rules";
    if (const auto why = attempt(r); !why.isEmpty())
        return why;
    if (!r.tryAnswer(reply(200, trial)) || tryAt(r).section(" / ", 3) != said)
        return tryAt(r);
    r.model.editAmounts();
    return r.model.draft()["ready"].toBool() && r.model.trial().isEmpty() ? QString()
                                                                          : "the old result";
}
QString openedPair(DraftRig &r) {
    return openedTried(r, rulesPair(), "G", triedBody("Pair"),
                       "100 1 0:00:00 1:00:00 +0.0012 No | 1. Alpha: Selected, Time 0:00:00 > "
                       "0:00:00 No, Points +0.0012 > +0.0012 | 2. Beta: Off");
}
// The change that gives Alpha these actions, all but the Bits or what only a save has.
QJsonObject listOrder(const HttpReply &rules, const QJsonArray &actions) {
    auto alpha = listOf(rules)[0].toObject();
    alpha["actions"] = actions;
    return orderOf(rules, "replace", 0, alpha);
}
// Sends it for a trial, with a target only where one is given, and tries to go on meanwhile. Says
// what went wrong, or nothing.
QString listSent(DraftRig &r, const HttpReply &rules, const QJsonArray &actions, int all = 1,
                 int tries = 0) {
    if (const auto why = sendDraft(r, all, tries); !why.isEmpty())
        return why;
    qsizetype targets = 0;
    for (const QJsonValue action : actions)
        targets += action["delta"].toObject().contains("target_ref");
    auto change = listOrder(rules, actions);
    change["bits"] = "100";
    const auto &body = r.drafts.last();
    if (orderIn(body) != change || ruleIn(body).count("target_ref") != targets)
        return body;
    const auto before = saveAt(r) + listAt(r);
    pushList(r);
    return r.drafts.size() == all && saveAt(r) + listAt(r) == before ? QString() : "it went on";
}
// The same with this answer. Says how the page stands then, and which actions added nothing.
QString listTried(DraftRig &r, const HttpReply &rules, const QJsonArray &actions,
                  const QByteArray &answer, int all = 1, int tries = 0) {
    if (const auto why = listSent(r, rules, actions, all, tries); !why.isEmpty())
        return why;
    if (!r.draftAnswer(reply(200, answer)))
        return "no answer";
    auto said = saveAt(r) + " idle";
    for (const auto &index : r.model.draft()["idle"].toList())
        said += ' ' + index.toString();
    return said;
}
// Saves it as `settings`, which a new read gives with the actions `after`. Says how the page stands
// then, with these actions.
QString listSaved(DraftRig &r, const HttpReply &rules, const QJsonArray &actions,
                  const QByteArray &settings, const QJsonArray &after) {
    if (const auto id = savedOf(r, listOrder(rules, actions)); id.size() != 32)
        return id;
    const auto before = saveAt(r) + listAt(r);
    pushList(r);
    if (saveAt(r) + listAt(r) != before || r.saves.size() != 1)
        return "it went on";
    if (!r.saveAnswer(reply(200, savedBody(settings))) || !r.model.draft().isEmpty() ||
        saveAt(r) != u"offered | time.loading / saved / 100 /  /  // time.saved")
        return "not confirmed";
    if (!r.rulesAnswer(savedActions(rules, settings, after)))
        return "no read";
    QStringList shown;
    for (const auto &entry : r.model.rules()[0].toMap()["changes"].toList()) {
        const auto one = entry.toMap();
        shown << QString("%1 %2 %3")
                     .arg(one["nameId"].toString(), one["amount"].toString(),
                          one["unitId"].toString())
                     .trimmed();
    }
    return saveAt(r) + " / " + shown.join(" | ");
}
// Pair with a third action of 17 ms or of a millionth of a point: how its list stands, what is sent
// or with a target read again, and the trial of the points.
const QString kPairListed = kListTime + " | " + kListPoints + " | ";
const QString kTimeListed =
    kPairListed + "page.time 0:00:00.017 / closed rules.append_time 0 > 3 [3]";
const QString kPointListed =
    kPairListed + "rules.points 0.000001 / closed rules.append_points 0 > 3 [3]";
QJsonArray timeAdded(const QString &target = {}) {
    return {pairTime(), pairPoints(), actionOf(kNewAction, kMilliseconds, "17", target)};
}
QJsonArray pointAdded(const QString &target = {}) {
    return {pairTime(), pairPoints(), actionOf(kNewAction, kMicroPoints, "1", target)};
}
const QByteArray kPointTrial = listTrial(
    "ce", "1 0 3600000 1201 false",
    kTimeRun + ',' + kPointsRun + ',' + effect(kNewAction.toLatin1(), "micro_points", "1", "1"));
// Opens Pair and adds one of them. Says how the list was before and is then.
QString added(DraftRig &r, bool time) {
    if (const auto why = openedList(r, rulesPair()); !why.isEmpty())
        return why;
    const auto before = listAt(r);
    r.model.appendAction(time);
    r.model.editAmount(2, time ? "0:00:00.017" : "0.000001");
    return before + ", " + listAt(r);
}

// #1901: one change of the triggers of Alpha. Rows T1-T17 are those of the brief's table.
const QString kTriggers = "rules.edit_triggers";
const QString kS = "scene.support.kind.subscription", kTier =
                                                          " (rules.subscription_tier rules.equal "
                                                          "1000)";
const QString kC = "rules.cheer (guided.bits rules.at_least 100)";
const QString kSoloDraft = kAlphaOn + " / 100 /  /  // ", kPairDraft = kPairOn + " / 100 /  /  // ";
const QString kHit = kAlphaWins + kToSave;
const QString kMiss =
    kJudged + "100 0 0:00:00 1:00:00 0 No | 1. Alpha: Condition not met" + kToSave;
const QString kPairHit = "100 1 0:00:00 1:00:00 +0.0012 No | 1. Alpha: Selected, Time 0:00:00 > "
                         "0:00:00 No, Points +0.0012 > +0.0012 | 2. Beta: Off";
const QString kSoloKept = " / offered | [Alpha] / 0 0 [] / ";
const QString kAppended = kS + kTier + " | " + kC +
                          " | rules.cheer / closed rules.append_trigger "
                          "0 > 3,  > rules.cheer";
const QString kRemoved = kS + kTier + " / closed rules.remove_trigger 2 > 0, rules.cheer > ";
const QString kSoloWhen = "* Subscription | Subscription tier equal to [1000]";
const QString kCheerWhen = "* Cheer | Bits at least 100";
QByteArray soloMiss(const QByteArray &settings) {
    return tried(settings, "100", {}, "0 0 3600000 0 false",
                 '[' + decided("61", "condition_no_match") + ']');
}
// `rules` as other settings, with these triggers of Alpha, and that rule as a request has it.
HttpReply soloWith(const QJsonArray &triggers) {
    return rulesWithTriggers(solo(), "7332", triggers);
}
QJsonObject triggered(const HttpReply &rules, const QJsonArray &triggers) {
    return ruleWith(rules, 0, {{0, "triggers", triggers}});
}
// Every trigger with its conditions, and a "!" if this server does not receive it, then whether the
// list can be changed, or how it is: what was done, the old and the new number, from 1 or 0 for
// none, and the old and the new kind.
QString triggersAt(const DraftRig &r) {
    const auto draft = r.model.draft(), list = draft["triggers"].toMap();
    for (const char *key : {"open", "changeId", "from", "to", "fromId", "toId", "items", "kinds"})
        if (draft["changeId"] != kTriggers || !list.contains(key))
            return QString("no ") + key;
    QStringList said;
    for (const auto &entry : list["items"].toList()) {
        const auto item = entry.toMap();
        said << item["nameId"].toString() + (item["offered"].toBool() ? "" : "!");
        for (const auto &shown : item["condition"].toList()) {
            const auto line = shown.toMap();
            QStringList words{line["path"].toString()};
            for (const auto &part : line["parts"].toList())
                words << part.toMap().first().toString();
            words.removeAll("");
            said.last() += " (" + words.join(' ') + ')';
        }
    }
    const auto what = list["changeId"].toString();
    return said.join(" | ") + (list["open"].toBool() ? " / open" : " / closed") +
           (what.isEmpty() ? QString()
                           : QString(" %1 %2 > %3, %4 > %5")
                                 .arg(what)
                                 .arg(list["from"].toInt())
                                 .arg(list["to"].toInt())
                                 .arg(list["fromId"].toString(), list["toId"].toString()));
}
// What the trigger at `index` can become, each with the field that prevents it, if one does.
QString choicesOf(const DraftRig &r, int index) {
    QStringList said;
    const auto item = r.model.draft()["triggers"].toMap()["items"].toList().value(index).toMap();
    if (!item.contains("choices"))
        return "no choices";
    for (const auto &entry : item["choices"].toList()) {
        const auto choice = entry.toMap();
        const auto field = choice["fieldId"].toString();
        said << choice["kind"].toString() + (field.isEmpty() ? "" : " ! " + field);
    }
    return said.join(", ");
}
// How many trials of the rules, trials of a change and saves were sent.
QString sentBy(const DraftRig &r) {
    return QString("%1 %2 %3").arg(r.tries.size()).arg(r.drafts.size()).arg(r.saves.size());
}
// Every edit, every send and another change. Says what that did, or nothing.
QString pushed(DraftRig &r) {
    const auto at = [&r] { return saveAt(r) + triggersAt(r) + sentBy(r); };
    const auto before = at();
    r.model.appendTrigger("cheer");
    r.model.changeTrigger(0, "gift_bundle");
    r.model.removeTrigger(0);
    r.model.moveTrigger(0, 1);
    r.model.beginChange(kTriggers);
    r.model.editAmounts();
    r.model.switchRule();
    r.model.edit("99");
    r.model.submit();
    r.model.save();
    return at() == before ? QString() : "it went on: " + at();
}
// Opens Solo and removes the cheer. Says why it cannot, or nothing. The rule is then this one.
QString cheerless(DraftRig &r) {
    const auto why = first(r, solo(), kTriggers);
    r.model.removeTrigger(1);
    return why;
}
QJsonObject onlyTier() { return triggered(solo(), {tierOf("subscription")}); }
// The same draft tried and saved: the ID of the save, or what went wrong.
QString cheerlessSaved(DraftRig &r) {
    const auto said = judged(r, solo(), 0, onlyTier(), soloMiss("dd"));
    return said == kMiss ? savedOf(r, orderOf(solo(), "replace", 0, onlyTier())) : said;
}
// Tries and saves these triggers with the settings of `trial`. Says what the page says of the
// trial, then of the rules once they are read again, and when Alpha applies.
QString completed(DraftRig &r, const HttpReply &rules, const QJsonArray &triggers,
                  const QByteArray &trial, int tries = 0) {
    const auto alpha = triggered(rules, triggers);
    const auto settings = QJsonDocument::fromJson(trial)["configuration_ref"].toString();
    auto said = judged(r, rules, 0, alpha, trial, 1, tries);
    said += " / " + kept(r, rules, 0, alpha, settings.toLatin1());
    return said + " / " + whenOf(r.model);
}

// #1911: one condition of a rule added or changed. Rows FC1-FC18 are those of the brief's table: B
// is Bits at least 100 and D Bits at most 500.
struct EnglishRig : DraftRig {
    using DraftRig::DraftRig;
    LanguageModel language{"en_US", std::nullopt};
};
const QString kConditions = "rules.edit_conditions";
const QString kAdd = "rules.add_condition", kChange = "rules.change_condition";
QJsonObject bitsOf(const QString &op, const QString &value) {
    return leaf("count", "bits", op, value);
}
QJsonArray rangeOf() { return group("all", {bitsOf("at_least", "100"), bitsOf("at_most", "500")}); }
QJsonObject linked(const QString &tag, const QJsonArray &children) { return {{tag, children}}; }
// The triggers of Solo with this condition of its cheer, which is that of `rules` as it is sent.
QJsonArray cheerWith(const QJsonArray &condition) {
    return {tierOf("subscription"), trigger("cheer", condition)};
}
// The first of these that the page would miss, or nothing.
QString missing(const QVariantMap &map, std::initializer_list<const char *> keys) {
    for (const char *key : keys)
        if (!map.contains(key))
            return QString("no ") + key;
    return {};
}
// The conditions of every trigger, those for all events first, each with its place. After it stands
// "*" if it can be changed, "+" if one can be added there and "!" if it can only be read.
QString conditionsAt(const DraftRig &r) {
    const auto draft = r.model.draft(), all = draft["conditions"].toMap();
    if (const auto no = missing(all, {"open", "trees", "form"});
        draft["changeId"] != kConditions || !no.isEmpty())
        return "conditions: " + no;
    QStringList said;
    for (const auto &entry : all["trees"].toList()) {
        const auto tree = entry.toMap();
        if (const auto no = missing(tree, {"nameId", "add", "lines"}); !no.isEmpty())
            return "a tree: " + no;
        said << tree["nameId"].toString() + (tree["add"].toBool() ? " +" : "");
        for (const auto &shown : tree["lines"].toList()) {
            const auto line = shown.toMap();
            if (const auto no =
                    missing(line, {"path", "parts", "node", "add", "change", "readonly"});
                !no.isEmpty())
                return "a line: " + no;
            QStringList words{line["path"].toString()};
            for (const auto &part : line["parts"].toList())
                words << part.toMap().first().toString();
            said.last() += " (" + words.join(' ') + (line["change"].toBool() ? " *" : "") +
                           (line["add"].toBool() ? " +" : "") +
                           (line["readonly"].toBool() ? " !" : "") + ')';
        }
    }
    return said.join(" | ") + (all["open"].toBool() ? " / open" : " / closed");
}
// The form: what is done at which place, then the fields, the comparisons and the values with the
// chosen one in brackets, or the number as typed, and whether it can be tried. A choice without a
// catalog name is a literal one.
QString formAt(const DraftRig &r) {
    const auto form = r.model.draft()["conditions"].toMap()["form"].toMap();
    if (form.isEmpty())
        return "an empty form";
    if (const auto no = missing(form, {"changeId", "tree", "path", "fields", "comparisons",
                                       "values", "text", "problemId", "done"});
        !no.isEmpty())
        return "a form: " + no;
    const auto listed = [&form](const char *key) {
        QStringList said;
        for (const auto &entry : form[key].toList()) {
            const auto one = entry.toMap();
            const auto name = one.contains("nameId") ? one["nameId"].toString()
                                                     : "literal " + one["text"].toString();
            said << (one["on"].toBool() ? '[' + name + ']' : name);
        }
        return said.join(", ");
    };
    const auto problem = form["problemId"].toString();
    return QString("%1 %2:%3 / ")
               .arg(form["changeId"].toString())
               .arg(form["tree"].toInt())
               .arg(form["path"].toString()) +
           listed("fields") + " / " + listed("comparisons") + " / " + listed("values") +
           form["text"].toString() + (problem.isEmpty() ? problem : " ! " + problem) +
           (form["done"].toBool() ? " / done" : " / waiting");
}
// The six comparisons of a number and the two of everything else, with the chosen one.
QString ordersOf(const QString &chosen, int count = 6) {
    QStringList said{"equal", "not_equal", "less", "at_most", "greater", "at_least"};
    for (auto &one : said)
        one = one == chosen ? "[rules." + one + ']' : "rules." + one;
    return said.first(count).join(", ");
}
const QString kPaused = "timer.status.paused";
// The fields for all events, of a cheer, of gifts and of a subscription, then those for all events
// of payments alone and of a payment.
const QString kNamed = "rules.actor_display_name", kActor = "rules.person";
const QString kArrived = "rules.arrival_utc_ms", kTipped = "rules.source_amount";
const QString kSharedFields = kPaused + ", " + kNamed + ", " + kActor;
const QString kCommonFields = kSharedFields + ", " + kArrived;
const QString kCheerFields = "guided.bits, " + kCommonFields;
const QString kGiftFields =
    "rules.gift_count, " + kSharedFields + ", rules.subscription_tier, " + kArrived;
const QString kSubscriptionFields =
    kSharedFields + ", rules.subscription_tier, rules.subscription_classification, " + kArrived;
const QString kPaidFields = kNamed + ", " + kArrived, kPaymentFields = kPaidFields + ", " + kTipped;
// These with one of them chosen.
QString marked(const QString &all, const QString &one) {
    return QString(all).replace(one, '[' + one + ']');
}
const QString kBitsForm = " / " + marked(kCheerFields, "guided.bits") + " / ";
const QString kSoloTrees = "rules.common + | " + kS +
                           " (1 rules.subscription_tier rules.equal 1000 * +) | "
                           "rules.cheer (1 guided.bits rules.at_least 100 * +)";
// Goes to the place and enters all of a condition there.
void entered(DraftRig &r, int tree, int node, const QString &what, const QString &field,
             const QString &op, const QString &value) {
    r.model.startCondition(tree, node, what);
    r.model.editCondition("field", field);
    r.model.editCondition("comparison", op);
    r.model.editCondition("value", value);
}
// Tries `rule` in place of the one at `index` and gives this answer. Says what went wrong, or
// nothing.
QString answered(DraftRig &r, const HttpReply &rules, int index, const QJsonObject &rule,
                 const QByteArray &answer, int all = 1) {
    auto sent = orderOf(rules, "replace", index, rule);
    sent["bits"] = "100";
    if (const auto why = sendDraft(r, all); !why.isEmpty())
        return why;
    if (orderIn(r.drafts.last()) != sent)
        return "another change";
    return r.draftAnswer(reply(200, answer)) ? QString() : QString("no answer");
}
// The same with these triggers of Alpha, then saved. Says what the page says of the trial, then of
// the rules once they are read again, and when Alpha applies.
QString carried(DraftRig &r, const HttpReply &rules, const QJsonArray &triggers,
                const QByteArray &trial) {
    const auto alpha = triggered(rules, triggers);
    const auto settings = QJsonDocument::fromJson(trial)["configuration_ref"].toString();
    if (const auto why = answered(r, rules, 0, alpha, acceptedBody(trial)); !why.isEmpty())
        return why;
    auto said = orderAt(r).section(" / ", 2);
    said += " / " + kept(r, rules, 0, alpha, settings.toLatin1());
    return said + " / " + whenOf(r.model);
}
// Every edit, every send and another change. Says what that did, or nothing.
QString probed(DraftRig &r) {
    const auto at = [&r] { return saveAt(r) + conditionsAt(r) + formAt(r) + sentBy(r); };
    const auto before = at();
    r.model.startCondition(-1, -1, kAdd);
    r.model.startCondition(1, 0, kChange);
    r.model.editCondition("field", "paused");
    r.model.editCondition("comparison", "equal");
    r.model.editCondition("value", "7");
    r.model.beginChange(kConditions);
    r.model.editAmounts();
    r.model.edit("99");
    r.model.submit();
    r.model.save();
    return at() == before ? QString() : "it went on: " + at();
}
// Opens Solo and adds D beside B. Says why it cannot, or nothing.
QString ranged(DraftRig &r) {
    const auto why = first(r, solo(), kConditions);
    entered(r, 1, 0, kAdd, "bits", "at_most", "500");
    return why;
}
QJsonObject rangeRule() { return triggered(solo(), cheerWith(rangeOf())); }
const QString kRangeForm = kAdd + " 2:1.2" + kBitsForm + ordersOf("at_most") + " / 500 / done";
const QString kRangeTrees = "rules.common | " + kS +
                            " (1 rules.subscription_tier rules.equal 1000) | rules.cheer (1 "
                            "rules.all) (1.1 guided.bits rules.at_least 100) (1.2 guided.bits "
                            "rules.at_most 500) / closed";
const QString kRangeWhen = "* Cheer | 1 All | 1.1 Bits at least 100 | 1.2 Bits at most 500";
// What a refusal names: the rule, the trigger or that it is for all events, the place and the
// entry.
QString citedAt(const DraftRig &r) {
    const auto refusal = r.model.trial()["refusal"].toMap();
    QStringList said{missing(refusal, {"rule", "common", "trigger", "path", "entryId"})};
    for (const char *key : {"rule", "common", "trigger", "path", "entryId"})
        said << refusal[key].toString();
    return said.join(' ').trimmed();
}

// #1912: one condition removed. Rows FR1-FR5 are those of the brief's table.
const QString kRemove = "rules.remove_condition", kAsked = " /  /  /  / done - ";
// Solo up to the condition of its cheer, once something was done.
const QString kSoloLeft =
    "rules.common | " + kS + " (1 rules.subscription_tier rules.equal 1000) | rules.cheer";
// Every condition that can be removed: its tree, from 1 or 0 for all events, and its place.
QString removableAt(const DraftRig &r) {
    QStringList said;
    const auto trees = r.model.draft()["conditions"].toMap()["trees"].toList();
    for (int i = 0; i < trees.size(); ++i)
        for (const auto &shown : trees[i].toMap()["lines"].toList()) {
            const auto line = shown.toMap();
            if (const auto no = missing(line, {"path", "remove"}); !no.isEmpty())
                return "a line: " + no;
            if (line["remove"].toBool())
                said << QString("%1:%2").arg(i).arg(line["path"].toString());
        }
    return said.join(' ');
}
// Removes the condition there. Says what is to choose, all that goes with its old place, and the
// conditions that are left.
QString removal(DraftRig &r, int tree, int node) {
    r.model.startCondition(tree, node, kRemove);
    const auto form = r.model.draft()["conditions"].toMap()["form"].toMap();
    if (const auto no = missing(form, {"removed"}); !no.isEmpty())
        return "a form: " + no;
    QStringList gone;
    for (const auto &shown : form["removed"].toList()) {
        const auto line = shown.toMap();
        if (const auto no = missing(line, {"path", "parts"}); !no.isEmpty())
            return "a removed line: " + no;
        QStringList words{line["path"].toString()};
        for (const auto &part : line["parts"].toList())
            words << part.toMap().first().toString();
        gone << words.join(' ');
    }
    return formAt(r) + " - " + gone.join(", ") + " - " + conditionsAt(r);
}

// #1955: names, persons and subscriptions in one condition. Rows FT1-FT13 are those of the brief's
// table.
const QString kTierField = "rules.subscription_tier",
              kTypeField = "rules.subscription_classification";
const QString kTiers = "rules.tier_1, rules.tier_2, rules.tier_3";
const QString kTypes = "rules.new_subscription, rules.resub";
QJsonObject textOf(const QString &field, const QString &op, const QString &value) {
    return leaf("text", field, op, value);
}
// The sender with this ID, for the channel with the ID 42.
QJsonObject senderOf(const QString &op, const QString &id) {
    return {{"actor",
             QJsonObject{
                 {"provider", "twitch"}, {"source_account", "42"}, {"actor_id", id}, {"op", op}}}};
}
// The form, then what only a text or a person has in it: the service, each input with what is typed
// and what is wrong with it, whether the empty text can be chosen and is, and the hint.
QString textsAt(const DraftRig &r) {
    const auto form = r.model.draft()["conditions"].toMap()["form"].toMap();
    if (const auto no = missing(form, {"texts", "provider", "empty", "hintId"}); !no.isEmpty())
        return "a form: " + no;
    QStringList said{formAt(r)};
    for (const auto &part : form["provider"].toMap())
        said << part.toString();
    for (const auto &entry : form["texts"].toList()) {
        const auto one = entry.toMap();
        if (const auto no = missing(one, {"nameId", "text", "problemId"}); !no.isEmpty())
            return "a text: " + no;
        said << one["nameId"].toString() + " [" + one["text"].toString() + ']' +
                    one["problemId"].toString();
    }
    for (const auto &entry : form["empty"].toList())
        said << entry.toMap()["nameId"].toString() +
                    (entry.toMap()["on"].toBool() ? " on" : " off");
    return (said << form["hintId"].toString()).join(" / ");
}
QString nameWith(const QString &text, const QString &empty = "off") {
    return " / rules.value [" + text + "] / rules.no_text " + empty + " / rules.display_name_hint";
}
QString personWith(const QString &account, const QString &id) {
    return " / provider.twitch / rules.source_account [" + account + "] / rules.actor_id [" + id +
           "] / rules.person_hint";
}
// The form of a field out of `all`, up to the values.
QString formWith(const QString &place, const QString &all, const QString &field,
                 const QString &op) {
    return place + " / " + marked(all, field) + " / " + ordersOf(op, 2) + " / ";
}
const QString kUnknownFact = "100 / guided.missing_fact / 1. Alpha: Missing information" + kToSave;
// Tries and saves what cannot be sent. Says how the page stands then.
QString unsent(DraftRig &r) {
    r.model.edit("100");
    r.model.submit();
    r.model.save();
    return saveAt(r) + sentBy(r);
}
const QString kUnsent = kSoloDraft + "0 0 0";
// The form as `read` tells it, then what `unsent` says. The attempt must not change the form.
QString unsentWith(DraftRig &r, QString (*read)(const DraftRig &)) {
    const auto before = read(r);
    const auto said = unsent(r);
    const auto after = read(r);
    if (before != after)
        return "the form changed: " + before + " -> " + after;
    return before + said;
}
const QString kPersonLine = " rules.provider twitch rules.source_account 42 rules.actor_id ";
const QString kSoloClosed = kSoloLeft + " (1 guided.bits rules.at_least 100) / closed";
const QString kPersonTrees =
    "rules.common (1 rules.actor_equal" + kPersonLine + "7) | " + kSoloClosed.section(" | ", 1);

// #1956: the arrival or the amount of a tip in one condition. Rows FA1-FA10 are those of the
// brief's table.
const QString kArrival = "arrival_utc_ms", kTip = "source_amount";
QJsonObject arrivalOf(const QString &op, const QString &value) {
    return leaf("integer", kArrival, op, value);
}
QJsonObject tipOf(const QString &op, const QString &amount, const QString &currency) {
    return money(kTip, op, amount, currency);
}
// Every order as the server spells it, and in English.
const QStringList kOrders{"equal", "not_equal", "less", "at_most", "greater", "at_least"},
    kOrderWords{"equal to", "not equal to", "less than", "at most", "greater than", "at least"};
// Begins this change there, unless one has begun, and gives it this field, unless it has it. Says
// that it cannot be entered, or nothing.
QString goTo(DraftRig &r, int tree, int node, const QString &what, const QString &field) {
    r.model.startCondition(tree, node, what);
    r.model.editCondition("field", field);
    const auto form = r.model.draft()["conditions"].toMap()["form"].toMap();
    for (const auto &entry : form["fields"].toList())
        if (entry.toMap()["word"] == field && entry.toMap()["on"].toBool())
            return {};
    return "this cannot be entered: " + field;
}
// The same in the only trigger of these rules, the first thing after signing in.
QString firstTo(EnglishRig &r, const HttpReply &rules, const QString &field, bool add) {
    r.model.setLanguageModel(r.language);
    const auto why = first(r, rules, kConditions);
    return why.isEmpty() ? goTo(r, 0, add ? -1 : 0, add ? kAdd : kChange, field) : why;
}
// The conditions, the form with its inputs, then what they mean as a moment, or the number that no
// input can show.
QString pairAt(const DraftRig &r) {
    const auto form = r.model.draft()["conditions"].toMap()["form"].toMap();
    if (const auto no = missing(form, {"moment", "momentId"}); !no.isEmpty())
        return "a form: " + no;
    return conditionsAt(r) + " - " + textsAt(r) + " / " + form["momentId"].toString() + ": " +
           form["moment"].toString();
}
// The same with this condition of the only trigger, as the page lists it, or none, and one of the
// `fields` chosen.
QString pairWith(const QString &trigger, const QString &shown, bool add, const QString &fields,
                 const QString &field, const QString &op, const QString &rest) {
    return "rules.common | rules." + trigger + (shown.isEmpty() ? "" : " (1 " + shown + ')') +
           " / closed - " + (add ? kAdd : kChange) + " 1:1 / " + marked(fields, field) + " / " +
           ordersOf(op) + " / " + rest;
}
// An input as textsAt tells it. After a "]" the `text` says what is wrong with it.
QString inputWith(const QString &name, const QString &text) {
    return " / " + name + " [" + text + (text.contains(']') ? "" : "]");
}
QString arrivalWith(const QString &date, const QString &clock, const QString &moment = ": ") {
    return inputWith("time.day", date) + inputWith("page.time", clock) +
           " / rules.arrival_format / " + moment;
}
QString tipWith(const QString &amount, const QString &currency) {
    return inputWith("rules.tip_amount", amount) + inputWith("rules.currency", currency) +
           " / rules.tip_hint / : ";
}
const QString kDone = " / done", kWaiting = " / waiting";
const QString kBadArrival = "]rules.bad_arrival", kBadTip = "]rules.bad_tip_amount";
HttpReply cheerOnly(const QJsonArray &condition = {}) {
    return soloWith({trigger("cheer", condition)});
}
HttpReply tipOnly(const QJsonArray &condition = {}) {
    return soloWith({trigger("payment_received", condition)});
}

// #1764: a condition or a group arranged. Rows FG1-FG14 are those of the brief's table: A is Bits
// at least 100, B Bits greater than 100, U that the event is paused and P its provider.
const QString kArrange = "rules.arrange";
// Handwritten nodes such as "L1,2 A !3 U": All, At least one (Y) or Not with its links, or a leaf.
QJsonArray nodes(const QString &said) {
    const QHash<QString, QJsonObject> leaves{{"A", bitsOf("at_least", "100")},
                                             {"B", bitsOf("greater", "100")},
                                             {"U", leaf("flag", "paused", "equal", true)},
                                             {"P", textOf("provider", "equal", "twitch")}};
    QJsonArray all;
    for (const auto &one : said.split(' ')) {
        const auto to = QJsonArray::fromStringList(one.sliced(1).split(','));
        all << (leaves.contains(one)  ? leaves[one]
                : one.startsWith('!') ? QJsonObject{{"not", to[0]}}
                                      : linked(one.startsWith('L') ? "all" : "any", to));
    }
    return all;
}
// `lines` such as "1 L|1.1 A", with L for All, Y for At least one and ! for Not, in the words of
// conditionsAt, or of whenOf for `saved` ones.
QString lined(const QString &lines, bool saved = false) {
    static const QHash<QString, std::pair<QString, QString>> words{
        {"L", {"rules.all", "All"}},
        {"Y", {"rules.any", "At least one"}},
        {"!", {"rules.not", "Not"}},
        {"A", {"guided.bits rules.at_least 100", "Bits at least 100"}},
        {"B", {"guided.bits rules.greater 100", "Bits greater than 100"}},
        {"U", {"timer.status.paused rules.equal provider.yes", "Paused equal to Yes"}},
        {"P", {"rules.provider rules.equal twitch", "Provider equal to [twitch]"}}};
    QStringList said;
    for (const auto &line : lines.split('|')) {
        const auto path = line.section(' ', 0, 0);
        const auto [raw, shown] = words[line.section(' ', 1)];
        said << (saved ? path + ' ' + shown : " (" + path + ' ' + raw + ')');
    }
    return !saved ? said.join("") : said.size() == 1 ? said[0].sliced(2) : said.join(" | ");
}
QString cheerLines(const QString &lines) {
    return "rules.common | rules.cheer" + lined(lines) + " / closed";
}
// Opens the conditions and begins with the line there, if the page offers that. Says why it cannot,
// or nothing.
QString arranging(DraftRig &r, int tree, int node) {
    const auto trees = r.model.draft()["conditions"].toMap()["trees"].toList();
    for (const auto &shown : trees.value(tree + 1).toMap()["lines"].toList()) {
        const auto line = shown.toMap();
        if (const auto no = missing(line, {"node", "arrange"}); !no.isEmpty())
            return "a line: " + no;
        if (line["node"] != node)
            continue;
        r.model.startCondition(tree, node, kArrange);
        return QString(line["arrange"] == true ? "" : "not offered");
    }
    return "no such line";
}
QString arrangingFirst(DraftRig &r, const HttpReply &rules, int tree, int node, int index = 0) {
    const auto why = first(r, rules, kConditions, index);
    return why.isEmpty() ? arranging(r, tree, node) : why;
}
// The form, then what can be done, the limit that prevents something, and what was done with the
// new place.
QString waysAt(const DraftRig &r) {
    const auto form = r.model.draft()["conditions"].toMap()["form"].toMap();
    if (const auto no = missing(form, {"ways", "way", "limitId"}); !no.isEmpty())
        return "a form: " + no;
    const auto placed = [](const QString &what, const QVariantMap &way) {
        return (what + ' ' + way["path"].toString() + ' ' + way["kindId"].toString()).trimmed();
    };
    QStringList said;
    for (const auto &entry : form["ways"].toList()) {
        const auto way = entry.toMap();
        const auto word = way["word"].toString();
        const bool named = way["nameId"] == "rules." + word.section('/', 0, 0);
        said << (named ? placed(word, way) : "another name: " + word);
    }
    const auto done = form["way"].toMap();
    const auto what = placed(done["nameId"].toString(), done) + " > " + done["to"].toString();
    return formAt(r) + " - " + said.join(", ") + " - " + form["limitId"].toString() + " - " +
           (done.isEmpty() ? QString() : what);
}
// The same for the line at `path` of the only trigger, before and after the choice.
QString waysOf(const QString &path, const QString &offers, const QString &limit = {}) {
    return kArrange + " 1:" + path + " /  /  /  / waiting - " + offers + " - " + limit + " - ";
}
QString wayDone(const QString &path, const QString &what, const QString &to) {
    return kArrange + " 1:" + path + " /  /  /  / done -  -  - " + what + " > " + to;
}
// Makes each of these choices. Says which of them changed anything, also once all is sent.
QString refusedWays(DraftRig &r, const QString &words, const QString &entry = "arrange") {
    const auto held = r.model.draft();
    const auto said = saveAt(r);
    for (const auto &word : words.split(' ')) {
        r.model.editCondition(entry, word);
        if (r.model.draft() != held || saveAt(r) != said)
            return "it did: " + word;
    }
    const auto sent = unsent(r);
    return r.model.draft() == held && sent == kUnsent ? QString() : "sent: " + sent;
}
// `count` times Not, one below the other: as nodes from the index `at` on, and as lines from
// `path`.
QString nots(int count, int at) {
    return !count ? QString() : " !" + QString::number(at + 1) + nots(count - 1, at + 1);
}
QString nots(int count, const QString &path) {
    return !count ? QString() : '|' + path + " !" + nots(count - 1, path + ".1");
}
// What the only trigger's line offers on a page of its own, after all of `words` were refused.
QString offered(const QString &given, int node, const QString &words) {
    EnglishRig r;
    const auto why = arrangingFirst(r, cheerOnly(nodes(given)), 0, node);
    const auto ways = waysAt(r);
    return why + ways + refusedWays(r, words) + sentBy(r);
}
} // namespace

class DesktopClientTests : public QObject {
    Q_OBJECT

  private slots:
    void A_setupCapabilities() {
        for (bool status : {false, true}) {
            for (bool trial : {false, true}) {
                SetupRig r(!status && !trial
                               ? negotiatedWith({"api.login.v1", "api.setup-status.v10",
                                                 "api.setup-trial.v10"})
                               : setupCapabilities(status, trial));
                auto &m = r.guide;
                m.submit();
                QVERIFY(r.cleared() && m.statusId().isEmpty() && !m.offered());
                QCOMPARE(r.get.sent + r.postTrial.sent, 0);
                r.signIn();
                QCOMPARE(m.statusId(), status ? "guided.checking" : "guided.absent");
                QCOMPARE(m.offered(), trial);
                QCOMPARE(r.get.sent, int(status));
                QCOMPARE(r.postTrial.sent, 0);
                if (status)
                    QVERIFY(r.get.deliver(setupSample()));
                QCOMPARE(m.expanded(), status || trial);
                QCOMPARE(m.trialId(), status && !trial ? "guided.no_trial" : "");
                m.submit();
                QCOMPARE(r.postTrial.sent, int(trial));
                QVERIFY(r.validSetup && r.wire.calls.isEmpty());
            }
        }
    }

    void C_resumeSetup() {
        {
            SetupRig r;
            QVERIFY(r.first());
            const auto s = r.guide.status();
            QCOMPARE(s["currency"], "EUR");
            QCOMPARE(s["initial"], "1:00:00");
            QVERIFY(s["maximum"].toString().isEmpty());
            QCOMPARE(s["rules"], "1");
            QCOMPARE(s["targets"], "2");
            QCOMPARE(s["services"], "guided.open");
            QCOMPARE(s["start"], "guided.open");
            for (auto key : {"twitch", "elements"})
                QCOMPARE(s[key], "provider.no");
            for (auto key : {"linked", "stored"})
                QCOMPARE(s[key], "provider.unknown");
            QVERIFY(r.trial());
            r.guide.edit("987");
        }
        auto changed = setupSample();
        changed.body.replace("EUR", "USD")
            .replace("maximum_ms\": null", "maximum_ms\": \"3900000\"")
            .replace("rule_count\": \"1", "rule_count\": \"0")
            .replace("milestone_count\": \"2", "milestone_count\": \"0")
            .replace("rules\", \"state\": \"done", "rules\", \"state\": \"open")
            .replace("milestones\", \"state\": \"done", "milestones\", \"state\": \"open");
        SetupRig r;
        QVERIFY(r.first(changed));
        auto s = r.guide.status();
        QCOMPARE(s["currency"], "USD");
        QCOMPARE(s["initial"], "1:00:00");
        QCOMPARE(s["maximum"], "1:05:00");
        QCOMPARE(s["rules"], "0");
        QCOMPARE(s["targets"], "0");
        QCOMPARE(s["ruleState"], "guided.open");
        QCOMPARE(s["targetState"], "guided.open");
        QVERIFY(r.next(setupSample(true)));
        s = r.guide.status();
        QCOMPARE(s["start"], "guided.done");
        QCOMPARE(s["currency"], "EUR");
        QCOMPARE(s["initial"], "1:00:00");
        QVERIFY(s["maximum"].toString().isEmpty());
        QCOMPARE(s["rules"], "1");
        QCOMPARE(s["targets"], "2");
        QCOMPARE(r.guide.bits(), "100");
        QVERIFY(r.guide.result().isEmpty() && r.submitted.isEmpty());
    }

    void D_setupFlags() {
        struct Case {
            bool twitch, elements;
            QJsonValue consent, token;
            QString linked, stored;
        };
        const Case rows[]{{true, false, false, {}, "provider.no", "provider.unknown"},
                          {false, true, {}, false, "provider.unknown", "provider.no"},
                          {true, true, {}, {}, "provider.unknown", "provider.unknown"},
                          {true, true, true, true, "provider.yes", "provider.yes"}};
        for (const auto &row : rows) {
            auto o = QJsonDocument::fromJson(setupSample().body).object();
            o["providers"] = QJsonArray{QJsonObject{{"provider", "twitch"},
                                                    {"configured", row.twitch},
                                                    {"linked", row.consent}},
                                        QJsonObject{{"provider", "streamelements"},
                                                    {"configured", row.elements},
                                                    {"linked", row.token}}};
            auto steps = o["steps"].toArray();
            steps[5] = QJsonObject{{"step", "services"}, {"state", "not_available"}};
            const bool rules = row.twitch;
            o["rule_count"] = rules ? "4096" : "0";
            o["milestone_count"] = rules ? "0" : "4096";
            steps[rules ? 8 : 7] =
                QJsonObject{{"step", rules ? "milestones" : "rules"}, {"state", "open"}};
            o["steps"] = steps;
            SetupRig r;
            QVERIFY(r.first(reply(200, QJsonDocument(o).toJson())));
            const auto s = r.guide.status();
            QCOMPARE(s["services"], "guided.console");
            QCOMPARE(s["twitch"], row.twitch ? "provider.yes" : "provider.no");
            QCOMPARE(s["elements"], row.elements ? "provider.yes" : "provider.no");
            QCOMPARE(s["linked"].toString(), row.linked);
            QCOMPARE(s["stored"].toString(), row.stored);
            QCOMPARE(s["rules"], rules ? "4096" : "0");
            QCOMPARE(s["targets"], rules ? "0" : "4096");
            QCOMPARE(s["ruleState"], rules ? "guided.done" : "guided.open");
            QCOMPARE(s["targetState"], rules ? "guided.open" : "guided.done");
        }
    }

    void E_setupBlockers() {
        SetupRig r(setupCapabilities(true, true, true));
        QVERIFY(r.first() && r.wire.read(ready()));
        QVERIFY(r.guide.blockerIds().isEmpty());
        QVERIFY(r.next(blockedSetup({"hard_end_reached"})));
        QCOMPARE(r.guide.blockerIds(), QStringList{"guided.deadline"});
        QVERIFY(r.next(blockedSetup({"start_not_permitted"})));
        QCOMPARE(r.guide.blockerIds(), QStringList{"guided.permission"});
        QVERIFY(r.next(blockedSetup()));
        QCOMPARE(r.guide.blockerIds(), (QStringList{"guided.deadline", "guided.permission"}));
        QVERIFY(r.next(setupSample(true)));
        QVERIFY(r.guide.blockerIds().isEmpty() && r.timer.canStart());
        QCOMPARE(r.wire.calls.size(), 1);
    }

    void F_invalidSetup() {
        const auto good = setupSample().body;
        const auto owner = R"({"step": "owner", "state": "done"})";
        const auto url = R"({"step": "public_url", "state": "done"})";
        const QByteArray marker(17, 'x');
        const QList<QByteArray> invalid{
            QByteArray(good).replace(QByteArray(owner) + ",", ""),
            QByteArray(good).replace(owner, "swap").replace(url, owner).replace("swap", url),
            QByteArray(good).insert(1, "\"extra\":\"" + marker + "\","),
            QByteArray(good).insert(1, "\"rule_count\":\"1\","),
            QByteArray(good).replace("not_available", "unavailable"),
            QByteArray(good).replace("false", "true"),
            QByteArray(good).replace("null}", "true}"),
            QByteArray(good).replace("rule_count\": \"1", "rule_count\": \"0"),
            blockedSetup({"start_not_permitted", "hard_end_reached"}).body,
            setupSample(true).body.replace("[]", "[\"hard_end_reached\"]"),
            QByteArray(good).replace("3600000", "9223372036854775808"),
            QByteArray(good).replace("maximum_ms\": null", "maximum_ms\": \"3599999\"")};
        SetupRig r;
        QVERIFY(r.first(blockedSetup()));
        for (const auto &bad : invalid) {
            QVERIFY(bad != good && r.next(reply(200, bad)));
            QVERIFY(r.guide.status().isEmpty() && r.guide.blockerIds().isEmpty());
            QCOMPARE(r.guide.statusId(), "guided.invalid");
            QVERIFY(r.next(blockedSetup()) && !r.guide.status().isEmpty());
        }
    }

    void G_setupCadence() {
        using namespace std::chrono_literals;
        SetupRig r;
        QVERIFY(r.first(blockedSetup()));
        r.poll.advance(999ms);
        QCOMPARE(r.get.sent, 1);
        r.poll.advance(1ms);
        QCOMPARE(r.get.sent, 2);
        r.guide.submit();
        r.poll.advance(2s);
        QVERIFY(!r.guide.status().isEmpty() && r.guide.pending());
        r.poll.advance(1ms);
        QVERIFY(r.guide.status().isEmpty() && r.guide.blockerIds().isEmpty());
        QCOMPARE(r.guide.statusId(), "guided.unavailable");
        r.poll.advance(5s);
        QVERIFY(r.get.deliver(unavailable()));
        QCOMPARE(r.get.sent, 2);
        QCOMPARE(r.guide.statusId(), "guided.unavailable");
        QVERIFY(r.postTrial.deliver(trialSample()));
        QVERIFY(r.next(setupSample()) && !r.guide.status().isEmpty());
        QVERIFY(!r.guide.result().isEmpty() && r.validSetup);
        QCOMPARE(r.get.sent, 3);
        QCOMPARE(r.postTrial.sent, 1);
    }

    void H_setupSession() {
        using namespace std::chrono_literals;
        SetupRig r;
        auto &m = r.guide;
        QVERIFY(r.first(blockedSetup()));
        m.toggle();
        for (const auto mode : {"retry", "loss", "account", "detach"}) {
            m.edit("42");
            m.submit();
            r.poll.advance(1s);
            QVERIFY(r.get.pending && r.postTrial.pending);
            const QByteArray action(mode);
            if (action == "account")
                r.login.invalidateSession();
            else if (action == "detach")
                m.detach();
            else {
                r.server.replies.clear();
                r.connection.transportLost();
            }
            QVERIFY(r.cleared() && m.statusId().isEmpty() && m.trialId().isEmpty());
            QVERIFY(r.get.late && r.postTrial.late && !r.get.pending && !r.postTrial.pending);
            if (action == "account")
                r.login.signIn(QString(9, 'v'), QString(9, 'p'));
            else if (action == "detach")
                m.bind(r.connection, r.login, r);
            else {
                r.server.replies = {setupCapabilities(true, action != "loss")};
                r.reconnect.advance(2s);
            }
            r.get.late(blockedSetup());
            r.postTrial.late(reply(401, {}));
            QVERIFY(m.status().isEmpty() && m.result().isEmpty() && !m.pending());
            QCOMPARE(r.login.state(), LoginModel::State::SignedIn);
            if (action == "loss") {
                QVERIFY(!m.offered() && m.bits().isEmpty());
                r.server.replies = {setupCapabilities()};
                r.connection.transportLost();
            }
            if (action == "account" || action == "detach")
                QCOMPARE(m.statusId(), "guided.checking");
            QVERIFY(r.get.deliver(setupSample()));
            QCOMPARE(m.expanded(), action == "account" || action == "detach");
            if (m.expanded())
                m.toggle();
        }
        QCOMPARE(r.postTrial.sent, 4);
    }

    void I_setupFailures() {
        for (bool trial : {false, true}) {
            SetupRig r;
            auto &m = r.guide;
            QVERIFY(r.first(blockedSetup()) && r.trial());
            for (int status : {403, 401}) {
                r.poll.advance(std::chrono::seconds(1));
                if (trial)
                    m.submit();
                QVERIFY((trial ? r.postTrial : r.get).deliver(reply(status, {})));
                QVERIFY(r.cleared() && !r.get.pending);
                if (status == 401) {
                    QCOMPARE(r.login.state(), LoginModel::State::SignedOut);
                    QVERIFY(m.statusId().isEmpty() && m.trialId().isEmpty());
                    break;
                }
                QCOMPARE(r.login.state(), LoginModel::State::SignedIn);
                QCOMPARE(m.statusId(), "guided.denied");
                QCOMPARE(m.trialId(), "guided.trial_denied");
                QVERIFY(r.next(setupSample()) && r.trial() && !m.result().isEmpty());
            }
        }
        SetupRig r;
        QVERIFY(r.first());
        const auto badBits = reply(400, R"({"code":"invalid_primitive","correlation_id":null})");
        for (auto failure : {badBits, unavailable(), reply(503, "{}"),
                             reply(200, trialSample().body, "text/plain")}) {
            QVERIFY(r.trial() && r.trial(failure));
            QVERIFY(r.guide.result().isEmpty() && !r.guide.status().isEmpty());
            QCOMPARE(r.guide.trialId(), failure.status == 400 ? "guided.refused"
                                        : failure.body == unavailable().body
                                            ? "guided.trial_unavailable"
                                            : "guided.trial_invalid");
        }
    }

    void J_setupBits() {
        SetupRig r;
        r.signIn();
        auto &m = r.guide;
        for (const auto &bad :
             QStringList{"", "0", "01", "+1", "-1", "1 ", "١", "1000001", QString(40000, '1')}) {
            m.edit(bad);
            m.submit();
            QCOMPARE(m.trialId(), "guided.bad_bits");
            QCOMPARE(r.postTrial.sent, 0);
        }
        for (const auto &n : QStringList{"1", "1000000"}) {
            m.edit(n);
            QVERIFY(m.result().isEmpty());
            m.submit();
            m.edit("42");
            m.submit();
            QCOMPARE(m.bits(), n);
            QVERIFY(m.pending());
            auto sample = trialSample();
            sample.body.replace("\"100\"", "\"" + n.toLatin1() + "\"");
            QVERIFY(r.postTrial.deliver(sample) && !m.result().isEmpty());
        }
        QCOMPARE(r.submitted, (QStringList{"1", "1000000"}));
        QVERIFY(r.validSetup);
    }

    void K_setupFigures_data() {
        QTest::addColumn<QString>("bits");
        QTest::addColumn<QString>("matched");
        QTest::addColumn<QString>("delta");
        QTest::addColumn<QString>("after");
        QTest::addColumn<bool>("limited");
        QTest::addColumn<QString>("change");
        QTest::addColumn<QString>("time");
        QTest::addColumn<QString>("scoreDelta");
        QTest::addColumn<QString>("scoreEnglish");
        QTest::addColumn<QString>("scoreGerman");
        QTest::newRow("K-match") << QString("100") << QString("1") << QString("60000")
                                 << QString("3660000") << false << QString("+0:01:00")
                                 << QString("1:01:00") << QString("0") << QString("0")
                                 << QString("0");
        QTest::newRow("K-none") << QString("99") << QString("0") << QString("0")
                                << QString("3600000") << false << QString("0:00:00")
                                << QString("1:00:00") << QString("0") << QString("0")
                                << QString("0");
        QTest::newRow("K-cap") << QString("100") << QString("1") << QString("10000")
                               << QString("3610000") << true << QString("+0:00:10")
                               << QString("1:00:10") << QString("0") << QString("0")
                               << QString("0");
        QTest::newRow("K1") << QString("100") << QString("1") << QString("10250")
                            << QString("3610250") << false << QString("+0:00:10.250")
                            << QString("1:00:10.250") << QString("0") << QString("0")
                            << QString("0");
        QTest::newRow("K2-display")
            << QString("100") << QString("1") << QString("-60000") << QString("3540000") << false
            << QString("-0:01:00") << QString("0:59:00") << QString("0") << QString("0")
            << QString("0");
        // The K-match trial with other score changes: no empty decimals in either language.
        QTest::newRow("score-whole")
            << QString("100") << QString("1") << QString("60000") << QString("3660000") << false
            << QString("+0:01:00") << QString("1:01:00") << QString("2000000000") << QString("2000")
            << QString("2000");
        QTest::newRow("score-one-decimal")
            << QString("100") << QString("1") << QString("60000") << QString("3660000") << false
            << QString("+0:01:00") << QString("1:01:00") << QString("1000500000")
            << QString("1000.5") << QString("1000,5");
        QTest::newRow("score-negative")
            << QString("100") << QString("1") << QString("60000") << QString("3660000") << false
            << QString("+0:01:00") << QString("1:01:00") << QString("-1000010")
            << QString("-1.00001") << QString("-1,00001");
    }
    void K_setupFigures() {
        QFETCH(QString, bits);
        QFETCH(QString, matched);
        QFETCH(QString, delta);
        QFETCH(QString, after);
        QFETCH(bool, limited);
        QFETCH(QString, change);
        QFETCH(QString, time);
        QFETCH(QString, scoreDelta);
        QFETCH(QString, scoreEnglish);
        QFETCH(QString, scoreGerman);
        SetupRig r(setupCapabilities(true, true, true));
        QVERIFY(r.first() && r.wire.read(ready()));
        auto &m = r.guide;
        const auto original = m.status();
        auto o = QJsonDocument::fromJson(trialSample().body).object();
        o["bits"] = bits;
        o["matched_rules"] = matched;
        o["main_delta_ms"] = delta;
        o["main_after_ms"] = after;
        o["limited"] = limited;
        o["score_delta_micro_points"] = scoreDelta;
        m.edit(bits);
        m.submit();
        QVERIFY(r.postTrial.deliver(reply(200, QJsonDocument(o).toJson())));
        for (bool de : {false, true}) {
            if (de) {
                QVERIFY(r.language.setLanguage("de"));
                change.replace('.', ',');
                time.replace('.', ',');
            }
            const auto result = m.result();
            QCOMPARE(result["bits"].toString(), bits);
            QCOMPARE(result["matched"].toString(), matched);
            QCOMPARE(result["change"].toString(), change);
            QCOMPARE(result["after"].toString(), time);
            QCOMPARE(result["score"].toString(), de ? scoreGerman : scoreEnglish);
            QCOMPARE(qtTrId(result["limited"].toString().toLatin1().constData()),
                     de ? (limited ? "Ja" : "Nein") : (limited ? "Yes" : "No"));
            QCOMPARE(m.status(), original);
            QVERIFY(r.timer.canStart() && r.wire.calls.size() == 1);
            QCOMPARE(r.postTrial.sent, 1);
        }
    }

    void L_setupResults() {
        SetupRig r;
        r.signIn();
        auto &m = r.guide;
        for (auto reason : {"limit_reached", "missing_fact", "unsupported_rule"}) {
            QVERIFY(r.trial() && !m.result().isEmpty());
            QVERIFY(r.trial(refusedTrial(reason)) && m.result().isEmpty());
            QCOMPARE(m.trialId(), QString("guided.") + reason);
        }
        auto exact = trialSample();
        exact.body.replace("\"0\"", "\"9007199254740993\"");
        QVERIFY(r.trial(exact));
        QCOMPARE(m.result()["score"], "9007199254.740993");
        QVERIFY(r.language.setLanguage("de"));
        QCOMPARE(m.result()["score"], "9007199254,740993");
        const auto good = trialSample().body;
        for (const auto &bad : {QByteArray(good).replace("\"100\"", "\"101\""),
                                QByteArray(good).replace("true", "false"),
                                QByteArray(good).replace("\"permissions\",\"milestones\"",
                                                         "\"milestones\",\"permissions\""),
                                QByteArray(good).insert(1, "\"reason\":\"limit_reached\","),
                                refusedTrial("other").body, QByteArray(good).replace("\"0\"", "0"),
                                QByteArray(good).replace("\"0\"", "\"9223372036854775808\"")}) {
            QVERIFY(bad != good && r.trial(reply(200, bad)));
            QVERIFY(m.result().isEmpty());
            QCOMPARE(m.trialId(), "guided.trial_invalid");
        }
    }

    void request_data() {
        QTest::addColumn<QStringList>("required");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("request/minimum") << QStringList{} << example("negotiate-minimum.json");
        QTest::newRow("request/required-capability")
            << QStringList{"example.unregistered.v1"}
            << example("negotiate-unknown-capability.json");
    }

    void request() {
        QFETCH(QStringList, required);
        QFETCH(QByteArray, expected);
        FakeServer server;
        server.replies = {negotiatedEmpty()};
        NegotiateClient(server, required).negotiate();
        QCOMPARE(server.calls.size(), 1);
        QCOMPARE(server.calls.at(0).path, QStringLiteral("/api/v1/negotiate"));
        QJsonParseError error{};
        const QJsonDocument sent = QJsonDocument::fromJson(server.calls.at(0).body, &error);
        QCOMPARE(error.error, QJsonParseError::NoError);
        QVERIFY(sent.isObject());
        QCOMPARE(sent.object(), QJsonDocument::fromJson(expected).object());
        // One occurrence per member: a duplicate key would be collapsed by the parser above.
        QCOMPARE(server.calls.at(0).body.count("\"supported_versions\""), 1);
        QCOMPARE(server.calls.at(0).body.count("\"required_capabilities\""), 1);
    }

    void classify_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QByteArray>("contentType");
        QTest::addColumn<QByteArrayList>("extra");
        QTest::addColumn<int>("state");
        QTest::addColumn<int>("reason");
        QTest::addColumn<QStringList>("caps");
        QTest::addColumn<QString>("code");
        const auto row = [](const char *tag, int status, const QByteArray &body,
                            ConnectionState state, int reason, const QString &code = kUnchecked,
                            const QByteArray &contentType = "application/json",
                            const QByteArrayList &extra = {}, const QStringList &caps = {}) {
            QTest::newRow(tag) << status << body << contentType << extra << asInt(state) << reason
                               << caps << code;
        };
        const auto C = ConnectionState::Connected;
        const auto I = ConnectionState::Incompatible;
        const auto O = ConnectionState::Offline;
        const int unrecognized = asInt(IncompatibleReason::UnrecognizedResponse);
        const QByteArray empty = example("negotiated-empty.json");

        // Only a valid negotiated 200 is Connected.
        row("connected-empty", 200, empty, C, kNoReason, QString());
        row("connected-unknown-cap", 200, example("negotiated-unknown-capability.json"), C,
            kNoReason, QString());
        row("connected-registered", 200,
            R"({"selected_version":"api.v1","capabilities":["api.timer-editorial.v1"]})", C,
            kNoReason, QString(), "application/json", {}, {"api.timer-editorial.v1"});
        QTest::newRow("connected-header-case")
            << 200 << empty << QByteArray() << QByteArrayList{"content-type: application/json"}
            << asInt(C) << kNoReason << QStringList{} << QString();
        row("connected-64-capabilities", 200, capabilities200(64), C, kNoReason, QString(),
            "application/json", {}, {"api.timer-editorial.v1"});
        row("connected-escaped-version", 200,
            object200(R"("selected_version":"api\u002ev1","capabilities":[])"), C, kNoReason,
            QString());

        // Recognized incompatibility (§3 selection order, §4 failure table).
        row("incompatible-version", 409, example("failure-incompatible-version.json"), I,
            asInt(IncompatibleReason::NoMutualVersion), "incompatible_version", "application/json",
            {kUpgrade});
        row("unsupported-capability", 422, example("failure-unsupported-capability.json"), I,
            asInt(IncompatibleReason::RequiredCapabilityMissing), "unsupported_capability",
            "application/json", {kUpgrade});
        row("not-found", 404, example("failure-not-found.json"), I,
            asInt(IncompatibleReason::RouteNotServed), "invalid_primitive");

        // Every other status: closed failure, never best-effort decoding.
        row("status-400", 400, example("failure-invalid-json.json"), I, unrecognized);
        row("status-403", 403, example("failure-not-authorized.json"), I, unrecognized);
        row("status-405", 405, example("failure-not-found.json"), I, unrecognized, kUnchecked,
            "application/json", {"Allow: POST"});
        row("status-406", 406, example("failure-not-found.json"), I, unrecognized);
        row("status-413", 413, example("failure-resource-limit.json"), I, unrecognized);
        row("status-415", 415, example("failure-not-found.json"), I, unrecognized);
        row("status-431", 431, example("failure-resource-limit.json"), I, unrecognized);
        row("status-500", 500, example("failure-unavailable.json"), I, unrecognized);
        row("status-204", 204, QByteArray(), I, unrecognized);
        row("status-206", 206, empty, I, unrecognized);
        row("status-302", 302, empty, I, unrecognized, kUnchecked, "application/json",
            {"Location: /api/v1/negotiate"});
        row("status-304", 304, empty, I, unrecognized);

        // 409/422 must carry the closed code and the exact upgrade header token.
        row("409-no-upgrade", 409, example("failure-incompatible-version.json"), I, unrecognized);
        row("409-upgrade-name-near-miss", 409, example("failure-incompatible-version.json"), I,
            unrecognized, kUnchecked, "application/json",
            {"X-Subathon-Upgrades: compatible-client-or-server"});
        row("409-upgrade-value-prefix", 409, example("failure-incompatible-version.json"), I,
            unrecognized, kUnchecked, "application/json",
            {"X-Subathon-Upgrade: compatible-client"});
        row("409-upgrade-value-suffix", 409, example("failure-incompatible-version.json"), I,
            unrecognized, kUnchecked, "application/json",
            {"X-Subathon-Upgrade: compatible-client-or-server-v2"});
        row("409-upgrade-name-lower-case", 409, example("failure-incompatible-version.json"), I,
            asInt(IncompatibleReason::NoMutualVersion), "incompatible_version", "application/json",
            {"x-subathon-upgrade: compatible-client-or-server"});
        row("409-command-conflict", 409, example("failure-conflict.json"), I, unrecognized,
            kUnchecked, "application/json", {kUpgrade});
        row("422-no-upgrade", 422, example("failure-unsupported-capability.json"), I, unrecognized);
        row("422-wrong-code", 422, example("failure-incompatible-version.json"), I, unrecognized,
            kUnchecked, "application/json", {kUpgrade});

        // Malformed 200: one defect each.
        row("malformed-200/reference-version", 200, kNearMissVersion, I, unrecognized);
        row("malformed-200/api-v2", 200,
            object200(R"("selected_version":"api.v2","capabilities":[])"), I, unrecognized);
        row("malformed-200/api-v10", 200,
            object200(R"("selected_version":"api.v10","capabilities":[])"), I, unrecognized);
        row("malformed-200/upper-case", 200,
            object200(R"("selected_version":"API.v1","capabilities":[])"), I, unrecognized);
        row("malformed-200/trailing-space", 200,
            object200(R"("selected_version":"api.v1 ","capabilities":[])"), I, unrecognized);
        row("malformed-200/null-version", 200,
            object200(R"("selected_version":null,"capabilities":[])"), I, unrecognized);
        row("malformed-200/missing-version", 200, object200(R"("capabilities":[])"), I,
            unrecognized);
        row("malformed-200/missing-capabilities", 200, object200(R"("selected_version":"api.v1")"),
            I, unrecognized);
        row("malformed-200/extra-member", 200,
            object200(R"("selected_version":"api.v1","capabilities":[],"lease":"00")"), I,
            unrecognized);
        row("malformed-200/duplicate-key", 200,
            object200(
                R"("selected_version":"api.v1","selected_version":"api.v1","capabilities":[])"),
            I, unrecognized);
        row("malformed-200/capabilities-string", 200,
            object200(R"("selected_version":"api.v1","capabilities":"api.timer-editorial.v1")"), I,
            unrecognized);
        row("malformed-200/duplicate-capability", 200,
            object200(
                R"("selected_version":"api.v1","capabilities":["example.future.v1","example.future.v1"])"),
            I, unrecognized);
        row("malformed-200/invalid-identifier", 200,
            object200(R"("selected_version":"api.v1","capabilities":["Example.Future.v1"])"), I,
            unrecognized);
        row("malformed-200/number-identifier", 200,
            object200(R"("selected_version":"api.v1","capabilities":[1])"), I, unrecognized);
        row("malformed-200/65-capabilities", 200, capabilities200(65), I, unrecognized);
        row("malformed-200/top-level-array", 200, "[]", I, unrecognized);
        row("malformed-200/not-json", 200, "selected_version=api.v1", I, unrecognized);
        row("malformed-200/empty-body", 200, QByteArray(), I, unrecognized);
        row("malformed-200/trailing-data", 200, empty + "x", I, unrecognized);
        row("malformed-200/bom", 200, "\xEF\xBB\xBF" + empty, I, unrecognized);
        row("malformed-200/failure-body", 200, example("failure-unavailable.json"), I,
            unrecognized);
        row("malformed-200/no-content-type", 200, empty, I, unrecognized, kUnchecked, QByteArray());
        row("malformed-200/text-json", 200, empty, I, unrecognized, kUnchecked, "text/json");
        row("malformed-200/jsonp", 200, empty, I, unrecognized, kUnchecked, "application/jsonp");
        row("malformed-200/json-seq", 200, empty, I, unrecognized, kUnchecked,
            "application/json-seq");
        row("malformed-200/charset-parameter", 200, empty, I, unrecognized, kUnchecked,
            "application/json; charset=utf-8");

        // Offline only for 503/unavailable and no response.
        row("unavailable", 503, example("failure-unavailable.json"), O, kNoReason, "unavailable");
        row("transport-failure", kTransportFailure, QByteArray(), O, kNoReason, QString());
        row("503-outcome-unknown", 503, example("failure-outcome-unknown.json"), I, unrecognized);
        row("503-empty-body", 503, QByteArray(), I, unrecognized);
    }

    void classify() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(QByteArray, contentType);
        QFETCH(QByteArrayList, extra);
        QFETCH(int, state);
        QFETCH(int, reason);
        QFETCH(QStringList, caps);
        QFETCH(QString, code);
        FakeServer server;
        if (status != kTransportFailure)
            server.replies = {reply(status, body, contentType, extra)};
        const NegotiateOutcome outcome = NegotiateClient(server, {}).negotiate();
        QCOMPARE(asInt(outcome.state), state);
        QCOMPARE(server.calls.size(), 1);
        if (reason == kNoReason)
            QVERIFY(!outcome.reason.has_value());
        else
            QCOMPARE(asInt(outcome.reason.value_or(IncompatibleReason{-1})), reason);
        QCOMPARE(outcome.capabilities, caps);
        if (code != kUnchecked)
            QCOMPARE(outcome.failureCode, code);
    }

    void modelStartConnectedGatesCapabilities() {
        FakeServer server;
        server.replies = {reply(
            200,
            R"({"selected_version":"api.v1","capabilities":["api.timer-editorial.v1","example.future.v1"]})")};
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
        QSignalSpy spy(&model, &ConnectionModel::stateChanged);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Connected);
        QCOMPARE(recorded(spy).last(), ConnectionState::Connected);
        QVERIFY(model.hasCapability("api.timer-editorial.v1"));
        QVERIFY(!model.hasCapability("example.future.v1"));
        QCOMPARE(model.capabilities(), QStringList{"api.timer-editorial.v1"});
    }

    void modelStartIncompatible() {
        FakeServer server;
        server.replies = {reply(409, example("failure-incompatible-version.json"),
                                "application/json", {kUpgrade})};
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Incompatible);
        QVERIFY(model.reason() == IncompatibleReason::NoMutualVersion);
        QVERIFY(!model.hasCapability("api.timer-editorial.v1"));
        clock.advance(ms(10000)); // Incompatible never retries, automatically or explicitly
        model.retry();
        QCOMPARE(server.calls.size(), 1);
        QCOMPARE(model.state(), ConnectionState::Incompatible);
    }

    void modelTransportLostRenegotiates() {
        FakeServer server;
        server.replies = {negotiatedEmpty()};
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Connected);
        QSignalSpy spy(&model, &ConnectionModel::stateChanged);
        model.transportLost();
        QCOMPARE(recorded(spy), (QList<ConnectionState>{ConnectionState::Reconnecting,
                                                        ConnectionState::Connected}));
        QCOMPARE(server.calls.size(), 2);
        QCOMPARE(server.calls.at(1).path, QStringLiteral("/api/v1/negotiate"));
    }

    void modelLosingConnectionHidesCapabilities() {
        FakeServer server;
        server.replies = {reply(
            200, R"({"selected_version":"api.v1","capabilities":["api.timer-editorial.v1"]})")};
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
        model.start();
        QVERIFY(model.hasCapability("api.timer-editorial.v1"));
        server.replies = {TransportFailure{}};
        model.transportLost();
        QCOMPARE(model.state(), ConnectionState::Offline);
        QVERIFY(!model.hasCapability("api.timer-editorial.v1"));
        QVERIFY(model.capabilities().isEmpty());
    }

    void modelRetryRecovers() {
        FakeServer server;
        server.replies = {TransportFailure{}, negotiatedEmpty()};
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Offline);
        QSignalSpy spy(&model, &ConnectionModel::stateChanged);
        model.retry();
        QCOMPARE(recorded(spy), (QList<ConnectionState>{ConnectionState::Reconnecting,
                                                        ConnectionState::Connected}));
        clock.advance(ms(1000)); // retry() cancelled the pending automatic attempt
        QCOMPARE(server.calls.size(), 2);
        QCOMPARE(model.state(), ConnectionState::Connected);
    }

    void modelAutoRetryAtInterval_data() { addPolicyRows(); }
    void modelAutoRetryAtInterval() {
        QFETCH(int, intervalMs);
        QFETCH(int, attempts);
        FakeServer server;
        server.replies = {TransportFailure{}, negotiatedEmpty()};
        FakeClock clock;
        ConnectionModel model(server, {}, policy(intervalMs, attempts), clock);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Offline);
        clock.advance(ms(intervalMs - 1)); // no POST before the interval
        QCOMPARE(server.calls.size(), 1);
        QCOMPARE(model.state(), ConnectionState::Offline);
        int observed = -1;
        server.onPost = [&] { observed = asInt(model.state()); };
        clock.advance(ms(1)); // first automatic attempt succeeds
        QCOMPARE(server.calls.size(), 2);
        QCOMPARE(observed, asInt(ConnectionState::Reconnecting));
        QCOMPARE(model.state(), ConnectionState::Connected);
    }

    // Exactly `attempts` automatic POSTs; then Offline for good until an explicit retry().
    void modelAutoRetryIsBounded_data() { addPolicyRows(); }
    void modelAutoRetryIsBounded() {
        QFETCH(int, intervalMs);
        QFETCH(int, attempts);
        FakeServer server; // every call fails
        FakeClock clock;
        ConnectionModel model(server, {}, policy(intervalMs, attempts), clock);
        model.start();
        QCOMPARE(model.state(), ConnectionState::Offline);
        for (int attempt = 1; attempt < attempts; ++attempt) {
            clock.advance(ms(intervalMs));
            QCOMPARE(server.calls.size(), 1 + attempt);
            QCOMPARE(model.state(), ConnectionState::Reconnecting);
        }
        clock.advance(ms(intervalMs)); // the last attempt
        QCOMPARE(server.calls.size(), 1 + attempts);
        QCOMPARE(model.state(), ConnectionState::Offline);
        clock.advance(ms(intervalMs * 10));
        QCOMPARE(server.calls.size(), 1 + attempts);
        model.retry(); // explicit retry still works and starts a fresh cycle
        QCOMPARE(server.calls.size(), 2 + attempts);
        QCOMPARE(model.state(), ConnectionState::Offline);
        clock.advance(ms(intervalMs));
        QCOMPARE(server.calls.size(), 3 + attempts);
    }

    // Success on the last attempt connects and restores the full attempt budget.
    void modelAutoRetrySuccessResetsAttempts_data() { addPolicyRows(); }
    void modelAutoRetrySuccessResetsAttempts() {
        QFETCH(int, intervalMs);
        QFETCH(int, attempts);
        FakeServer server;
        for (int i = 0; i < attempts; ++i)
            server.replies.append(TransportFailure{});
        server.replies.append(negotiatedEmpty());
        server.replies.append(TransportFailure{}); // repeats from here on
        FakeClock clock;
        ConnectionModel model(server, {}, policy(intervalMs, attempts), clock);
        model.start();
        for (int attempt = 1; attempt <= attempts; ++attempt)
            clock.advance(ms(intervalMs));
        QCOMPARE(model.state(), ConnectionState::Connected);
        QCOMPARE(server.calls.size(), 1 + attempts);
        model.transportLost();
        QCOMPARE(model.state(), ConnectionState::Offline);
        for (int attempt = 1; attempt <= attempts + 1; ++attempt)
            clock.advance(ms(intervalMs));
        QCOMPARE(server.calls.size(), 2 + 2 * attempts);
        QCOMPARE(model.state(), ConnectionState::Offline);
    }

    void modelRefusesUnboundedPolicy_data() {
        QTest::addColumn<int>("intervalMs");
        QTest::addColumn<int>("attempts");
        QTest::newRow("zero-attempts") << 1000 << 0;
        QTest::newRow("negative-attempts") << 1000 << -1;
        QTest::newRow("zero-interval") << 0 << 2;
        QTest::newRow("negative-interval") << -1 << 2;
    }

    void modelRefusesUnboundedPolicy() {
        QFETCH(int, intervalMs);
        QFETCH(int, attempts);
        FakeServer server;
        FakeClock clock;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 ConnectionModel(server, {}, policy(intervalMs, attempts), clock));
        QCOMPARE(server.calls.size(), 0);
    }

    // One invalid reply (a near-miss selected_version) arriving from each of the five states.
    // Reconnecting is the state in which the reply arrives for the connected and offline rows.
    void modelFailClosedPerState_data() {
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("seenAtPost");
        const auto R = asInt(ConnectionState::Reconnecting);
        QTest::newRow("from-connecting")
            << asInt(ConnectionState::Connecting) << asInt(ConnectionState::Connecting);
        QTest::newRow("from-connected-via-reconnecting") << asInt(ConnectionState::Connected) << R;
        QTest::newRow("from-offline-via-reconnecting") << asInt(ConnectionState::Offline) << R;
        QTest::newRow("from-incompatible") << asInt(ConnectionState::Incompatible) << -1;
    }

    void modelFailClosedPerState() {
        QFETCH(int, from);
        QFETCH(int, seenAtPost);
        const auto start = static_cast<ConnectionState>(from);
        FakeServer server;
        FakeClock clock;
        ConnectionModel model(server, {}, policy(1000, 2), clock);
        if (start == ConnectionState::Connected)
            server.replies = {negotiatedEmpty()};
        if (start == ConnectionState::Incompatible)
            server.replies = {reply(409, example("failure-incompatible-version.json"),
                                    "application/json", {kUpgrade})};
        if (start != ConnectionState::Connecting) {
            model.start();
            QCOMPARE(model.state(), start);
        }
        int observed = -1;
        server.onPost = [&] { observed = asInt(model.state()); };
        server.replies = {reply(200, kNearMissVersion)};
        if (start == ConnectionState::Connecting)
            model.start();
        else if (start == ConnectionState::Connected)
            model.transportLost();
        else
            model.retry();
        const ConnectionState after = model.state();
        QVERIFY(after == ConnectionState::Offline || after == ConnectionState::Incompatible);
        if (seenAtPost != -1)
            QCOMPARE(observed, seenAtPost);
        if (start == ConnectionState::Incompatible) // retry() does not leave Incompatible
            QCOMPARE(server.calls.size(), 1);
        QVERIFY(!model.hasCapability("api.timer-editorial.v1"));
    }

    // Source: owner answer Z (#1154 decision 1154.5): "the RetryPolicy defaults are every 2 s,
    // up to 15 attempts, then Offline with Retry."
    void defaultRetryPolicy() {
        const RetryPolicy defaults = default_retry_policy();
        QCOMPARE(defaults.interval, ms(2000));
        QCOMPARE(defaults.maxAttempts, 15);
    }

    void qtimerClockFiresOnce() {
        QTimerClock clock;
        int fired = 0;
        clock.singleShot(ms(kTimerMs), [&] { ++fired; });
        QCOMPARE(fired, 0); // never inside singleShot()
        QTRY_COMPARE_WITH_TIMEOUT(fired, 1, kGenerousMs);
        QTest::qWait(kQuietMs);
        QCOMPARE(fired, 1);
    }

    void qtimerClockLaterCallReplaces() {
        QTimerClock clock;
        int first = 0;
        int second = 0;
        clock.singleShot(ms(kTimerMs), [&] { ++first; });
        clock.singleShot(ms(kTimerMs), [&] { ++second; });
        QTRY_COMPARE_WITH_TIMEOUT(second, 1, kGenerousMs);
        QTest::qWait(kQuietMs);
        QCOMPARE(first, 0);
        QCOMPARE(second, 1);
    }

    void qtimerClockCancelPreventsFiring() {
        QTimerClock clock;
        int cancelled = 0;
        int later = 0;
        clock.singleShot(ms(kTimerMs), [&] { ++cancelled; });
        clock.cancel();
        QTest::qWait(kQuietMs);
        QCOMPARE(cancelled, 0);
        clock.singleShot(ms(kTimerMs), [&] { ++later; }); // the clock still works after cancel
        QTRY_COMPARE_WITH_TIMEOUT(later, 1, kGenerousMs);
        QCOMPARE(cancelled, 0);
    }

    // The real clock drives one automatic retry; the FakeClock rows above pin the counts.
    void modelQTimerClockRetry() {
        FakeServer server; // empty queue: every POST is a transport failure
        QTimerClock clock;
        ConnectionModel model(server, {}, policy(kTimerMs, 1), clock);
        QSignalSpy spy(&model, &ConnectionModel::stateChanged);
        int observed = -1;
        server.onPost = [&] { observed = asInt(model.state()); };
        model.start();
        QCOMPARE(model.state(), ConnectionState::Offline);
        QCOMPARE(server.calls.size(), 1); // the retry waits for the event loop
        QTRY_COMPARE_WITH_TIMEOUT(server.calls.size(), 2, kGenerousMs);
        QCOMPARE(observed, asInt(ConnectionState::Reconnecting));
        QCOMPARE(server.calls.at(1).path, QStringLiteral("/api/v1/negotiate"));
        QCOMPARE(recorded(spy),
                 (QList<ConnectionState>{ConnectionState::Offline, ConnectionState::Reconnecting,
                                         ConnectionState::Offline}));
        QTest::qWait(kQuietMs); // maxAttempts 1: nothing more is sent
        QCOMPARE(server.calls.size(), 2);
        QCOMPARE(model.state(), ConnectionState::Offline);
    }

    void appearance_data() {
        QTest::addColumn<bool>("systemDark");
        QTest::addColumn<int>("choice"); // -1 keeps the default
        QTest::addColumn<bool>("flipTo");
        QTest::addColumn<int>("expectedChoice");
        QTest::addColumn<bool>("darkBefore");
        QTest::addColumn<bool>("darkAfter");
        QTest::addColumn<int>("darkSignals");
        const int S = int(Appearance::System), L = int(Appearance::Light),
                  D = int(Appearance::Dark);
        // System follows the system appearance immediately.
        QTest::newRow("appearance-default-follows-dark")
            << false << -1 << true << S << false << true << 1;
        QTest::newRow("appearance-default-follows-light")
            << true << -1 << false << S << true << false << 1;
        // An explicit choice ignores the system appearance.
        QTest::newRow("appearance-light-under-dark-system")
            << true << L << false << L << false << false << 1;
        QTest::newRow("appearance-dark-under-light-system")
            << false << D << true << D << true << true << 1;
        QTest::newRow("appearance-system-chosen-again")
            << true << S << false << S << true << false << 1;
    }

    void appearance() {
        QFETCH(bool, systemDark);
        QFETCH(int, choice);
        QFETCH(bool, flipTo);
        QFETCH(int, expectedChoice);
        QFETCH(bool, darkBefore);
        QFETCH(bool, darkAfter);
        QFETCH(int, darkSignals);
        AppearanceModel model(systemDark);
        QSignalSpy spy(&model, &AppearanceModel::darkChanged);
        if (choice != -1)
            model.setAppearance(static_cast<Appearance>(choice));
        QCOMPARE(int(model.appearance()), expectedChoice);
        QCOMPARE(model.dark(), darkBefore);
        model.setSystemDark(flipTo);
        QCOMPARE(model.dark(), darkAfter);
        QCOMPARE(spy.count(), darkSignals);
    }

    void explicitAppearance_data() {
        QTest::addColumn<Appearance>("choice");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<QByteArray>("value");
        QTest::newRow("light") << Appearance::Light << false << QByteArray("light");
        QTest::newRow("dark") << Appearance::Dark << true << QByteArray("dark");
    }

    void explicitAppearance() {
        QFETCH(Appearance, choice);
        QFETCH(bool, dark);
        QFETCH(QByteArray, value);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("profile/preferences.ini");
        AppearanceModel model(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light, path);
        model.setAppearance(choice);
        QCOMPARE(savedValue(fileBytes(path), "appearance"), value);
        AppearanceModel reopened(dark ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark, path);
        QCOMPARE(reopened.appearance(), choice);
        QCOMPARE(reopened.dark(), dark);
    }

    void savedSystemAppearance() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("preferences.ini");
        QVERIFY(seedFile(path, "[General]\nappearance=dark\nother=keep\n"));
        AppearanceModel model(Qt::ColorScheme::Unknown, path);
        QCOMPARE(model.appearance(), Appearance::Dark);
        QVERIFY(model.dark());
        model.setAppearance(Appearance::System);
        QCOMPARE(model.appearance(), Appearance::System);
        QVERIFY(!model.dark());
        const auto bytes = fileBytes(path);
        QCOMPARE(savedValue(bytes, "appearance"), QByteArray("system"));
        QCOMPARE(savedValue(bytes, "other"), QByteArray("keep"));
        AppearanceModel reopened(Qt::ColorScheme::Unknown, path);
        QCOMPARE(reopened.appearance(), Appearance::System);
        QVERIFY(!reopened.dark());
        reopened.setSystemDark(true);
        QVERIFY(reopened.dark());
        QCOMPARE(fileBytes(path), bytes);
    }

    void appearanceFallback_data() {
        QTest::addColumn<QByteArray>("input");
        QTest::addColumn<bool>("blocked");
        QTest::newRow("missing-file") << QByteArray{} << false;
        QTest::newRow("missing-key") << QByteArray("[General]\nother=keep\n") << false;
        QTest::newRow("unknown") << QByteArray("[General]\nappearance=Dark\n") << false;
        QTest::newRow("malformed") << QByteArray("[unfinished\n") << false;
        QTest::newRow("inaccessible") << QByteArray("regular file") << true;
    }

    void appearanceFallback() {
        QFETCH(QByteArray, input);
        QFETCH(bool, blocked);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto firstPath = dir.filePath("first.ini");
        AppearanceModel first(Qt::ColorScheme::Dark, firstPath);
        first.setAppearance(Appearance::Light);
        const auto seed = dir.filePath("second");
        if (!input.isEmpty())
            QVERIFY(seedFile(seed, input));
        const auto path = blocked ? seed + "/preferences.ini" : seed;
        AppearanceModel second(Qt::ColorScheme::Dark, path);
        QCOMPARE(second.appearance(), Appearance::System);
        QVERIFY(second.dark());
        QCOMPARE(QFile::exists(seed), !input.isEmpty());
        QCOMPARE(fileBytes(seed), input);
        second.setAppearance(Appearance::Light);
        QCOMPARE(second.appearance(), Appearance::Light);
        QVERIFY(!second.dark());
        if (blocked) {
            QVERIFY(!QFile::exists(path));
            QCOMPARE(fileBytes(seed), input);
        }
        QCOMPARE(savedValue(fileBytes(firstPath), "appearance"), QByteArray("light"));
        AppearanceModel reopened(Qt::ColorScheme::Dark, firstPath);
        QCOMPARE(reopened.appearance(), Appearance::Light);
        QVERIFY(!reopened.dark());
    }

    void independentAppearances() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto a = dir.filePath("a.ini");
        const auto b = dir.filePath("b.ini");
        AppearanceModel first(Qt::ColorScheme::Dark, a);
        AppearanceModel second(Qt::ColorScheme::Dark, b);
        first.setAppearance(Appearance::Light);
        second.setAppearance(Appearance::Dark);
        QCOMPARE(first.appearance(), Appearance::Light);
        QVERIFY(!first.dark());
        QCOMPARE(second.appearance(), Appearance::Dark);
        QVERIFY(second.dark());
        first.setAppearance(Appearance::System);
        QCOMPARE(first.appearance(), Appearance::System);
        QVERIFY(first.dark());
        QCOMPARE(second.appearance(), Appearance::Dark);
        QVERIFY(second.dark());
        QCOMPARE(savedValue(fileBytes(a), "appearance"), QByteArray("system"));
        QCOMPARE(savedValue(fileBytes(b), "appearance"), QByteArray("dark"));
        AppearanceModel reopenedA(Qt::ColorScheme::Dark, a);
        AppearanceModel reopenedB(Qt::ColorScheme::Dark, b);
        QCOMPARE(reopenedA.appearance(), Appearance::System);
        QCOMPARE(reopenedB.appearance(), Appearance::Dark);
    }

    void language_data() {
        QTest::addColumn<QString>("detected");
        QTest::addColumn<QString>("saved"); // empty: nothing saved
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("connected");
        QTest::newRow("language-detected-de") << "de_DE" << QString() << "de" << "Verbunden";
        QTest::newRow("language-detected-de-ch") << "de_CH" << QString() << "de" << "Verbunden";
        QTest::newRow("language-fallback-en") << "fr_FR" << QString() << "en" << "Connected";
        QTest::newRow("language-saved-en-wins") << "de_DE" << "en" << "en" << "Connected";
        QTest::newRow("language-saved-de-wins") << "en_US" << "de" << "de" << "Verbunden";
    }

    void language() {
        QFETCH(QString, detected);
        QFETCH(QString, saved);
        QFETCH(QString, language);
        QFETCH(QString, connected);
        LanguageModel model(detected, saved.isEmpty() ? std::nullopt : std::optional(saved));
        QCOMPARE(model.language(), language);
        QCOMPARE(qtTrId("connection.status.connected"), connected);
    }

    void languageSwitchesLiveWithoutChangingLocale() {
        const QLocale before;
        LanguageModel model("en_US", std::nullopt);
        QCOMPARE(qtTrId("connection.status.disconnected"), QStringLiteral("Disconnected"));
        QSignalSpy spy(&model, &LanguageModel::languageChanged);
        QVERIFY(model.setLanguage("de"));
        QCOMPARE(model.language(), QStringLiteral("de"));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(qtTrId("connection.status.disconnected"), QStringLiteral("Nicht verbunden"));
        QCOMPARE(QLocale().name(), before.name());
    }

    // #501, L1-L6: the language in the preferences file. L1: a saved choice overrides the device.
    void savedLanguage_data() {
        QTest::addColumn<QString>("detected");
        QTest::addColumn<QString>("saved");
        QTest::addColumn<QString>("connected");
        QTest::newRow("L1-en") << "de_DE" << "en" << "Connected";
        QTest::newRow("L1-de") << "en_US" << "de" << "Verbunden";
    }

    void savedLanguage() {
        QFETCH(QString, detected);
        QFETCH(QString, saved);
        QFETCH(QString, connected);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("preferences.ini");
        const QByteArray seed =
            "[General]\nlanguage=" + saved.toLatin1() + "\nappearance=dark\nother=keep\n";
        QVERIFY(seedFile(path, seed));
        const AppearanceModel appearance(Qt::ColorScheme::Light, path);
        const auto model = LanguageModel::fromPreferences(detected, path);
        QCOMPARE(model->language(), saved);
        QCOMPARE(qtTrId("connection.status.connected"), connected);
        QCOMPARE(appearance.appearance(), Appearance::Dark);
        QCOMPARE(fileBytes(path), seed);
    }

    // L2: choosing the detected language is a choice; detecting or refusing one is not.
    void detectedLanguageChosen() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("profile/preferences.ini");
        {
            const auto model = LanguageModel::fromPreferences("de_CH", path);
            QSignalSpy spy(model.get(), &LanguageModel::languageChanged);
            QCOMPARE(model->language(), QStringLiteral("de"));
            QVERIFY(!model->setLanguage("de_CH"));
            QVERIFY(!QFile::exists(dir.filePath("profile")));
            QVERIFY(model->setLanguage("de"));
            QCOMPARE(spy.count(), 0);
            QCOMPARE(savedKeys(path), QByteArrayList({"de", "", ""}));
        }
        QCOMPARE(LanguageModel::fromPreferences("en_US", path)->language(), QStringLiteral("de"));
    }

    // L3: the file changes under both models; each saves its own key and keeps the others.
    void languageKeepsAppearance() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("preferences.ini");
        const QByteArray seed = "[General]\nappearance=light\n";
        QVERIFY(seedFile(path, seed));
        const QLocale before;
        AppearanceModel appearance(Qt::ColorScheme::Light, path);
        const auto model = LanguageModel::fromPreferences("fr_FR", path);
        QCOMPARE(model->language(), QStringLiteral("en"));
        QCOMPARE(fileBytes(path), seed);
        QVERIFY(seedFile(path, "[General]\nappearance=sepia\nother=keep\n"));
        QSignalSpy spy(model.get(), &LanguageModel::languageChanged);
        QVERIFY(model->setLanguage("de"));
        QCOMPARE(model->language(), QStringLiteral("de"));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(qtTrId("connection.status.connected"), QStringLiteral("Verbunden"));
        QCOMPARE(QLocale().name(), before.name());
        QCOMPARE(savedKeys(path), QByteArrayList({"de", "sepia", "keep"}));
        appearance.setAppearance(Appearance::Dark);
        QCOMPARE(savedKeys(path), QByteArrayList({"de", "dark", "keep"}));
    }

    // L4: the other order, with a language that the program does not know.
    void appearanceKeepsLanguage() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("preferences.ini");
        const QByteArray seed = "[General]\nlanguage=de_CH\nappearance=dark\n";
        QVERIFY(seedFile(path, seed));
        AppearanceModel appearance(Qt::ColorScheme::Dark, path);
        const auto model = LanguageModel::fromPreferences("en_US", path);
        QCOMPARE(model->language(), QStringLiteral("en"));
        QCOMPARE(fileBytes(path), seed);
        QVERIFY(seedFile(path, "[General]\nlanguage=fr\nappearance=dark\nother=keep\n"));
        appearance.setAppearance(Appearance::Light);
        QCOMPARE(savedKeys(path), QByteArrayList({"fr", "light", "keep"}));
        QVERIFY(model->setLanguage("de"));
        QCOMPARE(savedKeys(path), QByteArrayList({"de", "light", "keep"}));
    }

    // L5: without a usable file the choice holds for this session. A rewrite drops the comment.
    void languageWithoutFile_data() {
        QTest::addColumn<QString>("path"); // a leading slash stands for the temporary directory
        QTest::addColumn<QByteArray>("seed");
        const QByteArray sentinel = "; comment\n[General]\nlanguage=de\n";
        QTest::newRow("L5-damaged") << "/file" << QByteArray("[unfinished\n");
        QTest::newRow("L5-blocked") << "/file/child" << QByteArray("regular file");
        QTest::newRow("L5-empty") << "" << sentinel;
        QTest::newRow("L5-relative") << "file" << sentinel;
    }

    void languageWithoutFile() {
        QFETCH(QString, path);
        QFETCH(QByteArray, seed);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        if (path.startsWith('/'))
            path.prepend(dir.path());
        const auto restore =
            qScopeGuard([before = QDir::currentPath()] { QDir::setCurrent(before); });
        QVERIFY(QDir::setCurrent(dir.path()));
        const auto file = dir.filePath("file");
        QVERIFY(seedFile(file, seed));
        const auto model = LanguageModel::fromPreferences("fr_FR", path);
        QCOMPARE(model->language(), QStringLiteral("en"));
        QCOMPARE(fileBytes(file), seed);
        QSignalSpy spy(model.get(), &LanguageModel::languageChanged);
        QVERIFY(model->setLanguage("de"));
        QCOMPARE(model->language(), QStringLiteral("de"));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(qtTrId("connection.status.connected"), QStringLiteral("Verbunden"));
        if (path == file)
            QVERIFY(!fileBytes(file).isEmpty());
        else
            QCOMPARE(fileBytes(file), seed);
        QCOMPARE(QDir(dir.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot),
                 QStringList{"file"});
    }

    // L6: two profiles on one machine.
    void independentLanguages() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto a = dir.filePath("a.ini");
        const auto b = dir.filePath("b.ini");
        QByteArray bytes;
        {
            const auto model = LanguageModel::fromPreferences("de_DE", a);
            QVERIFY(!QFile::exists(a));
            QVERIFY(model->setLanguage("en"));
            bytes = fileBytes(a);
            QCOMPARE(savedValue(bytes, "language"), QByteArray("en"));
        }
        {
            const auto model = LanguageModel::fromPreferences("en_US", b);
            QVERIFY(!QFile::exists(b));
            QVERIFY(model->setLanguage("de"));
            QCOMPARE(savedValue(fileBytes(b), "language"), QByteArray("de"));
            QCOMPARE(fileBytes(a), bytes);
        }
        QCOMPARE(LanguageModel::fromPreferences("de_DE", a)->language(), QStringLiteral("en"));
        QCOMPARE(LanguageModel::fromPreferences("en_US", b)->language(), QStringLiteral("de"));
    }

    // S7 (#2045): a line that Qt cannot read is dropped by the next save and is no failure.
    void damagedLineIsNoFailure() {
        QTemporaryDir dir;
        const auto path = dir.filePath("preferences.ini");
        QVERIFY(seedFile(path, "[General]\nappearance=light\n[extra]\nbroken\n"));
        AppearanceModel appearance(Qt::ColorScheme::Light, path);
        const auto language = LanguageModel::fromPreferences("en_US", path);
        const auto saved = [&] { return fileBytes(path).replace("\r\n", "\n"); };
        appearance.setAppearance(Appearance::Dark);
        QVERIFY(!appearance.saveFailed() && !language->saveFailed());
        QCOMPARE(saved(), QByteArray("[General]\nappearance=dark\n"));
        QVERIFY(language->setLanguage("de"));
        QVERIFY(!appearance.saveFailed() && !language->saveFailed());
        QCOMPARE(saved(), QByteArray("[General]\nappearance=dark\nlanguage=de\n"));
    }
#ifdef Q_OS_LINUX
    // S8 (#2045): a theme that fails only at the write is not saved later with the language. Qt
    // writes beside the target of a link, and there the folder refuses it.
    void lateFailureStaysAFailure() {
        QTemporaryDir dir;
        const auto path = dir.filePath("preferences.ini"), sub = dir.filePath("sub");
        const QByteArray seed = "[General]\nappearance=light\n";
        QVERIFY(QDir().mkdir(sub) && seedFile(sub + "/file", seed) &&
                QFile::link(sub + "/file", path));
        AppearanceModel appearance(Qt::ColorScheme::Light, path);
        const auto language = LanguageModel::fromPreferences("en_US", path);
        const auto usual = QFile::permissions(sub);
        const auto restore = qScopeGuard([&] { QFile::setPermissions(sub, usual); });
        QVERIFY(QFile::setPermissions(sub, QFile::ReadOwner | QFile::ExeOwner));
        appearance.setAppearance(Appearance::Dark);
        QVERIFY(appearance.saveFailed());
        QCOMPARE(fileBytes(path), seed);
        QVERIFY(QFile::setPermissions(sub, usual));
        QVERIFY(language->setLanguage("de"));
        QCOMPARE(fileBytes(path), QByteArray(seed + "language=de\n"));
        QVERIFY(appearance.saveFailed() && !language->saveFailed());
        appearance.setAppearance(Appearance::Light);
        appearance.setAppearance(Appearance::Dark);
        QVERIFY(!appearance.saveFailed());
        QCOMPARE(fileBytes(path), QByteArray("[General]\nappearance=dark\nlanguage=de\n"));
        // Without a saved theme too, and what stands below a key of that name stays.
        const QByteArray below = "[appearance]\ncustom=keep\n";
        QVERIFY(seedFile(sub + "/file", below));
        QVERIFY(QFile::setPermissions(sub, QFile::ReadOwner | QFile::ExeOwner));
        appearance.setAppearance(Appearance::Light);
        QVERIFY(appearance.saveFailed());
        QCOMPARE(fileBytes(path), below);
        QVERIFY(QFile::setPermissions(sub, usual));
        QVERIFY(language->setLanguage("en") && !language->saveFailed());
        QVERIFY(fileBytes(path).contains(below));
        QCOMPARE(AppearanceModel(Qt::ColorScheme::Light, path).appearance(), Appearance::System);
    }
#endif

    // F1 (#501): English words with the German decimal sign in the guided setup and its trial.
    void formatInGuidedSetup() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("preferences.ini");
        const auto seed = formatSeed("en", "de_DE");
        QVERIFY(seedFile(path, seed));
        SetupRig r; // before the model from the file, whose translator has to win
        const auto language = LanguageModel::fromPreferences("de", path);
        QCOMPARE(language->language(), QStringLiteral("en"));
        QCOMPARE(fileBytes(path), seed);
        r.guide.setLanguageModel(*language);
        auto setup = QJsonDocument::fromJson(setupSample().body).object();
        setup["timer_initial_ms"] = "3600000";
        setup["timer_maximum_ms"] = "3610250";
        QVERIFY(r.first(reply(200, QJsonDocument(setup).toJson())));
        auto trial = QJsonDocument::fromJson(trialSample().body).object();
        trial["bits"] = "100";
        trial["matched_rules"] = "1";
        trial["main_delta_ms"] = "10250";
        trial["main_after_ms"] = "3610250";
        trial["score_delta_micro_points"] = "-1000010";
        trial["limited"] = false;
        QVERIFY(r.trial(reply(200, QJsonDocument(trial).toJson())));
        const auto figures = [&r] {
            const auto status = r.guide.status(), result = r.guide.result();
            QStringList said;
            for (auto key : {"initial", "maximum", "maximumMs"})
                said << status[key].toString();
            for (auto key : {"bits", "matched", "change", "after", "score"})
                said << result[key].toString();
            return said.join(" | ");
        };
        for (const auto &[words, no] : {std::pair("en", "No"), {"de", "Nein"}, {"en", "No"}}) {
            QVERIFY(language->setLanguage(words));
            QCOMPARE(figures(), "1:00:00 | 1:00:10,250 | 3610250 | 100 | 1 | +0:00:10,250 | "
                                "1:00:10,250 | -1,00001");
            const auto limited = r.guide.result()["limited"].toString().toLatin1();
            QCOMPARE(qtTrId(limited.constData()), no);
            QCOMPARE(savedKeys(path), QByteArrayList({words, "dark", "keep"}));
            QCOMPARE(savedValue(fileBytes(path), "formatLocale"), QByteArray("de_DE"));
            QVERIFY(r.validSetup && r.get.sent == 1 && r.postTrial.sent == 1);
        }
    }

    // F2 (#501): German words with English dates on the page Time, saved and typed.
    void formatInTime() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("preferences.ini");
        QVERIFY(seedFile(path, formatSeed("de", "en_US")));
        const auto language = LanguageModel::fromPreferences("de_DE", path);
        TimeRig r;
        r.model.setLanguageModel(*language);
        QCOMPARE(r.begin(), kTimeOpen);
        const QString moment = "15 March 2027, 19:00 (UTC+0)";
        QCOMPARE(r.next(timeReply("G end")), timeEndAs(moment));
        r.model.edit();
        QCOMPARE(r.rest(), "[2027-03-15][19:00] " + moment + " | grace [0:02] fresh");
        const QString typed =
            "[1970-01-01][00:00] 1 January 1970, 00:00 (UTC+0) | grace [0:02] fresh";
        QCOMPARE(r.typeEnd("1970-01-01", "00:00"), typed);
        for (auto words : {"en", "de"}) {
            QVERIFY(language->setLanguage(words));
            QCOMPARE(r.at(), timeEndAs(moment));
            QCOMPARE(r.rest(), typed);
        }
        QVERIFY(r.timeValid && r.timeReads == 1 && r.timeSaves.isEmpty());
    }

    // F3 (#501): the live progress takes its points and dates from the file, not from the system.
    void formatInLiveProgress() {
        const auto restore = qScopeGuard([before = QLocale()] { QLocale::setDefault(before); });
        QLocale::setDefault(QLocale::c());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("preferences.ini");
        QVERIFY(seedFile(path, formatSeed("en", "de_DE")));
        const auto language = LanguageModel::fromPreferences("en_US", path);
        TimerRig r(detailsCapabilities());
        ProgressPeer progress;
        FakeClock poll;
        MilestoneViewModel model(
            poll, [&poll] { return poll.now(); }, [] { return QTimeZone(QTimeZone::UTC); });
        model.setLanguageModel(*language);
        model.bind(r.connection, r.login, progress);
        r.signIn();
        auto body = QJsonDocument::fromJson(example("milestone-details.json")).object();
        auto interval = body["interval"].toObject();
        interval["earned_micro_points"] = "500500000";
        body["interval"] = interval;
        body["score_micro_points"] = "1500500000";
        body["remaining_micro_points"] = "499500000";
        QVERIFY(progress.answer(reply(200, QJsonDocument(body).toJson())));
        const auto shown = [&model] {
            const auto display = model.display();
            QStringList said;
            for (auto key : {"score", "previous", "next", "remaining", "fill"})
                said << display[key].toString();
            for (auto key : {"names", "times"})
                said << display[key].toStringList().join(';');
            return said.join(" | ");
        };
        for (auto words : {"en", "de"}) {
            QVERIFY(language->setLanguage(words));
            QCOMPARE(shown(), "1500,5 | 1000 | 2000 | 499,5 | 500500 | Karaoke <3; | "
                              "1. Januar 1970, 00:00;");
        }
        QCOMPARE(progress.routes, QByteArrayList{"details"});
        QCOMPARE(QLocale().name(), QStringLiteral("C"));
    }

    // F4 (#501): an unknown format counts as none and stays in the file.
    void unknownFormat() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("preferences.ini");
        const auto seed = formatSeed("en", "de_BAD");
        QVERIFY(seedFile(path, seed));
        const auto language = LanguageModel::fromPreferences("de", path);
        TimeRig r;
        r.model.setLanguageModel(*language);
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G end")), timeEndAs("15 March 2027, 19:00 (UTC+0)"));
        QCOMPARE(fileBytes(path), seed);
        QVERIFY(language->setLanguage("de"));
        QCOMPARE(r.at(), timeEndAs("15. März 2027, 19:00 (UTC+0)"));
        QCOMPARE(savedKeys(path), QByteArrayList({"de", "dark", "keep"}));
        QCOMPARE(savedValue(fileBytes(path), "formatLocale"), QByteArray("de_BAD"));
        QVERIFY(r.timeValid && r.timeReads == 1 && r.timeSaves.isEmpty());
    }

    // M1 (#501): another format at once in the guided setup and its trial, whatever the language.
    void formatChosenInGuidedSetup() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("preferences.ini");
        QVERIFY(seedFile(path, formatSeed("en", "en_US")));
        SetupRig r; // as in F1
        const auto language = LanguageModel::fromPreferences("de", path);
        r.guide.setLanguageModel(*language);
        auto setup = QJsonDocument::fromJson(setupSample().body).object();
        setup["reporting_currency"] = "CHF";
        setup["timer_initial_ms"] = "3600000";
        setup["timer_maximum_ms"] = "3610250";
        QVERIFY(r.first(reply(200, QJsonDocument(setup).toJson())));
        QVERIFY(r.trial(reply(
            200,
            R"({"simulated":true,"bits":"100","matched_rules":"1","main_delta_ms":"10250","limited":false,)"
            R"("main_after_ms":"3610250","score_delta_micro_points":"-1000010","not_covered":)"
            R"(["other_events","live_state","permissions","milestones","providers"]})")));
        const auto figures = [&r] {
            auto all = r.guide.status();
            all.insert(r.guide.result());
            QStringList said;
            for (auto key : {"currency", "initial", "maximum", "maximumMs", "bits", "matched",
                             "change", "after", "score"})
                said << all[key].toString();
            return said.join(" | ");
        };
        const QString dots = "CHF | 1:00:00 | 1:00:10.250 | 3610250 | 100 | 1 | +0:00:10.250 | "
                             "1:00:10.250 | -1.00001",
                      commas = "CHF | 1:00:00 | 1:00:10,250 | 3610250 | 100 | 1 | +0:00:10,250 | "
                               "1:00:10,250 | -1,00001";
        QSignalSpy words(language.get(), &LanguageModel::languageChanged);
        QCOMPARE(figures(), dots);
        const bool chosen = chooseFormat(*language, "de_DE");
        QCOMPARE(figures(), commas);
        QVERIFY(chosen);
        QSignalSpy told(language.get(), SIGNAL(formatChanged()));
        const auto keeps = [&](const QByteArray &code, const QByteArray &name) {
            return language->property("formatChoice") == QString(name) &&
                   savedKeys(path) == QByteArrayList({code, "dark", "keep"}) &&
                   savedValue(fileBytes(path), "formatLocale") == name && !language->saveFailed();
        };
        for (const auto &[code, no, usual] :
             {std::tuple("en", "No", dots), {"de", "Nein", commas}}) {
            QVERIFY(language->setLanguage(code));
            for (const auto &[name, text] :
                 {std::pair("de_DE", commas), {"en_US", dots}, {"", usual}}) {
                QVERIFY(chooseFormat(*language, name) && keeps(code, name));
                QCOMPARE(figures(), text);
                const auto limited = r.guide.result()["limited"].toString().toLatin1();
                QCOMPARE(qtTrId(limited.constData()), no);
            }
        }
        QVERIFY(!language->formatLocale() && fileBytes(path).contains("\nformatLocale="));
        // A name that is none of the three does nothing.
        QVERIFY(chooseFormat(*language, "de_DE"));
        QVERIFY(!chooseFormat(*language, "de-BAD") && keeps("de", "de_DE"));
        QCOMPARE(words.count(), 1);
        QCOMPARE(told.count(), 6);
        QVERIFY(r.validSetup && r.get.sent == 1 && r.postTrial.sent == 1);
    }

    // M2 (#501): the page Time while its draft is open, and the sign of its durations, which the
    // inputs do not take over.
    void formatChosenInTime() {
        LanguageModel language("en_US", std::nullopt);
        TimeRig r;
        r.model.setLanguageModel(language);
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G end")), timeEndAs("15 March 2027, 19:00 (UTC+0)"));
        r.typeEnd("1970-01-01", "00:00");
        const auto draft = r.draft();
        for (const auto &[name, end, typed] :
             {std::tuple("de_DE", "15. März 2027, 19:00 (UTC+0)", "1. Januar 1970, 00:00 (UTC+0)"),
              {"en_US", "15 March 2027, 19:00 (UTC+0)", "1 January 1970, 00:00 (UTC+0)"}}) {
            chooseFormat(language, name);
            QCOMPARE(r.at(), timeEndAs(end));
            QCOMPARE(r.rest(), "[1970-01-01][00:00] " + QString(typed) + " | grace [0:02] fresh");
            QCOMPARE(r.draft(), draft);
        }
        QVERIFY(r.timeValid && r.timeReads == 1 && r.timeSaves.isEmpty());

        QVERIFY(chooseFormat(language, "de_DE"));
        TimeRig n;
        n.model.setLanguageModel(language);
        QCOMPARE(n.begin(), kTimeOpen);
        QCOMPARE(n.next(timeWith({{"initial_main_ms", "1250"},
                                  {"maximum_main_ms", "1500"},
                                  {"grace_duration_ms", "7750"}})),
                 "offered | 0:00:01,250 | 0:00:01,500 | true | 0:00:07,750 | false | true");
        n.model.edit();
        QCOMPARE(n.draft(), "same | [0:00:01.250][0:00:01.500]");
        QVERIFY(language.setLanguage("de") && chooseFormat(language, "")); // as before any choice
        QVERIFY(n.at().startsWith("offered | 0:00:01.250 | 0:00:01.500 | "));
    }

    // M3 (#501): the sample that is shown, from its exact points, without another read.
    void formatChosenInLiveProgress() {
        const auto restore = qScopeGuard([before = QLocale()] { QLocale::setDefault(before); });
        QLocale::setDefault(QLocale::c());
        LanguageModel language("en_US", std::nullopt);
        TimerRig r(detailsCapabilities());
        ProgressPeer progress;
        FakeClock poll;
        MilestoneViewModel model(
            poll, [&poll] { return poll.now(); }, [] { return QTimeZone(QTimeZone::UTC); });
        model.setLanguageModel(language);
        model.bind(r.connection, r.login, progress);
        r.signIn();
        auto body = QJsonDocument::fromJson(example("milestone-details.json")).object();
        body["interval"] =
            QJsonObject{{"earned_micro_points", "500500000"}, {"span_micro_points", "1000000000"}};
        body["score_micro_points"] = "1500500000";
        body["remaining_micro_points"] = "499500000";
        QVERIFY(progress.answer(reply(200, QJsonDocument(body).toJson())));
        const auto shown = [&model] {
            const auto display = model.display();
            QStringList said;
            for (auto key : {"score", "previous", "next", "remaining", "fill", "percent"})
                said << display[key].toString();
            for (auto key : {"targets", "names", "times"})
                said << display[key].toStringList().join(';');
            return said.join(" | ");
        };
        const QString dots = "1500.5 | 1000 | 2000 | 499.5 | 500500 | 50% | 1000;2000 | "
                             "Karaoke <3; | 1 January 1970, 00:00;",
                      commas = "1500,5 | 1000 | 2000 | 499,5 | 500500 | 50% | 1000;2000 | "
                               "Karaoke <3; | 1. Januar 1970, 00:00;";
        QCOMPARE(shown(), dots);
        for (const auto &[name, text] : {std::pair("de_DE", commas), {"en_US", dots}}) {
            chooseFormat(language, name);
            QCOMPARE(shown(), text);
            QCOMPARE(QLocale().name(), QStringLiteral("C"));
        }
        // Without a choice the points are again as the system had them at the reply.
        QLocale::setDefault(QLocale(QLocale::German));
        QVERIFY(chooseFormat(language, "de_DE") && chooseFormat(language, ""));
        QCOMPARE(shown(), dots);
        QCOMPARE(QLocale().name(), QStringLiteral("de_DE"));
        QCOMPARE(progress.routes, QByteArrayList{"details"});
    }

    // M7 (#501): what does not count as a format. The views then follow the language, as before.
    void savedFormatIsNone_data() {
        QTest::addColumn<QString>("path"); // as in L5
        QTest::addColumn<QByteArray>("seed");
        const auto with = [](const QByteArray &value) {
            return "[General]\nformatLocale=" + value + "\nother=keep\n";
        };
        QTest::newRow("missing") << "/none" << QByteArray("[General]\n");
        QTest::newRow("absent") << "/file" << QByteArray("[General]\nother=keep\n");
        for (const QByteArray value : {"", "de_BAD", "de-DE", "DE_de", "@ByteArray(de_DE)"})
            QTest::newRow(value.isEmpty() ? "empty" : value.constData()) << "/file" << with(value);
        QTest::newRow("damaged") << "/file" << QByteArray("[unfinished\n");
        QTest::newRow("blocked") << "/file/child" << QByteArray("regular file");
        QTest::newRow("no path") << "" << with("de_DE");
        QTest::newRow("relative") << "file" << with("de_DE");
    }
    void savedFormatIsNone() {
        QFETCH(QString, path);
        QFETCH(QByteArray, seed);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto restore = qScopeGuard([folder = QDir::currentPath(), before = QLocale()] {
            QDir::setCurrent(folder);
            QLocale::setDefault(before);
        });
        QLocale::setDefault(QLocale::c());
        QVERIFY(QDir::setCurrent(dir.path()) && seedFile("file", seed));
        if (path.startsWith('/'))
            path.prepend(dir.path());
        const auto language = LanguageModel::fromPreferences("fr_FR", path);
        QVERIFY(!language->formatLocale());
        TimeRig r;
        r.model.setLanguageModel(*language);
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G end")), timeEndAs("15 March 2027, 19:00 (UTC+0)"));
        QCOMPARE(fileBytes("file"), seed);
        QVERIFY(!QFile::exists("none"));
        QVERIFY(language->setLanguage("de"));
        QCOMPARE(r.at(), timeEndAs("15. März 2027, 19:00 (UTC+0)"));
    }

    // #1801, #1817: the whole texts about StreamElements as an optional service (C1), the check of
    // a token (V1) and a refused connection (C3).
    void accountTexts_data() {
        QTest::addColumn<QString>("en");
        QTest::addColumn<QString>("de");
        QTest::newRow("configuration.changed_after_start")
            << R"(The server file changed after the first Start, so the application is unavailable. The server does not say which entry changed. Restore the server file as it was at the first Start.)"
            << R"(Die Serverdatei wurde nach dem ersten Start geändert, deshalb ist die Anwendung nicht verfügbar. Der Server sagt nicht, welcher Eintrag geändert wurde. Stellen Sie die Serverdatei wieder so her, wie sie beim ersten Start war.)";
        QTest::newRow("elements.channel")
            << R"(StreamElements is optional.)" << R"(StreamElements ist optional.)";
        QTest::newRow("elements.invalid")
            << R"(This token cannot be used here. It must have 1 to 2,048 characters, without spaces or umlauts. Nothing was sent.)"
            << R"(Dieses Token ist hier nicht verwendbar. Es muss 1 bis 2.048 Zeichen haben, ohne Leerzeichen und Umlaute. Es wurde nichts gesendet.)";
        QTest::newRow("provider.guide.elements1.expected")
            << R"(If Connection shows “Connected”, keep the setup as it is. Before the first entry, Configured or Token stored shows “No”.)"
            << R"(Steht unter „Verbindung“ „Verbunden“, lassen Sie die Einrichtung unverändert. Vor der ersten Eingabe steht unter „Konfiguriert“ oder unter „Token gespeichert“ „Nein“.)";
        QTest::newRow("provider.guide.shared6.instruction")
            << R"(6. For StreamElements, leave the existing entry and its settlement_policy alone.)"
            << R"(6. Lassen Sie den vorhandenen Eintrag für StreamElements und seinen Wert settlement_policy unverändert.)";
        QTest::newRow("provider.guide.shared6.expected")
            << R"(The entry is the same as in step 1. StreamElements needs nothing new in this file.)"
            << R"(Der Eintrag ist derselbe wie in Schritt 1. Für StreamElements ist in dieser Datei nichts Neues nötig.)";
        QTest::newRow("provider.guide.shared6.help")
            << R"(If the entry changed by mistake, close the editor without saving and start again at step 4. Keep tokens and other secrets out of this file.)"
            << R"(Wurde der Eintrag versehentlich geändert, schließen Sie den Editor ohne zu speichern und beginnen Sie wieder bei Schritt 4. Tokens und andere Geheimnisse gehören nicht in diese Datei.)";
        QTest::newRow("provider.refusal.unauthorized")
            << R"(StreamElements denied access. Check that the JWT is complete and still valid. The server does not try again by itself. To try again, save the JWT again or restart the server.)"
            << R"(StreamElements hat den Zugriff verweigert. Prüfen Sie, ob das JWT vollständig und noch gültig ist. Der Server versucht es nicht von selbst erneut. Speichern Sie dafür das JWT noch einmal oder starten Sie den Server neu.)";
        QTest::newRow("provider.refusal.bad_request")
            << R"(StreamElements rejected the request as invalid. Check for a server update. The server does not try again by itself. To try again, save the JWT again or restart the server.)"
            << R"(StreamElements hat die Anfrage als ungültig abgelehnt. Prüfen Sie, ob ein Serverupdate verfügbar ist. Der Server versucht es nicht von selbst erneut. Speichern Sie dafür das JWT noch einmal oder starten Sie den Server neu.)";
        QTest::newRow("provider.refusal.message_type")
            << R"(StreamElements rejected the message type. Check for a server update. The server does not try again by itself.)"
            << R"(StreamElements hat den Nachrichtentyp abgelehnt. Prüfen Sie, ob ein Serverupdate verfügbar ist. Der Server versucht es nicht von selbst erneut.)";
        QTest::newRow("provider.refusal.internal")
            << R"(StreamElements refused the connection and reported an internal error. The server tries again by itself.)"
            << R"(StreamElements hat die Verbindung abgelehnt und meldet einen internen Fehler. Der Server versucht es von selbst erneut.)";
        QTest::newRow("provider.refusal.deadline")
            << R"(StreamElements refused the connection because authorization timed out. Check the server’s internet connection. The server tries again by itself.)"
            << R"(StreamElements hat die Verbindung abgelehnt. Die Frist für die Autorisierung ist abgelaufen. Prüfen Sie die Internetverbindung des Servers. Der Server versucht es von selbst erneut.)";
        QTest::newRow("provider.refusal.rate_limit")
            << R"(StreamElements refused the connection and reported too many requests. Check whether several servers are trying to connect. The server tries again by itself.)"
            << R"(StreamElements hat die Verbindung abgelehnt und meldet zu viele Anfragen. Prüfen Sie, ob mehrere Server versuchen, sich zu verbinden. Der Server versucht es von selbst erneut.)";
        QTest::newRow("provider.refusal.other")
            << R"(StreamElements refused the connection. The reason is unclear. Check the JWT. The server does not try again by itself. To try again, save the JWT again or restart the server.)"
            << R"(StreamElements hat die Verbindung abgelehnt. Der Grund ist unklar. Prüfen Sie das JWT. Der Server versucht es nicht von selbst erneut. Speichern Sie dafür das JWT noch einmal oder starten Sie den Server neu.)";
        // #1813
        QTest::newRow("provider.refusal.channel_mismatch")
            << R"(StreamElements named a different channel ID than that of the channel in use. No tips are counted. Check that the JWT is from the right channel. The server does not try again by itself. To try again, save the JWT again or restart the server. The channel can be changed only before the first Start.)"
            << R"(StreamElements hat eine andere Kanal-ID genannt als die des verwendeten Kanals. Es werden keine Tips gezählt. Prüfen Sie, ob das JWT zum richtigen Kanal gehört. Der Server versucht es nicht von selbst erneut. Speichern Sie dafür das JWT noch einmal oder starten Sie den Server neu. Der Kanal lässt sich nur vor dem ersten Start ändern.)";
        QTest::newRow("provider.reported_channel") << R"(Channel ID from StreamElements: {id})"
                                                   << R"(Kanal-ID von StreamElements: {id})";
        // #1817, V1: what became of one check of a token, and a service without a setup.
        const auto pair = [](const char *id, const char *en, const char *de) {
            QTest::newRow(id) << QString::fromUtf8(en) << QString::fromUtf8(de);
        };
        pair("elements.rejected", "StreamElements refused the token or access to tips.",
             "StreamElements hat das Token oder den Zugriff auf Tips abgelehnt.");
        pair("elements.timeout", "StreamElements did not answer in time.",
             "StreamElements hat nicht rechtzeitig geantwortet.");
        pair("elements.lost", "The server lost its connection to StreamElements.",
             "Der Server hat die Verbindung zu StreamElements verloren.");
        pair("elements.invalid_reply", "The server could not verify the StreamElements reply.",
             "Der Server konnte die Antwort von StreamElements nicht prüfen.");
        pair("elements.missing_channel", "StreamElements did not name a channel.",
             "StreamElements hat keinen Kanal genannt.");
        pair("elements.cancelled", "The check was cancelled.", "Die Prüfung wurde abgebrochen.");
        pair("elements.first_after_start",
             "You can only add StreamElements before the first Start.",
             "Sie können StreamElements nur vor dem ersten Start hinzufügen.");
        pair("elements.different_after_start",
             "After Start you can only replace the token for the current channel.",
             "Nach dem Start können Sie nur das Token für den aktuellen Kanal ersetzen.");
        pair("elements.failed", "The token could not be checked. Nothing was saved.",
             "Das Token konnte nicht geprüft werden. Es wurde nichts gespeichert.");
        pair("elements.current", "Current channel: {id}", "Aktueller Kanal: {id}");
        pair("elements.use", "Save the channel shown by StreamElements?",
             "Den von StreamElements genannten Kanal speichern?");
        pair("provider.not_set_up", "Not set up", "Nicht eingerichtet");
    }
    void accountTexts() {
        QFETCH(QString, en);
        QFETCH(QString, de);
        LanguageModel model("en_US", std::nullopt);
        QCOMPARE(qtTrId(QTest::currentDataTag()), en);
        QVERIFY(model.setLanguage("de"));
        QCOMPARE(qtTrId(QTest::currentDataTag()), de);
    }

    void languageRefusesUnsupported() {
        LanguageModel model("en_US", std::nullopt);
        QCOMPARE(model.language(), QStringLiteral("en"));
        QVERIFY(!model.setLanguage("fr"));
        QVERIFY(!model.setLanguage("DE"));
        QCOMPARE(model.language(), QStringLiteral("en"));
        QCOMPARE(qtTrId("connection.status.connected"), QStringLiteral("Connected"));
    }

    // K8: a late 401 to a read that a new sign-in cancelled (#2068) changes nothing that is shown,
    // and the read that replaces it has the new sign-in.
    void K8_timer() {
        SignOutPeer peer;
        TimerRig r;
        QVERIFY(r.observe(active()));
        r.wake.advance(ms(1000));
        r.login.bindSignOut(peer);
        r.server.loginReplies = {loginAgain()};
        r.wire.bearer = bearerAgain();
        QCOMPARE(r.login.renew(QString(8, 'p')), LoginModel::Renewal::Renewed);
        QVERIFY(r.wire.late);
        QVERIFY(r.wire.reading());
        std::exchange(r.wire.late, {})(reply(401, {}));
        QCOMPARE(r.login.state(), LoginModel::State::SignedIn);
        QCOMPARE(peer.signOuts, 0);
        QCOMPARE(r.timer.readErrorId(), "");
        QCOMPARE(r.timer.statusId(), "timer.status.running");
        QVERIFY(r.wire.read(active()));
        QCOMPARE(r.timer.statusId(), "timer.status.running");
    }
    void K8_milestones() {
        SignOutPeer peer;
        ProgressRig r;
        QVERIFY(r.begin() && r.deliver(2));
        r.poll.advance(ms(1000));
        denyLate(r, peer, r.progress.pending, r.progress.bearer);
        QCOMPARE(r.model.statusId(), "");
        QVERIFY(r.model.view());
        QVERIFY(r.next(progressExample(2)));
    }
    void K8_providers() {
        SignOutPeer peer;
        ProviderRig r;
        QVERIFY(r.first());
        r.poll.advance(ms(1000));
        denyLate(r, peer, r.peer.current, r.peer.bearer);
        QCOMPARE(r.model.statusId(), "");
        QVERIFY(!r.model.rows().isEmpty());
        QVERIFY(r.next(providers()));
    }
    void K8_overlayLinks() {
        SignOutPeer peer;
        OverlayRig r;
        QVERIFY(r.first("active 4"));
        r.poll.advance(ms(1000));
        denyLate(r, peer, r.linkPending, r.linkBearer);
        QCOMPARE(r.at(), "active replace revoke on");
        QVERIFY(r.read(linkStates("active 4")));
    }
    void K8_guidedSetup() {
        SignOutPeer peer;
        SetupRig r;
        QVERIFY(r.first());
        r.poll.advance(ms(1000));
        denyLate(r, peer, r.get.pending, r.setupBearer);
        QCOMPARE(r.guide.statusId(), "");
        QVERIFY(!r.guide.status().isEmpty());
        QVERIFY(r.next(setupSample()) && r.validSetup);
    }
    // The trial has no answer then, and it is not sent again.
    void K8_guidedTrial() {
        SignOutPeer peer;
        SetupRig r;
        QVERIFY(r.first());
        r.guide.submit();
        denyLate(r, peer, r.postTrial.pending, r.setupBearer);
        QCOMPARE(r.guide.trialId(), "guided.trial_unavailable");
        QVERIFY(r.next(setupSample()) && r.validSetup);
        QCOMPARE(r.postTrial.sent, 1);
    }

    // #1762: the time settings, against a scripted peer. The rows are the pull request's table.
    void TimeM1_offer() {
        TimeRig other("api.setup-time.v10"), r;
        QCOMPARE(other.begin(), "in, 0, absent");
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
    }

    void TimeM2_unusable_data() {
        QTest::addColumn<QByteArray>("part");
        QTest::addColumn<QByteArray>("wrong");
        const auto row = [](const char *name, QByteArray part, QByteArray wrong) {
            QTest::newRow(name) << part << wrong;
        };
        row("extra key", "{", R"({"extra":"1",)");
        row("no reuse", R"("grace_reuse":"fresh",)", "");
        row("revision twice", R"("revision":"0")", R"("revision":"0","revision":"0")");
        row("initial as a number", R"("3600000")", "3600000");
        row("initial 0", R"("3600000")", R"("0")");
        row("revision 01", R"("revision":"0")", R"("revision":"01")");
        row("end too large", R"(end_utc_ms":null)", R"(end_utc_ms":"9223372036854775808")");
        row("maximum below initial", R"(maximum_main_ms":null)", R"(maximum_main_ms":"1")");
        row("confirmation", R"("end_mode":"grace")", R"("end_mode":"confirmation")");
        row("editable as a string", R"("editable":true)", R"("editable":"true")");
    }
    void TimeM2_unusable() {
        QFETCH(QByteArray, part);
        QFETCH(QByteArray, wrong);
        auto body = example("setup-time.json");
        QCOMPARE(body.count(part), 1);
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        QCOMPARE(r.next(reply(200, body.replace(part, wrong))), "offered | time.protocol");
        QCOMPARE(r.next(timeReply("G")), kTimeG);
    }

    void TimeM3_expiry() {
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        r.poll.advance(ms(1000));
        QCOMPARE(r.timeReads, 2);
        r.poll.advance(ms(2000));
        QCOMPARE(r.at(), kTimeG);
        r.poll.advance(ms(1));
        QCOMPARE(r.at(), "offered | time.unavailable");
        QCOMPARE(r.timeReads, 2);
        QCOMPARE(r.next(timeReply("N")), kTimeN);
    }

    // Z1: the clock goes forward and back in Berlin. Z2: both ends of the range at UTC+5:45.
    void TimeZ1Z2_zone_data() {
        QTest::addColumn<QString>("end"); // empty: every number at its limit
        QTest::addColumn<QString>("expected");
        const auto row = [](const char *name, const char *end, const char *expected) {
            QTest::newRow(name) << end << QString("offered | ") + expected;
        };
        row("Z1 before the gap", "1711846799999",
            "1:00 | 2024-03-31 | 01:59:59.999 | 31 March 2024, 01:59:59.999 (UTC+1) | true | 0:02 "
            "| false | true");
        row("Z1 after the gap", "1711846800000",
            "1:00 | 2024-03-31 | 03:00 | 31 March 2024, 03:00 (UTC+2) | true | 0:02 | false | "
            "true");
        row("Z1 first 02:30", "1729989000000",
            "1:00 | 2024-10-27 | 02:30 | 27 October 2024, 02:30 (UTC+2) | true | 0:02 | false | "
            "true");
        row("Z1 second 02:30", "1729992600000",
            "1:00 | 2024-10-27 | 02:30 | 27 October 2024, 02:30 (UTC+1) | true | 0:02 | false | "
            "true");
        row("Z2 zero", "0",
            "1:00 | 1970-01-01 | 05:45 | 1 January 1970, 05:45 (UTC+5:45) | false | 0:00 | true | "
            "true");
        row("Z2 largest", "",
            "2562047788015:12:55.807 | 2562047788015:12:55.807 | 292278994-08-17 | 12:57:55.807 | "
            "17 August 292278994, 12:57:55.807 (UTC+5:45) | false | 2562047788015:12:55.807 | "
            "true | true");
    }
    void TimeZ1Z2_zone() {
        QFETCH(QString, end);
        QFETCH(QString, expected);
        auto answer = timeReply(end.isEmpty() ? "largest" : "G");
        auto body = QJsonDocument::fromJson(answer.body).object();
        if (!end.isEmpty())
            body["hard_end_utc_ms"] = end;
        if (end == u"0") {
            body["end_mode"] = "immediate";
            body["grace_duration_ms"] = "0";
            body["grace_reuse"] = "shared";
        }
        TimeRig r;
        r.zone = end.size() > 1 ? berlin() : quarterToSix();
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(reply(200, QJsonDocument(body).toJson())), expected);
    }

    void TimeZ3_denied_data() {
        QTest::addColumn<bool>("renewed");
        QTest::newRow("present session") << false;
        QTest::newRow("earlier session") << true;
    }
    void TimeZ3_denied() {
        QFETCH(bool, renewed);
        SignOutPeer peer;
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        r.poll.advance(ms(1000));
        if (renewed) {
            denyLate(r, peer, r.timePending, r.timeBearer);
            QCOMPARE(r.at(), kTimeG);
            QCOMPARE(r.next(timeReply("N")), kTimeN);
        } else {
            QCOMPARE(r.next(reply(401, {})), "absent");
            QCOMPARE(r.login.state(), LoginModel::State::SignedOut);
        }
    }

    void TimeZ4_lost() {
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        const auto offer = std::exchange(r.server.replies, {});
        QCOMPARE(r.next(TransportFailure{}), "offered | time.unavailable");
        r.server.replies = offer;
        r.reconnect.advance(ms(2000));
        QCOMPARE(r.at(), "offered | time.loading");
        r.model.detach();
        QCOMPARE(r.timeLate.size(), 1);
        QSignalSpy changes(&r.model, &TimeSetupModel::changed);
        r.timeLate.first()(timeReply("N"));
        QCOMPARE(r.at(), "absent");
        QCOMPARE(changes.size(), 0);
        QCOMPARE(r.timeReads, 3);
    }

    void TimeZ10_noZone() {
        TimeRig r;
        r.zone = QTimeZone();
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        QCOMPARE(r.next(timeReply("G end")), "offered | time.unavailable");
    }

    // #1763: the draft and the save, against the same peer. The rows are the brief's table.
    void TimeM4_save() {
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        r.session.advance(std::chrono::minutes(5));
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        QCOMPARE(r.type("0:00:01", "0:00:01.500"), "save | " + kTyped);
        r.poll.advance(ms(1000));
        QCOMPARE(r.timeReads, 2);
        r.model.save();
        r.model.save();
        const QString saving = "offered | time.saving / saving | " + kTyped;
        r.model.change("9:00", "");
        r.model.discard();
        QCOMPARE(r.at() + " / " + r.draft(), saving);
        QCOMPARE(r.timeLate.size(), 1);
        r.timeLate.first()(timeReply("G"));
        QCOMPARE(r.at() + " / " + r.draft(), saving);
        QCOMPARE(r.timeSaves.size(), 1);
        const auto first = timeSaveId(r.timeSaves[0], kSaveD);
        QVERIFY2(!first.isEmpty(), "not the one exact save");

        QCOMPARE(r.saved(timeSaved("1")), "offered | time.loading / none | time.saved");
        QCOMPARE(r.timeReads, 3);
        QCOMPARE(r.after(timeReply("D at 1")), kTimeD + " / none | time.saved");
        QCOMPARE(r.type("0:00:01", ""), "save | [0:00:01][]");
        r.model.save();
        QCOMPARE(r.timeSaves.size(), 2);
        const auto second = timeSaveId(r.timeSaves[1], "1000 null null grace 120000 fresh 1");
        QVERIFY2(!second.isEmpty() && second != first, "not the next exact save");
        QCOMPARE(logins(r.server), 1);
    }

    void TimeM8_refused_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("code");
        QTest::addColumn<QString>("message");
        const auto row = [](int status, const char *code, const char *message) {
            QTest::addRow("%d %s", status, code) << status << QByteArray(code) << QString(message);
        };
        row(400, "invalid_encoding", "time.encoding");
        row(400, "invalid_json", "time.encoding");
        row(400, "invalid_primitive", "time.invalid");
        row(403, "", "time.forbidden"); // the real port passes no body of a 403 on
        row(405, "invalid_primitive", "time.unsupported");
        row(406, "invalid_primitive", "time.unsupported");
        row(415, "invalid_primitive", "time.unsupported");
        row(413, "resource_limit", "time.large");
        row(431, "resource_limit", "time.large");
    }
    void TimeM8_refused() {
        QFETCH(int, status);
        QFETCH(QByteArray, code);
        QFETCH(QString, message);
        TimeRig r;
        QCOMPARE(r.drafted(), kTimeG + " / save | " + kTyped);
        r.model.save();
        const auto kept = "frozen | " + kTyped + " | " + message;
        QCOMPARE(r.saved(code.isEmpty() ? reply(status, {}) : timeRefused(status, code)),
                 "offered | time.loading / " + kept);
        QCOMPARE(r.after(timeReply("503")), "offered | time.unavailable / " + kept);
        QCOMPARE(r.timeSaves.size(), 1);
        QCOMPARE(logins(r.server), 1);
    }

    void TimeM9_conflict_data() {
        QTest::addColumn<QString>("answer");
        QTest::addColumn<QString>("facts");
        QTest::addColumn<QString>("message");
        QTest::newRow("changed") << "G at 1" << kTimeG << " | time.changed";
        QTest::newRow("locked") << "G locked" << kTimeLocked << "";
    }
    void TimeM9_conflict() {
        QFETCH(QString, answer);
        QFETCH(QString, facts);
        QFETCH(QString, message);
        TimeRig r;
        QCOMPARE(r.drafted(), kTimeG + " / save | " + kTyped);
        r.model.save();
        QCOMPARE(r.saved(timeRefused(409, "conflict")),
                 "offered | time.loading / frozen | " + kTyped + " | time.conflict");
        QCOMPARE(r.after(timeReply(answer)), facts + " / compare | " + kTyped + message);
        r.model.save();
        r.model.discard();
        QCOMPARE(r.at() + " / " + r.draft(), facts + " / none");
        QCOMPARE(r.timeSaves.size(), 1);
    }

    void TimeM10_unsure_data() {
        QTest::addColumn<HttpReply>("answer"); // status 0: the connection is lost
        QTest::addColumn<QString>("known");    // what is then said about the settings
        QTest::newRow("503 unavailable") << unavailable() << "time.unavailable";
        QTest::newRow("503 outcome_unknown") << unknownOutcome() << "time.loading";
        QTest::newRow("truncated") << reply(200, R"({"revision":"1")") << "time.loading";
        QTest::newRow("revision 2") << timeSaved("2") << "time.loading";
        QTest::newRow("lost") << HttpReply{} << "time.unavailable";
    }
    void TimeM10_unsure() {
        QFETCH(HttpReply, answer);
        QFETCH(QString, known);
        TimeRig r;
        QCOMPARE(r.drafted(), kTimeG + " / save | " + kTyped);
        r.model.save();
        const auto unsure = "frozen | " + kTyped + " | time.unsure";
        if (answer.status) {
            QCOMPARE(r.saved(answer), "offered | " + known + " / " + unsure);
        } else {
            const auto offer = std::exchange(r.server.replies, {});
            QCOMPARE(r.saved(TransportFailure{}), "offered | " + known + " / " + unsure);
            r.server.replies = offer;
            r.reconnect.advance(ms(2000));
            QCOMPARE(r.at() + " / " + r.draft(), "offered | time.loading / " + unsure);
        }
        QCOMPARE(r.after(timeReply("G")), kTimeG + " / save | " + kTyped + " | time.unsure");
        QCOMPARE(r.timeSaves.size(), 1);
        r.model.save();
        QCOMPARE(r.timeSaves.size(), 2);
        QVERIFY2(!timeSaveId(r.timeSaves[0], kSaveD).isEmpty(), "not the exact save");
        QVERIFY2(r.timeSaves[1] == r.timeSaves[0], "not the same save again");
        QCOMPARE(r.saved(unavailable()), "offered | time.unavailable / " + unsure);
        QCOMPARE(r.after(timeReply("D at 1")),
                 kTimeD + " / compare | " + kTyped + " | time.unsure | time.changed");
        r.model.save();
        QCOMPARE(r.timeSaves.size(), 2);
    }

    void TimeM11_elsewhere_data() {
        QTest::addColumn<QByteArray>("part");
        QTest::addColumn<QByteArray>("other");
        QTest::addColumn<QString>("initial");
        QTest::newRow("revision") << QByteArray(R"("0")") << QByteArray(R"("1")") << "1:00";
        QTest::newRow("initial") << QByteArray("3600000") << QByteArray("7200000") << "2:00";
    }
    void TimeM11_elsewhere() {
        QFETCH(QByteArray, part);
        QFETCH(QByteArray, other);
        QFETCH(QString, initial);
        auto body = example("setup-time.json");
        QCOMPARE(body.count(part), 1);
        TimeRig r;
        QCOMPARE(r.drafted(), kTimeG + " / save | " + kTyped);
        r.next(reply(200, body.replace(part, other)));
        QCOMPARE(r.draft(), "compare | " + kTyped + " | time.changed");
        r.model.save();
        QCOMPARE(r.timeSaves.size(), 0);
        r.model.discard();
        r.model.edit();
        QCOMPARE(r.draft(), "same | [" + initial + "][]");
    }

    void TimeM12_denied_data() {
        QTest::addColumn<QString>("request");
        for (const char *request : {"poll", "save", "poll of the earlier session"})
            QTest::newRow(request) << request;
    }
    void TimeM12_denied() {
        QFETCH(QString, request);
        SignOutPeer peer;
        TimeRig r;
        QCOMPARE(r.drafted(), kTimeG + " / save | " + kTyped);
        if (request == u"save") {
            r.model.save();
            QCOMPARE(r.saved(reply(401, {})), "absent / none");
        } else if (request == u"poll") {
            QCOMPARE(r.after(reply(401, {})), "absent / none");
        } else {
            r.poll.advance(ms(1000));
            denyLate(r, peer, r.timePending, r.timeBearer);
            QCOMPARE(r.at() + " / " + r.draft(), kTimeG + " / save | " + kTyped);
            QCOMPARE(r.after(timeReply("G")), kTimeG + " / save | " + kTyped);
            QCOMPARE(r.timeSaves.size(), 0);
            return;
        }
        QCOMPARE(r.login.state(), LoginModel::State::SignedOut);
    }

    void TimeM13_late() {
        TimeRig r;
        QCOMPARE(r.drafted(), kTimeG + " / save | " + kTyped);
        r.model.save();
        const auto unsure = " / frozen | " + kTyped + " | time.unsure";
        const auto offer = std::exchange(r.server.replies, {});
        r.connection.transportLost();
        QCOMPARE(r.at() + " / " + r.draft(), "offered | time.unavailable" + unsure);
        r.server.replies = offer;
        r.reconnect.advance(ms(2000));
        QVERIFY(r.timeSaveLate);
        r.timeSaveLate(timeSaved("1"));
        QCOMPARE(r.at() + " / " + r.draft(), "offered | time.loading" + unsure);
        r.model.detach();
        QCOMPARE(r.timeLate.size(), 1);
        r.timeLate.first()(timeReply("G"));
        QCOMPARE(r.at() + " / " + r.draft(), "absent / none");
        QCOMPARE(r.timeSaves.size(), 1);
    }

    void TimeP1_input_data() {
        QTest::addColumn<QString>("initial");
        QTest::addColumn<QString>("maximum");
        QTest::addColumn<QString>("wrong");
        for (const char *text :
             {"", "12", "0:00", "-1:00", "1:60", "0:00:60", "0:00:00.1", "2562047788015:12:55.808"})
            QTest::addRow("initial '%s'", text)
                << text << "0:00:01.500" << "timeInitial | time.duration";
        QTest::newRow("maximum too low") << "0:00:01" << "0:00:00.999"
                                         << "timeMaximum | time.minimum";
    }
    void TimeP1_input() {
        QFETCH(QString, initial);
        QFETCH(QString, maximum);
        QFETCH(QString, wrong);
        TimeRig r;
        const auto kept = "save | [" + initial + "][" + maximum + ']';
        QCOMPARE(r.drafted(timeReply("G"), initial, maximum), kTimeG + " / " + kept);
        r.model.save();
        QCOMPARE(r.at() + " / " + r.draft(), kTimeG + " / " + kept + " | " + wrong);
        QCOMPARE(r.timeSaves.size(), 0);
    }

    // P2: what was not edited goes back as it came, and every digit arrives.
    void TimeP2_smallest() {
        TimeRig r;
        QCOMPARE(r.drafted(timeReply("G"), "0:00:00,001", "0:00:00,001"),
                 kTimeG + " / save | [0:00:00,001][0:00:00,001]");
        r.model.save();
        QVERIFY(!timeSaveId(r.timeSaves.value(0), "1 1 null grace 120000 fresh 0").isEmpty());
        QCOMPARE(r.saved(timeSaved("1")), "offered | time.loading / none | time.saved");
        auto body = timeReply("G at 1").body;
        body.replace(R"("3600000")", R"("1")")
            .replace(R"("maximum_main_ms": null)", R"("maximum_main_ms": "1")");
        QCOMPARE(r.next(reply(200, body)),
                 "offered | 0:00:00.001 | 0:00:00.001 | true | 0:02 | false | true");
        QCOMPARE(r.type("0:00:00.001", ""), "save | [0:00:00.001][]");
        r.model.save();
        QVERIFY(!timeSaveId(r.timeSaves.value(1), "1 null null grace 120000 fresh 1").isEmpty());
    }
    void TimeP2_berlin() {
        TimeRig r;
        r.zone = berlin();
        auto body = example("setup-time.json");
        body.replace(R"(end_utc_ms":null)", R"(end_utc_ms":"1729992600000")");
        const QString facts =
            "offered | 1:00 | 2024-10-27 | 02:30 | 27 October 2024, 02:30 (UTC+1) "
            "| true | 0:02 | false | true";
        QCOMPARE(r.drafted(reply(200, body), "1:00", "2:00"), facts + " / save | [1:00][2:00]");
        r.model.save();
        QCOMPARE(r.timeSaves.size(), 1);
        QVERIFY(!timeSaveId(r.timeSaves[0], "3600000 7200000 1729992600000 grace 120000 fresh 0")
                     .isEmpty());
    }
    void TimeP2_largest() {
        const QString most = "2562047788015:12:55.807", less = "2562047788015:12:55.806";
        const QString both = '[' + less + "][" + most + ']';
        const QString members = "9223372036854775806 9223372036854775807 9223372036854775807 "
                                "immediate 9223372036854775807 shared ";
        TimeRig r;
        const auto read = r.drafted(timeReply("largest at 9223372036854775806"), less, most);
        QCOMPARE(read.section(" / ", 1), "save | " + both);
        r.model.save();
        QVERIFY(!timeSaveId(r.timeSaves.value(0), members + "9223372036854775806").isEmpty());
        QCOMPARE(r.saved(timeSaved("9223372036854775807")),
                 "offered | time.loading / none | time.saved");
        r.next(timeReply("largest"));
        QCOMPARE(r.type(less, most), "save | " + both);
        r.model.save();
        QVERIFY(!timeSaveId(r.timeSaves.value(1), members + "9223372036854775807").isEmpty());
        QCOMPARE(r.saved(unavailable()),
                 "offered | time.unavailable / frozen | " + both + " | time.unsure");
    }

    void TimeP3_frozen_data() {
        QTest::addColumn<QString>("reason");
        QTest::newRow("too old") << "time.unavailable";
        QTest::newRow("403") << "time.denied";
    }
    void TimeP3_frozen() {
        QFETCH(QString, reason);
        TimeRig r;
        QCOMPARE(r.drafted(), kTimeG + " / save | " + kTyped);
        r.poll.advance(ms(1000));
        r.poll.advance(ms(2000));
        QCOMPARE(r.at() + " / " + r.draft(), kTimeG + " / save | " + kTyped);
        QStringList heard;
        connect(&r.model, &TimeSetupModel::changed, this, [&] { heard << r.at(); });
        if (reason == u"time.denied")
            r.next(reply(403, {}));
        else
            r.poll.advance(ms(1));
        QCOMPARE(heard, QStringList("offered | " + reason));
        r.model.save();
        QCOMPARE(r.draft(), "frozen | " + kTyped);
        QCOMPARE(r.after(timeReply("G")), kTimeG + " / save | " + kTyped);
        QCOMPARE(r.timeSaves.size(), 0);
    }

    void TimeP4_renewed() {
        SignOutPeer peer;
        TimeRig r;
        QCOMPARE(r.drafted(), kTimeG + " / save | " + kTyped);
        r.model.save();
        denyLate(r, peer, r.timeSavePending, r.timeBearer);
        QCOMPARE(r.at() + " / " + r.draft(),
                 "offered | time.loading / frozen | " + kTyped + " | time.unsure");
        QCOMPARE(r.after(timeReply("G")), kTimeG + " / save | " + kTyped + " | time.unsure");
        QCOMPARE(r.timeSaves.size(), 1);
    }

    void TimeP5_corrected() {
        TimeRig r;
        QCOMPARE(r.drafted(), kTimeG + " / save | " + kTyped);
        r.model.save();
        r.saved(timeRefused(404, "invalid_primitive"));
        r.next(timeReply("G"));
        QCOMPARE(r.draft(), "save | " + kTyped + " | time.unsupported");
        QCOMPARE(r.type("0:00:01.250", "0:00:01.500"), "save | [0:00:01.250][0:00:01.500]");
        r.model.save();
        QCOMPARE(r.timeSaves.size(), 2);
        const auto id = timeSaveId(r.timeSaves[1], "1250 1500 null grace 120000 fresh 0");
        QVERIFY2(!id.isEmpty() && id != timeSaveId(r.timeSaves[0], kSaveD), "not a new save");
    }

    void TimeP6_locked() {
        TimeRig r;
        QCOMPARE(r.drafted(timeReply("G locked")), kTimeLocked + " / none");
        r.model.save();
        QCOMPARE(r.at() + " / " + r.draft(), kTimeLocked + " / none");
        QCOMPARE(r.timeSaves.size(), 0);
    }

    // R1762-1: the menu hears of the offer alone, so that a page in the making is left alone.
    void TimeP7_offer() {
        TimeRig r;
        const auto *meta = r.model.metaObject();
        QSignalSpy offers(&r.model,
                          meta->property(meta->indexOfProperty("offered")).notifySignal());
        QVERIFY(offers.isValid());
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(offers.size(), 1);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        r.model.enter();
        QCOMPARE(r.at(), "offered | time.loading");
        QCOMPARE(offers.size(), 1);
        r.model.detach();
        QCOMPARE(offers.size(), 2);
    }

    // #1679: the hard end and the settings at zero, in the same draft. The rows are the brief's
    // table. Members of a save stand in the order of the contract, its revision last.
    void TimeM5_largest() {
        const QString most = "2562047788015:12:55.807", limits = '[' + most + "][" + most + ']';
        const QString moment = "17 August 292278994, 07:12:55.807 (UTC+0)";
        const QString end = "[292278994-08-17][07:12:55.807] " + moment + " | ";
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeWith({{"hard_end_utc_ms", "9223372036854775807"},
                                  {"revision", "9223372036854775806"}})),
                 "offered | 1:00 | 292278994-08-17 | 07:12:55.807 | " + moment +
                     " | true | 0:02 | false | true");
        QCOMPARE(r.type(most, most), "save | " + limits);
        QCOMPARE(r.typeZero(false, most, true), end + "immediate [" + most + "] shared");
        r.model.save();
        QVERIFY(r.sent(1, "9223372036854775807 9223372036854775807 9223372036854775807 immediate "
                          "9223372036854775807 shared 9223372036854775806"));
        QCOMPARE(r.saved(timeSaved("9223372036854775807")),
                 "offered | time.loading / none | time.saved");
        QCOMPARE(r.next(timeReply("largest")), "offered | " + most + " | " + most +
                                                   " | 292278994-08-17 | 07:12:55.807 | " + moment +
                                                   " | false | " + most + " | true | true");
        QCOMPARE(r.typeZero(false, most, false), end + "immediate [" + most + "] fresh");
        r.model.save();
        QVERIFY(r.sent(2, "9223372036854775807 9223372036854775807 9223372036854775807 immediate "
                          "9223372036854775807 fresh 9223372036854775807"));
        QCOMPARE(r.saved(unavailable()),
                 "offered | time.unavailable / frozen | " + limits + " | time.unsure");
        QVERIFY(r.timePending);
    }

    void TimeM6_limits_data() {
        QTest::addColumn<QString>("initial");
        QTest::addColumn<QString>("maximum");
        QTest::addColumn<QString>("wrong");
        for (const char *text : {"0:00", "-1:00", "1:60", "2562047788015:12:55.808"})
            QTest::newRow(text) << text << "0:00:01.500" << "timeInitial | time.duration";
        QTest::newRow("maximum below") << "0:00:01" << "0:00:00.001"
                                       << "timeMaximum | time.minimum";
    }
    void TimeM6_limits() {
        QFETCH(QString, initial);
        QFETCH(QString, maximum);
        QFETCH(QString, wrong);
        TimeRig r;
        const auto kept = kTimeN + " / save | [" + initial + "][" + maximum + ']';
        QCOMPARE(r.drafted(timeReply("N"), initial, maximum), kept);
        r.model.save();
        QCOMPARE(r.at() + " / " + r.draft(), kept + " | " + wrong);
        QCOMPARE(r.timeSaves.size(), 0);
    }

    // A maximum that is no duration is not the empty one, which means no limit. G has none, so
    // emptying it there leaves nothing to save until another entry changes.
    void TimeM6_maximum_data() {
        QTest::addColumn<QString>("answer");
        QTest::addColumn<QString>("facts");
        QTest::addColumn<QString>("initial");
        QTest::addColumn<QString>("emptied");
        QTest::addColumn<QString>("last");
        QTest::addColumn<QString>("members");
        QTest::newRow("N") << "N" << kTimeN << "0:00:01" << "save | [0:00:01][]" << "0:00:01"
                           << "1000 null null grace 7000 shared 0";
        QTest::newRow("G") << "G" << kTimeG << "1:00" << "same | [1:00][]" << "0:00:02"
                           << "2000 null null grace 120000 fresh 0";
    }
    void TimeM6_maximum() {
        QFETCH(QString, answer);
        QFETCH(QString, facts);
        QFETCH(QString, initial);
        QFETCH(QString, emptied);
        QFETCH(QString, last);
        QFETCH(QString, members);
        TimeRig r;
        const auto kept = facts + " / save | [" + initial + "][12]";
        QCOMPARE(r.drafted(timeReply(answer), initial, "12"), kept);
        r.model.save();
        QCOMPARE(r.at() + " / " + r.draft(), kept + " | timeMaximum | time.duration");
        QCOMPARE(r.timeSaves.size(), 0);
        QCOMPARE(r.type(initial, ""), emptied);
        r.type(last, "");
        r.model.save();
        QVERIFY(r.sent(1, members));
    }

    void TimeM7_smallest() {
        const QString first = "[1970-01-01][00:00] 1 January 1970, 00:00 (UTC+0) | ";
        TimeRig r;
        QCOMPARE(r.drafted(timeReply("N"), "0:00:00,001", "0:00:00,001"),
                 kTimeN + " / save | [0:00:00,001][0:00:00,001]");
        QCOMPARE(r.typeEnd("1970-01-01", "00:00"), first + "grace [0:00:07] shared");
        QCOMPARE(r.typeZero(false, "0:00", true), first + "immediate [0:00] shared");
        r.model.save();
        QVERIFY(r.sent(1, "1 1 0 immediate 0 shared 0"));
        QCOMPARE(r.saved(timeSaved("1")), "offered | time.loading / none | time.saved");
        QCOMPARE(r.next(timeWith({{"initial_main_ms", "1"},
                                  {"maximum_main_ms", "1"},
                                  {"hard_end_utc_ms", "0"},
                                  {"end_mode", "immediate"},
                                  {"grace_duration_ms", "0"},
                                  {"grace_reuse", "shared"},
                                  {"revision", "1"}})),
                 "offered | 0:00:00.001 | 0:00:00.001 | 1970-01-01 | 00:00 | 1 January 1970, 00:00 "
                 "(UTC+0) | false | 0:00 | true | true");
        QCOMPARE(r.type("0:00:00.001", ""), "save | [0:00:00.001][]");
        QCOMPARE(r.typeEnd("", ""), "[][] | immediate [0:00] shared");
        r.model.save();
        QVERIFY(r.sent(2, "1 null null immediate 0 shared 1"));
        QVERIFY(timeSaveId(r.timeSaves[0], "1 1 0 immediate 0 shared 0") !=
                timeSaveId(r.timeSaves[1], "1 null null immediate 0 shared 1"));
    }

    // A new hard end: what is typed, the moment that is shown and the one that is sent.
    void TimeE_entered_data() {
        QTest::addColumn<QTimeZone>("zone");
        QTest::addColumn<QString>("date");
        QTest::addColumn<QString>("clock");
        QTest::addColumn<QString>("moment");
        QTest::addColumn<QString>("utc");
        const auto row = [](const char *name, const QTimeZone &zone, const char *date,
                            const char *clock, const char *moment, const char *utc) {
            QTest::newRow(name) << zone << QString(date) << QString(clock) << QString(moment)
                                << QString(utc);
        };
        row("E1 repeated hour", berlin(), "2024-10-27", "02:30", "27 October 2024, 02:30 (UTC+2)",
            "1729989000000");
        row("E2 skipped hour", berlin(), "2024-03-31", "02:30", "31 March 2024, 03:30 (UTC+2)",
            "1711848600000");
        row("E3 local date and UTC apart", quarterToSix(), "1970-01-01", "05:45:00.123",
            "1 January 1970, 05:45:00.123 (UTC+5:45)", "123");
        row("E8 earliest", QTimeZone::UTC, "1970-01-01", "00:00", "1 January 1970, 00:00 (UTC+0)",
            "0");
        row("E9 latest", QTimeZone::UTC, "9999-12-31", "23:59:59.999",
            "31 December 9999, 23:59:59.999 (UTC+0)", "253402300799999");
    }
    void TimeE_entered() {
        QFETCH(QTimeZone, zone);
        QFETCH(QString, date);
        QFETCH(QString, clock);
        QFETCH(QString, moment);
        QFETCH(QString, utc);
        TimeRig r;
        r.zone = zone;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        QCOMPARE(r.typeEnd(date, clock),
                 '[' + date + "][" + clock + "] " + moment + " | grace [0:02] fresh");
        QCOMPARE(r.draft(), "save | [1:00][]");
        r.model.save();
        QVERIFY(r.sent(1, "3600000 null " + utc + " grace 120000 fresh 0"));
    }

    void TimeE_refused_data() {
        QTest::addColumn<QTimeZone>("zone");
        QTest::addColumn<QString>("date");
        QTest::addColumn<QString>("clock");
        QTest::addColumn<QString>("wrong");
        const auto row = [](const char *name, const char *date, const char *clock,
                            const char *wrong, const QTimeZone &zone = QTimeZone::UTC) {
            QTest::newRow(name) << zone << QString(date) << QString(clock) << QString(wrong);
        };
        row("M6 no such day", "2023-02-29", "12:00", "timeDate | time.date");
        row("M6 before 1970", "1969-12-31", "23:59:59.999", "timeDate | time.date");
        row("M6 after 9999", "292278994-08-17", "07:12:55.808", "timeDate | time.date");
        row("E5 date alone", "2027-03-15", "", "timeClock | time.date");
        row("E5 time alone", "", "20:00", "timeDate | time.date");
        row("E12 24:00", "1970-01-01", "24:00", "timeClock | time.date");
        row("E12 one digit after the point", "1970-01-01", "00:00:00.1", "timeClock | time.date");
        row("E12 one ms before 1970 in UTC", "1970-01-01", "05:44:59.999", "timeClock | time.date",
            quarterToSix());
        row("E13 no zone", "2027-03-15", "20:00", "timeClock | time.zone_error", QTimeZone());
    }
    void TimeE_refused() {
        QFETCH(QTimeZone, zone);
        QFETCH(QString, date);
        QFETCH(QString, clock);
        QFETCH(QString, wrong);
        TimeRig r;
        r.zone = zone;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        const auto kept = '[' + date + "][" + clock + "] | grace [0:02] fresh";
        QCOMPARE(r.typeEnd(date, clock), kept);
        r.model.save();
        QCOMPARE(r.at() + " / " + r.draft(), kTimeG + " / save | [1:00][] | " + wrong);
        QCOMPARE(r.rest(), kept);
        QCOMPARE(r.timeSaves.size(), 0);
    }

    void TimeE4_cleared() {
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        const QString moment = "15 March 2027, 19:00 (UTC+0)";
        QCOMPARE(r.next(timeReply("G end")), "offered | 1:00 | 2027-03-15 | 19:00 | " + moment +
                                                 " | true | 0:02 | false | true");
        r.model.edit();
        QCOMPARE(r.rest(), "[2027-03-15][19:00] " + moment + " | grace [0:02] fresh");
        QCOMPARE(r.typeEnd("", ""), "[][] | grace [0:02] fresh");
        r.model.save();
        QVERIFY(r.sent(1, "3600000 null null grace 120000 fresh 0"));
    }

    // E6, E7: a hard end that nobody edits goes back to the millisecond, also from the second of
    // two equal hours and from beyond the years that can be entered.
    void TimeE6_untouched() {
        const QString moment = "27 October 2024, 02:30:00.123 (UTC+1)";
        TimeRig r;
        r.zone = berlin();
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeWith({{"hard_end_utc_ms", "1729992600123"}})),
                 "offered | 1:00 | 2024-10-27 | 02:30:00.123 | " + moment +
                     " | true | 0:02 | false | true");
        QCOMPARE(r.typeZero(true, "0:02", true),
                 "[2024-10-27][02:30:00.123] " + moment + " | grace [0:02] shared");
        r.model.save();
        QVERIFY(r.sent(1, "3600000 null 1729992600123 grace 120000 shared 0"));
    }
    void TimeE7_untouched() {
        const QString most = "2562047788015:12:55.807";
        const QString moment = "17 August 292278994, 12:57:55.807 (UTC+5:45)";
        TimeRig r;
        r.zone = quarterToSix();
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("largest at 0")),
                 "offered | " + most + " | " + most + " | 292278994-08-17 | 12:57:55.807 | " +
                     moment + " | false | " + most + " | true | true");
        QCOMPARE(r.typeZero(true, most, true),
                 "[292278994-08-17][12:57:55.807] " + moment + " | grace [" + most + "] shared");
        r.model.save();
        QVERIFY(r.sent(1, "9223372036854775807 9223372036854775807 9223372036854775807 grace "
                          "9223372036854775807 shared 0"));
    }

    // The draft keeps the zone it began with, and says so; the next one has the new zone.
    void TimeE10_zoneChanged() {
        const QString typed =
            "[2027-03-15][20:01] 15 March 2027, 20:01 (UTC+1) | grace [0:02] fresh";
        const QString moved = "offered | 1:00 | 2027-03-16 | 00:45 | 16 March 2027, 00:45 "
                              "(UTC+5:45) | true | 0:02 | false | true";
        TimeRig r;
        r.zone = berlin();
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G end")),
                 "offered | 1:00 | 2027-03-15 | 20:00 | 15 March 2027, 20:00 (UTC+1) | true | 0:02 "
                 "| false | true");
        QCOMPARE(r.typeEnd("2027-03-15", "20:01"), typed);
        r.zone = quarterToSix();
        QCOMPARE(r.after(timeReply("G end")), moved + " / save | [1:00][] | time.zone_changed");
        QCOMPARE(r.rest(), typed);
        r.model.save();
        QVERIFY(r.sent(1, "3600000 null 1805137260000 grace 120000 fresh 0"));
        r.saved(timeRefused(400, "invalid_primitive"));
        r.next(timeReply("G end"));
        r.model.discard();
        r.model.edit();
        QCOMPARE(r.draft(), "same | [1:00][]");
        QCOMPARE(r.rest(),
                 "[2027-03-16][00:45] 16 March 2027, 00:45 (UTC+5:45) | grace [0:02] fresh");
    }

    void TimeE11_retyped() {
        const QString zero = " | grace [0:02] fresh";
        TimeRig r;
        r.zone = berlin();
        QCOMPARE(r.begin(), kTimeOpen);
        r.next(timeWith({{"hard_end_utc_ms", "1729992600000"}}));
        r.model.edit();
        QCOMPARE(r.rest(), "[2024-10-27][02:30] 27 October 2024, 02:30 (UTC+1)" + zero);
        QCOMPARE(r.typeEnd("2024-10-27", "02:31"),
                 "[2024-10-27][02:31] 27 October 2024, 02:31 (UTC+2)" + zero);
        QCOMPARE(r.typeEnd("2024-10-27", "02:30"),
                 "[2024-10-27][02:30] 27 October 2024, 02:30 (UTC+2)" + zero);
        QCOMPARE(r.draft(), "save | [1:00][]");
        r.model.save();
        QVERIFY(r.sent(1, "3600000 null 1729989000000 grace 120000 fresh 0"));
    }

    void TimeC1_period_data() {
        QTest::addColumn<QString>("period");
        for (const char *text : {"", "12", "-1:00", "2562047788015:12:55.808"})
            QTest::addRow("period '%s'", text) << text;
    }
    void TimeC1_period() {
        QFETCH(QString, period);
        const QString facts = "offered | 1:00 | false | 0:02 | false | true";
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeWith({{"end_mode", "immediate"}})), facts);
        const auto kept = "[][] | immediate [" + period + "] fresh";
        QCOMPARE(r.typeZero(false, period, false), kept);
        r.model.save();
        QCOMPARE(r.at() + " / " + r.draft(),
                 facts + " / save | [1:00][] | timePeriod | time.grace_error");
        QCOMPARE(r.rest(), kept);
        QCOMPARE(r.timeSaves.size(), 0);
    }

    void TimeC2_noPeriod() {
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        QCOMPARE(r.typeZero(false, "0:00", true), "[][] | immediate [0:00] shared");
        r.model.save();
        QVERIFY(r.sent(1, "3600000 null null immediate 0 shared 0"));
        QCOMPARE(r.saved(timeSaved("1")), "offered | time.loading / none | time.saved");
        QCOMPARE(r.next(timeWith({{"end_mode", "immediate"},
                                  {"grace_duration_ms", "0"},
                                  {"grace_reuse", "shared"},
                                  {"revision", "1"}})),
                 "offered | 1:00 | false | 0:00 | true | true");
        QCOMPARE(r.typeZero(true, "0:00", true), "[][] | grace [0:00] shared");
        r.model.save();
        QVERIFY(r.sent(2, "3600000 null null grace 0 shared 1"));
    }

    void TimeC3_retry() {
        const QString fresh = "3600000 null null grace 7001 fresh 0";
        const QString again = kTimeG + " / save | [1:00][] | time.unsure";
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        QCOMPARE(r.typeZero(true, "0:02:00", false), "[][] | grace [0:02:00] fresh");
        QCOMPARE(r.draft(), "same | [1:00][]");
        r.model.save();
        QCOMPARE(r.timeSaves.size(), 0);
        QCOMPARE(r.typeZero(true, "0:00:07,001", false), "[][] | grace [0:00:07,001] fresh");
        r.model.save();
        QVERIFY(r.sent(1, fresh));
        r.saved(unavailable());
        QCOMPARE(r.after(timeReply("G")), again);
        r.model.save();
        QVERIFY2(r.sent(2, fresh) && r.timeSaves[1] == r.timeSaves[0], "not the same save again");
        r.saved(unavailable());
        QCOMPARE(r.after(timeReply("G")), again);
        QCOMPARE(r.typeZero(true, "0:00:07,001", true), "[][] | grace [0:00:07,001] shared");
        r.model.save();
        const QString other = "3600000 null null grace 7001 shared 0";
        QVERIFY(r.sent(3, other));
        QVERIFY(timeSaveId(r.timeSaves[2], other) != timeSaveId(r.timeSaves[1], fresh));
    }

    void TimeC4_elsewhere() {
        const QString facts = "offered | 1:00 | true | 0:00 | false | true";
        TimeRig r;
        QCOMPARE(r.begin(), kTimeOpen);
        QCOMPARE(r.next(timeReply("G")), kTimeG);
        QCOMPARE(r.typeZero(true, "0:02", true), "[][] | grace [0:02] shared");
        QCOMPARE(r.after(timeWith({{"grace_duration_ms", "0"}})),
                 facts + " / compare | [1:00][] | time.changed");
        QCOMPARE(r.typeZero(false, "0:03", false), "[][] | grace [0:02] shared");
        r.model.save();
        r.model.discard();
        QCOMPARE(r.at() + " / " + r.draft(), facts + " / none");
        QCOMPARE(r.timeSaves.size(), 0);
    }

    // #1784: the rules in force. D rows read and spell one reply, M rows use a scripted peer. They
    // are the brief's table.
    void RulesD_read_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QStringList>("expected");
        const auto example = rulesReply("G").body;
        const QStringList protocol{"none: time.protocol"}, unknown{"none: rules.unknown"};
        const auto row = [](const char *name, const QByteArray &body, const QStringList &expected) {
            QTest::newRow(name) << body << expected;
        };
        row("D1 G", example, kRulesG);
        row("D1 E0", rulesReply("E0").body, {"6530"});
        row("D2 Pair", rulesPair("9223372036854775807", "-9223372036854775808").body,
            {"7061",
             QString("61@31 | Alpha | <b>A</b>\ne") + QChar(0x301) +
                 " | on | 9223372036854775807 | 1 | #2 | 616464@31 milliseconds 6d61696e -0.40 | "
                 "63@31 micro_points 70 1.20e+03",
             "62@31 | Beta |  | off | -9223372036854775808 | 1 | "});
        row("D3 name twice", rulesWith(R"("name":)", R"("name":"A","name":)"), protocol);
        row("D3 extra member", rulesWith(R"("definitions")", R"("a":"1","definitions")"), protocol);
        row("D3 no group key", rulesWith(R"("exclusive_group_ref":null,)", ""), protocol);
        row("D3 enabled as text", rulesWith("true", R"("true")"), protocol);
        row("D3 priority as a number", rulesWith(R"("0")", "0"), protocol);
        row("D3 priority 01", rulesWith(R"("0")", R"("01")"), protocol);
        const auto alpha = ruleLike("61", "Alpha");
        row("D3 reference twice", rulesOf("7061", {alpha, ruleLike("61", "Beta")}).body, protocol);
        row("D3 exclusion", rulesWith(R"(rule_refs":[])", R"(rule_refs":["62"])"), protocol);
        auto wrong = alpha;
        wrong["triggers"] = QJsonObject();
        row("D3 triggers as an object", rulesOf("7061", {wrong}).body, protocol);
        row("D3 blank target", rulesWith(R"("6d61696e")", R"("")"), protocol);
        row("D3 no condition", rulesWith(R"(common_condition":[])", R"(common_condition":null)"),
            protocol);
        row("D4 kind of change", rulesWith("delta", "future"), unknown);
        row("D4 unit", rulesWith("milliseconds", "future"), unknown);
        row("D5 largest", example.leftJustified(65536, ' '), kRulesG);
        row("D5 one more", example.leftJustified(65537, ' '), protocol);
    }
    void RulesD_read() {
        QFETCH(QByteArray, body);
        QTEST(rulesIn(reply(200, body)), "expected");
    }

    // One change in the words of both languages: row, unit and amount, then what is said.
    void RulesD_amount_data() {
        QTest::addColumn<QString>("said");
        for (const auto *row :
             {"D6 milliseconds 60000 | Time +0:01:00 | Zeit +0:01:00",
              "D6 milliseconds -60000 | Time -0:01:00 | Zeit -0:01:00",
              "D6 milliseconds 0 | Time 0:00:00 | Zeit 0:00:00",
              "D6 milliseconds -0 | Time 0:00:00 | Zeit 0:00:00",
              "D6 milliseconds 9223372036854775807 | Time +2562047788015:12:55.807 | "
              "Zeit +2562047788015:12:55,807",
              "D6 milliseconds 9223372036854775808 | Time 9223372036854775808 ms | "
              "Zeit 9223372036854775808 ms",
              "D7 micro_points 1000000 | Points +1 | Punkte +1",
              "D7 micro_points -1000000 | Points -1 | Punkte -1",
              "D7 micro_points 0 | Points 0 | Punkte 0", "D7 micro_points -0 | Points 0 | Punkte 0",
              "D7 micro_points 9223372036854775807 | Points +9223372036854.775807 | "
              "Punkte +9223372036854,775807",
              "D7 micro_points 9223372036854775808 | Points 9223372036854775808 millionths of a "
              "point | Punkte 9223372036854775808 Millionstel eines Punkts",
              "D8 milliseconds -0.40 | Time -0.40 ms | Zeit -0.40 ms",
              "D8 milliseconds -0e0 | Time -0e0 ms | Zeit -0e0 ms",
              "D8 micro_points 1.20e+03 | Points 1.20e+03 millionths of a point | "
              "Punkte 1.20e+03 Millionstel eines Punkts",
              // #1785 (R1784-2): the lowest number of 64 bits and the one below it.
              "D6 milliseconds -9223372036854775808 | Time -2562047788015:12:55.808 | "
              "Zeit -2562047788015:12:55,808",
              "D6 milliseconds -9223372036854775809 | Time -9223372036854775809 ms | "
              "Zeit -9223372036854775809 ms",
              "D7 micro_points -9223372036854775808 | Points -9223372036854.775808 | "
              "Punkte -9223372036854,775808",
              "D7 micro_points -9223372036854775809 | Points -9223372036854775809 millionths of a "
              "point | Punkte -9223372036854775809 Millionstel eines Punkts"})
            QTest::newRow(row) << QString(row);
    }
    void RulesD_amount() {
        QFETCH(QString, said);
        const auto given = said.section(" | ", 0, 0).split(' ');
        LanguageModel language("en_US", std::nullopt);
        QStringList words{given.join(' ')};
        for (const auto &locale : {"en", "de"}) {
            QVERIFY(language.setLanguage(locale));
            const auto change =
                rules_json::display({"61", "31", given[1], "70", given[2]}, QLocale(locale));
            const auto word = [&change](const char *key) {
                const auto id = change[key].toString().toLatin1();
                return id.isEmpty() ? QString() : qtTrId(id.constData());
            };
            words << QStringList{word("nameId"), change["amount"].toString(), word("unitId")}
                         .join(' ')
                         .trimmed();
        }
        QCOMPARE(words.join(" | "), said);
    }

    void RulesM0_notOffered() {
        RulesRig r("api.setup-rules.v10");
        QCOMPARE(r.begin(), "in, 0, absent / 0, absent");
    }

    void RulesM1_expiry() {
        RulesRig r;
        QCOMPARE(r.begin(), kRulesOpen);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        r.poll.advance(ms(1000));
        QCOMPARE(r.rulesReads, 2);
        r.poll.advance(ms(2000));
        QCOMPARE(r.at(), kShownG);
        r.poll.advance(ms(1));
        QCOMPARE(r.at(), "offered | time.unavailable");
        QCOMPARE(r.rulesReads, 2);
        QCOMPARE(r.next(rulesReply("Pair")), kShownPair);
    }

    void RulesM2_refused_data() {
        QTest::addColumn<QString>("expected"); // after the status and the code of the refusal
        for (auto name :
             {"400 invalid_encoding time.encoding", "400 invalid_json time.encoding",
              "400 invalid_primitive time.invalid", "405 invalid_primitive time.unsupported",
              "406 invalid_primitive time.unsupported", "431 resource_limit time.large",
              "503 unavailable time.unavailable", "503 {} time.protocol", "403  time.denied"})
            QTest::newRow(name) << QString(name);
    }
    void RulesM2_refused() {
        QFETCH(QString, expected);
        const auto parts = expected.split(' ');
        const int status = parts[0].toInt();
        const auto code = parts[1].toLatin1();
        RulesRig r;
        QCOMPARE(r.begin(), kRulesOpen);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(r.next(code.size() < 3 ? reply(status, code) : timeRefused(status, code)),
                 "offered | " + parts[2]);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(r.rulesReads, 3);
    }

    void RulesM3_denied_data() {
        QTest::addColumn<bool>("renewed");
        QTest::newRow("present session") << false;
        QTest::newRow("earlier session") << true;
    }
    void RulesM3_denied() {
        QFETCH(bool, renewed);
        SignOutPeer peer;
        RulesRig r;
        QCOMPARE(r.begin(), kRulesOpen);
        if (renewed) {
            denyLate(r, peer, r.rulesPending, r.rulesBearer);
            QCOMPARE(r.rulesReads, 2);
            QCOMPARE(r.next(rulesReply("G")), kShownG);
        } else {
            QCOMPARE(r.next(reply(401, {})), "absent");
            QCOMPARE(r.login.state(), LoginModel::State::SignedOut);
        }
    }

    void RulesM4_lost_data() {
        QTest::addColumn<bool>("answered");
        QTest::newRow("no reply") << false;
        QTest::newRow("status 0") << true;
    }
    void RulesM4_lost() {
        QFETCH(bool, answered);
        TimerRig other(negotiatedWith({"api.login.v1", kRules}));
        RulesPeer peer;
        other.signIn();
        QCOMPARE(other.login.state(), LoginModel::State::SignedIn);
        RulesRig r;
        QCOMPARE(r.begin(), kRulesOpen);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        const auto offer = std::exchange(r.server.replies, {});
        QCOMPARE(r.next(answered ? TransportResult(HttpReply{}) : TransportFailure{}),
                 "offered | time.unavailable");
        r.server.replies = offer;
        r.reconnect.advance(ms(2000));
        QCOMPARE(r.at(), "offered | time.loading");
        r.model.detach();
        QCOMPARE(r.rulesLate.size(), 1);
        QVERIFY(r.rulesValid); // #1785 (R1784-2): the third read too
        r.model.bind(other.connection, other.login, peer);
        r.model.enter();
        QCOMPARE(peer.rulesReads, 1);
        QSignalSpy changes(&r.model, &RulesSetupModel::changed);
        r.rulesLate.first()(rulesReply("G"));
        QCOMPARE(changes.size(), 0);
        QCOMPARE(r.at(), "offered | time.loading");
        QVERIFY(peer.rulesAnswer(rulesReply("E0")));
        QCOMPARE(r.at(), "offered | rules.empty");
        QCOMPARE(r.rulesReads, 3);
        r.model.detach(); // before the other rig and its peer go
    }

    void RulesM5_onlyOpen() {
        RulesRig r;
        r.signIn();
        r.poll.advance(ms(4000));
        QCOMPARE(r.at(), "offered");
        QCOMPARE(r.rulesReads, 0);
        QCOMPARE(r.begin(), kRulesOpen);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        r.poll.advance(ms(1000));
        QCOMPARE(r.rulesReads, 2);
        r.model.leave();
        QCOMPARE(r.rulesLate.size(), 1);
        QCOMPARE(r.at(), "offered");
        QVERIFY(!r.poll.scheduled());
        r.rulesLate.first()(rulesReply("Pair"));
        r.poll.advance(ms(4000));
        QCOMPARE(r.at(), "offered");
        QCOMPARE(r.rulesReads, 2);
        r.model.enter();
        QCOMPARE(r.at(), "offered | time.loading");
        QCOMPARE(r.rulesReads, 3);
        QVERIFY(r.rulesValid);
    }

    // #1785: when a rule applies. The A rows are what is said of a whole condition, the D rows
    // what is refused. They are the brief's table.
    void RulesA_when_data() {
        QTest::addColumn<QJsonObject>("rule");
        QTest::addColumn<QString>("en");
        QTest::addColumn<QString>("de");
        const auto rule = [](const QJsonArray &common, const QJsonArray &triggers) {
            return ruleWhen("61", "When", common, triggers);
        };
        QTest::newRow("A1 example")
            << ruleLike("61", "When")
            << QString("* Subscription | Subscription tier equal to [1000] | * Cheer | Bits at "
                       "least 100")
            << QString("* Abonnement | Abostufe gleich [1000] | * Cheer | Bits mindestens 100");

        auto kinds = allKinds();
        kinds << trigger("cheer", {leaf("count", "bits", "greater", "0")});
        QTest::newRow("A2 every kind")
            << rule({}, kinds)
            << QString(
                   "* Subscription | * Gift bundle | * Cheer | * Payment received | * Payment "
                   "confirmed | * Refund | * Support total changed | * Chat command | * Manual "
                   "adjustment | * Schedule | * Timer expired | * Milestone reached | * Modifier "
                   "started | * Modifier expired | * Named event | * Cheer | Bits greater than 0")
            << QString("* Abonnement | * Geschenkpaket | * Cheer | * Zahlung eingegangen | * "
                       "Zahlung bestätigt | * Erstattung | * Gesamtsumme geändert | * Chatbefehl | "
                       "* Manuelle Korrektur | * Zeitplan | * Timer abgelaufen | * Meilenstein "
                       "erreicht | * Modifikator aktiviert | * Modifikator abgelaufen | * "
                       "Benanntes Ereignis | * Cheer | Bits größer als 0");

        QTest::newRow("A3 nested")
            << rule(nestedTree(), {mostGifts()})
            << QString("1 All | 1.1 At least one | 1.1.1 Not | 1.1.1.1 Not equal to Provider [p] "
                       "Source account [a] Person ID [u] | 1.1.2 Provider equal to [] | 1.2 Paused "
                       "equal to No | * Gift bundle | Gifts at most 18446744073709551615")
            << QString(
                   "1 Alle | 1.1 Mindestens eine | 1.1.1 Nicht | 1.1.1.1 Ungleich Anbieter [p] "
                   "Quellkonto [a] Personenkennung [u] | 1.1.2 Anbieter gleich [] | 1.2 Pausiert "
                   "gleich Nein | * Geschenkpaket | Geschenke höchstens 18446744073709551615");

        QTest::newRow("A4 numbers")
            << ruleOfNumbers("61", "When")
            << QString("1 All | 1.1 Source time (UTC ms) equal to -9223372036854775808 | 1.2 "
                       "Arrival time (UTC ms) equal to 9223372036854775807 | 1.3 Source time equal "
                       "to 1970-01-02 00:00:00.123 UTC | 1.4 Main time left greater than "
                       "+0:01:00.001 | 1.5 Grace left less than 0:00:00 | 1.6 Score at least +1.2 "
                       "| * Manual adjustment | Adjustment equal to -0:01:00")
            << QString("1 Alle | 1.1 Quellzeit (UTC ms) gleich -9223372036854775808 | 1.2 "
                       "Eingangszeit (UTC ms) gleich 9223372036854775807 | 1.3 Quellzeit gleich "
                       "1970-01-02 00:00:00.123 UTC | 1.4 Restzeit größer als +0:01:00,001 | 1.5 "
                       "Restliche Nachfrist kleiner als 0:00:00 | 1.6 Punktestand mindestens +1,2 "
                       "| * Manuelle Korrektur | Korrektur gleich -0:01:00");

        const auto arrival = [](const char *value) {
            return leaf("integer", "arrival_utc_ms", "equal", value);
        };
        QTest::newRow("A4b ends of the calendar")
            << rule(group("any",
                          {arrival("0"), arrival("253402300799999"), arrival("253402300800000")}),
                    {trigger("schedule")})
            << QString("1 At least one | 1.1 Arrival time equal to 1970-01-01 00:00:00.000 UTC | "
                       "1.2 Arrival time equal to 9999-12-31 23:59:59.999 UTC | 1.3 Arrival time "
                       "(UTC ms) equal to 253402300800000 | * Schedule")
            << QString("1 Mindestens eine | 1.1 Eingangszeit gleich 1970-01-01 00:00:00.000 UTC | "
                       "1.2 Eingangszeit gleich 9999-12-31 23:59:59.999 UTC | 1.3 Eingangszeit "
                       "(UTC ms) gleich 253402300800000 | * Zeitplan");

        QTest::newRow("A5 money and text")
            << rule({leaf("text", "actor_display_name", "equal", ownText())},
                    {trigger("payment_received", {money("source_amount", "less", "-0.40", "EUR")}),
                     trigger("support_aggregate_change",
                             {money("aggregate_amount", "equal", "1.20e+03", "USD")}),
                     trigger("subscription",
                             {money("subscription_valuation", "greater", "2.00", "CHF")})})
            << QString("Display name equal to [ <b>&</b>\ne") + QChar(0x301) +
                   " ] | * Payment received | Original amount less than -0.40 EUR | * Support "
                   "total changed | Total amount equal to 1.20e+03 USD | * Subscription | "
                   "Subscription value greater than 2.00 CHF"
            << QString("Anzeigename gleich [ <b>&</b>\ne") + QChar(0x301) +
                   " ] | * Zahlung eingegangen | Ursprungsbetrag kleiner als -0.40 EUR | * "
                   "Gesamtsumme geändert | Gesamtbetrag gleich 1.20e+03 USD | * Abonnement | "
                   "Abowert größer als 2.00 CHF";
        // Beside the table: the last three words, and a text that starts with U+FEFF.
        const auto marked = QChar(0xfeff) + QString("x");
        QTest::newRow("A5b unequal and marked")
            << rule(
                   group("all", {leaf("count", "bits", "not_equal", "0"), person("equal", marked)}),
                   {trigger("cheer")})
            << QString("1 All | 1.1 Bits not equal to 0 | 1.2 Equal to Provider [p] Source account "
                       "[a] Person ID [") +
                   marked + "] | * Cheer"
            << QString("1 Alle | 1.1 Bits ungleich 0 | 1.2 Gleich Anbieter [p] Quellkonto [a] "
                       "Personenkennung [") +
                   marked + "] | * Cheer";

        const auto text = [](const char *field) { return leaf("text", field, "equal", "x"); };
        const auto flag = [](const char *field) { return leaf("flag", field, "equal", true); };
        QTest::newRow("A6 every other field")
            << rule(group("all",
                          {text("source_account"), text("connection_ref"),
                           state("timer_lifecycle", "ready"), state("timer_lifecycle", "active"),
                           state("timer_lifecycle", "finished"), state("countdown_phase", "main"),
                           state("countdown_phase", "grace")}),
                    {trigger("subscription", {text("subscription_classification")}),
                     trigger("payment_received",
                             group("all",
                                   {text("payment_kind"), state("payment_evidence", "unconfirmed"),
                                    state("payment_evidence", "confirmed"),
                                    state("payment_evidence", "not_applicable")})),
                     trigger("chat_command",
                             group("all", {text("command_ref"), flag("chat_broadcaster"),
                                           flag("chat_moderator"), flag("chat_vip"),
                                           flag("chat_subscriber"), flag("chat_unsubscribed")})),
                     trigger("schedule", {text("schedule_ref")}),
                     trigger("timer_expiry",
                             group("all", {state("timer_transition", "main_expired"),
                                           state("timer_transition", "grace_started"),
                                           state("timer_transition", "grace_expired"),
                                           state("timer_transition", "confirmation_required"),
                                           state("timer_transition", "hard_end_reached"),
                                           state("timer_transition", "finished")})),
                     trigger("milestone_completion", {text("milestone_ref")}),
                     trigger("modifier_activation", {text("modifier_ref")}),
                     trigger("named_event", {text("event_name")})})
            << QString(
                   "1 All | 1.1 Source account equal to [x] | 1.2 Connection equal to [x] | 1.3 "
                   "Timer status equal to Ready | 1.4 Timer status equal to Active | 1.5 Timer "
                   "status equal to Finished | 1.6 Phase equal to Main time | 1.7 Phase equal to "
                   "Grace period | * Subscription | Subscription type equal to [x] | * Payment "
                   "received | 1 All | 1.1 Payment type equal to [x] | 1.2 Payment status equal to "
                   "Unconfirmed | 1.3 Payment status equal to Confirmed | 1.4 Payment status equal "
                   "to Not applicable | * Chat command | 1 All | 1.1 Command equal to [x] | 1.2 "
                   "Broadcaster equal to Yes | 1.3 Moderator equal to Yes | 1.4 VIP equal to Yes | "
                   "1.5 Subscriber equal to Yes | 1.6 Unsubscribed equal to Yes | * Schedule | "
                   "Schedule equal to [x] | * Timer expired | 1 All | 1.1 Timer change equal to "
                   "Main expired | 1.2 Timer change equal to Grace started | 1.3 Timer change "
                   "equal to Grace expired | 1.4 Timer change equal to Confirmation required | 1.5 "
                   "Timer change equal to Hard end reached | 1.6 Timer change equal to Finished | "
                   "* Milestone reached | Milestone equal to [x] | * Modifier started | Modifier "
                   "equal to [x] | * Named event | Event name equal to [x]")
            << QString(
                   "1 Alle | 1.1 Quellkonto gleich [x] | 1.2 Verbindung gleich [x] | 1.3 "
                   "Timerstatus gleich Bereit | 1.4 Timerstatus gleich Aktiv | 1.5 Timerstatus "
                   "gleich Beendet | 1.6 Phase gleich Hauptzeit | 1.7 Phase gleich Nachfrist | * "
                   "Abonnement | Aboart gleich [x] | * Zahlung eingegangen | 1 Alle | 1.1 "
                   "Zahlungsart gleich [x] | 1.2 Zahlungsstatus gleich Unbestätigt | 1.3 "
                   "Zahlungsstatus gleich Bestätigt | 1.4 Zahlungsstatus gleich Nicht zutreffend | "
                   "* Chatbefehl | 1 Alle | 1.1 Befehl gleich [x] | 1.2 Kanalinhaber gleich Ja | "
                   "1.3 Moderator gleich Ja | 1.4 VIP gleich Ja | 1.5 Abonnent gleich Ja | 1.6 "
                   "Ohne Abo gleich Ja | * Zeitplan | Zeitplan gleich [x] | * Timer abgelaufen | 1 "
                   "Alle | 1.1 Timerwechsel gleich Hauptzeit abgelaufen | 1.2 Timerwechsel gleich "
                   "Nachfrist begonnen | 1.3 Timerwechsel gleich Nachfrist abgelaufen | 1.4 "
                   "Timerwechsel gleich Bestätigung erforderlich | 1.5 Timerwechsel gleich Festes "
                   "Ende erreicht | 1.6 Timerwechsel gleich Beendet | * Meilenstein erreicht | "
                   "Meilenstein gleich [x] | * Modifikator aktiviert | Modifikator gleich [x] | * "
                   "Benanntes Ereignis | Ereignisname gleich [x]");
    }
    void RulesA_when() {
        QFETCH(QJsonObject, rule);
        LanguageModel language("en_US", std::nullopt);
        RulesRig r;
        r.model.setLanguageModel(language);
        QCOMPARE(r.begin(), kRulesOpen);
        QCOMPARE(r.next(rulesOf("7061", {rule})), "offered | [When]");
        QTEST(whenOf(r.model), "en");
        QVERIFY(language.setLanguage("de"));
        QTEST(whenOf(r.model), "de");
        QVERIFY(r.rulesReads == 1 && r.rulesValid);
    }

    void RulesA7_selected() {
        const auto like = [](const QString &ref, const QString &name, const char *bits = "100") {
            return ruleWhen(
                ref, name, {},
                {trigger("subscription", {leaf("text", "subscription_tier", "equal", "1000")}),
                 trigger("cheer", {leaf("count", "bits", "at_least", bits)})});
        };
        const auto said = [](const QString &bits) {
            return "* Subscription | Subscription tier equal to [1000] | * Cheer | Bits at least " +
                   bits;
        };
        LanguageModel language("en_US", std::nullopt);
        RulesRig r;
        r.model.setLanguageModel(language);
        QCOMPARE(r.begin(), kRulesOpen);
        const auto two = rulesOf("6131", {like("61", "Alpha"), like("62", "Beta")});
        QCOMPARE(r.next(two), "offered | [Alpha] | Beta");
        r.model.select(1);
        QCOMPARE(r.at(), "offered | Alpha | [Beta]");
        QCOMPARE(whenOf(r.model), said("100"));
        QSignalSpy changes(&r.model, &RulesSetupModel::changed);
        QCOMPARE(r.next(two), "offered | Alpha | [Beta]");
        QCOMPARE(changes.size(), 0);
        QCOMPARE(whenOf(r.model), said("100"));
        QCOMPARE(r.next(rulesOf("6132", {like("61", "Alpha"), like("63", "Gamma"),
                                         like("62", "Beta", "101")})),
                 "offered | Alpha | Gamma | [Beta]");
        QCOMPARE(whenOf(r.model), said("101"));
        QCOMPARE(r.next(rulesOf("6133", {like("61", "Alpha")})), "offered | [Alpha]");
        QCOMPARE(whenOf(r.model), said("100"));
    }

    // The second rule, which is off, with one thing in its conditions that cannot be shown.
    void RulesD_when_data() {
        QTest::addColumn<QJsonArray>("common");
        QTest::addColumn<QJsonArray>("triggers");
        QTest::addColumn<QString>("problem");
        const QJsonArray sound{trigger("cheer")};
        const QString unknown = "rules.unknown", protocol = "time.protocol";
        const auto row = [](const char *name, const QJsonArray &common, const QJsonArray &triggers,
                            const QString &problem) {
            QTest::newRow(name) << common << triggers << problem;
        };
        const auto bits = [](const char *op, const QJsonValue &value) {
            return leaf("count", "bits", op, value);
        };
        const auto cheer = [&row](const char *name, const QJsonObject &node, const QString &why) {
            row(name, {}, {trigger("cheer", {node})}, why);
        };
        row("D1 kind", {}, {trigger("future")}, unknown);
        cheer("D1 node", leaf("future", "bits", "equal", "1"), unknown);
        cheer("D1 field", leaf("count", "future", "equal", "1"), unknown);
        cheer("D1 comparison", bits("future", "1"), unknown);
        row("D1 state", {}, {trigger("payment_received", {state("payment_evidence", "unknown")})},
            unknown);

        row("D2 no trigger", {}, {}, protocol);
        auto more = trigger("cheer");
        more["more"] = "1";
        row("D2 more in a trigger", {}, {more}, protocol);
        more = trigger("cheer");
        more["condition"] = QJsonValue::Null;
        row("D2 condition null", {}, {more}, protocol);
        auto both = bits("equal", "1");
        both["flag"] = leaf("flag", "paused", "equal", true)["flag"];
        cheer("D2 two in a node", both, protocol);
        cheer("D2 no comparison", {{"count", QJsonObject{{"field", "bits"}, {"value", "1"}}}},
              protocol);
        cheer("D2 flag as text", leaf("flag", "paused", "equal", "false"), protocol);
        cheer("D2 text less", leaf("text", "provider", "less", "x"), protocol);
        cheer("D2 count as a number", bits("equal", 1), protocol);
        cheer("D2 count 01", bits("equal", "01"), protocol);
        cheer("D2 count too large", bits("equal", "18446744073709551616"), protocol);
        cheer("D2 integer -0", leaf("integer", "source_utc_ms", "equal", "-0"), protocol);
        row("D2 amount 1.", {},
            {trigger("payment_received", {money("source_amount", "equal", "1.", "EUR")})},
            protocol);

        const auto paused = leaf("flag", "paused", "equal", true);
        const auto to = [](const QString &tag, const QJsonValue &children) {
            return QJsonObject{{tag, children}};
        };
        row("D3 all of nothing", {to("all", QJsonArray())}, sound, protocol);
        row("D3 the root", {to("any", QJsonArray{"0"})}, sound, protocol);
        row("D3 01", {to("not", "01"), paused}, sound, protocol);
        row("D3 past the end", {to("not", "2"), paused}, sound, protocol);
        row("D3 as a number", {to("not", 1), paused}, sound, protocol);
        row("D3 circle", {to("not", "1"), to("not", "1")}, sound, protocol);
        row("D3 twice", {to("all", QJsonArray{"1", "1"}), paused}, sound, protocol);
        row("D3 no link", {paused, paused}, sound, protocol);
        row("D4 16 levels", notChain(15, paused), sound, "");
        row("D4 17 levels", notChain(16, paused), sound, protocol);
    }
    void RulesD_when() {
        QFETCH(QJsonArray, common);
        QFETCH(QJsonArray, triggers);
        QFETCH(QString, problem);
        const auto answer = [](const QJsonArray &second, const QJsonArray &events) {
            auto beta = ruleWhen("62", "Beta", second, events);
            beta["enabled"] = false;
            return rulesOf("7061", {ruleLike("61", "Alpha"), beta});
        };
        const QString change = "616464@31 milliseconds 6d61696e 60000";
        const QString rest = " | One minute per qualifying event | %1 | 0 | 0 |  | " + change;
        const QStringList both{"7061", "61@31 | Alpha" + rest.arg("on"),
                               "62@31 | Beta" + rest.arg("off")};
        QCOMPARE(rulesIn(answer({}, {trigger("cheer")})), both); // sound but for this
        const auto given = answer(common, triggers);
        QVERIFY(given.body.size() < 65536);
        QCOMPARE(rulesIn(given), problem.isEmpty() ? both : QStringList{"none: " + problem});
    }

    // #1806 (D7): a word of the vocabulary in the wrong place is no newer word.
    void RulesCD7_misplaced() {
        const auto off = [](const QJsonArray &triggers) {
            auto beta = ruleWhen("62", "Beta", {}, triggers);
            beta["enabled"] = false;
            return rulesIn(rulesOf("7061", {ruleLike("61", "Alpha"), beta}));
        };
        QCOMPARE(off({trigger("cheer")}).size(), 3);
        QCOMPARE(off({trigger("future")}), QStringList{"none: rules.unknown"});
        for (auto word : {"count", "timer_lifecycle", "all", "any", "not", "actor", "actor_id"})
            QCOMPARE(off({trigger(word)}), QStringList{"none: time.protocol"});
    }

    // #418: the rules are tried with a number of Bits. D rows read one answer, M rows use a
    // scripted peer. They are the brief's table.
    void RulesCD_tried_data() {
        QTest::addColumn<QString>("rules");
        QTest::addColumn<QString>("bits");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("en");
        QTest::addColumn<QString>("de"); // empty where English is enough
        const auto row = [](const char *name, const QString &rules, const QString &en,
                            const QString &de = {}, const QString &bits = "100") {
            QTest::newRow(name) << rules << bits
                                << triedBody(rules != u"G"   ? rules
                                             : bits == u"99" ? "99"
                                                             : "Z")
                                << en << de;
        };
        row("D1 Z", "G", kOutG,
            "100 1 +0:01:00 1:01:00 0 Nein | 1. Subscription or cheer: Ausgewählt, Zeit +0:01:00 > "
            "+0:01:00 Nein");
        row("D1 99", "G", "99 0 0:00:00 1:00:00 0 No | 1. Subscription or cheer: Condition not met",
            "99 0 0:00:00 1:00:00 0 Nein | 1. Subscription or cheer: Bedingung nicht erfüllt",
            "99");
        row("D1 E0", "E0", "100 0 0:00:00 1:00:00 0 No");
        row("D2 K", "K",
            "100 1 +0:00:10 1:00:10 +1.2 Yes | 1. Alpha: Selected, Time +0:01:00 > +0:00:10 Yes, "
            "Points +1.2 > +1.2 | 2. Beta: Excluded by 1. Alpha | 3. Gamma: Group won by 1. Alpha "
            "| 4. Delta: Off | 1. Alpha = 2. Beta = 3. Gamma",
            "100 1 +0:00:10 1:00:10 +1,2 Ja | 1. Alpha: Ausgewählt, Zeit +0:01:00 > +0:00:10 Ja, "
            "Punkte +1,2 > +1,2 | 2. Beta: Ausgeschlossen durch 1. Alpha | 3. Gamma: Gewinner der "
            "Gruppe 1. Alpha | 4. Delta: Aus | 1. Alpha = 2. Beta = 3. Gamma");
        row("D2 Pair", "Pair",
            "100 1 0:00:00 1:00:00 +0.0012 No | 1. Alpha: Selected, Time 0:00:00 > 0:00:00 No, "
            "Points +0.0012 > +0.0012 | 2. Beta: Off",
            "100 1 0:00:00 1:00:00 +0,0012 Nein | 1. Alpha: Ausgewählt, Zeit 0:00:00 > 0:00:00 "
            "Nein, Punkte +0,0012 > +0,0012 | 2. Beta: Aus");
        row("D3 missing fact", "missing_fact",
            "guided.missing_fact | 1. Alpha: Missing information",
            "guided.missing_fact | 1. Alpha: Angaben fehlen");
        row("D3 unsupported rule", "unsupported_rule",
            "guided.unsupported_rule | 1. Alpha: Selected");
        row("D3 limit", "limit_reached", "guided.limit_reached | no selection");

        // The ends of 64 bits, only to be shown: nothing says that they can be booked.
        const QByteArray low = "-9223372036854775808", high = "9223372036854775807";
        for (const QByteArray unit : {"milliseconds", "micro_points"}) {
            const bool time = unit == "milliseconds";
            QString hours = "Time -2562047788015:12:55.808 > +2562047788015:12:55.807 No, Time "
                            "+2562047788015:12:55.807 > -2562047788015:12:55.808 No";
            QString points = "Points -9223372036854.775808 > +9223372036854.775807, Points "
                             "+9223372036854.775807 > -9223372036854.775808";
            QTest::newRow("D4 " + unit)
                << QString(unit) << "100"
                << tried("6c", "100", {}, "1 0 3600000 0 false",
                         '[' +
                             decided("61", "selected",
                                     effect("616464", unit, low, high) + ',' +
                                         effect("63", unit, high, low)) +
                             ']')
                << QString("100 1 0:00:00 1:00:00 0 No | 1. Alpha: Selected, ") +
                       (time ? hours : points)
                << QString("100 1 0:00:00 1:00:00 0 Nein | 1. Alpha: Ausgewählt, ") +
                       QString(time ? hours : points)
                           .replace('.', ',')
                           .replace("Time", "Zeit")
                           .replace("No", "Nein")
                           .replace("Points", "Punkte");
        }

        // One place of a good answer changed. Nothing of it is shown.
        const auto wrong = [](const char *name, const QString &rules, const QByteArray &part,
                              const QByteArray &other) {
            QTest::newRow(name) << rules << "100"
                                << changed(triedBody(rules == u"G" ? "Z" : rules), part, other)
                                << "none: guided.trial_invalid" << "";
        };
        const auto z = triedBody("Z");
        const auto from = [](const QByteArray &body, const char *start, const char *end) {
            const auto at = body.indexOf(start);
            return body.mid(at, body.indexOf(end, at) - at);
        };
        wrong("D5 bits twice", "G", R"("bits":"100")", R"("bits":"100","bits":"100")");
        wrong("D5 extra member", "G", R"("reason")", R"("a":"1","reason")");
        wrong("D5 not simulated", "G", "true", "false");
        wrong("D5 other bits", "G", R"("bits":"100")", R"("bits":"99")");
        wrong("D5 not covered", "G", R"("milestones","providers")", R"("providers","milestones")");
        wrong("D5 no reason", "G", R"("reason":null,)", "");
        wrong("D5 no totals", "G", from(z, R"("totals")", R"(,"rules")"), R"("totals":null)");
        wrong("D5 no rules", "G", from(z, R"("rules")", R"(,"priority_ties")"), R"("rules":null)");
        wrong("D5 count 01", "G", R"("matched_rules":"1")", R"("matched_rules":"01")");
        wrong("D5 time as a number", "G", R"("3660000")", "3660000");
        wrong("D5 points too large", "G", R"(points":"0")", R"(points":"9223372036854775808")");
        wrong("D5 limited as text", "G", R"(false},"rules")", R"("false"},"rules")");
        wrong("D5 reason and totals", "missing_fact", R"("totals":null)",
              from(z, R"("totals")", R"(,"rules")"));
        wrong("D5 reason and changes", "unsupported_rule", R"("actions":[])",
              R"("actions":[)" + effect("616464", "milliseconds", "-60000", "-60000") + ']');

        const auto beta = decided("62", "excluded", {}, "61");
        const auto gamma = decided("63", "exclusive_group", {}, "61");
        const auto time = effect("616464", "milliseconds", "60000", "10000", "true");
        const auto points = effect("63", "micro_points", "1200000", "1200000");
        wrong("D6 rules swapped", "K", beta + ',' + gamma, gamma + ',' + beta);
        wrong("D6 unknown decision", "K", "disabled", "future");
        wrong("D6 unknown blocker", "K", beta, decided("62", "excluded", {}, "65"));
        wrong("D6 no blocker", "K", beta, decided("62", "excluded"));
        wrong("D6 change missing", "K", ',' + points, "");
        wrong("D6 changes swapped", "K", time + ',' + points, points + ',' + time);
        wrong("D6 other unit", "K", "micro_points\",", "milliseconds\",");
        wrong("D6 other change", "K", R"("action_ref":"63")", R"("action_ref":"65")");
        wrong("D6 time -0", "K", R"("requested":"60000")", R"("requested":"-0")");
        wrong("D6 time too large", "K", R"("applied":"10000")",
              R"("applied":"9223372036854775808")");
        wrong("D6 unknown tie", "K", R"("63"]])", R"("65"]])");

        // #1826
        const auto minute = effect("616464", "milliseconds", "60000", "60000");
        const QByteArray ties = R"("priority_ties":[)";
        wrong("SD7 blocker of another group", "Apart", decided("63", "selected", minute),
              decided("63", "exclusive_group", {}, "61"));
        wrong("SD7 blocker without a group", "Apart", decided("64", "selected", minute),
              decided("64", "exclusive_group", {}, "63"));
        wrong("SD7 tie of two groups", "Apart", ties, ties + R"(["62","63"])");
        wrong("SD7 tie without a group", "Apart", ties, ties + R"(["63","64"])");
        wrong("SD7 tie of two priorities", "Apart", ties, ties + R"(["61","62"])");
        wrong("SD7 blocker of a second group", "Groups", decided("63", "selected", minute),
              decided("63", "exclusive_group", {}, "61"));
        wrong("SD7 tie of a second group", "Groups", ties, ties + R"(["62","63"])");
        wrong("R13 excluded and in the group", "K", beta,
              decided("62", "exclusive_group", {}, "61"));
    }
    void RulesCD_tried() {
        QFETCH(QString, rules);
        QFETCH(QString, bits);
        QFETCH(QByteArray, body);
        QFETCH(QString, en);
        QFETCH(QString, de);
        const auto read = rules_json::decode(rulesReply(rules));
        QVERIFY(read.rules && body.size() < 65536);
        QStringList names;
        for (const auto &rule : read.rules->definitions)
            names << rule.name;
        const auto [trial, problem] = rules_json::tryOut(reply(200, body), *read.rules, bits);
        const auto say = [&](const QString &locale) {
            if (!trial)
                return "none: " + problem;
            QStringList said{trial->reason};
            said << trialOf(rules_json::display(*trial, QLocale(locale)), names);
            said.removeAll("");
            return said.join(" | ");
        };
        LanguageModel language("en_US", std::nullopt);
        QCOMPARE(say("en"), en);
        QVERIFY(language.setLanguage("de"));
        if (!de.isEmpty())
            QCOMPARE(say("de"), de);
    }

    void RulesCM0_noTrial() {
        const auto refused = [](RulesRig &r) {
            r.model.edit("100");
            r.model.submit();
            return tryAt(r).section(" / ", 1) + ' ' + QString::number(r.tries.size());
        };
        RulesRig other("api.setup-rules.v10"), r;
        QCOMPARE(other.begin(), "in, 0, absent / 0, absent");
        QCOMPARE(refused(other), " /  /  0");
        r.signIn();
        QCOMPARE(refused(r), " /  /  0");
        QCOMPARE(r.begin(), kRulesOpen);
        QCOMPARE(refused(r), " /  /  0");
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        r.model.leave();
        QCOMPARE(refused(r), " /  /  0");
        QCOMPARE(other.rulesReads + r.rulesReads, 1);
    }

    void RulesCM1_once_data() {
        QTest::addColumn<QByteArray>("answer");
        QTest::addColumn<QString>("outcome");
        QTest::newRow("1") << changed(triedBody("99"), R"("99")", R"("1")")
                           << "1 0 0:00:00 1:00:00 0 No | 1. Subscription or cheer: Condition not "
                              "met";
        QTest::newRow("1000000") << changed(triedBody("Z"), R"("100")", R"("1000000")")
                                 << "1000000" + kOutG.mid(3);
    }
    void RulesCM1_once() {
        QFETCH(QByteArray, answer);
        QFETCH(QString, outcome);
        const QString bits = QTest::currentDataTag();
        LanguageModel language("en_US", std::nullopt);
        RulesRig r;
        QCOMPARE(r.begin(), kRulesOpen);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(attempt(r, bits), "");
        r.model.submit();
        r.model.edit("5");
        const auto running = kShownG + " / " + bits + " / guided.running / ";
        QCOMPARE(tryAt(r), running);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(r.rulesReads, 2);
        QCOMPARE(tryAt(r), running);
        QVERIFY(r.tryAnswer(reply(200, answer)));
        QCOMPARE(tryAt(r), kShownG + " / " + bits + " /  / " + outcome);
        r.model.edit("7");
        QCOMPARE(tryAt(r), kShownG + " / 7 /  / ");
        QCOMPARE(r.tries, QStringList{bits});
    }

    void RulesCM2_input_data() {
        QTest::addColumn<QString>("bits");
        for (const QString bits :
             {"", "0", "01", " 1", "1 ", "+1", "-1", "1.0", "1e2", "\u0661", "1000001", "10000000"})
            QTest::newRow(qPrintable('[' + bits + ']')) << bits;
    }
    void RulesCM2_input() {
        QFETCH(QString, bits);
        RulesRig r;
        QCOMPARE(r.begin(), kRulesOpen);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        r.model.edit(bits);
        r.model.submit();
        QCOMPARE(tryAt(r), kShownG + " / " + bits + " / guided.bad_bits / ");
        QCOMPARE(r.tries.size(), 0);
    }

    void RulesCM3_refused_data() {
        QTest::addColumn<QString>("expected"); // after the status and the code of the refusal
        for (auto name :
             {"400 invalid_encoding time.encoding", "400 invalid_json time.encoding",
              "400 invalid_primitive guided.refused", "404 invalid_primitive time.unsupported",
              "405 invalid_primitive time.unsupported", "406 invalid_primitive time.unsupported",
              "415 invalid_primitive time.unsupported", "413 resource_limit time.large",
              "431 resource_limit time.large", "403  guided.trial_denied",
              "503 unavailable guided.trial_unavailable", "503 {} guided.trial_invalid",
              "200 {} guided.trial_invalid"})
            QTest::newRow(name) << QString(name);
    }
    void RulesCM3_refused() {
        QFETCH(QString, expected);
        const auto parts = expected.split(' ');
        const int status = parts[0].toInt();
        const auto code = parts[1].toLatin1();
        LanguageModel language("en_US", std::nullopt);
        RulesRig r;
        QCOMPARE(firstAttempt(r), "");
        QVERIFY(r.tryAnswer(triedReply("Z")));
        QCOMPARE(tryAt(r), kTriedG);
        r.model.submit();
        QCOMPARE(tryAt(r), kShownG + " / 100 / guided.running / ");
        QVERIFY(r.tryAnswer(code.size() < 3 ? reply(status, code) : timeRefused(status, code)));
        QCOMPARE(tryAt(r), status == 403 ? "offered | guided.trial_denied / 100 /  / "
                                         : kShownG + " / 100 / " + parts[2] + " / ");
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(r.model.trialId(), status == 403 ? "" : parts[2]);
        QCOMPARE(r.tries.size(), 2);
        QVERIFY(r.rulesValid);
    }

    void RulesCM4_expiry() {
        RulesRig r;
        QCOMPARE(firstAttempt(r), "");
        r.poll.advance(ms(1000));
        r.poll.advance(ms(2000));
        QCOMPARE(r.rulesReads, 2);
        QCOMPARE(tryAt(r), kShownG + " / 100 / guided.running / ");
        r.poll.advance(ms(1));
        const QString gone = "offered | time.unavailable / 100 /  / ";
        QCOMPARE(tryAt(r), gone);
        QCOMPARE(r.triesLate.size(), 1);
        r.triesLate.first()(triedReply("Z"));
        QCOMPARE(tryAt(r), gone);
        QVERIFY(r.rulesAnswer(rulesReply("G")));
        QCOMPARE(tryAt(r), kShownG + " / 100 /  / ");
        QCOMPARE(r.tries.size(), 1);
        QVERIFY(r.rulesValid);
    }

    void RulesCM5_changed_data() {
        QTest::addColumn<QString>("expected");
        QTest::newRow("version") << kShownG + " / 100 / rules.changed / ";
        QTest::newRow("Pair") << kShownPair + " / 100 / rules.changed / ";
        QTest::newRow("503") << "offered | time.unavailable / 100 /  / ";
    }
    void RulesCM5_changed() {
        QFETCH(QString, expected);
        const QString name = QTest::currentDataTag();
        LanguageModel language("en_US", std::nullopt);
        RulesRig r;
        const auto version = rulesOf("6732", {ruleLike("737562", "Subscription or cheer")});
        QCOMPARE(firstAttempt(r), "");
        r.next(name == u"version" ? version : rulesReply(name));
        QCOMPARE(tryAt(r), expected);
        QCOMPARE(r.triesLate.size(), 1);
        r.triesLate.first()(triedReply("Z"));
        QCOMPARE(tryAt(r), expected);
        if (name == u"version") {
            QCOMPARE(r.next(rulesReply("G")), kShownG);
            QCOMPARE(r.model.trialId(), "rules.changed");
            QCOMPARE(attempt(r), "");
            QVERIFY(r.tryAnswer(triedReply("Z")));
            QCOMPARE(tryAt(r), kTriedG);
            QCOMPARE(r.next(version), kShownG);
            QCOMPARE(tryAt(r), expected);
        }
        QCOMPARE(r.tries.size(), name == u"version" ? 2 : 1);
        QVERIFY(r.rulesValid);
    }

    void RulesCM6_moved() {
        RulesRig r;
        QCOMPARE(firstAttempt(r), "");
        r.poll.advance(ms(1000));
        QCOMPARE(r.rulesReads, 2);
        QVERIFY(r.tryAnswer(triedReply("moved")));
        const QString waiting = "offered | time.loading / 100 / rules.changed / ";
        QCOMPARE(tryAt(r), waiting);
        QCOMPARE(r.rulesReads, 3);
        QCOMPARE(r.rulesLate.size(), 1);
        r.rulesLate.first()(rulesReply("G"));
        QCOMPARE(tryAt(r), waiting);
        QVERIFY(r.rulesAnswer(rulesReply("Pair")));
        QCOMPARE(tryAt(r), kShownPair + " / 100 / rules.changed / ");
        QCOMPARE(r.tries.size(), 1);
        QCOMPARE(attempt(r), ""); // only by the owner
        QVERIFY(r.rulesValid);
    }

    void RulesCM7_session_data() { RulesM3_denied_data(); }
    void RulesCM7_session() {
        QFETCH(bool, renewed);
        SignOutPeer peer;
        RulesRig r;
        QCOMPARE(firstAttempt(r), "");
        if (!renewed) {
            QVERIFY(r.tryAnswer(reply(401, {})));
            QCOMPARE(tryAt(r), "absent /  /  / ");
            QCOMPARE(r.login.state(), LoginModel::State::SignedOut);
            return;
        }
        r.login.bindSignOut(peer);
        r.server.loginReplies = {loginAgain()};
        QCOMPARE(r.login.renew(QString(8, 'p')), LoginModel::Renewal::Renewed);
        r.rulesBearer = bearerAgain();
        QCOMPARE(tryAt(r), kShownG + " /  /  / ");
        QCOMPARE(r.triesLate.size(), 1);
        r.triesLate.first()(reply(401, {}));
        QCOMPARE(r.login.state(), LoginModel::State::SignedIn);
        QCOMPARE(r.rulesReads, 1);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(r.tries.size(), 1);
        QVERIFY(r.rulesValid);
    }

    void RulesCM8_lost_data() { RulesM4_lost_data(); }
    void RulesCM8_lost() {
        QFETCH(bool, answered);
        TimerRig other(negotiatedWith({"api.login.v1", kRules}));
        RulesPeer peer;
        other.signIn();
        QCOMPARE(other.login.state(), LoginModel::State::SignedIn);
        RulesRig r;
        QCOMPARE(firstAttempt(r), "");
        const auto offer = std::exchange(r.server.replies, {});
        QVERIFY(r.tryAnswer(answered ? TransportResult(HttpReply{}) : TransportFailure{}));
        QCOMPARE(tryAt(r), "offered | time.unavailable /  /  / ");
        r.server.replies = offer;
        r.reconnect.advance(ms(2000));
        QVERIFY(r.rulesAnswer(rulesReply("G")));
        QCOMPARE(tryAt(r), kShownG + " /  /  / ");
        QCOMPARE(r.tries.size(), 1);
        QCOMPARE(attempt(r), "");
        r.model.detach();
        QCOMPARE(r.triesLate.size(), 1);
        QVERIFY(r.rulesValid);
        r.model.bind(other.connection, other.login, peer);
        r.model.enter();
        QSignalSpy changes(&r.model, &RulesSetupModel::changed);
        r.triesLate.first()(triedReply("Z"));
        QCOMPARE(changes.size(), 0);
        QVERIFY(peer.rulesAnswer(rulesReply("E0")));
        QCOMPARE(tryAt(r), "offered | rules.empty /  /  / ");
        QCOMPARE(peer.tries.size(), 0);
        r.model.detach(); // before the other rig and its peer go
    }

    // The answer comes when the rules are too old, but before the wake that ends them.
    void RulesCM9_late() {
        const auto late = [](RulesRig &r, const QString &answer) {
            if (const auto why = firstAttempt(r); !why.isEmpty())
                return why;
            r.poll.advance(ms(1000));
            r.poll.cancel();
            r.poll.advance(ms(2001));
            return r.tryAnswer(triedReply(answer)) ? tryAt(r) : "no trial is out";
        };
        RulesRig r, other;
        const QString denied = "offered | guided.trial_denied / 100 /  / ";
        QCOMPARE(late(r, "403"), denied);
        QCOMPARE(r.rulesLate.size(), 1);
        r.rulesLate.first()(rulesReply("G"));
        QCOMPARE(tryAt(r), denied);
        QCOMPARE(r.rulesReads, 2);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(r.rulesReads, 3);
        QCOMPARE(r.tries.size(), 1);
        QVERIFY(r.rulesValid);
        QCOMPARE(late(other, "Z"), "offered | time.unavailable / 100 /  / ");
    }

    // That the settings changed is said while the new rules load and with them, not without them.
    void RulesCM10_notice_data() {
        QTest::addColumn<QString>("expected");
        QTest::newRow("refused") << "offered | time.denied / 100 /  / ";
        QTest::newRow("failed") << "offered | time.unavailable / 100 /  / ";
        QTest::newRow("expired") << "offered | time.unavailable / 100 /  / ";
    }
    void RulesCM10_notice() {
        QFETCH(QString, expected);
        const QString name = QTest::currentDataTag();
        RulesRig r;
        QCOMPARE(firstAttempt(r), "");
        QVERIFY(r.tryAnswer(triedReply("moved")));
        QCOMPARE(tryAt(r), "offered | time.loading / 100 / rules.changed / ");
        if (name != u"failed") {
            QCOMPARE(r.next(rulesReply("G")), kShownG);
            QCOMPARE(tryAt(r), kShownG + " / 100 / rules.changed / ");
        }
        if (name == u"expired") {
            r.poll.advance(ms(1000));
            r.poll.advance(ms(2001));
        } else {
            r.next(rulesReply(name == u"refused" ? "403" : "503"));
        }
        QCOMPARE(tryAt(r), expected);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(tryAt(r), kShownG + " / 100 /  / ");
        QVERIFY(r.rulesValid);
    }

    // #1826: one rule switched on or off and tried, but not saved. D rows are one request or one
    // answer, M rows use a scripted peer. They are the brief's table.
    void RulesSD1_request_data() {
        QTest::addColumn<QByteArray>("rules");
        QTest::addColumn<int>("place");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("G") << rulesReply("G").body << 0 << draftOfG();

        // The second of three, with everything a rule can hold.
        const auto pair = QJsonDocument::fromJson(rulesPair().body)["definitions"].toArray();
        auto first = ruleLike("7a", "First"), alpha = pair[0].toObject();
        auto action = first["actions"][0].toObject();
        action["action_ref"] = "7a61";
        first["actions"] = QJsonArray{action};
        alpha["name"] = QChar(0xFEFF) + QString("Alpha");
        alpha["description"] = ownText();
        alpha["common_condition"] = nestedTree();
        QByteArray rule =
            R"({"rule_ref":"61","name":"\ufeffAlpha","description":" <b>&</b>\ne\u0301 ","enabled":)"
            R"(false,"priority":"20","exclusive_group_ref":"67","excluded_rule_refs":["62"],)"
            R"("common_condition":[{"all":["2","1"]},{"flag":{"field":"paused","op":"equal",)"
            R"("value":false}},{"any":["4","3"]},{"text":{"field":"provider","op":"equal","value":)"
            R"(""}},{"not":"5"},{"actor":{"provider":"p","source_account":"a","actor_id":"u","op":)"
            R"("not_equal"}}],"triggers":[{"kind":"subscription","condition":[{"text":{"field":)"
            R"("subscription_tier","op":"equal","value":"1000"}}]},{"kind":"cheer","condition":[)"
            R"({"count":{"field":"bits","op":"at_least","value":"100"}}]}],"actions":[)"
            R"({"action_ref":"616464","delta":{"unit":"milliseconds","target_ref":"6d61696e",)"
            R"("fixed":"-0.40"}},{"action_ref":"63","delta":{"unit":"micro_points","target_ref":)"
            R"("70","fixed":"1.20e+03"}}]})";
        // As a member the text is escaped once more.
        rule.replace('\\', "\\\\").replace('"', "\\\"");
        QByteArray expected =
            R"({"bits":"100","configuration_ref":"7061","kind":"replace","index":"1","definition":"@"})";
        QTest::newRow("everything")
            << rulesOf("7061", {first, alpha, pair[1]}).body << 1 << expected.replace("@", rule);
    }
    void RulesSD1_request() {
        QFETCH(QByteArray, rules);
        QFETCH(int, place);
        QFETCH(QByteArray, expected);
        const auto read = rules_json::decode(reply(200, rules));
        QVERIFY(read.rules && read.rules->definitions[place].enabled);
        const auto name = read.rules->definitions[place].name;
        const auto [body, problem] =
            rules_json::switchRequest(*read.rules, place, "100", timerAuthorization());
        QVERIFY(!body.isEmpty());
        QCOMPARE(problem, "");
        const auto sent = draftIn(body);
        QCOMPARE(sent, draftIn(expected));
        QCOMPARE(sent["definition"]["name"].toString(), name);
        QCOMPARE(name.startsWith(QChar(0xFEFF)), place == 1);
        QCOMPARE(sent["definition"].toObject().size(), 10);
        QVERIFY(!body.contains("version_ref"));
        QVERIFY(*read.rules == *rules_json::decode(reply(200, rules)).rules);
    }

    void RulesSD2_accepted_data() {
        QTest::addColumn<HttpReply>("rules");
        QTest::addColumn<QByteArray>("trial");
        QTest::addColumn<QString>("expected");
        QTest::newRow("K") << rulesReply("K0") << triedBody("K")
                           << "0 |  | 100 1 +0:00:10 1:00:10 +1.2 Yes | 1. Alpha: Selected, Time "
                              "+0:01:00 > +0:00:10 Yes, Points +1.2 > +1.2 | 2. Beta: Excluded by "
                              "1. Alpha | 3. Gamma: Group won by 1. Alpha | 4. Delta: Off | 1. "
                              "Alpha = 2. Beta = 3. Gamma";
        QTest::newRow("missing fact")
            << switched(rulesReply("missing_fact"), 0, false, "6d67") << triedBody("missing_fact")
            << "0 | guided.missing_fact | 1. Alpha: Missing information";
    }
    void RulesSD2_accepted() {
        QFETCH(HttpReply, rules);
        QFETCH(QByteArray, trial);
        QFETCH(QString, expected);
        LanguageModel language("en_US", std::nullopt);
        const auto read = rules_json::decode(rules);
        QVERIFY(read.rules && !read.rules->definitions[0].enabled);
        QStringList names;
        for (const auto &rule : read.rules->definitions)
            names << rule.name;
        const auto [out, problem] =
            rules_json::trySwitched(reply(200, acceptedBody(trial)), *read.rules, 0, "100");
        QVERIFY(out);
        QVERIFY(!out->refusal);
        QCOMPARE(problem, "");
        const QStringList said{out->revision, out->reason};
        QCOMPARE((said + trialOf(rules_json::display(*out, QLocale("en")), names)).join(" | "),
                 expected);
    }

    void RulesSD3_wrong_data() {
        QTest::addColumn<QByteArray>("body");
        const auto wrong = [](const char *name, const QByteArray &part, const QByteArray &other) {
            QTest::newRow(name) << changed(acceptedBody(triedBody("K")), part, other);
        };
        const auto beta = decided("62", "excluded", {}, "61");
        const auto gamma = decided("63", "exclusive_group", {}, "61");
        wrong("accepted twice", R"({"accepted":true)", R"({"accepted":true,"accepted":true)");
        wrong("extra member", R"("revision")", R"("a":"1","revision")");
        wrong("revision as a number", R"("revision":"0")", R"("revision":0)");
        wrong("revision 01", R"("revision":"0")", R"("revision":"01")");
        wrong("no version", R"("73657475702f312f30")", "null");
        wrong("same settings", R"("configuration_ref":"6b")", R"("configuration_ref":"6a")");
        wrong("extra member of the trial", R"("simulated")", R"("a":"1","simulated")");
        wrong("other Bits", R"("bits":"100")", R"("bits":"101")");
        wrong("rules swapped", beta + ',' + gamma, gamma + ',' + beta);
        wrong("unknown blocker", beta, decided("62", "excluded", {}, "65"));
        wrong("other change", R"("action_ref":"63")", R"("action_ref":"65")");
        wrong("unknown tie", R"("63"]])", R"("65"]])");

        // Alpha is on in these rules, and Delta is still off.
        const auto delta = decided("64", "disabled");
        const auto time = effect("616464", "milliseconds", "60000", "0");
        wrong("rule off selected", delta, decided("64", "selected", time));
        wrong("rule on is off", beta, decided("62", "disabled"));
        wrong("blocker of none", delta, decided("64", "disabled", {}, "61"));
        wrong("change of none", delta, decided("64", "disabled", time));
        wrong("tie of one", R"(["61","62","63"])", R"(["61"])");
        wrong("tie with one off", R"("63"]])", R"("63","64"]])");
        wrong("blocker off", gamma, decided("63", "exclusive_group", {}, "64"));
        wrong("blocker blocked", gamma, decided("63", "exclusive_group", {}, "62"));
        wrong("blocker without exclusion", gamma, decided("63", "excluded", {}, "61"));
        wrong("tie with itself", R"(["61","62","63"])", R"(["61","61"])");
        wrong("tie in another order", R"(["61","62","63"])", R"(["61","63","62"])");
        QTest::newRow("tie without rules")
            << acceptedBody(tried("6b", "100", "limit_reached", {}, "null", R"([["61","62"]])"));
    }
    void RulesSD3_wrong() {
        QFETCH(QByteArray, body);
        const auto read = rules_json::decode(rulesReply("K0"));
        QVERIFY(read.rules && body != acceptedBody(triedBody("K")));
        const auto [out, problem] =
            rules_json::trySwitched(reply(200, body), *read.rules, 0, "100");
        QCOMPARE(problem, "guided.trial_invalid");
        QVERIFY(!out);
    }

    void RulesSD4_refused_data() {
        QTest::addColumn<QString>("expected"); // the text, the rule's index and the action
        const auto row = [](const char *answer, const char *expected) {
            QTest::newRow(answer) << QString(expected);
        };
        row("invalid_syntax definition", "Invalid rule format. @0.0");
        row("unknown_key rules.definitions[0]", "Unknown field. @0.0");
        row("missing_key rules.definitions[0]", "A required field is missing. @0.0");
        row("invalid_value index", "Invalid value. @0.0");
        row("unsupported_value rules.definitions[0].actions[0].delta", "Unsupported value. @0.1");
        row("resource_limit rules", "The change exceeds a server limit. @-1.0");
    }
    void RulesSD4_refused() {
        QFETCH(QString, expected);
        LanguageModel language("en_US", std::nullopt);
        const auto read = rules_json::decode(rulesReply("G"));
        QVERIFY(read.rules);
        const auto [out, problem] =
            rules_json::trySwitched(draftReply(QTest::currentDataTag()), *read.rules, 0, "100");
        QVERIFY(out);
        QCOMPARE(problem, "");
        const auto shown = rules_json::display(*out, QLocale("en"));
        const auto said = shown["refusal"].toMap();
        QCOMPARE(shown.size(), 1);
        QCOMPARE(qtTrId(said["nameId"].toByteArray().constData()) +
                     QString(" @%1.%2").arg(said["rule"].toInt()).arg(said["action"].toInt()),
                 expected);
    }

    // The answer to another change: the example's own, which gives the rule another amount.
    void RulesSD5_other() {
        const auto read = rules_json::decode(rulesReply("G"));
        QVERIFY(read.rules);
        const auto [out, problem] = rules_json::trySwitched(
            reply(200, example("setup-rules-draft-result.json")), *read.rules, 0, "100");
        QCOMPARE(problem, "guided.trial_invalid");
        QVERIFY(!out);
    }

    // A refusal of something else than the switched rule or the whole list.
    void RulesSD6_place_data() {
        QTest::addColumn<QByteArray>("detail");
        for (const char *place : {"[1].actions[0].delta", "[0].future", "[0].triggers[9].kind",
                                  "[0].actions[0].version_ref"})
            QTest::newRow(place) << QByteArray("null");
        QTest::newRow("[0].excluded_rule_refs[0]") << QByteArray(R"("no such rule")");
        QTest::newRow("[0].actions[0].delta")
            << QByteArray(R"("rules.definitions[1] does not rank lower")");
    }
    void RulesSD6_place() {
        QFETCH(QByteArray, detail);
        const auto read = rules_json::decode(rulesReply("K"));
        QVERIFY(read.rules);
        const auto problem = [&](const QByteArray &place, const QByteArray &why) {
            const auto body = refusedBody("invalid_value", "rules.definitions" + place);
            const auto answer = reply(200, changed(body, R"("detail":null)", R"("detail":)" + why));
            return rules_json::trySwitched(answer, *read.rules, 0, "100").problem;
        };
        QCOMPARE(problem("[0].triggers[0].kind", "null"), "");
        QCOMPARE(problem(QTest::currentDataTag(), detail), "guided.trial_invalid");
    }

    void RulesSM1_once() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(firstDraft(r), "");
        const auto running = kOffG + " / 100 / guided.running / ";
        r.model.submit();
        r.model.edit("5");
        r.model.discard();
        QCOMPARE(draftAt(r), running);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(draftAt(r), running);
        QCOMPARE(draftIn(r.drafts.first()), draftIn(draftOfG()));
        QVERIFY(r.draftAnswer(draftReply("G off")));
        QCOMPARE(draftAt(r), kTriedOff);
        QVERIFY(r.model.rules()[0].toMap()["enabled"].toBool());
        r.model.edit("99");
        QCOMPARE(draftAt(r), kOffG + " / 99 /  / ");
        r.model.discard();
        QCOMPARE(draftAt(r), kSavedG + " / 99 /  / ");
        QVERIFY(r.tries.isEmpty() && r.model.canSwitch());
        QCOMPARE(attempt(r), "");
        QVERIFY(r.tryAnswer(triedReply("Z")));
        QCOMPARE(tryAt(r), kTriedG);
        QCOMPARE(r.drafts.size(), 1);
        QVERIFY(r.rulesValid);
    }

    void RulesSM2_right_data() {
        QTest::addColumn<QString>("expected");
        QTest::newRow("author_use rules.definitions[0].actions[0].delta")
            << "You do not have the right to this credit. @0.1";
        QTest::newRow("author_grant rules.definitions[0].actions[1].delta")
            << "You may use this credit yourself, but not put it into a rule. @0.2";
    }
    void RulesSM2_right() {
        QFETCH(QString, expected);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(staged(r, rulesReply("K")), "");
        QCOMPARE(sendDraft(r), "");
        QVERIFY(r.draftAnswer(draftReply(QTest::currentDataTag())));
        const auto shown =
            "offered | [Alpha] | Beta | Gamma | Delta / 1. Alpha off / 100 /  / no selection / " +
            expected;
        QCOMPARE(draftAt(r), shown);
        QCOMPARE(r.next(rulesReply("K")), shown.section(" / ", 0, 0));
        QCOMPARE(draftAt(r), shown);
        QCOMPARE(r.drafts.size(), 1);
        QVERIFY(r.rulesValid);
    }

    void RulesSM3_input() {
        DraftRig r;
        QCOMPARE(staged(r), "");
        r.model.edit("01");
        r.model.submit();
        QCOMPARE(draftAt(r), kOffG + " / 01 / guided.bad_bits / ");
        QCOMPARE(r.drafts.size(), 0);
        QCOMPARE(sendDraft(r), "");
        QCOMPARE(draftIn(r.drafts.last()), draftIn(draftOfG()));
    }
    // Two backslashes and two quotation marks for each of these, which the server allows in a file.
    void RulesSM3_large() {
        auto rule = ruleLike("737562", "Subscription or cheer");
        rule["description"] = QString(2400, '"');
        const auto rules = rulesOf("7271", {rule});
        QVERIFY(rules.body.size() < 65536 && 4 * 2400 > 4096);
        DraftRig r;
        QCOMPARE(staged(r, rules), "");
        r.model.edit("100");
        r.model.submit();
        QCOMPARE(draftAt(r), kOffG + " / 100 / time.large / ");
        QCOMPARE(r.drafts.size() + r.tries.size(), 0);
    }

    void RulesSM4_failed_data() {
        QTest::addColumn<QString>("notice");
        for (const auto &[answer, notice] :
             {std::pair("400 invalid_primitive", "time.invalid"),
              {"413 resource_limit", "time.large"},
              {"431 resource_limit", "time.large"},
              {"503 unavailable", "guided.trial_unavailable"},
              {"future_code index", "guided.trial_invalid"},
              {"author_use rules.definitions[0].actions[9].delta", "guided.trial_invalid"}})
            QTest::newRow(answer) << QString(notice);
    }
    void RulesSM4_failed() {
        QFETCH(QString, notice);
        DraftRig r;
        QCOMPARE(firstDraft(r), "");
        QVERIFY(r.draftAnswer(draftReply(QTest::currentDataTag())));
        const auto shown = kOffG + " / 100 / " + notice + " / ";
        QCOMPARE(draftAt(r), shown);
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(draftAt(r), shown);
        QCOMPARE(r.drafts.size(), 1);
        QVERIFY(r.rulesValid);
    }

    void RulesSM5_conflict() {
        DraftRig r;
        QCOMPARE(firstDraft(r), "");
        r.poll.advance(ms(1000));
        QCOMPARE(r.rulesReads, 2);
        QVERIFY(r.draftAnswer(draftReply("409 conflict")));
        const QString reading = "offered | time.loading / saved / 100 / rules.draft_conflict / ";
        QCOMPARE(draftAt(r), reading);
        QCOMPARE(r.rulesLate.size(), 1);
        QCOMPARE(r.rulesReads, 3);
        r.rulesLate.first()(rulesReply("G"));
        QCOMPARE(draftAt(r), reading);
        QVERIFY(r.rulesAnswer(rulesOf("6732", {ruleLike("737562", "Subscription or cheer")})));
        QCOMPARE(draftAt(r), kOffG + " frozen / 100 / rules.draft_stale / ");
        r.model.submit();
        QCOMPARE(r.drafts.size() + r.tries.size(), 1);
        QVERIFY(!r.model.canSwitch());
        r.model.discard();
        QCOMPARE(draftAt(r), kSavedG + " / 100 /  / ");
        QVERIFY(r.model.canSwitch());
        r.model.switchRule();
        QCOMPARE(sendDraft(r, 2), "");
        QCOMPARE(draftIn(r.drafts.last())["configuration_ref"].toString(), "6732");
    }

    void RulesSM6_ended_data() {
        QTest::addColumn<QString>("expected");
        QTest::newRow("expired") << "offered | time.unavailable / saved / 100 /  / ";
        QTest::newRow("started") << kOffG + " frozen / 100 / time.locked / ";
        QTest::newRow("changed") << kShownPair + " / 1. Subscription or cheer off frozen / 100 / "
                                                 "rules.draft_stale / ";
    }
    void RulesSM6_ended() {
        QFETCH(QString, expected);
        const QString how = QTest::currentDataTag();
        DraftRig r;
        QCOMPARE(firstDraft(r), "");
        r.poll.advance(ms(1000));
        if (how == u"expired") {
            r.poll.advance(ms(2000));
            QCOMPARE(draftAt(r), kOffG + " / 100 / guided.running / ");
            r.poll.advance(ms(1));
        } else if (how == u"started") {
            r.timePoll.advance(ms(1000));
            QVERIFY(r.timeAnswer(timeReply("G locked")));
        } else {
            QVERIFY(r.rulesAnswer(rulesReply("Pair")));
        }
        QCOMPARE(draftAt(r), expected);
        QCOMPARE(r.draftsLate.size(), 1);
        r.draftsLate.first()(draftReply("G off"));
        QCOMPARE(draftAt(r), expected);
        r.model.submit();
        QCOMPARE(r.drafts.size(), 1);
        if (how == u"expired") {
            QVERIFY(r.rulesAnswer(rulesReply("G")));
            QCOMPARE(draftAt(r), kOffG + " / 100 /  / ");
            QCOMPARE(sendDraft(r, 2), "");
            return;
        }
        r.model.discard();
        QCOMPARE(r.model.canSwitch(), how == u"changed");
        QCOMPARE(attempt(r), "");
        QVERIFY(r.rulesValid);
    }

    void RulesSM7_session_data() {
        QTest::addColumn<QString>("expected");
        QTest::newRow("401") << "absent / saved /  /  / ";
        QTest::newRow("403") << "offered | guided.trial_denied / saved / 100 /  / ";
        QTest::newRow("renewed") << kSavedG + " /  /  / ";
    }
    void RulesSM7_session() {
        QFETCH(QString, expected);
        const QString how = QTest::currentDataTag();
        SignOutPeer peer;
        DraftRig r;
        QCOMPARE(firstDraft(r), "");
        if (how == u"renewed") {
            r.login.bindSignOut(peer);
            r.server.loginReplies = {loginAgain()};
            QCOMPARE(r.login.renew(QString(8, 'p')), LoginModel::Renewal::Renewed);
            r.rulesBearer = r.timeBearer = bearerAgain();
            QCOMPARE(r.draftsLate.size(), 1);
            r.draftsLate.first()(reply(401, {}));
        } else {
            r.poll.advance(ms(1000));
            QCOMPARE(r.rulesReads, 2);
            QVERIFY(r.draftAnswer(reply(how.toInt(), {})));
            QCOMPARE(r.rulesLate.size(), 1);
        }
        QCOMPARE(draftAt(r), expected);
        QCOMPARE(r.login.state() == LoginModel::State::SignedIn, how != u"401");
        if (how == u"403") {
            r.rulesLate.first()(rulesReply("G"));
            QCOMPARE(draftAt(r), expected);
        }
        if (how != u"401") {
            QCOMPARE(r.next(rulesReply("G")), kShownG);
            QCOMPARE(draftAt(r), how == u"403" ? kOffG + " / 100 /  / " : expected);
        }
        QCOMPARE(r.drafts.size(), 1);
        QVERIFY(r.rulesValid);
    }

    void RulesSM8_lost_data() { RulesM4_lost_data(); }
    void RulesSM8_lost() {
        QFETCH(bool, answered);
        DraftRig r;
        QCOMPARE(firstDraft(r), "");
        const auto offer = std::exchange(r.server.replies, {});
        QVERIFY(r.draftAnswer(answered ? TransportResult(HttpReply{}) : TransportFailure{}));
        QCOMPARE(draftAt(r), "offered | time.unavailable / saved / 100 /  / ");
        r.server.replies = offer;
        r.reconnect.advance(ms(2000));
        QVERIFY(r.rulesAnswer(rulesReply("G")));
        QCOMPARE(draftAt(r), kOffG + " waiting / 100 / time.unavailable / ");
        r.model.submit();
        QVERIFY(r.timeAnswer(timeReply("G")));
        QCOMPARE(draftAt(r), kOffG + " / 100 /  / ");
        QCOMPARE(r.drafts.size(), 1);
        QCOMPARE(sendDraft(r, 2), "");
        r.model.detach();
        QCOMPARE(r.draftsLate.size(), 1);
        QSignalSpy changes(&r.model, &RulesSetupModel::changed);
        r.draftsLate.first()(draftReply("G off"));
        QCOMPARE(changes.size(), 0);
        QCOMPARE(draftAt(r), "absent / saved /  /  / ");
        QVERIFY(r.rulesValid && r.timeValid);
    }

    // What is known at 3,000 ms is not at 3,001, also before the wake says so.
    void RulesSM9_unknown_data() {
        QTest::addColumn<bool>("timed");
        QTest::newRow("sending") << true;
        QTest::newRow("time") << true;
        QTest::newRow("status") << false;
        QTest::newRow("told") << true; // of the language, with the outcome there already
    }
    void RulesSM9_unknown() {
        QFETCH(bool, timed);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r(timed);
        QVERIFY(r.begin() == kRulesOpen && r.notStarted() && r.rulesAnswer(rulesReply("G")));
        r.model.switchRule();
        auto &clock = timed ? r.timePoll : r.statusPoll;
        clock.advance(ms(1000));
        clock.advance(ms(2000));
        clock.cancel();
        if (QTest::currentDataTag() == QByteArray("sending")) {
            connect(&r.model, &RulesSetupModel::changed, &r.model, [&] {
                if (r.model.trying())
                    clock.advance(ms(1));
            });
            r.model.edit("100");
            r.model.submit();
            QCOMPARE(r.drafts.size(), 0);
        } else if (QTest::currentDataTag() == QByteArray("told")) {
            QCOMPARE(sendDraft(r), "");
            QVERIFY(r.draftAnswer(draftReply("G off")));
            clock.advance(ms(1));
            r.model.setLanguageModel(language);
        } else {
            QCOMPARE(sendDraft(r), "");
            clock.advance(ms(1));
            QVERIFY(r.draftAnswer(draftReply("G off")));
        }
        QCOMPARE(clock.now(), ms(3001));
        QVERIFY(!r.model.trying());
        QCOMPARE(draftAt(r), kOffG + " waiting / 100 / time.unavailable / ");
        QStringList told;
        connect(&r.model, &RulesSetupModel::changed, &r.model, [&] { told << draftAt(r); });
        QVERIFY(r.notStarted());
        QCOMPARE(draftAt(r), kOffG + " / 100 /  / ");
        QCOMPARE(told, QStringList(kOffG + " / 100 /  / "));
    }

    // Without a draft, when another rule is selected in between.
    void RulesSM10_selected() {
        DraftRig r;
        QVERIFY(r.begin() == kRulesOpen && r.notStarted() && r.rulesAnswer(rulesReply("K")));
        r.timePoll.advance(ms(1000));
        r.timePoll.cancel();
        r.timePoll.advance(ms(2001));
        r.model.select(1);
        QVERIFY(!r.model.canSwitch());
        QList<bool> told;
        connect(&r.model, &RulesSetupModel::changed, &r.model,
                [&] { told << r.model.canSwitch(); });
        QVERIFY(r.notStarted());
        QCOMPARE(told, QList{true});
    }

    // #1827: the save of the switch that was tried. Rows WD1-WD3 and WM1-WM9.
    void RulesWD1_request_data() {
        QTest::addColumn<QByteArray>("accepted");
        QTest::addColumn<QString>("revision");
        QTest::newRow("G") << draftReply("G off").body << "0";
        QTest::newRow("Pair") << acceptedBody(tried("7062", "100", {}, "0 0 3600000 0 false",
                                                    '[' + decided("61", "disabled") + ',' +
                                                        decided("62", "disabled") + ']'),
                                              "7", "73657475702f382f30")
                              << "7";
    }
    void RulesWD1_request() {
        QFETCH(QByteArray, accepted);
        QFETCH(QString, revision);
        const auto given = rulesReply(QTest::currentDataTag());
        const auto read = rules_json::decode(given);
        QVERIFY(read.rules);
        const auto [trial, why] =
            rules_json::trySwitched(reply(200, accepted), *read.rules, 0, "100");
        QVERIFY(trial);
        const QString id(32, 'a');
        const auto [body, problem] =
            rules_json::saveRequest(*read.rules, 0, *trial, id, timerAuthorization());
        const auto sent = QJsonDocument::fromJson(body).object();
        QCOMPARE(sent.keys(), QStringList({"configuration_ref", "definition", "expected_revision",
                                           "index", "kind", "operation_id"}));
        QCOMPARE(problem, "");
        // The rule as the server gave it, off and without a version.
        const auto settings = QJsonDocument::fromJson(given.body);
        auto rule = settings["definitions"][0].toObject();
        QJsonArray actions;
        for (const QJsonValue action : rule["actions"].toArray())
            actions << QJsonObject{{"action_ref", action["action_ref"]},
                                   {"delta", action["delta"]}};
        rule["actions"] = actions;
        rule["enabled"] = false;
        rule.remove("version_ref");
        const QJsonObject expected{{"configuration_ref", settings["configuration_ref"]},
                                   {"kind", "replace"},
                                   {"index", "0"},
                                   {"definition", rule},
                                   {"operation_id", id},
                                   {"expected_revision", revision}};
        QCOMPARE(draftIn(body), expected);
        const auto draft =
            rules_json::switchRequest(*read.rules, 0, "100", timerAuthorization()).body;
        QCOMPARE(sent["definition"], QJsonDocument::fromJson(draft)["definition"]);
    }

    void RulesWD2_confirmed_data() {
        QTest::addColumn<QByteArray>("body");
        const auto wrong = [](const char *name, const QByteArray &part, const QByteArray &other) {
            QTest::newRow(name) << changed(savedBody("7273"), part, other);
        };
        wrong("accepted twice", R"({"accepted":true)", R"({"accepted":true,"accepted":true)");
        wrong("extra member", R"("revision")", R"("a":"1","revision")");
        wrong("revision as a number", R"("revision":"1")", R"("revision":1)");
        wrong("revision 01", R"("revision":"1")", R"("revision":"01")");
        wrong("revision 2", R"("revision":"1")", R"("revision":"2")");
        wrong("other settings", R"("7273")", R"("7274")");
        wrong("no version", R"("73657475702f312f30")", "null");
        wrong("other version", R"("73657475702f312f30")", R"("73657475702f312f31")");
    }
    void RulesWD2_confirmed() {
        QFETCH(QByteArray, body);
        const auto read = rules_json::decode(rulesReply("G"));
        QVERIFY(read.rules);
        const auto accepted =
            rules_json::trySwitched(draftReply("G off"), *read.rules, 0, "100").trial;
        QVERIFY(accepted);
        const auto good =
            rules_json::trySaved(reply(200, savedBody("7273")), *read.rules, 0, *accepted);
        QCOMPARE(good.problem, "time.saved");
        const auto [trial, problem] =
            rules_json::trySaved(reply(200, body), *read.rules, 0, *accepted);
        QCOMPARE(problem, "time.unsure");
        QVERIFY(!trial);
    }

    void RulesWD3_refused_data() { RulesSD4_refused_data(); }
    void RulesWD3_refused() {
        QFETCH(QString, expected);
        LanguageModel language("en_US", std::nullopt);
        const auto read = rules_json::decode(rulesReply("G"));
        QVERIFY(read.rules);
        const auto accepted =
            rules_json::trySwitched(draftReply("G off"), *read.rules, 0, "100").trial;
        QVERIFY(accepted);
        const auto [trial, problem] =
            rules_json::trySaved(saveReply(QTest::currentDataTag()), *read.rules, 0, *accepted);
        QVERIFY(trial);
        QCOMPARE(problem, "");
        const auto shown = rules_json::display(*trial, QLocale("en"));
        const auto said = shown["refusal"].toMap();
        QCOMPARE(shown.size(), 1);
        QCOMPARE(qtTrId(said["nameId"].toByteArray().constData()) +
                     QString(" @%1.%2").arg(said["rule"].toInt()).arg(said["action"].toInt()),
                 expected);
    }

    void RulesWM1_once() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(staged(r), "");
        r.model.save();
        QCOMPARE(sendDraft(r), "");
        r.model.save();
        QVERIFY(r.draftAnswer(draftReply("G off")));
        QCOMPARE(saveAt(r), kTriedOff + " // [Save]");
        r.model.edit("99");
        r.model.save();
        QCOMPARE(saveAt(r), kOffG + " / 99 /  /  // ");
        QCOMPARE(r.saves.size(), 0);
        QCOMPARE(sendDraft(r, 2), "");
        QVERIFY(r.draftAnswer(draftReply("G off")));
        r.poll.advance(ms(1000));
        QVERIFY(r.rulesPending);
        QCOMPARE(sendSave(r), "");
        r.model.save();
        r.model.edit("5");
        r.model.discard();
        r.model.submit();
        r.rulesLate.value(0)(rulesReply("Pair"));
        r.poll.advance(ms(1000));
        QCOMPARE(saveAt(r), kTriedOff + " // time.saving");
        QCOMPARE(QList<int>({int(r.saves.size()), int(r.drafts.size()), int(r.tries.size()),
                             int(r.rulesLate.size()), r.rulesReads}),
                 QList<int>({1, 2, 0, 1, 2}));
        const auto first = ruleSaveId(r.saves.first(), draftIn(draftOfG()), "0");
        QVERIFY(!first.isEmpty());

        QVERIFY(r.saveAnswer(saveReply("saved 7273")));
        QCOMPARE(saveAt(r), "offered | time.loading / saved / 100 /  /  // time.saved");
        QCOMPARE(r.rulesReads, 3);
        QVERIFY(r.rulesAnswer(rulesReply("G saved")));
        QCOMPARE(saveAt(r), kSavedG + " / 100 /  /  // time.saved");
        QVERIFY(!r.model.rules()[0].toMap()["enabled"].toBool());
        QCOMPARE(attempt(r), "");
        const auto off = '[' + decided("737562", "disabled") + ']';
        QVERIFY(r.tryAnswer(reply(200, tried("7273", "100", {}, "0 0 3600000 0 false", off))));
        QCOMPARE(saveAt(r), QString(kTriedOff).replace(kOffG, kSavedG) + " // ");

        // On again is another change, from the saved rules.
        r.model.switchRule();
        QCOMPARE(sendDraft(r, 3, 1), "");
        const auto z = triedBody("Z");
        const auto version = QJsonDocument::fromJson(z)["configuration_ref"].toString().toLatin1();
        QVERIFY(r.draftAnswer(
            reply(200, acceptedBody(changed(z, version, "7a32"), "1", "73657475702f322f30"))));
        QCOMPARE(sendSave(r, 2), "");
        auto on = draftIn(draftOfG());
        auto rule = on["definition"].toObject();
        rule["enabled"] = true;
        on["definition"] = rule;
        on["configuration_ref"] = "7273";
        const auto second = ruleSaveId(r.saves.last(), on, "1");
        QVERIFY(!second.isEmpty() && second != first);
        QVERIFY(r.rulesValid);
    }

    // The save is of the rule that was tried, also with another one selected.
    void RulesWM2_right_data() { RulesSM2_right_data(); }
    void RulesWM2_right() {
        QFETCH(QString, expected);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(staged(r, rulesReply("K0"), timeWith({{"maximum_main_ms", "3610000"}})), "");
        QCOMPARE(sendDraft(r), "");
        QVERIFY(r.draftAnswer(draftReply("K on")));
        r.model.select(1);
        QCOMPARE(sendSave(r), "");
        const auto sent = draftIn(r.saves.first());
        QCOMPARE(sent["configuration_ref"], "6a");
        QCOMPARE(sent["index"], "0");
        QCOMPARE(sent["definition"]["name"], "Alpha");
        QCOMPARE(sent["definition"]["enabled"], true);
        QVERIFY(r.saveAnswer(saveReply(QTest::currentDataTag())));
        const auto shown = "offered | Alpha | [Beta] | Gamma | Delta / 1. Alpha on / 100 /  / "
                           "no selection / " +
                           expected + " // ";
        QCOMPARE(saveAt(r), shown);
        QCOMPARE(r.next(rulesReply("K0")), shown.section(" / ", 0, 0));
        QCOMPARE(saveAt(r), shown);
        r.model.save();
        QCOMPARE(r.saves.size(), 1);
        QCOMPARE(sendDraft(r, 2), "");
        QVERIFY(r.draftAnswer(draftReply("K on")));
        QVERIFY(r.model.canSave() && r.rulesValid);
    }

    void RulesWM3_failed_data() {
        QTest::addColumn<QString>("notice");
        for (const auto &[answer, notice] :
             {std::pair("400 invalid_json", "time.encoding"),
              {"400 invalid_primitive", "time.invalid"},
              {"413 resource_limit", "time.large"},
              {"431 resource_limit", "time.large"},
              {"author_use rules.definitions[0].actions[9].delta", "time.unsure"}})
            QTest::newRow(answer) << QString(notice);
    }
    void RulesWM3_failed() {
        QFETCH(QString, notice);
        DraftRig r;
        QCOMPARE(firstSave(r), "");
        QVERIFY(r.saveAnswer(saveReply(QTest::currentDataTag())));
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(saveAt(r), kOffG + " / 100 /  /  // " + notice);
        r.model.save();
        QCOMPARE(r.saves.size(), 1);
        QVERIFY(r.rulesValid);
    }

    void RulesWM4_conflict_data() {
        QTest::addColumn<HttpReply>("rules");
        QTest::addColumn<QString>("shown");
        QTest::newRow("time only")
            << rulesOf("6732", {ruleLike("737562", "Subscription or cheer")}) << kShownG;
        QTest::newRow("other rules") << rulesReply("Pair") << kShownPair;
    }
    void RulesWM4_conflict() {
        QFETCH(HttpReply, rules);
        QFETCH(QString, shown);
        DraftRig r;
        QCOMPARE(firstSave(r), "");
        QVERIFY(r.saveAnswer(saveReply("409 conflict")));
        QCOMPARE(saveAt(r), "offered | time.loading / saved / 100 /  /  // rules.save_conflict");
        QCOMPARE(r.rulesReads, 2);
        QVERIFY(r.rulesAnswer(rules));
        const auto stale = shown + " / 1. Subscription or cheer off frozen / 100 / "
                                   "rules.draft_stale /  // rules.save_conflict";
        QCOMPARE(saveAt(r), stale);
        r.model.edit("5");
        r.model.submit();
        r.model.save();
        QCOMPARE(saveAt(r), stale);
        QCOMPARE(r.drafts.size() + r.saves.size(), 2);
        r.model.discard();
        QCOMPARE(saveAt(r), shown + " / saved / 100 /  /  // ");
        r.model.switchRule();
        r.model.save();
        QCOMPARE(sendDraft(r, 2), "");
        QCOMPARE(r.saves.size(), 1);
    }

    // An equal read of the settings that the trial named shows what is in force now, not that
    // this save made it so.
    void RulesWM5_unsure_data() {
        QTest::addColumn<QString>("rules");
        QTest::addColumn<QString>("expected");
        const QString frozen = " / 1. Subscription or cheer off frozen / 100 / ";
        QTest::newRow("503 unavailable") << "G" << kOffG + " / 100 /  /  // time.unsure";
        QTest::newRow("no reply") << "G saved" << kShownG + frozen + " /  // rules.in_force";
        QTest::newRow("status 0") << "Pair"
                                  << kShownPair + frozen + "rules.draft_stale /  // time.unsure";
        QTest::newRow("saved 7273 2") << "G" << kOffG + " / 100 /  /  // time.unsure";
    }
    void RulesWM5_unsure() {
        QFETCH(QString, rules);
        QFETCH(QString, expected);
        const QString how = QTest::currentDataTag();
        const bool cut = how == u"no reply", lost = cut || how == u"status 0";
        DraftRig r;
        QCOMPARE(firstSave(r), "");
        const auto offer = r.server.replies;
        if (lost)
            r.server.replies.clear();
        QVERIFY(r.saveAnswer(cut    ? TransportResult(TransportFailure{})
                             : lost ? HttpReply{}
                                    : saveReply(how)));
        QCOMPARE(saveAt(r), QString("offered | %1 / saved / 100 /  /  // time.unsure")
                                .arg(lost ? "time.unavailable" : "time.loading"));
        r.server.replies = offer;
        if (lost) {
            r.reconnect.advance(ms(2000));
            QVERIFY(r.timeAnswer(timeReply("G")));
        }
        QCOMPARE(r.rulesReads, 2);
        QVERIFY(r.rulesAnswer(rulesReply(rules)));
        QCOMPARE(saveAt(r), expected);
        r.model.save();
        QCOMPARE(r.saves.size(), 1);
        if (rules != u"G") {
            r.model.submit();
            QCOMPARE(r.drafts.size(), 1);
            r.model.discard();
            QCOMPARE(saveAt(r).section(" / ", 1), "saved / 100 /  /  // ");
            return;
        }
        QCOMPARE(sendDraft(r, 2), "");
        QVERIFY(r.draftAnswer(draftReply("G off")));
        QCOMPARE(sendSave(r, 2), "");
        const auto id = ruleSaveId(r.saves.first(), draftIn(draftOfG()), "0");
        QVERIFY(!id.isEmpty());
        QCOMPARE(ruleSaveId(r.saves.last(), draftIn(draftOfG()), "0"), id);
    }

    void RulesWM6_started_data() {
        QTest::addColumn<QString>("rules");
        QTest::addColumn<QString>("expected");
        QTest::newRow("409 conflict") << "G" << kOffG + " frozen / 100 / time.locked /  // ";
        QTest::newRow("saved 7273") << "G saved" << kSavedG + " / 100 /  /  // time.saved";
    }
    void RulesWM6_started() {
        QFETCH(QString, rules);
        QFETCH(QString, expected);
        DraftRig r;
        QCOMPARE(firstSave(r), "");
        r.timePoll.advance(ms(1000));
        QVERIFY(r.timeAnswer(timeReply("G locked")));
        r.poll.advance(ms(3001));
        QCOMPARE(saveAt(r), "offered | time.unavailable / saved / 100 /  /  // time.saving");
        QVERIFY(r.savePending && r.savesLate.isEmpty());
        QCOMPARE(r.rulesReads, 1);
        QVERIFY(r.saveAnswer(saveReply(QTest::currentDataTag())));
        QVERIFY(r.rulesAnswer(rulesReply(rules)));
        QCOMPARE(saveAt(r), expected);
        QCOMPARE(r.model.rules()[0].toMap()["enabled"].toBool(), rules == u"G");
        r.timePoll.advance(ms(1000));
        QVERIFY(r.timeAnswer(timeReply("G")));
        QCOMPARE(saveAt(r), expected);
        r.model.save();
        r.model.discard();
        QVERIFY(!r.model.canSwitch());
        QCOMPARE(r.saves.size(), 1);
        QCOMPARE(attempt(r), "");
    }

    void RulesWM7_session_data() {
        QTest::addColumn<QString>("expected");
        QTest::newRow("401") << "absent / saved /  /  /  // ";
        QTest::newRow("403") << "offered | time.forbidden / saved / 100 /  /  // ";
        QTest::newRow("renewed") << kSavedG + " /  /  /  // ";
        QTest::newRow("left") << "offered / saved /  /  /  // ";
    }
    void RulesWM7_session() {
        QFETCH(QString, expected);
        const QString how = QTest::currentDataTag();
        SignOutPeer peer;
        DraftRig r;
        QCOMPARE(firstSave(r), "");
        if (how == u"renewed") {
            r.login.bindSignOut(peer);
            r.server.loginReplies = {loginAgain()};
            QCOMPARE(r.login.renew(QString(8, 'p')), LoginModel::Renewal::Renewed);
            r.rulesBearer = r.timeBearer = bearerAgain();
        } else if (how == u"left") {
            r.model.leave();
        } else {
            QVERIFY(r.saveAnswer(reply(how.toInt(), {})));
        }
        if (how == u"renewed" || how == u"left") {
            QCOMPARE(r.savesLate.size(), 1);
            r.savesLate.first()(how == u"left" ? saveReply("saved 7273") : reply(401, {}));
        }
        QCOMPARE(saveAt(r), expected);
        QCOMPARE(r.login.state() == LoginModel::State::SignedIn, how != u"401");
        if (how != u"401") {
            r.model.enter();
            QCOMPARE(r.next(rulesReply("G")), kShownG);
            QCOMPARE(saveAt(r),
                     how == u"403" ? kOffG + " / 100 /  /  // " : kSavedG + " /  /  /  // ");
        }
        QCOMPARE(r.saves.size(), 1);
        QVERIFY(r.rulesValid);
    }

    // As SM9: what is known at 3,000 ms is not at 3,001, also before a wake says so.
    void RulesWM8_lapsed_data() {
        QTest::addColumn<QString>("expected");
        QTest::newRow("time") << kOffG + " waiting / 100 / time.unavailable /  // ";
        QTest::newRow("rules") << "offered | time.unavailable / saved / 100 /  /  // ";
        // The page was not told yet when the owner pressed.
        QTest::newRow("time before") << kOffG + " waiting / 100 / time.unavailable /  // ";
        QTest::newRow("time before a trial") << kOffG + " waiting / 100 / time.unavailable /  // ";
    }
    void RulesWM8_lapsed() {
        QFETCH(QString, expected);
        const QByteArray row = QTest::currentDataTag();
        const bool time = row.startsWith("time");
        DraftRig r;
        QCOMPARE(firstDraft(r), "");
        QVERIFY(r.draftAnswer(draftReply("G off")));
        auto &clock = time ? r.timePoll : r.poll;
        clock.advance(ms(1000));
        clock.advance(ms(2000));
        clock.cancel();
        QVERIFY(r.model.canSave());
        if (row == "time")
            connect(&r.model, &RulesSetupModel::changed, &r.model, [&] {
                if (r.model.saveId() == u"time.saving")
                    clock.advance(ms(1));
            });
        else
            clock.advance(ms(1));
        row.endsWith("trial") ? r.model.submit() : r.model.save();
        QCOMPARE(clock.now(), ms(3001));
        QCOMPARE(saveAt(r), expected);
        QVERIFY(r.rulesPending);
        QVERIFY(time ? r.timeAnswer(timeReply("G")) : r.rulesAnswer(rulesReply("G")));
        QCOMPARE(saveAt(r), kOffG + " / 100 /  /  // ");
        r.model.save();
        QCOMPARE(r.saves.size(), 0);
        QCOMPARE(r.drafts.size(), 1);
        QVERIFY(r.rulesValid);
    }

    // The trial has a reason instead of figures, which prevents no save.
    void RulesWM9_reason() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(staged(r, switched(rulesReply("missing_fact"), 0, false, "6d67")), "");
        QCOMPARE(sendDraft(r), "");
        QVERIFY(r.draftAnswer(reply(200, acceptedBody(triedBody("missing_fact")))));
        QCOMPARE(saveAt(r), "offered | [Alpha] / 1. Alpha on / 100 / guided.missing_fact / "
                            "1. Alpha: Missing information // [Save]");
        QCOMPARE(sendSave(r), "");
        const auto sent = draftIn(r.saves.first());
        QCOMPARE(sent["definition"]["enabled"], true);
    }

    // #1837: the amounts of one rule, tried and saved. Rows M1-M10 are the brief's table.
    void RulesAM1_ends_data() {
        QTest::addColumn<QString>("fixed");
        QTest::addColumn<QByteArray>("reason");
        QTest::newRow("2562047788015:12:55.807")
            << "9223372036854775807" << QByteArray("limit_reached");
        QTest::newRow("-2562047788015:12:55.808")
            << "-9223372036854775808" << QByteArray("unsupported_rule");
    }
    void RulesAM1_ends() {
        QFETCH(QString, fixed);
        QFETCH(QByteArray, reason);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(opened(r, "G"), "");
        QCOMPARE(typedAt(r), "page.time +0:01:00");
        r.model.editAmount(0, QTest::currentDataTag());
        QCOMPARE(sendDraft(r), "");
        QCOMPARE(
            draftIn(r.drafts.first()),
            draftWith(rulesReply("G"), {actionOf("616464", kMilliseconds, fixed, "6d61696e")}));
        QVERIFY(r.draftAnswer(
            reply(200, acceptedBody(tried("6767", "100", reason, {},
                                          '[' + decided("737562", "selected") + ']')))));
        QCOMPARE(saveAt(r), kShownG + " / 1. Subscription or cheer on / 100 / guided." + reason +
                                " / 1. Subscription or cheer: Selected // [Save]");
    }

    void RulesAM2_points_data() {
        QTest::addColumn<QString>("fixed");
        QTest::addColumn<QString>("shown");
        QTest::addColumn<QVariantList>("idle");
        QTest::newRow("0") << "0" << "0" << QVariantList{1, 2};
        QTest::newRow("0,000001") << "1" << "+0.000001" << QVariantList{1};
        QTest::newRow("9223372036854.775807")
            << "9223372036854775807" << "+9223372036854.775807" << QVariantList{1};
    }
    void RulesAM2_points() {
        QFETCH(QString, fixed);
        QFETCH(QString, shown);
        QFETCH(QVariantList, idle);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(opened(r, "Pair"), "");
        r.model.editAmount(1, QTest::currentDataTag());
        QCOMPARE(sendDraft(r), "");
        QCOMPARE(draftIn(r.drafts.first()), pairWith("-0.40", fixed));
        QVERIFY(r.draftAnswer(draftReply("Pair 7062 0 3600000 " + fixed)));
        QCOMPARE(saveAt(r), kPairOn + " / 100 /  / 100 1 0:00:00 1:00:00 " + shown +
                                " No | 1. Alpha: Selected, Time 0:00:00 > 0:00:00 No, Points " +
                                shown + " > " + shown + " | 2. Beta: Off // [Save]");
        QCOMPARE(r.model.draft()["idle"].toList(), idle);
        QCOMPARE(sendSave(r), "");
        QVERIFY(!ruleSaveId(r.saves.first(), pairWith("-0.40", fixed), "0").isEmpty());
        QCOMPARE(ruleIn(r.saves.first()), ruleIn(r.drafts.first()));
    }

    // M4 (#501): a trial that is accepted already, and the save that follows it in either format.
    void RulesAM2_format() {
        LanguageModel language("en_US", std::nullopt);
        const auto said = [](const QString &points) {
            return kPairOn + " / 100 /  / 100 1 0:00:00 1:00:00 " + points +
                   " No | 1. Alpha: Selected, Time 0:00:00 > 0:00:00 No, Points " + points + " > " +
                   points + " | 2. Beta: Off // [Save]";
        };
        const QString typed = kListTime + " | rules.points 0,000001";
        for (const QString name : {"de_DE", "en_US"}) {
            DraftRig r;
            r.model.setLanguageModel(language);
            QCOMPARE(opened(r, "Pair"), "");
            r.model.editAmount(1, "0,000001");
            QCOMPARE(sendDraft(r), "");
            QVERIFY(r.draftAnswer(draftReply("Pair 7062 0 3600000 1")));
            QCOMPARE(saveAt(r), said(name == u"de_DE" ? "+0.000001" : "+0,000001"));
            chooseFormat(language, name);
            QCOMPARE(saveAt(r), said(name == u"de_DE" ? "+0,000001" : "+0.000001"));
            QCOMPARE(typedAt(r), typed);
            QCOMPARE(sendSave(r), "");
            QVERIFY(!ruleSaveId(r.saves.first(), pairWith("-0.40", "1"), "0").isEmpty());
            QCOMPARE(ruleIn(r.saves.first()), ruleIn(r.drafts.first()));
        }
    }

    // A field that holds the shown text again was not edited, and its amount goes back as it came.
    void RulesAM3_time_data() {
        QTest::addColumn<QString>("fixed");
        QTest::addColumn<HttpReply>("answer");
        QTest::addColumn<QString>("expected");
        QTest::newRow("0:05:00")
            << "300000" << draftReply("Pair 7062 300000 3900000 1200")
            << " /  / 100 1 +0:05:00 1:05:00 +0.0012 No | 1. Alpha: Selected, Time +0:05:00 > "
               "+0:05:00 No, Points +0.0012 > +0.0012 | 2. Beta: Off";
        QTest::newRow("-0:00:01,500")
            << "-1500"
            << reply(200, acceptedBody(tried("7062", "100", "unsupported_rule", {},
                                             '[' + decided("61", "selected") + ',' +
                                                 decided("62", "disabled") + ']')))
            << " / guided.unsupported_rule / 1. Alpha: Selected | 2. Beta: Off";
    }
    void RulesAM3_time() {
        QFETCH(QString, fixed);
        QFETCH(HttpReply, answer);
        QFETCH(QString, expected);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(opened(r, "Pair"), "");
        const QString points = "1.20e+03 millionths of a point";
        QCOMPARE(typedAt(r), "page.time -0.40 ms | rules.points " + points);
        r.model.editAmount(0, QTest::currentDataTag());
        r.model.editAmount(1, points + '0');
        r.model.editAmount(1, points);
        QCOMPARE(sendDraft(r), "");
        QCOMPARE(draftIn(r.drafts.first()), pairWith(fixed, "1.20e+03"));
        QVERIFY(r.draftAnswer(answer));
        QCOMPARE(saveAt(r), kPairOn + " / 100" + expected + " // [Save]");
        QCOMPARE(sendSave(r), "");
        QVERIFY(!ruleSaveId(r.saves.first(), pairWith(fixed, "1.20e+03"), "0").isEmpty());
        QCOMPARE(ruleIn(r.saves.first()), ruleIn(r.drafts.first()));
        QCOMPARE(r.drafts.size(), 1);
    }

    void RulesAM4_wrong_data() {
        QTest::addColumn<QString>("problem");
        for (const char *text :
             {"[]", "[5:00]", "[0:60:00]", "[300000]", "[0:00:00.1]", "[0:00:00.0001]"})
            QTest::newRow(text) << "rules.bad_time_amount";
        QTest::newRow("[2562047788015:12:55.808]") << "rules.amount_limit";
        QTest::newRow("[-0.000001]") << "rules.negative_points";
        QTest::newRow("[0.0000001]") << "rules.amount_limit";
        QTest::newRow("[1e3]") << "rules.bad_points_amount";
    }
    void RulesAM4_wrong() {
        QFETCH(QString, problem);
        const auto text = QString(QTest::currentDataTag()).chopped(1).mid(1);
        const bool points = text == u"1e3" || text.contains("0.00000");
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(opened(r, points ? "Pair" : "G"), "");
        r.model.editAmount(points, text);
        r.model.edit("100");
        r.model.submit();
        r.model.save();
        QCOMPARE(typedAt(r), (points ? "page.time -0.40 ms | rules.points " : "page.time ") + text +
                                 " ! " + problem);
        QCOMPARE(r.drafts.size() + r.tries.size() + r.saves.size(), 0);
        QCOMPARE(saveAt(r), (points ? kPairOn : kShownG + " / 1. Subscription or cheer on") +
                                " / 100 /  /  // ");
    }

    void RulesAM5_first_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("unit");
        QTest::addColumn<QString>("answer");
        QTest::addColumn<QString>("expected");
        QTest::newRow("time") << "0:00:00.001" << kMilliseconds << "66 time 1 3600001"
                              << "100 1 +0:00:00.001 1:00:00.001 0 No | 1. Alpha: Selected, Time "
                                 "+0:00:00.001 > +0:00:00.001 No";
        QTest::newRow("points") << "0.000001" << kMicroPoints << "67 points 1 3600000"
                                << "100 1 0:00:00 1:00:00 +0.000001 No | 1. Alpha: Selected, "
                                   "Points +0.000001 > +0.000001";
    }
    void RulesAM5_first() {
        QFETCH(QString, text);
        QFETCH(QString, unit);
        QFETCH(QString, answer);
        QFETCH(QString, expected);
        const auto settings = answer.section(' ', 0, 0);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(opened(r, "Empty"), "");
        r.model.edit("100");
        r.model.submit();
        QVERIFY(r.drafts.isEmpty() && typedAt(r).isEmpty());
        r.model.chooseAction(unit == kMilliseconds);
        r.model.editAmount(0, text);
        QCOMPARE(sendDraft(r), "");
        QCOMPARE(draftIn(r.drafts.first()), emptyWith(unit, "1"));
        QVERIFY(r.draftAnswer(draftReply("First " + answer)));
        QCOMPARE(saveAt(r), kAlphaOn + " / 100 /  / " + expected + " // [Save]");
        QCOMPARE(sendSave(r), "");
        QVERIFY(!ruleSaveId(r.saves.first(), emptyWith(unit, "1"), "0").isEmpty());
        QCOMPARE(ruleIn(r.saves.first()), ruleIn(r.drafts.first()));
        QVERIFY(r.saveAnswer(saveReply("saved " + settings)));
        QCOMPARE(saveAt(r), "offered | time.loading / saved / 100 /  /  // time.saved");
        QVERIFY(r.rulesAnswer(rulesReply("First " + answer.section(' ', 0, 2))));
        QCOMPARE(saveAt(r), "offered | [Alpha] / saved / 100 /  /  // time.saved");
        const auto changes = r.model.rules()[0].toMap()["changes"].toList();
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes[0].toMap()["amount"].toString(), '+' + text);
    }

    void RulesAM6_both() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(opened(r, "Pair"), "");
        r.model.editAmount(0, "0:00:00.001");
        r.model.editAmount(1, "0.000001");
        r.model.select(1);
        QCOMPARE(sendDraft(r), "");
        QCOMPARE(draftIn(r.drafts.first()), pairWith("1", "1"));
        QVERIFY(r.draftAnswer(draftReply("Pair 7062 1 3600001 1")));
        const QString draft = "offered | Alpha | [Beta] / 1. Alpha on / 100 /  / ";
        QCOMPARE(saveAt(r), draft + "100 1 +0:00:00.001 1:00:00.001 +0.000001 No | 1. Alpha: "
                                    "Selected, Time +0:00:00.001 > +0:00:00.001 No, Points "
                                    "+0.000001 > +0.000001 | 2. Beta: Off // [Save]");
        r.model.editAmount(1, "-0");
        QCOMPARE(saveAt(r), draft + " // ");
        r.model.save();
        QCOMPARE(r.saves.size(), 0);
        QCOMPARE(sendDraft(r, 2), "");
        QCOMPARE(draftIn(r.drafts.last()), pairWith("1", "-0"));
    }

    void RulesAM7_refused_data() {
        QTest::addColumn<int>("saves");
        QTest::addColumn<QString>("expected");
        QTest::newRow("author_use rules.definitions[0].actions[0].delta")
            << 0 << "You do not have the right to this credit.";
        QTest::newRow("author_grant rules.definitions[0].actions[0].delta")
            << 1 << "You may use this credit yourself, but not put it into a rule.";
        // A server that does not fill in the target yet.
        QTest::newRow("missing_key rules.definitions[0].actions[0].delta.target_ref")
            << 0 << "A required field is missing.";
    }
    void RulesAM7_refused() {
        QFETCH(int, saves);
        QFETCH(QString, expected);
        const QString why = QTest::currentDataTag();
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        if (saves) {
            QCOMPARE(firstAccepted(r, "points", "0.000001", "First 67 points 1 3600000"), "");
            QCOMPARE(sendSave(r), "");
            QVERIFY(r.saveAnswer(saveReply(why)));
        } else {
            QCOMPARE(firstAccepted(r, "points", "0.000001", why), "");
        }
        QCOMPARE(saveAt(r), kAlphaOn + " / 100 /  / no selection / " + expected + " @0.1 // ");
        QCOMPARE(typedAt(r), "rules.points 0.000001");
        r.model.save();
        QCOMPARE(r.saves.size(), saves);
    }

    void RulesAM8_start_data() {
        QTest::addColumn<QString>("expected");
        QTest::newRow("unknown") << " waiting / 100 / time.unavailable /  // ";
        QTest::newRow("locked") << " frozen / 100 / time.locked /  // ";
    }
    void RulesAM8_start() {
        QFETCH(QString, expected);
        const bool locked = QTest::currentDataTag() == QByteArray("locked");
        DraftRig r;
        QVERIFY(r.begin() == kRulesOpen && r.rulesAnswer(rulesReply("Empty")) && r.timePending);
        r.model.editAmounts();
        QVERIFY(r.model.draft().isEmpty() && r.timeAnswer(timeReply("G")));
        r.model.editAmounts();
        QVERIFY(r.model.draft()["ready"].toBool());
        r.model.chooseAction(true);
        r.model.editAmount(0, "0:00:00.001");
        QCOMPARE(sendDraft(r), "");
        r.timePoll.advance(ms(1000));
        QVERIFY(r.timePending);
        if (locked)
            QVERIFY(r.timeAnswer(timeReply("G locked")));
        else
            r.timePoll.advance(ms(2001));
        QCOMPARE(saveAt(r), kAlphaOn + expected);
        QCOMPARE(r.draftsLate.size(), 1);
        r.draftsLate.first()(draftReply("First 66 time 1 3600001"));
        const auto blocked = [&] {
            r.model.chooseAction(false);
            r.model.editAmount(0, "0:00:00.002");
            r.model.submit();
            r.model.save();
            return saveAt(r) + typedAt(r);
        };
        const QString typed = "page.time 0:00:00.001";
        QCOMPARE(blocked(), kAlphaOn + expected + typed);
        if (locked)
            r.timePoll.advance(ms(1000));
        QVERIFY(r.timeAnswer(timeReply("G")));
        if (locked) {
            QCOMPARE(blocked(), kAlphaOn + expected + typed);
        } else {
            QCOMPARE(saveAt(r) + typedAt(r), kAlphaOn + " / 100 /  /  // " + typed);
            QCOMPARE(sendDraft(r, 2), "");
        }
        QCOMPARE(r.drafts.size(), locked ? 1 : 2);
        QCOMPARE(r.saves.size(), 0);
    }

    void RulesAM9_changed_data() {
        QTest::addColumn<QString>("notice");
        QTest::newRow("read") << "";
        QTest::newRow("409 conflict") << "rules.save_conflict";
    }
    void RulesAM9_changed() {
        QFETCH(QString, notice);
        DraftRig r;
        QCOMPARE(firstAccepted(r, "time", "0:00:00.001", "First 66 time 1 3600001"), "");
        if (notice.isEmpty()) {
            r.poll.advance(ms(1000));
        } else {
            QCOMPARE(sendSave(r), "");
            QVERIFY(r.saveAnswer(saveReply(QTest::currentDataTag())));
        }
        QVERIFY(r.rulesAnswer(rulesReply("Pair")));
        const auto stale = kPairOn + " frozen / 100 / rules.draft_stale /  // " + notice;
        QCOMPARE(saveAt(r), stale);
        r.model.editAmount(0, "0:00:00.002");
        r.model.submit();
        r.model.save();
        QCOMPARE(saveAt(r), stale);
        QCOMPARE(typedAt(r), "page.time 0:00:00.001");
        QCOMPARE(r.drafts.size(), 1);
        QCOMPARE(r.saves.size(), notice.isEmpty() ? 0 : 1);
    }

    // A lost save is told apart from the next one by what it says, not only by its revision.
    void RulesAM10_unsure() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto lost = [&r](const QString &next) {
            const auto offer = r.server.replies;
            r.server.replies.clear();
            const bool answered = r.saveAnswer(TransportFailure{});
            r.server.replies = offer;
            r.reconnect.advance(ms(2000));
            return answered && r.timeAnswer(timeReply("G")) && r.rulesAnswer(rulesReply(next));
        };
        const auto idOf = [&r](const QString &fixed) {
            return ruleSaveId(r.saves.last(), emptyWith(kMilliseconds, fixed), "0");
        };
        QCOMPARE(firstAccepted(r, "time", "0:00:00.001", "First 66 time 1 3600001"), "");
        QCOMPARE(sendSave(r), "");
        QVERIFY(lost("Empty"));
        const QString unsure = kAlphaOn + " / 100 /  /  // time.unsure";
        QCOMPARE(saveAt(r) + typedAt(r), unsure + "page.time 0:00:00.001");
        QCOMPARE(r.saves.size(), 1);
        const auto id = idOf("1");
        QVERIFY(!id.isEmpty());
        QCOMPARE(sendDraft(r, 2), "");
        QVERIFY(r.draftAnswer(draftReply("First 66 time 1 3600001")));
        QCOMPARE(sendSave(r, 2), "");
        QCOMPARE(idOf("1"), id);
        QVERIFY(r.saveAnswer(saveReply("503 unavailable")));
        QVERIFY(r.rulesAnswer(rulesReply("Empty")));
        QCOMPARE(saveAt(r), unsure);
        r.model.editAmount(0, "0:00:00.002");
        QCOMPARE(sendDraft(r, 3), "");
        QCOMPARE(draftIn(r.drafts.last()), emptyWith(kMilliseconds, "2"));
        QVERIFY(r.draftAnswer(draftReply("First 68 time 2 3600002")));
        QCOMPARE(saveAt(r), kAlphaOn + " / 100 /  / 100 1 +0:00:00.002 1:00:00.002 0 No | 1. "
                                       "Alpha: Selected, Time +0:00:00.002 > +0:00:00.002 No // "
                                       "[Save]");
        QCOMPARE(sendSave(r, 3), "");
        QVERIFY(!idOf("2").isEmpty() && idOf("2") != id);
        QVERIFY(lost("First 68 time 2"));
        const QString there = kAlphaOn + " frozen / 100 /  /  // rules.in_force";
        QCOMPARE(saveAt(r), there);
        r.model.editAmount(0, "0:00:00.001");
        r.model.submit();
        r.model.save();
        QCOMPARE(saveAt(r) + typedAt(r), there + "page.time 0:00:00.002");
        QCOMPARE(r.drafts.size() + r.saves.size(), 6);
        r.model.discard();
        QCOMPARE(saveAt(r), "offered | [Alpha] / saved / 100 /  /  // ");
    }

    // #1838: the list and the texts of one rule changed, tried and saved. Rows O1-O15 are the
    // brief's table.
    void RulesO1_insert() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesReply("E0");
        QCOMPARE(first(r, rules, "rules.edit_text"), "no draft");
        for (const char *what : {"rules.duplicate", "rules.remove", "rules.move_up"})
            QCOMPARE(begun(r, what), "no draft");
        QCOMPARE(begun(r, "rules.insert"), "");
        const QString about = "offered | rules.empty / rules.insert 1. ";
        QCOMPARE(orderAt(r), about + " off [] [] #1  /  /  /  // ");
        r.model.editText(0, "X");
        const auto change = orderOf(rules, "new", 0, newRule("X"));
        QCOMPARE(triedAs(r, change, idle("81", kNewOff)), "");
        QCOMPARE(orderAt(r), about + "X off [X] [] #1 X / 100 /  / 100 0 0:00:00 1:00:00 0 No | "
                                     "1. X: Off // [Save]");
        QCOMPARE(stored(r, change, "81", {newRule("X")}), "offered | [X]" + kStored);
        QCOMPARE(listedAt(r, 0), (QVariantList{"X", "", false, 0}));
        r.model.editAmounts();
        QVERIFY(r.model.draft()["first"].toBool());
    }

    // The copy is tried with another rule selected, and is selected itself once it is there.
    void RulesO2_duplicate() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesReply("Pair");
        QCOMPARE(first(r, rules, "rules.duplicate"), "");
        r.model.select(1);
        const auto pair = listOf(rules);
        auto copy = pair[0].toObject();
        copy["rule_ref"] = kRule1;
        copy["enabled"] = false;
        const auto change = orderOf(rules, "new", 1, copy);
        const auto both = effect("616464", "milliseconds", "0", "0") + ',' +
                          effect("63", "micro_points", "1200", "1200");
        const auto off = decided("62", "disabled");
        const auto all = '[' + decided("61", "selected", both) + ',' + kNewOff + ',' + off + ']';
        const auto trial = tried("82", "100", {}, "1 0 3600000 1200 false", all);
        QCOMPARE(triedAs(r, change, acceptedBody(trial)), "");
        QCOMPARE(orderAt(r), "offered | Alpha | [Beta] / rules.duplicate 2. Alpha off [Alpha] [" +
                                 copy["description"].toString() +
                                 "] #1 Alpha #2 Alpha #3 Beta / 100 /  / 100 1 0:00:00 1:00:00 "
                                 "+0.0012 No | 1. Alpha: Selected, Time 0:00:00 > 0:00:00 No, "
                                 "Points +0.0012 > +0.0012 | 2. Alpha: Off | 3. Beta: Off // "
                                 "[Save]");
        QCOMPARE(stored(r, change, "82", {pair[0], stamped(copy), pair[1]}),
                 "offered | Alpha | [Alpha] | Beta" + kStored);
        for (const int i : {0, 1}) {
            QCOMPARE(r.model.rules()[i].toMap()["excludes"].toList(), QVariantList{2});
            QCOMPARE(listedAt(r, i),
                     (QVariantList{"Alpha", QStringLiteral("<b>A</b>\ne\u0301"), i == 0, 2}));
        }
    }

    void RulesO3_texts_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QByteArray>("settings");
        QTest::newRow("name") << kCat << QByteArray("83");
        QTest::newRow("description") << ownText() << QByteArray("84");
    }
    void RulesO3_texts() {
        QFETCH(QString, text);
        QFETCH(QByteArray, settings);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        r.model.setLanguageModel(language);
        const auto rules = rulesReply("G");
        QCOMPARE(first(r, rules, "rules.edit_text"), "");
        r.model.editText(text == kCat ? 0 : 1, text);
        auto rule = listOf(rules)[0].toObject();
        rule[QTest::currentDataTag()] = text;
        const auto change = orderOf(rules, "replace", 0, rule);
        QCOMPARE(triedAs(r, change, orderReply("Texts " + settings).body), "");
        const auto name = rule["name"].toString();
        const auto about = kShownG + " / rules.edit_text 1. " + name + " on [" + name + "] [" +
                           rule["description"].toString() + "] #1 " + name +
                           " / 100 /  / 100 1 +0:01:00 1:01:00 0 ";
        QCOMPARE(orderAt(r),
                 about + "No | 1. " + name + ": Selected, Time +0:01:00 > +0:01:00 No // [Save]");
        QVERIFY(language.setLanguage("de"));
        QCOMPARE(orderAt(r), about + "Nein | 1. " + name +
                                 ": Ausgewählt, Zeit +0:01:00 > +0:01:00 Nein // [Save]");
        QCOMPARE(stored(r, change, settings, {stamped(rule)}),
                 "offered | [" + name + ']' + kStored);
        QCOMPARE(listedAt(r, 0),
                 (text == kCat ? QVariantList{kCat, "One minute per qualifying event", true, 1}
                               : QVariantList{"Subscription or cheer",
                                              QStringLiteral(" <b>&</b>\ne\u0301 "), true, 1}));
    }

    void RulesO4_wrong_data() {
        QTest::addColumn<int>("field");
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("problem");
        const QString full(2048, QChar(0xE9));
        QTest::newRow("no name") << 0 << "" << "rules.name_required";
        QTest::newRow("4096 bytes") << 0 << full << "";
        QTest::newRow("4097 bytes") << 0 << full + 'x' << "rules.resource_limit";
        QTest::newRow("description") << 1 << QString(4097, 'x') << "rules.resource_limit";
    }
    void RulesO4_wrong() {
        QFETCH(int, field);
        QFETCH(QString, text);
        QFETCH(QString, problem);
        DraftRig r;
        QCOMPARE(first(r, rulesReply("G"), "rules.edit_text"), "");
        r.model.editText(field, text);
        r.model.edit("100");
        r.model.submit();
        r.model.save();
        const auto texts = r.model.draft()["texts"].toList();
        const auto wrong = texts[field].toMap();
        QCOMPARE(wrong["text"].toString(), text);
        QCOMPARE(wrong["problemId"].toString(), problem);
        QCOMPARE(texts[1 - field].toMap()["problemId"].toString(), "");
        QCOMPARE(r.model.trialId(), problem.isEmpty() ? "time.large" : "");
        QCOMPARE(r.model.bits(), "100");
        QCOMPARE(r.drafts.size() + r.tries.size() + r.saves.size(), 0);
    }

    void RulesO5_move_data() {
        QTest::addColumn<int>("from");
        QTest::addColumn<QString>("draft");
        QTest::addColumn<QString>("after");
        QTest::newRow("85") << 1 << "Alpha | [Beta] / rules.move_up 2. Beta on > 1"
                            << "[Beta] | Alpha";
        QTest::newRow("86") << 0 << "[Alpha] | Beta / rules.move_down 1. Alpha on > 2"
                            << "Beta | [Alpha]";
    }
    void RulesO5_move() {
        QFETCH(int, from);
        QFETCH(QString, draft);
        QFETCH(QString, after);
        const QByteArray settings = QTest::currentDataTag();
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesReply("T");
        QCOMPARE(first(r, rules, "rules.move_up"), "no draft");
        QCOMPARE(begun(r, "rules.move_down", 1), "no draft");
        QCOMPARE(attempt(r), "");
        const auto behind = decided("62", "exclusive_group", {}, "61");
        QVERIFY(r.tryAnswer(
            reply(200, tried("74", "100", {}, "1 60000 3660000 0 false",
                             '[' + decided("61", "selected", kMinute) + ',' + behind + ']',
                             R"([["61","62"]])"))));
        QCOMPARE(tryAt(r).section(" / ", 3),
                 "100 1 +0:01:00 1:01:00 0 No | 1. Alpha: Selected, Time +0:01:00 > +0:01:00 No | "
                 "2. Beta: Group won by 1. Alpha | 1. Alpha = 2. Beta");
        QCOMPARE(begun(r, from ? "rules.move_up" : "rules.move_down", from), "");
        auto change = orderOf(rules, "move", from);
        change["to"] = QString::number(1 - from);
        QCOMPARE(triedAs(r, change, orderReply("Beta first " + settings).body, 1, 1), "");
        QCOMPARE(orderAt(r), "offered | " + draft +
                                 " #1 Beta #2 Alpha / 100 /  / 100 1 +0:00:00.017 1:00:00.017 0 No "
                                 "| 1. Beta: Selected, Time +0:00:00.017 > +0:00:00.017 No | "
                                 "2. Alpha: Group won by 1. Beta | 1. Beta = 2. Alpha // [Save]");
        auto all = listOf(rules);
        all[from] = stamped(all[from].toObject(), false);
        QCOMPARE(stored(r, change, settings, {all[1], all[0]}), "offered | " + after + kStored);
    }

    void RulesO6_remove() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesReply("G");
        QCOMPARE(first(r, rules, "rules.move_up"), "no draft");
        QCOMPARE(begun(r, "rules.move_down"), "no draft");
        QCOMPARE(begun(r, "rules.remove"), "");
        const auto change = orderOf(rules, "remove", 0);
        QCOMPARE(triedAs(r, change, unversioned(idle("87", {}))), "");
        QCOMPARE(orderAt(r), kShownG + " / rules.remove 1. Subscription or cheer on / 100 /  / 100 "
                                       "0 0:00:00 1:00:00 0 No // [Save]");
        QCOMPARE(stored(r, change, "87", {}), "offered | rules.empty" + kStored);
        QCOMPARE(r.model.selected(), -1);
        QVERIFY(r.model.canInsert());
    }

    // An exclusion that no longer holds names both rules. One that contradicts the change is no
    // answer to it.
    void RulesO7_edge_data() {
        QTest::addColumn<QStringList>("details"); // the wrong one and the right one
        QTest::addColumn<QString>("en");
        QTest::addColumn<QString>("de");
        const QString gone = "no such rule", rank = "rules.definitions[0] does not rank lower";
        QTest::newRow("rules.remove")
            << QStringList{rank, gone} << "This rule excludes the removed rule. @0.0 > 2. Beta"
            << "Diese Regel schließt die entfernte Regel aus. @0.0 > 2. Beta";
        QTest::newRow("rules.move_up")
            << QStringList{gone, rank} << "The excluded rule must rank lower. @1.0 > 1. Beta"
            << "Die ausgeschlossene Regel muss nachrangig sein. @1.0 > 1. Beta";
    }
    void RulesO7_edge() {
        QFETCH(QStringList, details);
        QFETCH(QString, en);
        QFETCH(QString, de);
        const QString what = QTest::currentDataTag();
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(first(r, rulesReply("Pair"), what, 1), "");
        const QByteArray at = what == u"rules.remove" ? "[0]" : "[1]";
        const auto answer = [&](const QString &detail) {
            const auto body =
                refusedBody("invalid_value", "rules.definitions" + at + ".excluded_rule_refs[0]");
            return reply(200, changed(body, "null", '"' + detail.toLatin1() + '"'));
        };
        QCOMPARE(sendDraft(r), "");
        const QString about =
            what == u"rules.remove"
                ? "offered | Alpha | [Beta] / rules.remove 2. Beta off #1 Alpha / 100"
                : "offered | Alpha | [Beta] / rules.move_up 2. Beta off > 1 #1 Beta #2 Alpha / 100";
        QCOMPARE(orderAt(r), about + " / guided.running /  // ");
        QVERIFY(r.draftAnswer(answer(details[0])));
        QCOMPARE(orderAt(r), about + " / guided.trial_invalid /  // ");
        QCOMPARE(sendDraft(r, 2), "");
        QVERIFY(r.draftAnswer(answer(details[1])));
        QCOMPARE(orderAt(r), about + " /  / no selection / " + en + " // ");
        QVERIFY(language.setLanguage("de"));
        QCOMPARE(orderAt(r).section(" / ", 5), de + " // ");
        QCOMPARE(r.model.bits(), "100");
    }

    void RulesO8_right_data() {
        QTest::addColumn<QString>("expected");
        QTest::newRow("author_use") << "You do not have the right to this credit.";
        QTest::newRow("author_grant")
            << "You may use this credit yourself, but not put it into a rule.";
    }
    void RulesO8_right() {
        QFETCH(QString, expected);
        const QByteArray code = QTest::currentDataTag();
        const bool saving = code == "author_grant";
        const auto refusal = reply(200, refusedBody(code, "rules.definitions[1].actions[1].delta"));
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(first(r, rulesReply("Pair"), "rules.duplicate"), "");
        QCOMPARE(sendDraft(r), "");
        QCOMPARE(orderAt(r), kCopied + " / guided.running /  // ");
        if (saving) {
            const auto trial = tried("82", "100", "limit_reached", {}, "null");
            QVERIFY(r.draftAnswer(reply(200, acceptedBody(trial))));
            QCOMPARE(sendSave(r), "");
            QVERIFY(r.saveAnswer(refusal) && r.rulesAnswer(rulesReply("Pair")));
        } else {
            QVERIFY(r.draftAnswer(refusal));
        }
        QCOMPARE(orderAt(r), kCopied + " /  / no selection / " + expected + " @1.2 // ");
        r.model.save();
        QCOMPARE(r.drafts.size(), 1);
        QCOMPARE(r.saves.size(), saving ? 1 : 0);
    }
    // The figures of the accepted trial go with the save that the server refuses.
    void RulesO8_figures() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(first(r, rulesReply("Pair"), "rules.duplicate"), "");
        QCOMPARE(sendDraft(r), "");
        const auto all = '[' + decided("61", "selected", kTimeRun + ',' + kPointsRun) + ',' +
                         kNewOff + ',' + decided("62", "disabled") + ']';
        const auto trial = tried("82", "100", {}, "1 0 3600000 1200 false", all);
        QVERIFY(r.draftAnswer(reply(200, acceptedBody(trial))));
        QCOMPARE(orderAt(r), kCopied + " /  / 100 1 0:00:00 1:00:00 +0.0012 No | 1. Alpha: "
                                       "Selected, Time 0:00:00 > 0:00:00 No, Points +0.0012 > "
                                       "+0.0012 | 2. Alpha: Off | 3. Beta: Off // [Save]");
        QCOMPARE(sendSave(r), "");
        QVERIFY(r.saveAnswer(saveReply("author_grant rules.definitions[1].actions[1].delta")) &&
                r.rulesAnswer(rulesReply("Pair")));
        QCOMPARE(orderAt(r), kCopied + " /  / no selection / You may use this credit yourself, "
                                       "but not put it into a rule. @1.2 // ");
    }

    void RulesO9_start_data() { RulesAM8_start_data(); }
    void RulesO9_start() {
        QFETCH(QString, expected); // from the state on
        const bool locked = QTest::currentDataTag() == QByteArray("locked");
        DraftRig r;
        QVERIFY(r.begin() == kRulesOpen && r.rulesAnswer(rulesReply("G")) && r.timePending);
        QCOMPARE(begun(r, "rules.edit_text"), "no draft");
        QVERIFY(!r.model.canInsert() && r.timeAnswer(timeReply("G")));
        QCOMPARE(begun(r, "rules.edit_text"), "");
        r.model.editText(0, kCat);
        QCOMPARE(sendDraft(r), "");
        r.timePoll.advance(ms(1000));
        QVERIFY(r.timePending);
        if (locked)
            QVERIFY(r.timeAnswer(timeReply("G locked")));
        else
            r.timePoll.advance(ms(2001));
        QCOMPARE(r.draftsLate.size(), 1);
        r.draftsLate.first()(orderReply("Texts 83"));
        const auto about = [](const QString &state) {
            return kShownG + " / rules.edit_text 1. " + kCat + " on" + state.section(" / ", 0, 0) +
                   " [" + kCat + "] [One minute per qualifying event] #1 " + kCat + " / " +
                   state.section(" / ", 1);
        };
        const auto blocked = [&r] {
            r.model.editText(0, "X");
            r.model.edit("99");
            r.model.submit();
            r.model.save();
            return orderAt(r);
        };
        QCOMPARE(orderAt(r), about(expected));
        QCOMPARE(blocked(), about(expected));
        if (locked)
            r.timePoll.advance(ms(1000));
        QVERIFY(r.timeAnswer(timeReply("G")));
        QCOMPARE(locked ? blocked() : orderAt(r), about(locked ? expected : " / 100 /  /  // "));
        QCOMPARE(r.drafts.size() + r.saves.size(), 1);
        QVERIFY(locked || sendDraft(r, 2).isEmpty());
    }

    void RulesO10_changed_data() { RulesAM9_changed_data(); }
    void RulesO10_changed() {
        QFETCH(QString, notice);
        DraftRig r;
        QCOMPARE(first(r, rulesReply("G"), "rules.edit_text"), "");
        r.model.editText(0, kCat);
        QCOMPARE(sendDraft(r), "");
        QVERIFY(r.draftAnswer(orderReply("Texts 83")) && r.model.canSave());
        if (notice.isEmpty()) {
            r.poll.advance(ms(1000));
        } else {
            QCOMPARE(sendSave(r), "");
            QVERIFY(r.saveAnswer(saveReply(QTest::currentDataTag())));
        }
        QVERIFY(r.rulesAnswer(rulesReply("Pair")));
        const auto stale = kShownPair + " / rules.edit_text 1. " + kCat + " on frozen [" + kCat +
                           "] [One minute per qualifying event] #1 " + kCat +
                           " / 100 / rules.draft_stale /  // " + notice;
        QCOMPARE(orderAt(r), stale);
        r.model.editText(0, "X");
        r.model.edit("99");
        r.model.beginChange("rules.insert");
        r.model.submit();
        r.model.save();
        QCOMPARE(orderAt(r), stale);
        QCOMPARE(r.drafts.size(), 1);
        QCOMPARE(r.saves.size(), notice.isEmpty() ? 0 : 1);
    }

    void RulesO11_unsure() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesReply("E0");
        const auto lost = [&r](const HttpReply &next) {
            const auto offer = r.server.replies;
            r.server.replies.clear();
            const bool answered = r.saveAnswer(TransportFailure{});
            r.server.replies = offer;
            r.reconnect.advance(ms(2000));
            return answered && r.timeAnswer(timeReply("G")) && r.rulesAnswer(next);
        };
        const auto change = [&](const char *name) {
            return orderOf(rules, "new", 0, newRule(name));
        };
        const auto about = [](const QString &name, const QString &state = {}) {
            return " / rules.insert 1. " + name + " off" + state + " [" + name + "] [] #1 " + name +
                   " / 100 /  / ";
        };
        QCOMPARE(first(r, rules, "rules.insert"), "");
        r.model.editText(0, "X");
        QCOMPARE(triedAs(r, change("X"), idle("81", kNewOff)), "");
        const auto id = savedOf(r, change("X"));
        QCOMPARE(id.size(), 32);
        QVERIFY(lost(rules));
        const auto unsure = "offered | rules.empty" + about("X") + " // time.unsure";
        QCOMPARE(orderAt(r), unsure);
        QCOMPARE(r.saves.size(), 1);
        QCOMPARE(triedAs(r, change("X"), idle("81", kNewOff), 2), "");
        QCOMPARE(savedOf(r, change("X"), 2), id);
        QVERIFY(r.saveAnswer(saveReply("503 unavailable")) && r.rulesAnswer(rules));
        QCOMPARE(orderAt(r), unsure);
        r.model.editText(0, "Y");
        QCOMPARE(triedAs(r, change("Y"), idle("88", kNewOff), 3), "");
        QCOMPARE(orderAt(r), "offered | rules.empty" + about("Y") +
                                 "100 0 0:00:00 1:00:00 0 No | 1. Y: Off // [Save]");
        const auto other = savedOf(r, change("Y"), 3);
        QVERIFY(other.size() == 32 && other != id);
        QVERIFY(lost(rulesOf("88", {newRule("Y")})));
        QCOMPARE(orderAt(r), "offered | [Y]" + about("Y", " frozen") + " // rules.in_force");
        QCOMPARE(r.drafts.size() + r.saves.size(), 6);
    }

    void RulesO12_malformed_data() {
        QTest::addColumn<QString>("what");
        QTest::newRow("trial") << "rules.remove";
        QTest::newRow("save") << "rules.remove";
        QTest::newRow("order") << "rules.move_up";
    }
    void RulesO12_malformed() {
        QFETCH(QString, what);
        const bool moving = what == u"rules.move_up";
        const bool saving = QTest::currentDataTag() == QByteArray("save");
        DraftRig r;
        QCOMPARE(first(r, rulesReply(moving ? "T" : "G"), what, moving), "");
        QCOMPARE(sendDraft(r), "");
        const auto gone = idle("87", {});
        const auto beta = decided("62", "selected", effect("62", "milliseconds", "17", "17"));
        const auto alpha = decided("61", "exclusive_group", {}, "62");
        const auto saved =
            changed(orderReply("Beta first 85").body, beta + ',' + alpha, alpha + ',' + beta);
        QVERIFY(r.draftAnswer(reply(200, moving ? saved : saving ? unversioned(gone) : gone)));
        QCOMPARE(r.model.trialId(), saving ? "" : "guided.trial_invalid");
        QCOMPARE(r.model.canSave(), saving);
        if (!saving)
            return;
        QCOMPARE(sendSave(r), "");
        QVERIFY(r.saveAnswer(reply(200, savedBody("87", "1", ""))) && r.rulesPending);
        QCOMPARE(orderAt(r), "offered | time.loading / saved / 100 /  /  // time.unsure");
    }

    void RulesO13_noSelection() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const QJsonValue alpha = listOf(rulesReply("limit_reached"))[0];
        const auto rules = rulesOf("89", {alpha, ruleLike("62", "Beta")});
        QCOMPARE(first(r, rules, "rules.remove", 1), "");
        const auto answer = unversioned(acceptedBody(triedBody("limit_reached")));
        QCOMPARE(triedAs(r, orderOf(rules, "remove", 1), answer), "");
        QCOMPARE(orderAt(r), "offered | Alpha | [Beta] / rules.remove 2. Beta on #1 Alpha / 100 / "
                             "guided.limit_reached / no selection // [Save]");
    }

    // The first free reference, and an exclusion whose rule stands one place lower now.
    void RulesO14_between() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        auto alpha = ruleLike(kRule1, "Alpha");
        alpha["excluded_rule_refs"] = QJsonArray{"62"};
        const auto rules = rulesOf("90", {alpha, ruleLike("62", "Beta")});
        QCOMPARE(first(r, rules, "rules.insert"), "");
        r.model.editText(0, "X");
        const auto all = '[' + decided("72756c652f31", "selected", kMinute) + ',' +
                         decided("72756c652f32", "disabled") + ',' +
                         decided("62", "excluded", {}, "72756c652f31") + ']';
        const auto trial = tried("91", "100", {}, "1 60000 3660000 0 false", all);
        const auto change = orderOf(rules, "new", 1, newRule("X", "72756c652f32"));
        QCOMPARE(triedAs(r, change, acceptedBody(trial)), "");
        QCOMPARE(orderAt(r),
                 "offered | [Alpha] | Beta / rules.insert 2. X off [X] [] #1 Alpha #2 X "
                 "#3 Beta / 100 /  / 100 1 +0:01:00 1:01:00 0 No | 1. Alpha: Selected, "
                 "Time +0:01:00 > +0:01:00 No | 2. X: Off | 3. Beta: Excluded by 1. "
                 "Alpha // [Save]");
    }

    // Nothing is added to rules that this program cannot read, also if only one is unknown.
    void RulesO15_unreadable() {
        DraftRig r;
        QCOMPARE(first(r, rulesReply("kind"), "rules.insert"), "no draft");
        QCOMPARE(begun(r, "rules.duplicate"), "no draft");
        r.model.submit();
        QCOMPARE(orderAt(r), "offered | rules.unknown / saved /  /  /  // ");
        QVERIFY(!r.model.canInsert() && r.drafts.isEmpty() && r.tries.isEmpty());
        QCOMPARE(r.next(rulesReply("E0")), "offered | rules.empty");
        QCOMPARE(begun(r, "rules.insert"), "");
        QCOMPARE(orderAt(r), "offered | rules.empty / rules.insert 1.  off [] [] #1  /  /  /  // ");
    }

    // #1889: a save that is too large to be sent leaves the ID and the doubt with the last one that
    // was sent, and the doubt does not go on to another change.
    void RulesO16_retry() {
        DraftRig r;
        const auto rules = rulesReply("E0");
        const auto change = [&rules](const QString &name, const QString &about = {}) {
            auto rule = newRule(name);
            rule["description"] = about;
            return orderOf(rules, "new", 0, rule);
        };
        QCOMPARE(first(r, rules, "rules.insert"), "");
        r.model.editText(0, "X");
        QCOMPARE(triedAs(r, change("X"), idle("81", kNewOff)), "");
        const auto id = savedOf(r, change("X"));
        QCOMPARE(id.size(), 32);
        QVERIFY(r.saveAnswer(saveReply("503 unavailable")) && r.rulesAnswer(rules));
        QCOMPARE(r.model.saveId(), "time.unsure");
        r.model.editText(0, "Y");
        QCOMPARE(r.model.saveId(), ""); // since only X was sent
        r.model.editText(0, "");
        r.model.submit();
        QCOMPARE(r.model.saveId(), "");
        r.model.editText(0, "X");
        QCOMPARE(r.model.saveId(), "time.unsure");
        // The trial then has 4037 bytes of the 4096 that a request may have, and the save 4097.
        const QString about(3451 - timerAuthorization().size(), 'x');
        r.model.editText(1, about);
        QCOMPARE(triedAs(r, change("X", about), idle("82", kNewOff), 2), "");
        r.model.save();
        QCOMPARE(r.model.saveId(), "time.large");
        QCOMPARE(r.saves.size(), 1);
        r.model.editText(1, "");
        QCOMPARE(r.model.saveId(), "time.unsure");
        QCOMPARE(triedAs(r, change("X"), idle("81", kNewOff), 3), "");
        QCOMPARE(savedOf(r, change("X"), 2), id);
        QCOMPARE(r.saves[1], r.saves[0]);
        QVERIFY(r.saveAnswer(saveReply("503 unavailable")) && r.rulesAnswer(rules));
        r.model.editText(0, "Y");
        QCOMPARE(triedAs(r, change("Y"), idle("88", kNewOff), 4), "");
        const auto other = savedOf(r, change("Y"), 3);
        QVERIFY(other.size() == 32 && other != id);
        QVERIFY(r.saveAnswer(saveReply("409 conflict")) &&
                r.rulesAnswer(rulesOf("88", {newRule("Y")})));
        QCOMPARE(r.model.saveId(), "rules.save_conflict");
        QCOMPARE(r.model.trialId(), "rules.draft_stale");
    }
    // The connection is lost while the page is told of the save, before anything is sent.
    void RulesO17_unsent() {
        DraftRig r;
        const auto rules = rulesReply("E0");
        QCOMPARE(first(r, rules, "rules.insert"), "");
        r.model.editText(0, "X");
        QCOMPARE(triedAs(r, orderOf(rules, "new", 0, newRule("X")), idle("81", kNewOff)), "");
        const auto offer = std::exchange(r.server.replies, {});
        QVERIFY(r.model.canSave());
        connect(&r.model, &RulesSetupModel::changed, &r.connection, &ConnectionModel::transportLost,
                Qt::SingleShotConnection);
        r.model.save();
        r.server.replies = offer;
        r.reconnect.advance(ms(2000));
        QVERIFY(r.saves.isEmpty() && r.timeAnswer(timeReply("G")) && r.rulesAnswer(rules));
        QCOMPARE(orderAt(r), "offered | rules.empty / rules.insert 1. X off [X] [] #1 X / 100 /  "
                             "/  // ");
    }

    void RulesLM1_running() {
        LanguageModel language("en_US", std::nullopt);
        // The new name alone gives no page. Without it nothing of the page changes.
        LiveRig alone;
        alone.offer({kLive});
        QCOMPARE(alone.begin(), "in, 0, absent / 0, absent");
        LiveRig older({kTime, kClock, "api.live-rules.v10"});
        QCOMPARE(older.open(), "");
        QVERIFY(older.timeAnswer(timeReply("G locked")));
        older.model.switchRule();
        older.model.beginChange("rules.insert");
        QVERIFY(!older.model.canInsert() && older.model.draft().isEmpty());
        QCOMPARE(attempt(older), "");
        QVERIFY(older.tryAnswer(triedReply("Z")));
        QCOMPARE(tryAt(older), kTriedG);
        // Before the Start every request is the one of today.
        LiveRig ahead;
        QCOMPARE(ahead.open(test::ready()), "");
        QVERIFY(ahead.timeAnswer(timeReply("G")) && ahead.model.canSwitch());
        ahead.model.switchRule();
        QCOMPARE(sendDraft(ahead), "");
        QCOMPARE(draftIn(ahead.drafts.first()), draftIn(draftOfG()));
        QVERIFY(ahead.draftAnswer(draftReply("G off")));
        QCOMPARE(sendSave(ahead), "");
        QVERIFY(!ruleSaveId(ahead.saves.first(), draftIn(draftOfG()), "0").isEmpty());

        const QJsonObject held{{"pause_reasons", QJsonArray{"manual"}}};
        const QJsonObject grace{{"phase", "grace"}, {"main_ms", "0"}};
        auto both = grace;
        both["pause_reasons"] = QJsonArray{"manual"};
        for (const auto &sample : {active(), active(held), active(grace), active(both)}) {
            LiveRig r;
            QCOMPARE(r.open(sample), "");
            QVERIFY(r.model.canSwitch() && r.model.canInsert());
            QCOMPARE(attempt(r), "");
            QVERIFY(r.tryAnswer(triedReply("Z")));
            QCOMPARE(tryAt(r), kTriedG);
            QCOMPARE(liveTry(r, 1, 1), "");
            QVERIFY(r.draftAnswer(draftReply("G off")));
            QCOMPARE(saveAt(r), kTriedOff + " // [Save]");
            QCOMPARE(sendSave(r), "");
            r.model.save();
            QCOMPARE(r.saves.size(), 1);
            QVERIFY(!ruleSaveId(r.saves.first(), liveOfG(), "0").isEmpty());
            QVERIFY(r.saveAnswer(saveReply("saved 7273")));
            QCOMPARE(saveAt(r), "offered | time.loading / saved / 100 /  /  // time.saved");
            QVERIFY(r.rulesAnswer(rulesReply("G saved")));
            QCOMPARE(saveAt(r), kSavedG + " / 100 /  /  // time.saved");
            QVERIFY(r.model.canSwitch());
        }

        // A new rule in an empty list, one moved and one removed.
        LiveRig fresh;
        const auto empty = rulesReply("E0"), pair = rulesReply("T");
        QCOMPARE(fresh.open(active(both), empty), "");
        QCOMPARE(begun(fresh, "rules.insert"), "");
        fresh.model.editText(0, "X");
        auto change = liveOf(orderOf(empty, "new", 0, newRule("X")));
        QCOMPARE(triedAs(fresh, change, idle("81", kNewOff)), "");
        QCOMPARE(stored(fresh, change, "81", {newRule("X")}), "offered | [X]" + kStored);
        LiveRig moving;
        QCOMPARE(moving.open(active(), pair), "");
        QCOMPARE(begun(moving, "rules.move_up", 1), "");
        change = liveOf(orderOf(pair, "move", 1));
        change["to"] = "0";
        QCOMPARE(triedAs(moving, change, orderReply("Beta first 85").body), "");
        const auto two = listOf(pair);
        QCOMPARE(stored(moving, change, "85", {stamped(two[1].toObject(), false), two[0]}),
                 "offered | [Beta] | Alpha" + kStored);
        LiveRig removing;
        QCOMPARE(removing.open(active(grace), pair), "");
        QCOMPARE(begun(removing, "rules.remove"), "");
        change = liveOf(orderOf(pair, "remove", 0));
        QCOMPARE(triedAs(removing, change, orderReply("Alone 8c").body), "");
        QCOMPARE(stored(removing, change, "8c", {two[1]}), "offered | [Beta]" + kStored);
    }

    // Only a current word that the event runs lets the owner change, try or save anything.
    void RulesLM2_blocked() {
        const auto off = draftReply("G off");
        for (const QString how : {"finished", "503", "403", "expired"}) {
            LiveRig r;
            QCOMPARE(liveDraft(r), "");
            QVERIFY(r.draftAnswer(off) && r.model.canSave());
            if (how == u"expired") {
                r.wake.advance(ms(1000));
                r.wake.advance(ms(2000));
                QVERIFY(r.model.canSave());
                r.wake.advance(ms(1));
            } else {
                QVERIFY(r.clock(how == u"finished" ? finished()
                                : how == u"503"    ? unavailable()
                                                   : reply(403, {})));
            }
            const auto shown = how == u"finished"
                                   ? kOffG + " frozen / 100 / timer.status.finished /  // "
                                   : kOffG + " waiting / 100 / rules.live_wait /  // ";
            QCOMPARE(saveAt(r), shown);
            r.model.edit("5");
            r.model.submit();
            r.model.save();
            QCOMPARE(saveAt(r), shown);
            QCOMPARE(r.next(rulesReply("G")), kShownG); // the reads go on
            QCOMPARE(r.drafts.size() + r.saves.size(), 1);
            if (how == u"finished") {
                r.model.discard();
                r.model.switchRule();
                QVERIFY(!r.model.canInsert() && r.model.draft().isEmpty());
                QCOMPARE(attempt(r), "");
                continue;
            }
            // Back again, the change is there and has to be tried anew.
            QVERIFY(r.clock(active()));
            QCOMPARE(saveAt(r), kOffG + " / 100 /  /  // ");
            QCOMPARE(sendDraft(r, 2), "");
            QVERIFY(r.clock(unavailable()));
            QCOMPARE(r.draftsLate.size(), 1);
            r.draftsLate.first()(off);
            QVERIFY(r.clock(active()));
            QCOMPARE(saveAt(r), kOffG + " / 100 /  /  // ");
        }

        // The Start is known from the page Time, but nothing of the timer yet.
        LiveRig unknown;
        QVERIFY(unknown.begin() == kRulesOpen && unknown.timeAnswer(timeReply("G locked")) &&
                unknown.rulesAnswer(rulesReply("G")));
        unknown.model.switchRule();
        QVERIFY(!unknown.model.canInsert() && unknown.model.draft().isEmpty());
        QVERIFY(unknown.clock(active()) && unknown.model.canSwitch());

        // It ends while the page is told of the save, before anything is sent.
        LiveRig ending;
        QCOMPARE(liveDraft(ending), "");
        QVERIFY(ending.draftAnswer(off));
        bool told = false;
        connect(
            &ending.model, &RulesSetupModel::changed, &ending.model,
            [&] { told = ending.clock(finished()); }, Qt::SingleShotConnection);
        ending.model.save();
        QVERIFY(told && ending.saves.isEmpty());
        QCOMPARE(saveAt(ending), kOffG + " frozen / 100 / timer.status.finished /  // ");

        // The server knows it before this page does.
        LiveRig late;
        QCOMPARE(liveDraft(late), "");
        const int reads = late.rulesReads;
        QVERIFY(late.draftAnswer(draftReply("409 conflict")));
        QCOMPARE(saveAt(late), "offered | time.loading / saved / 100 / rules.live_conflict /  // ");
        QCOMPARE(late.rulesReads, reads + 1);
        QVERIFY(late.rulesAnswer(rulesReply("G")));
        QCOMPARE(saveAt(late), kOffG + " / 100 / rules.live_conflict /  // ");
        QCOMPARE(sendDraft(late, 2), "");
        QVERIFY(late.draftAnswer(draftReply("503 unavailable")));
        QCOMPARE(saveAt(late), kOffG + " / 100 / guided.trial_unavailable /  // ");
    }

    // R1944D-1: the next read comes before anything has said that the last one was too old.
    void RulesLM2_expired() {
        for (const bool pending : {false, true}) {
            LiveRig r;
            QCOMPARE(liveDraft(r), "");
            QVERIFY(pending || r.draftAnswer(draftReply("G off")));
            r.wake.advance(ms(1000)); // the next read is out
            r.wake.advance(ms(2000));
            r.wake.cancel();
            QCOMPARE(r.next(rulesReply("G")), kShownG);
            QVERIFY(r.model.canSave() != pending && r.model.trying() == pending);
            r.wake.advance(ms(1));
            QCOMPARE(r.wake.now(), ms(3001));
            QVERIFY(r.wire.read(active()));
            QCOMPARE(saveAt(r), kOffG + " / 100 /  /  // ");
            r.model.save();
            QCOMPARE(r.saves.size(), 0);
            QCOMPARE(r.draftsLate.size(), pending ? 1 : 0);
            QCOMPARE(sendDraft(r, 2), "");
            QCOMPARE(liveSave(r).size(), 32);
        }
    }

    // R1944D-3: a countdown moves with every frame, and the page Rules asks nothing for that.
    void RulesLM2_frames() {
        LiveRig r;
        FakeClock poll;
        int asked = 0, frames = 0;
        TimeSetupModel time{poll,
                            [&] {
                                ++asked;
                                return poll.now();
                            },
                            [] { return QTimeZone(QTimeZone::UTC); }};
        r.time.detach();
        time.bind(r.connection, r.login, r);
        r.model.bind(r.connection, r.login, r, &time, &r.guide, &r.timer);
        QCOMPARE(r.open(), "");
        QVERIFY(r.model.canSwitch() && r.timer.countdownText() == u"1:00:00");
        connect(&r.timer, &TimerViewModel::changed, &r.timer, [&] { ++frames; });
        const int before = asked;
        for (int i = 0; i < 10; ++i)
            r.wake.advance(ms(50));
        QCOMPARE(r.timer.countdownText(), "0:59:59");
        QCOMPARE(frames, 10);
        QCOMPARE(asked, before);
    }

    // The server offers the change only later, while the timer runs already.
    void RulesLM2_offered() {
        LiveRig r({kTime, kClock});
        QCOMPARE(r.open(), "");
        QVERIFY(r.clock(active()) && !r.model.canInsert());
        r.offer({kRules, kLive});
        QVERIFY(!r.model.canInsert());
        QVERIFY(r.clock(active()) && !r.model.canInsert());
        QVERIFY(r.rulesAnswer(rulesReply("G")));
        QCOMPARE(liveTry(r), "");
    }

    // Whoever says first that the event has started ends all that was read and tried before. Only
    // a save that was sent still gets its own answer.
    void RulesLM3_started() {
        const auto g = rulesReply("G");
        const auto crossed = [&](const QString &source, const QString &open) -> QString {
            const bool guided = source == u"guided", sent = open.contains(' ');
            LiveRig r(guided ? QStringList{"api.setup-status.v1", kClock, kLive}
                             : QStringList{kTime, kClock, kLive});
            const auto start = [&r, source, guided] {
                if (source == u"timer")
                    return r.clock(active());
                (guided ? r.statusPoll : r.timePoll).advance(ms(1000));
                return guided ? r.get.deliver(setupSample(true))
                              : r.timeAnswer(timeReply("G locked"));
            };
            if (!r.open(test::ready(), g).isEmpty() || !r.notStarted() || !r.model.canSwitch())
                return "no rules";
            const bool bits = open == u"/try" || open == u"read";
            if (!bits)
                r.model.switchRule();
            if (const auto why = bits ? attempt(r) : sendDraft(r); !why.isEmpty())
                return why;
            if ((open == u"read" && !r.tryAnswer(triedReply("Z"))) ||
                (!bits && open != u"/draft" && !r.draftAnswer(draftReply("G off"))))
                return "no answer";
            r.poll.advance(ms(1000)); // the old read is out
            const int reads = r.rulesReads;
            bool told = true;
            if (open == u"unsent") {
                connect(
                    &r.model, &RulesSetupModel::changed, &r.model, [&] { told = start(); },
                    Qt::SingleShotConnection);
                r.model.save();
            } else {
                if (const auto why = sent ? sendSave(r) : QString(); !why.isEmpty())
                    return why;
                told = start();
            }
            if (!told)
                return "no Start";
            if (sent ? r.rulesReads != reads || !r.savePending : r.rulesReads != reads + 1)
                return "no new read";
            for (const auto &[answers, good] : {std::pair(r.rulesLate, rulesReply("Pair")),
                                                {r.triesLate, triedReply("Z")},
                                                {r.draftsLate, draftReply("G off")}})
                for (const auto &done : answers) {
                    done(good);
                    done(reply(401, {}));
                }
            if (r.rulesLate.size() != 1 || r.triesLate.size() != (open == u"/try") ||
                r.draftsLate.size() != (open == u"/draft"))
                return "not cancelled";
            const QString loading = "offered | time.loading / saved /  /  /  // ";
            if (saveAt(r) != loading + (sent ? "time.saving" : ""))
                return saveAt(r);
            if (sent) { // its answer counts, and only then the rules are read
                const auto said = open == u"409 conflict" ? "rules.save_conflict" : "time.saved";
                if (!r.saveAnswer(saveReply(open)) || saveAt(r) != loading + said ||
                    r.rulesReads != reads + 1)
                    return "not settled: " + saveAt(r);
            }
            const bool stored = open == u"saved 7273", kept = !bits && !stored;
            const auto shown = kept ? kOffG + " frozen /  / rules.live_start /  // " +
                                          (sent ? "rules.save_conflict" : "")
                                    : kSavedG + " /  /  /  // " + (stored ? "time.saved" : "");
            if (!r.rulesAnswer(stored ? rulesReply("G saved") : g) || saveAt(r) != shown)
                return "then " + saveAt(r);
            r.model.edit("100");
            r.model.submit(); // without a draft the Bits alone
            r.model.save();
            if (r.drafts.size() != !bits || r.saves.size() != sent || bool(r.tryPending) == kept)
                return "sent again";
            if (r.tryPending && !r.tryAnswer(triedReply("503")))
                return "no answer";
            r.model.discard();
            if (source != u"timer" && !r.clock(active()))
                return "no timer";
            if (stored)
                return r.model.canSwitch() ? "" : "no change after it";
            const auto why = liveTry(r, kept ? 2 : 1, int(r.tries.size()));
            return !why.isEmpty() || liveSave(r, sent ? 2 : 1).size() == 32 ? why : "no live save";
        };
        for (const QString source : {"time", "guided", "timer"})
            for (const QString open :
                 {"accepted", "read", "/try", "/draft", "unsent", "saved 7273", "409 conflict"})
                QCOMPARE(source + ", " + open + ": " + crossed(source, open),
                         source + ", " + open + ": ");
    }

    void RulesLM4_refused() {
        const QString use = "author_use rules.definitions[0].actions[0].delta",
                      grant = "author_grant rules.definitions[0].actions[0].delta";
        LiveRig tries;
        QCOMPARE(liveDraft(tries), "");
        QVERIFY(tries.draftAnswer(draftReply("G off")) && tries.model.canSave());
        int all = 1;
        for (const auto &[answer, said] : {std::pair(use, QString("rules.author_use 0.1")),
                                           {grant, "rules.author_grant 0.1"},
                                           {"400 invalid_primitive", "time.invalid"},
                                           {"413 resource_limit", "time.large"},
                                           {"200", "guided.trial_invalid"}}) {
            QCOMPARE(sendDraft(tries, ++all), "");
            QVERIFY(tries.draftAnswer(draftReply(answer)));
            QCOMPARE(refusedAt(tries, tries.model.trialId()), said);
            QCOMPARE(draftAt(tries).section(" / ", 0, 2), kOffG + " / 100");
            QVERIFY(!tries.model.trial().contains("totals") && !tries.model.canSave());
        }
        for (const auto &[answer, said] : {std::pair(use, QString("rules.author_use 0.1")),
                                           {grant, "rules.author_grant 0.1"},
                                           {"400 invalid_primitive", "time.invalid"},
                                           {"413 resource_limit", "time.large"},
                                           {"200", "time.unsure"}}) {
            LiveRig r;
            QCOMPARE(liveDraft(r), "");
            QCOMPARE(liveSave(r).size(), 32);
            QVERIFY(r.saveAnswer(saveReply(answer)) && r.rulesAnswer(rulesReply("G")));
            QCOMPARE(refusedAt(r, r.model.saveId()), said);
            QCOMPARE(draftAt(r).section(" / ", 0, 2), kOffG + " / 100");
            QVERIFY(!r.model.trial().contains("totals") && !r.model.canSave());
        }

        // A reason instead of figures prevents no save.
        LiveRig reason;
        const auto rules = switched(rulesReply("missing_fact"), 0, false, "6d67");
        QCOMPARE(reason.open(active(), rules), "");
        reason.model.switchRule();
        QCOMPARE(sendDraft(reason), "");
        QVERIFY(reason.draftAnswer(reply(200, acceptedBody(triedBody("missing_fact")))));
        QCOMPARE(reason.model.trialId(), "guided.missing_fact");
        QCOMPARE(sendSave(reason), "");

        // As O16: the scope takes 15 of the 4096 bytes, so that this save has 4097 again.
        LiveRig r;
        const auto empty = rulesReply("E0");
        const auto change = [&empty](const QString &about = {}) {
            auto rule = newRule("X");
            rule["description"] = about;
            return liveOf(orderOf(empty, "new", 0, rule));
        };
        QCOMPARE(r.open(active(), empty), "");
        QCOMPARE(begun(r, "rules.insert"), "");
        r.model.editText(0, "X");
        QCOMPARE(triedAs(r, change(), idle("81", kNewOff)), "");
        const auto id = savedOf(r, change());
        QCOMPARE(id.size(), 32);
        QVERIFY(r.saveAnswer(saveReply("503 unavailable")) && r.rulesAnswer(empty));
        const QString about(3436 - timerAuthorization().size(), 'x');
        r.model.editText(1, about);
        QCOMPARE(triedAs(r, change(about), idle("82", kNewOff), 2), "");
        r.model.save();
        QCOMPARE(r.model.saveId(), "time.large");
        QCOMPARE(r.saves.size(), 1);
        r.model.editText(1, "");
        QCOMPARE(r.model.saveId(), "time.unsure");
        QCOMPARE(triedAs(r, change(), idle("81", kNewOff), 3), "");
        QCOMPARE(savedOf(r, change(), 2), id);
        QCOMPARE(r.saves[1], r.saves[0]);
    }

    // Without a clear answer only the owner goes on, from the same rules and after a new trial.
    void RulesLM5_unsure() {
        LiveRig r;
        QCOMPARE(liveDraft(r), "");
        const auto id = liveSave(r);
        QCOMPARE(id.size(), 32);
        QVERIFY(r.saveAnswer(saveReply("503 unavailable")));
        QCOMPARE(saveAt(r), "offered | time.loading / saved / 100 /  /  // time.unsure");
        QVERIFY(r.rulesAnswer(rulesReply("G")));
        const auto unsure = kOffG + " / 100 /  /  // time.unsure";
        QCOMPARE(saveAt(r), unsure);
        r.model.save();
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(r.saves.size() + r.drafts.size(), 2); // nothing by itself
        QCOMPARE(sendDraft(r, 2), "");
        QCOMPARE(liveSave(r, 2), id);
        QCOMPARE(r.saves[1], r.saves[0]);
        QVERIFY(r.saveAnswer(saveReply("503 unavailable")) && r.rulesAnswer(rulesReply("G")));
        // Another revision of the same bytes is another save.
        QCOMPARE(sendDraft(r, 3), "");
        const auto other = liveSave(r, 3, "1");
        QVERIFY(other.size() == 32 && other != id);
        QVERIFY(r.saveAnswer(saveReply("409 conflict")));
        QCOMPARE(saveAt(r), "offered | time.loading / saved / 100 /  /  // rules.live_conflict");
        // Once others are in force, this change is never sent again, also when they go back.
        QVERIFY(r.rulesAnswer(rulesReply("Pair")));
        QCOMPARE(r.next(rulesReply("G")), kShownG);
        QCOMPARE(saveAt(r), kOffG + " frozen / 100 / rules.draft_stale /  // rules.live_conflict");
        r.model.submit();
        r.model.save();
        QCOMPARE(r.saves.size() + r.drafts.size(), 6);
        r.model.discard();
        QCOMPARE(liveTry(r, 4), "");
        const auto next = liveSave(r, 4);
        QVERIFY(next.size() == 32 && next != other && next != id);

        // What the page can say after other ends: the rules that the trial named, or others.
        for (const auto &[answer, rules, shown] :
             {std::tuple(
                  QString("no reply"), QString("G saved"),
                  kShownG + " / 1. Subscription or cheer off frozen / 100 /  /  // rules.in_force"),
              {"saved 7273 2", "Pair",
               kShownPair + " / 1. Subscription or cheer off frozen / 100 / rules.draft_stale /  "
                            "// time.unsure"},
              {"saved 7273 2", "G", unsure}}) {
            LiveRig one;
            QCOMPARE(liveDraft(one), "");
            QCOMPARE(liveSave(one).size(), 32);
            const bool lost = answer == u"no reply";
            QVERIFY(one.saveAnswer(lost ? TransportResult(TransportFailure{}) : saveReply(answer)));
            QVERIFY(!lost || one.clock(active()));
            QVERIFY(one.rulesAnswer(rulesReply(rules)));
            QCOMPARE(saveAt(one), shown);
            one.model.save();
            QCOMPARE(one.saves.size(), 1);
        }
    }

    // A trial or a save is out when the page, the connection, the offer or the sign-in ends.
    void RulesLM6_session() {
        const auto ended = [](const QString &how, bool save) -> QString {
            LiveRig r;
            if (const auto why = liveDraft(r); !why.isEmpty())
                return why;
            const auto id = save ? liveSave(r) : QString();
            if (save && id.size() != 32)
                return id;
            // Each cancelled answer comes late, and then a denial of the former sign-in.
            const auto late = [&] {
                const auto &waiting = save ? r.savesLate : r.draftsLate;
                if (waiting.size() != 1)
                    return false;
                waiting.first()(save ? saveReply("saved 7273") : draftReply("G off"));
                waiting.first()(reply(401, {}));
                return true;
            };
            const auto signIn = [&](auto &&again) {
                r.server.loginReplies = {loginAgain()};
                r.rulesBearer = r.timeBearer = r.wire.bearer = bearerAgain();
                again();
            };
            const QString unsure = save ? "time.unsure" : "", empty = " /  /  /  // ";
            const auto g = rulesReply("G");
            if (how == u"401" || how == u"403") {
                const auto bare = reply(how.toInt(), {});
                if (!(save ? r.saveAnswer(bare) : r.draftAnswer(bare)))
                    return "no answer";
                const QString denied = save ? "time.forbidden" : "guided.trial_denied";
                const auto said = how == u"401"
                                      ? "absent / saved" + empty
                                      : "offered | " + denied + " / saved / 100 /  /  // ";
                return saveAt(r) == said && r.model.draft().isEmpty() ? "" : saveAt(r);
            }
            if (how == u"left") {
                r.model.leave();
                if (!late() || saveAt(r) != "offered / saved" + empty)
                    return saveAt(r);
                r.model.enter();
                return r.rulesAnswer(g) && saveAt(r) == kSavedG + empty ? "" : saveAt(r);
            }
            if (how == u"lost") {
                const auto offer = std::exchange(r.server.replies, {});
                r.connection.transportLost();
                if (!late() ||
                    saveAt(r) != "offered | time.unavailable / saved / 100 /  /  // " + unsure)
                    return saveAt(r);
                r.server.replies = offer;
                r.reconnect.advance(ms(2000));
                if (!r.rulesAnswer(g) ||
                    saveAt(r) != kOffG + " waiting / 100 / rules.live_wait /  // " + unsure ||
                    !r.clock(active()) || saveAt(r) != kOffG + " / 100 /  /  // " + unsure)
                    return "back: " + saveAt(r);
                r.model.save();
                if (r.drafts.size() != 1 || r.saves.size() != save)
                    return "sent by itself";
                if (const auto why = sendDraft(r, 2); !why.isEmpty())
                    return why;
                const auto again = liveSave(r, save ? 2 : 1);
                return again.size() == 32 && (!save || r.saves[0] == r.saves[1]) ? "" : again;
            }
            if (how == u"withdrawn") {
                r.offer({kRules});
                if (!late() || !r.clock(active()) || !r.rulesAnswer(g) ||
                    saveAt(r) != kOffG + " frozen / 100 / time.locked /  // " + unsure)
                    return saveAt(r);
                r.offer({kRules, kLive});
                if (!r.clock(active()) || !r.rulesAnswer(g) ||
                    saveAt(r) != kOffG + " frozen / 100 / rules.draft_stale /  // " + unsure)
                    return "offered again: " + saveAt(r);
                r.model.submit();
                r.model.discard();
                if (const auto why = liveTry(r, 2); !why.isEmpty())
                    return why;
                const auto other = liveSave(r, save ? 2 : 1);
                return other.size() == 32 && other != id ? "" : "the former save";
            }
            if (how == u"renewed") {
                signIn([&r] { r.login.renew(QString(8, 'p')); });
                if (!late() || saveAt(r) != kSavedG + empty || r.model.canSwitch())
                    return saveAt(r);
                return r.clock(active()) && r.model.canSwitch() ? "" : "no change after it";
            }
            // The sign-out is on its way: a save that is out still says what became of it.
            r.login.signOut();
            if (r.model.canInsert() || r.model.canSave() || (!save && !late()) ||
                (save && (!r.saveAnswer(saveReply("503 unavailable")) || !r.rulesAnswer(g))) ||
                saveAt(r) != kOffG + " waiting / 100 / rules.live_wait /  // " + unsure)
                return "signing out: " + saveAt(r);
            r.leaving.answerSignOut(
                SignOutPeer::signOutReply(how == u"not signed out" ? 503 : 200));
            if (how == u"not signed out")
                return saveAt(r) == kOffG + " / 100 /  /  // " + unsure ? "" : saveAt(r);
            if (saveAt(r) != "absent / saved" + empty)
                return saveAt(r);
            signIn([&r] { r.login.signIn(QString(8, 'v'), QString(8, 'p')); });
            const auto name = QJsonDocument::fromJson(r.server.calls.last().body)["username"];
            if (name != QString(8, 'v'))
                return "the same account";
            r.model.enter();
            return r.clock(active()) && r.rulesAnswer(g) && saveAt(r) == kSavedG + empty &&
                           r.model.canSwitch() && r.drafts.size() == 1 && r.saves.size() == save
                       ? ""
                       : "another sign-in: " + saveAt(r);
        };
        for (const bool save : {false, true})
            for (const QString how : {"lost", "left", "withdrawn", "renewed", "not signed out",
                                      "signed out", "401", "403"})
                QCOMPARE(how + ": " + ended(how, save), how + ": ");
    }

    // #1839: the priority, the group and the exclusions of one rule changed, tried and saved. Rows
    // G1-G17 are the brief's table. T is Alpha and Beta, equal in one group.
    void RulesG1_ends_data() {
        QTest::addColumn<QByteArray>("settings");
        QTest::addColumn<QByteArray>("who");
        QTest::addColumn<QString>("outcome");
        QTest::newRow("9223372036854775807")
            << QByteArray("a1") << QByteArray("62 exclusive_group")
            << kBetaWins + "Group won by 2. Beta | 2. Beta: " + kMomentRuns;
        QTest::newRow("-9223372036854775808")
            << QByteArray("a2") << QByteArray("61 exclusive_group")
            << kAlphaWins + " | 2. Beta: Group won by 1. Alpha";
    }
    void RulesG1_ends() {
        QFETCH(QByteArray, settings);
        QFETCH(QByteArray, who);
        QFETCH(QString, outcome);
        const QString priority = QTest::currentDataTag();
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesReply("T");
        QVERIFY(r.begin() == kRulesOpen && r.notStarted() && r.rulesAnswer(rules));
        QCOMPARE(attempt(r), "");
        QVERIFY(r.tryAnswer(reply(200, duel("74", "61 exclusive_group", kTie))));
        QCOMPARE(tryAt(r).section(" / ", 1),
                 kAlphaWins + " | 2. Beta: Group won by 1. Alpha" + kTied);
        QCOMPARE(begun(r, kSelection, 1), "");
        QCOMPARE(choicesAt(r), "0 / provider.none, [1 · 1. Alpha], rules.new_group / 1. Alpha");
        r.model.editPriority(priority);
        const auto beta = ruleWith(rules, 1, {{1, "priority", priority}});
        QCOMPARE(judged(r, rules, 1, beta, duel(settings, who), 1, 1), outcome + kToSave);
        QCOMPARE(kept(r, rules, 1, beta, settings),
                 "offered | Alpha | [Beta] / 0 1 [] | " + priority + " 1 []");
    }

    void RulesG2_priority_data() {
        QTest::addColumn<QByteArray>("settings");
        QTest::addColumn<QByteArray>("who");
        QTest::addColumn<QString>("outcome");
        QTest::newRow("10") << QByteArray("a3") << QByteArray("62 exclusive_group")
                            << kBetaWins + "Group won by 2. Beta | 2. Beta: " + kMomentRuns;
        QTest::newRow("0") << QByteArray("a4") << QByteArray("61 exclusive_group")
                           << kAlphaWins + " | 2. Beta: Group won by 1. Alpha";
    }
    void RulesG2_priority() {
        QFETCH(QByteArray, settings);
        QFETCH(QByteArray, who);
        QFETCH(QString, outcome);
        const QString priority = QTest::currentDataTag();
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules =
            rulesWithMembers(rulesReply("T"), "5a", {{0, "priority", "9"}, {1, "priority", "9"}});
        QCOMPARE(first(r, rules, kSelection, 1), "");
        QCOMPARE(choicesAt(r), "9 / provider.none, [1 · 1. Alpha], rules.new_group / 1. Alpha");
        r.model.editPriority(priority);
        const auto beta = ruleWith(rules, 1, {{1, "priority", priority}});
        QCOMPARE(judged(r, rules, 1, beta, duel(settings, who)), outcome + kToSave);
        QCOMPARE(kept(r, rules, 1, beta, settings),
                 "offered | Alpha | [Beta] / 9 1 [] | " + priority + " 1 []");
    }

    void RulesG3_wrong_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("empty") << "";
        for (const char *text :
             {"-0", "01", "+1", "1.5", " 1", "9223372036854775808", "-9223372036854775809"})
            QTest::newRow(text) << text;
    }
    void RulesG3_wrong() {
        QFETCH(QString, text);
        DraftRig r;
        QCOMPARE(first(r, rulesReply("T"), kSelection), "");
        const QString others = " / provider.none, [1 · 1. Alpha], rules.new_group / 2. Beta";
        r.model.editPriority(text);
        QCOMPARE(choicesAt(r), text + others);
        r.model.edit("100");
        r.model.submit();
        r.model.save();
        QCOMPARE(choicesAt(r), text + " ! rules.bad_priority" + others);
        QCOMPARE(orderAt(r), "offered | [Alpha] | Beta / rules.edit_selection 1. Alpha on #1 Alpha "
                             "#2 Beta / 100 /  /  // ");
        QCOMPARE(r.drafts.size() + r.tries.size() + r.saves.size(), 0);
    }

    // The new group has its number only after the save, by the first rule of each.
    void RulesG4_new() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = apart("5b", {{1, "exclusive_group_ref", "67726f75702f31"}});
        QCOMPARE(first(r, rules, kSelection), "");
        QCOMPARE(choicesAt(r), "0 / [provider.none], 1 · 2. Beta, rules.new_group / 2. Beta");
        r.model.chooseGroup(2);
        r.model.select(1);
        const auto alpha = ruleWith(rules, 0, {{0, "exclusive_group_ref", "67726f75702f32"}});
        QCOMPARE(judged(r, rules, 0, alpha, duel("a5", "both")), kBothRun);
        QCOMPARE(choicesAt(r), "0 / provider.none, 1 · 2. Beta, [rules.new_group] / 2. Beta");
        QCOMPARE(kept(r, rules, 0, alpha, "a5"), "offered | Alpha | [Beta] / 0 1 [] | 0 2 []");
    }

    void RulesG5_join_data() {
        QTest::addColumn<QJsonValue>("group");
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::newRow("a6") << QJsonValue() << "[provider.none], 1 · 1. Alpha, rules.new_group"
                            << "provider.none, [1 · 1. Alpha], rules.new_group";
        QTest::newRow("a7") << QJsonValue("68")
                            << "provider.none, 1 · 1. Alpha, [2 · 2. Beta], rules.new_group"
                            << "provider.none, [1 · 1. Alpha], 2 · 2. Beta, rules.new_group";
    }
    void RulesG5_join() {
        QFETCH(QJsonValue, group);
        QFETCH(QString, before);
        QFETCH(QString, after);
        const QByteArray settings = QTest::currentDataTag();
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules =
            apart("5c", {{0, "exclusive_group_ref", "67"}, {1, "exclusive_group_ref", group}});
        QCOMPARE(first(r, rules, kSelection, 1), "");
        QCOMPARE(choicesAt(r), "0 / " + before + " / 1. Alpha");
        r.model.chooseGroup(1);
        QCOMPARE(choicesAt(r), "0 / " + after + " / 1. Alpha");
        const auto beta = ruleWith(rules, 1, {{1, "exclusive_group_ref", "67"}});
        QCOMPARE(judged(r, rules, 1, beta, duel(settings, "61 exclusive_group", kTie)),
                 kAlphaWins + " | 2. Beta: Group won by 1. Alpha" + kTied + kToSave);
        QCOMPARE(kept(r, rules, 1, beta, settings), "offered | Alpha | [Beta] / 0 1 [] | 0 1 []");
    }

    void RulesG6_none() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesReply("T");
        QCOMPARE(first(r, rules, kSelection), "");
        r.model.chooseGroup(0);
        const auto alpha = ruleWith(rules, 0, {{0, "exclusive_group_ref", {}}});
        QCOMPARE(judged(r, rules, 0, alpha, duel("a8", "both")), kBothRun);
        QCOMPARE(kept(r, rules, 0, alpha, "a8"), "offered | [Alpha] | Beta / 0 0 [] | 0 1 []");
    }

    // Two rules with the same name are told apart by their numbers.
    void RulesG7_exclude_data() {
        QTest::addColumn<QByteArray>("settings");
        QTest::addColumn<QString>("priority");
        QTest::addColumn<QString>("outcome");
        QTest::addColumn<QString>("after");
        QTest::newRow("first") << QByteArray("a9") << "0"
                               << kAlphaWins + " | 2. Alpha: Excluded by 1. Alpha"
                               << "[Alpha] | Alpha / 0 0 [1] | 0 0 []";
        QTest::newRow("second") << QByteArray("aa") << "1"
                                << kBetaWins + "Excluded by 2. Alpha | 2. Alpha: " + kMomentRuns
                                << "Alpha | [Alpha] / 0 0 [] | 1 0 [0]";
    }
    void RulesG7_exclude() {
        QFETCH(QByteArray, settings);
        QFETCH(QString, priority);
        QFETCH(QString, outcome);
        QFETCH(QString, after);
        const int at = QTest::currentDataTag() == QByteArray("second"), other = 1 - at;
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = apart("5d", {{1, "name", "Alpha"}});
        QCOMPARE(first(r, rules, kSelection, at), "");
        const auto offered = QString::number(other + 1) + ". Alpha";
        QCOMPARE(choicesAt(r), "0 / [provider.none], rules.new_group / " + offered);
        r.model.editPriority(priority);
        r.model.exclude(other, true);
        QCOMPARE(choicesAt(r),
                 priority + " / [provider.none], rules.new_group / [" + offered + ']');
        const QByteArray winner = at ? "62" : "61", loser = at ? "61" : "62";
        const auto rule = ruleWith(
            rules, at,
            {{at, "priority", priority}, {at, "excluded_rule_refs", QJsonArray{QString(loser)}}});
        QCOMPARE(judged(r, rules, at, rule, duel(settings, winner + " excluded")),
                 outcome + kToSave);
        QCOMPARE(kept(r, rules, at, rule, settings), "offered | " + after);
    }

    void RulesG8_instead() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        auto gamma = ruleLike("63", "Gamma");
        gamma["actions"] = QJsonArray();
        const QJsonArray third{"63"};
        auto list = listOf(
            apart("5e", {{0, "excluded_rule_refs", third}, {1, "excluded_rule_refs", third}}));
        list << gamma;
        const auto rules = rulesOf("5e", list);
        QCOMPARE(first(r, rules, kSelection), "");
        QCOMPARE(choicesAt(r), "0 / [provider.none], rules.new_group / 2. Beta, [3. Gamma]");
        r.model.exclude(2, false);
        r.model.exclude(1, true);
        const auto alpha = ruleWith(rules, 0, {{0, "excluded_rule_refs", QJsonArray{"62"}}});
        const auto trial =
            tried("ab", "100", {}, "2 60000 3660000 0 false",
                  '[' + decided("61", "selected", kMinute) + ',' +
                      decided("62", "excluded", {}, "61") + ',' + decided("63", "selected") + ']');
        QCOMPARE(judged(r, rules, 0, alpha, trial),
                 kJudged + "100 2 +0:01:00 1:01:00 0 No | 1. Alpha: " + kMinuteRuns +
                     " | 2. Beta: Excluded by 1. Alpha | 3. Gamma: Selected" + kToSave);
        QCOMPARE(kept(r, rules, 0, alpha, "ab"),
                 "offered | [Alpha] | Beta | Gamma / 0 0 [1] | 0 0 [2] | 0 0 []");
    }

    // An exclusion that stands twice stays so until the owner clears it, which removes both.
    void RulesG9_twice() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const QJsonArray twice{"62", "62"};
        const auto rules = apart("5f", {{0, "excluded_rule_refs", twice}});
        QCOMPARE(first(r, rules, kSelection), "");
        for (const int index : {0, 2, -1, 1})
            r.model.exclude(index, true);
        for (const int choice : {-1, 2})
            r.model.chooseGroup(choice);
        QCOMPARE(choicesAt(r), "0 / [provider.none], rules.new_group / [2. Beta]");
        r.model.editPriority("1");
        auto alpha = ruleWith(rules, 0, {{0, "priority", "1"}});
        QCOMPARE(alpha["excluded_rule_refs"].toArray(), twice);
        QCOMPARE(judged(r, rules, 0, alpha, duel("ac", "61 excluded")),
                 kAlphaWins + " | 2. Beta: Excluded by 1. Alpha" + kToSave);
        r.model.exclude(1, false);
        QCOMPARE(orderAt(r).section(" / ", 2), kJudged + " // ");
        QCOMPARE(choicesAt(r), "1 / [provider.none], rules.new_group / 2. Beta");
        alpha["excluded_rule_refs"] = QJsonArray();
        QCOMPARE(judged(r, rules, 0, alpha, duel("ad", "both"), 2), kBothRun);
        QCOMPARE(kept(r, rules, 0, alpha, "ad"), "offered | [Alpha] | Beta / 1 0 [] | 0 0 []");
    }

    // The server says which exclusion is wrong, also one of a rule that is not changed.
    void RulesG10_rank_data() {
        QTest::addColumn<QByteArray>("source");
        QTest::addColumn<QByteArray>("target");
        QTest::addColumn<QString>("said");
        const QString first = kRankText + " @1.0 > 1. Alpha";
        QTest::newRow("backward") << QByteArray("1") << QByteArray("0") << first;
        QTest::newRow("cycle") << QByteArray("1") << QByteArray("0") << first;
        QTest::newRow("incoming") << QByteArray("0") << QByteArray("1")
                                  << kRankText + " @0.0 > 2. Beta";
    }
    void RulesG10_rank() {
        QFETCH(QByteArray, source);
        QFETCH(QByteArray, target);
        QFETCH(QString, said);
        const QByteArray row = QTest::currentDataTag();
        const bool incoming = row == "incoming";
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = incoming ? rulesReply("Pair")
                           : row == "cycle"
                               ? apart("60", {{0, "excluded_rule_refs", QJsonArray{"62"}}})
                               : apart("60");
        QCOMPARE(first(r, rules, kSelection, 1), "");
        QList<Member> members;
        if (incoming) {
            r.model.editPriority("21");
            members << Member{1, "priority", "21"};
        } else {
            r.model.exclude(0, true);
            members << Member{1, "excluded_rule_refs", QJsonArray{"61"}};
        }
        const auto choices = choicesAt(r);
        QCOMPARE(sendDraft(r), "");
        auto change = orderOf(rules, "replace", 1, ruleWith(rules, 1, members));
        change["bits"] = "100";
        QCOMPARE(orderIn(r.drafts.last()), change);
        QVERIFY(
            r.draftAnswer(edgeRefused('[' + source + "].excluded_rule_refs[0]",
                                      "rules.definitions[" + target + "] does not rank lower")));
        QCOMPARE(orderAt(r).section(" / ", 2), kJudged + "no selection / " + said + " // ");
        QCOMPARE(choicesAt(r), choices);
        r.model.save();
        QCOMPARE(r.saves.size(), 0);
    }

    // A rule that a saved exclusion names cannot be removed.
    void RulesG11_removed() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = apart("61");
        QCOMPARE(first(r, rules, kSelection), "");
        r.model.exclude(1, true);
        const auto alpha = ruleWith(rules, 0, {{0, "excluded_rule_refs", QJsonArray{"62"}}});
        QCOMPARE(judged(r, rules, 0, alpha, duel("ae", "61 excluded")),
                 kAlphaWins + " | 2. Beta: Excluded by 1. Alpha" + kToSave);
        QCOMPARE(kept(r, rules, 0, alpha, "ae"), "offered | [Alpha] | Beta / 0 0 [1] | 0 0 []");
        QCOMPARE(begun(r, "rules.remove", 1), "");
        QCOMPARE(sendDraft(r, 2), "");
        QCOMPARE(
            orderIn(r.drafts.last()),
            (QJsonObject{
                {"configuration_ref", "ae"}, {"kind", "remove"}, {"index", "1"}, {"bits", "100"}}));
        QVERIFY(r.draftAnswer(edgeRefused("[0].excluded_rule_refs[0]", "no such rule")));
        QCOMPARE(orderAt(r), "offered | Alpha | [Beta] / rules.remove 2. Beta on #1 Alpha / 100 /  "
                             "/ no selection / This rule excludes the removed rule. @0.0 > 2. Beta "
                             "// ");
        r.model.save();
        QCOMPARE(r.saves.size(), 1);
    }

    // Any other exclusion than the one that the change broke is no answer to it.
    void RulesG12_other_data() {
        QTest::addColumn<QByteArray>("place");
        QTest::addColumn<QByteArray>("detail");
        const QByteArray first = "[0].excluded_rule_refs[0]";
        QTest::newRow("target") << first << QByteArray("rules.definitions[0] does not rank lower");
        QTest::newRow("gone") << first << QByteArray("no such rule");
        QTest::newRow("edge") << QByteArray("[0].excluded_rule_refs[1]")
                              << QByteArray("rules.definitions[1] does not rank lower");
    }
    void RulesG12_other() {
        QFETCH(QByteArray, place);
        QFETCH(QByteArray, detail);
        DraftRig r;
        QCOMPARE(first(r, rulesReply("Pair"), kSelection, 1), "");
        r.model.editPriority("21");
        QCOMPARE(sendDraft(r), "");
        QVERIFY(r.draftAnswer(edgeRefused(place, detail)));
        QCOMPARE(orderAt(r).section(" / ", 2), "100 / guided.trial_invalid /  // ");
        QVERIFY(choicesAt(r).startsWith("21 / "));
    }

    // An outcome that the changed rules cannot have.
    void RulesG13_contradicts_data() {
        QTest::addColumn<int>("index");
        QTest::addColumn<QByteArray>("trial");
        QTest::newRow("no group") << 0 << duel("af", "61 exclusive_group");
        QTest::newRow("no exclusion") << 0 << duel("af", "61 excluded");
        QTest::newRow("no tie") << 1 << duel("af", "62 exclusive_group", kTie);
    }
    void RulesG13_contradicts() {
        QFETCH(int, index);
        QFETCH(QByteArray, trial);
        const QByteArray row = QTest::currentDataTag();
        const auto rules = row == "no group" ? rulesReply("T")
                           : row == "no tie"
                               ? rulesWithMembers(rulesReply("T"), "5a",
                                                  {{0, "priority", "9"}, {1, "priority", "9"}})
                               : apart("62", {{0, "excluded_rule_refs", QJsonArray{"62"}}});
        DraftRig r;
        QCOMPARE(first(r, rules, kSelection, index), "");
        if (row == "no group") {
            r.model.chooseGroup(0);
        } else if (row == "no tie") {
            r.model.editPriority("10");
        } else {
            r.model.exclude(1, false);
            r.model.editPriority("1");
        }
        QCOMPARE(sendDraft(r), "");
        QVERIFY(r.draftAnswer(reply(200, acceptedBody(trial))));
        QCOMPARE(orderAt(r).section(" / ", 2), "100 / guided.trial_invalid /  // ");
    }

    void RulesG14_right_data() { RulesO8_right_data(); }
    void RulesG14_right() {
        QFETCH(QString, expected);
        const QByteArray code = QTest::currentDataTag();
        const bool saving = code == "author_grant";
        const auto refusal = reply(200, refusedBody(code, "rules.definitions[0].actions[1].delta"));
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesReply("Pair");
        QCOMPARE(first(r, rules, kSelection), "");
        r.model.editPriority("21");
        const auto alpha = ruleWith(rules, 0, {{0, "priority", "21"}});
        const auto change = orderOf(rules, "replace", 0, alpha);
        if (saving) {
            QCOMPARE(judged(r, rules, 0, alpha, changed(triedBody("Pair"), "7061", "b1")),
                     kJudged +
                         "100 1 0:00:00 1:00:00 +0.0012 No | 1. Alpha: Selected, Time "
                         "0:00:00 > 0:00:00 No, Points +0.0012 > +0.0012 | 2. Beta: Off" +
                         kToSave);
            QCOMPARE(savedOf(r, change).size(), 32);
            QVERIFY(r.saveAnswer(refusal) && r.rulesAnswer(rules));
        } else {
            QCOMPARE(sendDraft(r), "");
            auto sent = change;
            sent["bits"] = "100";
            QCOMPARE(orderIn(r.drafts.last()), sent);
            QVERIFY(r.draftAnswer(refusal));
        }
        QCOMPARE(orderAt(r).section(" / ", 2),
                 kJudged + "no selection / " + expected + " @0.2 // ");
        QCOMPARE(choicesAt(r), "21 / provider.none, [1 · 1. Alpha], rules.new_group / [2. Beta]");
        r.model.save();
        QCOMPARE(r.drafts.size(), 1);
        QCOMPARE(r.saves.size(), saving ? 1 : 0);
    }

    void RulesG15_start_data() { RulesAM8_start_data(); }
    void RulesG15_start() {
        QFETCH(QString, expected); // from the state on
        const bool locked = QTest::currentDataTag() == QByteArray("locked");
        DraftRig r;
        QVERIFY(r.begin() == kRulesOpen && r.rulesAnswer(rulesReply("T")) && r.timePending);
        QCOMPARE(begun(r, kSelection, 1), "no draft");
        QVERIFY(r.timeAnswer(timeReply("G")));
        QCOMPARE(begun(r, kSelection, 1), "");
        r.model.editPriority("10");
        QCOMPARE(sendDraft(r), "");
        r.timePoll.advance(ms(1000));
        QVERIFY(r.timePending);
        if (locked)
            QVERIFY(r.timeAnswer(timeReply("G locked")));
        else
            r.timePoll.advance(ms(2001));
        QCOMPARE(r.draftsLate.size(), 1);
        r.draftsLate.first()(reply(200, acceptedBody(duel("b2", "62 exclusive_group"))));
        const auto at = [&r] { return orderAt(r) + " / " + choicesAt(r); };
        const auto about = [](const QString &state) {
            return "offered | Alpha | [Beta] / rules.edit_selection 2. Beta on" +
                   state.section(" / ", 0, 0) + " #1 Alpha #2 Beta / " + state.section(" / ", 1) +
                   " / 10 / provider.none, [1 · 1. Alpha], rules.new_group / 1. Alpha";
        };
        QCOMPARE(at(), about(expected));
        pushAll(r);
        QCOMPARE(at(), about(expected));
        QSignalSpy told(&r.model, &RulesSetupModel::changed);
        if (locked)
            r.timePoll.advance(ms(1000));
        QVERIFY(r.timeAnswer(timeReply("G")));
        if (locked) {
            pushAll(r);
            QCOMPARE(at(), about(expected));
        } else {
            QVERIFY(told.size() > 0);
            QCOMPARE(at(), about(" / 100 /  /  // "));
        }
        QCOMPARE(r.drafts.size() + r.saves.size(), 1);
        QVERIFY(locked || sendDraft(r, 2).isEmpty());
    }

    void RulesG16_changed_data() { RulesAM9_changed_data(); }
    void RulesG16_changed() {
        QFETCH(QString, notice);
        DraftRig r;
        const auto rules = rulesReply("T");
        QCOMPARE(first(r, rules, kSelection), "");
        r.model.chooseGroup(0);
        const auto change =
            orderOf(rules, "replace", 0, ruleWith(rules, 0, {{0, "exclusive_group_ref", {}}}));
        QCOMPARE(triedAs(r, change, acceptedBody(duel("a8", "both"))), "");
        QVERIFY(r.model.canSave());
        if (notice.isEmpty()) {
            r.poll.advance(ms(1000));
        } else {
            QCOMPARE(savedOf(r, change).size(), 32);
            QVERIFY(r.saveAnswer(saveReply(QTest::currentDataTag())));
        }
        QVERIFY(r.rulesAnswer(rulesReply("Pair")));
        const auto stale = kShownPair +
                           " / rules.edit_selection 1. Alpha on frozen #1 Alpha #2 Beta / 100 / "
                           "rules.draft_stale /  // " +
                           notice;
        const QString choices = "0 / [provider.none], 1 · 1. Alpha, rules.new_group / 2. Beta";
        QCOMPARE(orderAt(r), stale);
        QCOMPARE(choicesAt(r), choices);
        pushAll(r);
        r.model.beginChange(kSelection);
        QCOMPARE(orderAt(r), stale);
        QCOMPARE(choicesAt(r), choices);
        QCOMPARE(r.drafts.size(), 1);
        QCOMPARE(r.saves.size(), notice.isEmpty() ? 0 : 1);
    }

    void RulesG17_unsure() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesReply("T");
        const auto lost = [&r](const HttpReply &next) {
            const auto offer = std::exchange(r.server.replies, {});
            const bool answered = r.saveAnswer(TransportFailure{});
            r.server.replies = offer;
            r.reconnect.advance(ms(2000));
            return answered && r.timeAnswer(timeReply("G")) && r.rulesAnswer(next);
        };
        QCOMPARE(first(r, rules, kSelection), "");
        r.model.chooseGroup(0);
        const auto alpha = ruleWith(rules, 0, {{0, "exclusive_group_ref", {}}});
        const auto change = orderOf(rules, "replace", 0, alpha);
        QCOMPARE(judged(r, rules, 0, alpha, duel("a8", "both")), kBothRun);
        const auto id = savedOf(r, change);
        QCOMPARE(id.size(), 32);
        QVERIFY(lost(rules));
        const QString draft = "offered | [Alpha] | Beta / rules.edit_selection 1. Alpha on",
                      names = " #1 Alpha #2 Beta / 100 /  /  // ",
                      choices = "0 / [provider.none], 1 · 1. Alpha, rules.new_group / 2. Beta";
        QCOMPARE(orderAt(r), draft + names + "time.unsure");
        QCOMPARE(r.drafts.size() + r.saves.size(), 2);
        QCOMPARE(judged(r, rules, 0, alpha, duel("a8", "both"), 2), kBothRun);
        QCOMPARE(savedOf(r, change, 2), id);
        QVERIFY(lost(rulesOf("a8", {stamped(alpha), listOf(rules)[1]})));
        QCOMPARE(orderAt(r), draft + " frozen" + names + "rules.in_force");
        QCOMPARE(choicesAt(r), choices);
        QCOMPARE(r.drafts.size() + r.saves.size(), 4);
    }

    // #1891: one change of the list of the actions, tried and saved. Rows AL1-AL17 are A1-A17 of
    // the brief's table. Each trial and save here also shows that nothing can be edited meanwhile.
    void RulesAL1_append() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(openedPair(r), "");
        QCOMPARE(listAt(r), kPairOpen);
        r.model.appendAction(true);
        QCOMPARE(listAt(r), QString(kTimeListed).remove("0:00:00.017"));
        r.model.editAmount(2, "0:00:00.017");
        r.model.select(1);
        QCOMPARE(listAt(r), kTimeListed);
        QCOMPARE(listTried(r, rulesPair(), timeAdded(), draftReply("c1").body, 1, 1),
                 "offered | Alpha | [Beta] / 1. Alpha on / 100 /  / 100 1 +0:00:00.017 1:00:00.017 "
                 "+0.0012 No | 1. Alpha: Selected, Time 0:00:00 > 0:00:00 No, Points +0.0012 > "
                 "+0.0012, Time +0:00:00.017 > +0:00:00.017 No | 2. Beta: Off // [Save] idle 1");
        QCOMPARE(listSaved(r, rulesPair(), timeAdded(), "c1", timeAdded("6d61696e")),
                 "offered | Alpha | [Beta] / saved / 100 /  /  // time.saved / " + kStoredTime +
                     " | " + kStoredPoints + " | page.time +0:00:00.017");
        QCOMPARE(r.tries.size() + r.drafts.size() + r.saves.size(), 3);
    }

    // The first free name of an action is the second one here.
    void RulesAL2_taken() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const QString second = "616374696f6e2f32";
        const auto first = actionOf(kNewAction, kMilliseconds, "-0.40", "6d61696e");
        const auto rules = rulesWithActions(rulesPair(), "7132", {first, pairPoints()});
        QCOMPARE(openedList(r, rules), "");
        QCOMPARE(listAt(r), kPairOpen);
        r.model.appendAction(false);
        r.model.editAmount(2, "0,000001");
        QCOMPARE(listAt(r), QString(kPointListed).replace("0.000001", "0,000001"));
        const QJsonArray sent{first, pairPoints(), actionOf(second, kMicroPoints, "1")};
        const auto effects = effect(kNewAction.toLatin1(), "milliseconds", "0", "0") + ',' +
                             kPointsRun + ',' + effect(second.toLatin1(), "micro_points", "1", "1");
        QCOMPARE(listTried(r, rules, sent, listTrial("c2", "1 0 3600000 1201 false", effects)),
                 kPairOn +
                     " / 100 /  / 100 1 0:00:00 1:00:00 +0.001201 No | 1. Alpha: Selected, Time "
                     "0:00:00 > 0:00:00 No, Points +0.0012 > +0.0012, Points +0.000001 > "
                     "+0.000001 | 2. Beta: Off // [Save] idle 1");
        QCOMPARE(listSaved(r, rules, sent, "c2",
                           {first, pairPoints(), actionOf(second, kMicroPoints, "1", "70")}),
                 kPairSaved + kStoredTime + " | " + kStoredPoints + " | rules.points +0.000001");
    }

    void RulesAL3_unit_data() {
        QTest::addColumn<QString>("blank");
        QTest::addColumn<QString>("how");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<QString>("shown");
        QTest::newRow("0.000002")
            << "rules.points  | " + kListPoints << " / closed rules.to_points 1 > 1 [1]"
            << "0:00:00 1:00:00 +0.001202 No | 1. Alpha: Selected, Points +0.000002 > +0.000002, "
               "Points +0.0012 > +0.0012 | 2. Beta: Off // [Save] idle"
            << "rules.points +0.000002 | " + kStoredPoints;
        QTest::newRow("0:00:00.003")
            << kListTime + " | page.time " << " / closed rules.to_time 2 > 2 [2]"
            << "+0:00:00.003 1:00:00.003 0 No | 1. Alpha: Selected, Time 0:00:00 > 0:00:00 No, "
               "Time +0:00:00.003 > +0:00:00.003 No | 2. Beta: Off // [Save] idle 1"
            << kStoredTime + " | page.time +0:00:00.003";
    }
    void RulesAL3_unit() {
        QFETCH(QString, blank);
        QFETCH(QString, how);
        QFETCH(QString, expected);
        QFETCH(QString, shown);
        const QString text = QTest::currentDataTag();
        const bool points = text == u"0.000002";
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesPair();
        QCOMPARE(openedList(r, rules), "");
        QCOMPARE(listAt(r), kPairOpen);
        r.model.switchUnit(points ? 0 : 1);
        QCOMPARE(listAt(r), blank + how);
        r.model.editAmount(points ? 0 : 1, text);
        const auto changed = [points](const QString &target) {
            return points ? QJsonArray{actionOf("616464", kMicroPoints, "2", target), pairPoints()}
                          : QJsonArray{pairTime(), actionOf("63", kMilliseconds, "3", target)};
        };
        const auto trial =
            points ? listTrial("c3", "1 0 3600000 1202 false",
                               effect("616464", "micro_points", "2", "2") + ',' + kPointsRun)
                   : listTrial("c4", "1 3 3600003 0 false",
                               kTimeRun + ',' + effect("63", "milliseconds", "3", "3"));
        QCOMPARE(listTried(r, rules, changed({}), trial),
                 kPairOn + " / 100 /  / 100 1 " + expected);
        QCOMPARE(listSaved(r, rules, changed({}), points ? "c3" : "c4",
                           changed(points ? "70" : "6d61696e")),
                 kPairSaved + shown);
    }

    void RulesAL4_remove_data() {
        QTest::addColumn<QString>("left");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<QString>("shown");
        QTest::newRow("first") << kListPoints
                               << "+0.0012 No | 1. Alpha: Selected, Points +0.0012 > +0.0012 | 2. "
                                  "Beta: Off // [Save] idle"
                               << kStoredPoints;
        QTest::newRow("second") << kListTime
                                << "0 No | 1. Alpha: Selected, Time 0:00:00 > 0:00:00 No | 2. "
                                   "Beta: Off // [Save] idle 1"
                                << kStoredTime;
    }
    void RulesAL4_remove() {
        QFETCH(QString, left);
        QFETCH(QString, expected);
        QFETCH(QString, shown);
        const bool first = QTest::currentDataTag() == QByteArray("first");
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesPair();
        QCOMPARE(openedList(r, rules), "");
        QCOMPARE(listAt(r), kPairOpen);
        r.model.removeAction(first ? 0 : 1);
        QCOMPARE(listAt(r),
                 left + QString(" / closed rules.remove_action %1 > 0 [0]").arg(first ? 1 : 2));
        const QJsonArray sent{first ? pairPoints() : pairTime()};
        QCOMPARE(listTried(r, rules, sent,
                           first ? listTrial("c5", "1 0 3600000 1200 false", kPointsRun)
                                 : listTrial("c6", "1 0 3600000 0 false", kTimeRun)),
                 kPairOn + " / 100 /  / 100 1 0:00:00 1:00:00 " + expected);
        QCOMPARE(listSaved(r, rules, sent, first ? "c5" : "c6", sent), kPairSaved + shown);
    }

    // Without an action the rule stays, and only the next edit begins with the first one.
    void RulesAL5_last() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = solo();
        QCOMPARE(openedList(r, rules), "");
        QCOMPARE(listAt(r), kSoloOpen);
        r.model.removeAction(0);
        QCOMPARE(listAt(r), " / closed rules.remove_action 1 > 0 [0]");
        QCOMPARE(r.model.draft()["first"], QVariant(false));
        QCOMPARE(listTried(r, rules, {}, listTrial("c7", "1 0 3600000 0 false", {}, false)),
                 kAlphaOn + " / 100 /  / 100 1 0:00:00 1:00:00 0 No | 1. Alpha: Selected // [Save] "
                            "idle");
        QCOMPARE(listSaved(r, rules, {}, "c7", {}), kSoloSaved);
        r.model.editAmounts();
        QCOMPARE(r.model.draft()["first"], QVariant(true));
        QVERIFY(typedAt(r).isEmpty() && r.model.bits() == u"100");
        r.model.submit();
        QCOMPARE(r.drafts.size(), 1);
        r.model.chooseAction(true);
        QCOMPARE(typedAt(r), "page.time ");
        r.model.chooseAction(false);
        QCOMPARE(typedAt(r), "rules.points ");
    }

    void RulesAL6_move_data() {
        QTest::addColumn<int>("index");
        QTest::addColumn<int>("by");
        QTest::newRow("rules.move_up 2 > 1") << 1 << -1;
        QTest::newRow("rules.move_down 1 > 2") << 0 << 1;
    }
    void RulesAL6_move() {
        QFETCH(int, index);
        QFETCH(int, by);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(openedPair(r), "");
        QCOMPARE(listAt(r), kPairOpen);
        r.model.moveAction(index, by);
        QCOMPARE(listAt(r),
                 kListPoints + " | " + kListTime + " / closed " + QTest::currentDataTag() + " [0]");
        const auto rules = rulesPair();
        const QJsonArray sent{pairPoints(), pairTime()};
        QCOMPARE(listTried(r, rules, sent, draftReply("c8").body, 1, 1),
                 kPairOn + " / 100 /  / 100 1 0:00:00 1:00:00 +0.0012 No | 1. Alpha: Selected, "
                           "Points +0.0012 > +0.0012, Time 0:00:00 > 0:00:00 No | 2. Beta: Off // "
                           "[Save] idle 2");
        QCOMPARE(listSaved(r, rules, sent, "c8", sent),
                 kPairSaved + kStoredPoints + " | " + kStoredTime);
    }

    // The order counts where the time reaches its maximum, half a second after the start here.
    void RulesAL7_capped() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto moment = actionOf("62", kMilliseconds, "200", "6d61696e");
        const auto rules = rulesWithActions(solo(), "7137", {soloMinute(), moment});
        const auto cut = [](const QByteArray &applied) {
            return effect("616464", "milliseconds", "60000", applied, "true");
        };
        QCOMPARE(
            openedTried(r, rules, "D",
                        tried("7137", "100", {}, "1 500 1500 0 true",
                              '[' +
                                  decided("61", "selected",
                                          cut("500") + ',' +
                                              effect("62", "milliseconds", "200", "0", "true")) +
                                  ']'),
                        "100 1 +0:00:00.500 0:00:01.500 0 Yes | 1. Alpha: Selected, Time "
                        "+0:01:00 > +0:00:00.500 Yes, Time +0:00:00.200 > 0:00:00 Yes"),
            "");
        QCOMPARE(listAt(r), "page.time +0:01:00 | page.time +0:00:00.200 / open");
        r.model.moveAction(1, -1);
        QCOMPARE(listAt(r), "page.time +0:00:00.200 | page.time +0:01:00 / closed rules.move_up 2 "
                            "> 1 [0]");
        const QJsonArray sent{moment, soloMinute()};
        const auto trial =
            listTrial("c9", "1 500 1500 0 true",
                      effect("62", "milliseconds", "200", "200") + ',' + cut("300"), false);
        QCOMPARE(listTried(r, rules, sent, trial, 1, 1),
                 kAlphaOn + " / 100 /  / 100 1 +0:00:00.500 0:00:01.500 0 Yes | 1. Alpha: "
                            "Selected, Time +0:00:00.200 > +0:00:00.200 No, Time +0:01:00 > "
                            "+0:00:00.300 Yes // [Save] idle");
        QCOMPARE(listSaved(r, rules, sent, "c9", sent),
                 kSoloSaved + "page.time +0:00:00.200 | page.time +0:01:00");
    }

    // Times and points at the ends of 64 bits. Without figures the change can still be saved.
    void RulesAL8_ends_data() {
        QTest::addColumn<bool>("time");
        QTest::addColumn<QString>("fixed");
        QTest::addColumn<QByteArray>("trial");
        QTest::addColumn<QString>("expected");
        const auto held = [](const QByteArray &settings, const QByteArray &reason) {
            return acceptedBody(
                tried(settings, "100", reason, {}, '[' + decided("61", "selected") + ']'));
        };
        QTest::newRow("2562047788015:12:55.807")
            << true << "9223372036854775807" << held("ca", "limit_reached")
            << "guided.limit_reached / 1. Alpha: Selected";
        QTest::newRow("-2562047788015:12:55.808")
            << true << "-9223372036854775808" << held("cb", "unsupported_rule")
            << "guided.unsupported_rule / 1. Alpha: Selected";
        QTest::newRow("9223372036854.775807")
            << false << "9223372036854775807"
            << listTrial("cc", "1 60000 3660000 9223372036854775807 false",
                         kMinuteAlone + ',' +
                             effect(kNewAction.toLatin1(), "micro_points", "9223372036854775807",
                                    "9223372036854775807"),
                         false)
            << " / 100 1 +0:01:00 1:01:00 +9223372036854.775807 No | 1. Alpha: Selected, Time "
               "+0:01:00 > +0:01:00 No, Points +9223372036854.775807 > +9223372036854.775807";
    }
    void RulesAL8_ends() {
        QFETCH(bool, time);
        QFETCH(QString, fixed);
        QFETCH(QByteArray, trial);
        QFETCH(QString, expected);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(openedList(r, solo()), "");
        QCOMPARE(listAt(r), kSoloOpen);
        r.model.appendAction(time);
        r.model.editAmount(1, QTest::currentDataTag());
        const auto last = actionOf(kNewAction, time ? kMilliseconds : kMicroPoints, fixed);
        QCOMPARE(listTried(r, solo(), {soloMinute(), last}, trial),
                 kAlphaOn + " / 100 / " + expected + " // [Save] idle");
        QCOMPARE(r.model.trial().contains("totals"), !time);
    }

    void RulesAL9_wrong_data() {
        QTest::addColumn<QString>("problem");
        for (const char *text : {"[]", "[0:60:00]", "[0:00:00.1]"})
            QTest::newRow(text) << "rules.bad_time_amount";
        QTest::newRow("[2562047788015:12:55.808]") << "rules.amount_limit";
        QTest::newRow("[1e3]") << "rules.bad_points_amount";
        QTest::newRow("[0.0000001]") << "rules.amount_limit";
        QTest::newRow("[-0.000001]") << "rules.negative_points";
        QTest::newRow("[9223372036854.775808]") << "rules.amount_limit";
    }
    void RulesAL9_wrong() {
        QFETCH(QString, problem);
        const auto text = QString(QTest::currentDataTag()).chopped(1).mid(1);
        const bool time = text.isEmpty() || text.contains(':');
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(openedList(r, solo()), "");
        QCOMPARE(listAt(r), kSoloOpen);
        r.model.appendAction(time);
        if (!text.isEmpty())
            r.model.editAmount(1, text);
        r.model.edit("100");
        r.model.submit();
        r.model.save();
        QCOMPARE(listAt(r), QString("page.time +0:01:00 | %1 %2 ! %3 / closed rules.append_%4 0 > "
                                    "2 [2]")
                                .arg(time ? "page.time" : "rules.points", text, problem,
                                     time ? "time" : "points"));
        QCOMPARE(r.drafts.size() + r.tries.size() + r.saves.size(), 0);
        QCOMPARE(saveAt(r), kAlphaOn + " / 100 /  /  // ");
    }

    // Only one change that is possible, and none beside another amount.
    void RulesAL10_limits() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(openedList(r, solo()), "");
        QCOMPARE(listAt(r), kSoloOpen);
        for (const int index : {-1, 1, 2}) {
            if (index < 2)
                r.model.removeAction(index);
            r.model.switchUnit(index);
        }
        for (const int by : {-1, 1, 2})
            r.model.moveAction(0, by);
        QCOMPARE(listAt(r), kSoloOpen);
        r.model.editAmount(0, "0:00:01");
        r.model.removeAction(0);
        r.model.appendAction(false);
        QCOMPARE(listAt(r), "page.time 0:00:01 / closed");
        r.model.editAmount(0, "+0:01:00");
        QCOMPARE(listAt(r), kSoloOpen);
        r.model.appendAction(false);
        r.model.editAmount(1, "-0");
        const QString listed = "page.time +0:01:00 | rules.points -0 / closed rules.append_points "
                               "0 > 2 [2]";
        QCOMPARE(listAt(r), listed);
        r.model.removeAction(1);
        r.model.editAmount(0, "0:00:01");
        QCOMPARE(listAt(r), listed);
        const auto none = effect(kNewAction.toLatin1(), "micro_points", "0", "0");
        QCOMPARE(
            listTried(r, solo(), {soloMinute(), actionOf(kNewAction, kMicroPoints, "-0")},
                      listTrial("cd", "1 60000 3660000 0 false", kMinuteAlone + ',' + none, false)),
            kAlphaOn + " / 100 /  / 100 1 +0:01:00 1:01:00 0 No | 1. Alpha: Selected, Time "
                       "+0:01:00 > +0:01:00 No, Points 0 > 0 // [Save] idle 2");
    }

    void RulesAL11_refused_data() {
        QTest::addColumn<QString>("expected");
        QTest::newRow("author_use rules.definitions[0].actions[2].delta")
            << "You do not have the right to this credit.";
        // A server that does not fill in the target yet.
        QTest::newRow("missing_key rules.definitions[0].actions[2].delta.target_ref")
            << "A required field is missing.";
        QTest::newRow("author_grant rules.definitions[0].actions[2].delta")
            << "You may use this credit yourself, but not put it into a rule.";
    }
    void RulesAL11_refused() {
        QFETCH(QString, expected);
        const QString why = QTest::currentDataTag();
        const bool saving = why.startsWith("author_grant");
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesPair();
        QCOMPARE(added(r, true), kPairOpen + ", " + kTimeListed);
        QCOMPARE(listSent(r, rules, timeAdded()), "");
        QVERIFY(r.draftAnswer(draftReply(saving ? "c1" : why)));
        if (saving) {
            QCOMPARE(savedOf(r, listOrder(rules, timeAdded())).size(), 32);
            QVERIFY(r.saveAnswer(saveReply(why)) && r.rulesAnswer(rules));
        }
        QCOMPARE(saveAt(r), kPairOn + " / 100 /  / no selection / " + expected + " @0.3 // ");
        QCOMPARE(listAt(r), kTimeListed);
        r.model.save();
        QCOMPARE(r.saves.size(), saving ? 1 : 0);
    }

    // Answers that these actions cannot have.
    void RulesAL12_contradicts_data() {
        QTest::addColumn<HttpReply>("answer");
        QTest::newRow("order") << reply(200,
                                        listTrial("c1", "1 17 3600017 1200 false",
                                                  kNewRun + ',' + kPointsRun + ',' + kTimeRun));
        QTest::newRow("no such action")
            << draftReply("author_use rules.definitions[0].actions[3].delta");
        QTest::newRow("with the first target")
            << draftReply("missing_key rules.definitions[0].actions[0].delta.target_ref");
        QTest::newRow("with its target")
            << draftReply("missing_key rules.definitions[0].actions[1].delta.target_ref");
    }
    void RulesAL12_contradicts() {
        QFETCH(HttpReply, answer);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(added(r, true), kPairOpen + ", " + kTimeListed);
        QCOMPARE(listSent(r, rulesPair(), timeAdded()), "");
        QVERIFY(r.draftAnswer(answer));
        QCOMPARE(saveAt(r), kPairOn + " / 100 / guided.trial_invalid /  // ");
        QCOMPARE(listAt(r), kTimeListed);
    }

    void RulesAL13_start_data() { RulesAM8_start_data(); }
    void RulesAL13_start() {
        QFETCH(QString, expected);
        const bool locked = QTest::currentDataTag() == QByteArray("locked");
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesPair();
        QVERIFY(r.begin() == kRulesOpen && r.rulesAnswer(rules) && r.timePending);
        r.model.editAmounts();
        QVERIFY(r.model.draft().isEmpty() && r.timeAnswer(timeReply("G")));
        r.model.editAmounts();
        QCOMPARE(listAt(r), kPairOpen);
        r.model.appendAction(false);
        r.model.editAmount(2, "0.000001");
        QCOMPARE(listSent(r, rules, pointAdded()), "");
        r.timePoll.advance(ms(1000));
        QVERIFY(r.timePending);
        if (locked)
            QVERIFY(r.timeAnswer(timeReply("G locked")));
        else
            r.timePoll.advance(ms(2001));
        QCOMPARE(r.draftsLate.size(), 1);
        r.draftsLate.first()(reply(200, kPointTrial));
        QCOMPARE(saveAt(r), kPairOn + expected);
        pushList(r);
        QCOMPARE(saveAt(r) + listAt(r), kPairOn + expected + kPointListed);
        QSignalSpy told(&r.model, &RulesSetupModel::changed);
        if (locked)
            r.timePoll.advance(ms(1000));
        QVERIFY(r.timeAnswer(timeReply("G")));
        if (locked) {
            pushList(r);
            QCOMPARE(saveAt(r) + listAt(r), kPairOn + expected + kPointListed);
        } else {
            QVERIFY(told.size() > 0);
            QCOMPARE(saveAt(r) + listAt(r), kPairOn + " / 100 /  /  // " + kPointListed);
            QCOMPARE(listTried(r, rules, pointAdded(), kPointTrial, 2),
                     kPairOn + " / 100 /  / 100 1 0:00:00 1:00:00 +0.001201 No | 1. Alpha: "
                               "Selected, Time 0:00:00 > 0:00:00 No, Points +0.0012 > +0.0012, "
                               "Points +0.000001 > +0.000001 | 2. Beta: Off // [Save] idle 1");
        }
        QCOMPARE(r.drafts.size(), locked ? 1 : 2);
        QCOMPARE(r.saves.size(), 0);
    }

    void RulesAL14_changed_data() { RulesAM9_changed_data(); }
    void RulesAL14_changed() {
        QFETCH(QString, notice);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesPair();
        QCOMPARE(added(r, false), kPairOpen + ", " + kPointListed);
        QVERIFY(listTried(r, rules, pointAdded(), kPointTrial).endsWith(" // [Save] idle 1"));
        if (notice.isEmpty()) {
            r.poll.advance(ms(1000));
        } else {
            QCOMPARE(savedOf(r, listOrder(rules, pointAdded())).size(), 32);
            QVERIFY(r.saveAnswer(saveReply(QTest::currentDataTag())));
        }
        QVERIFY(r.rulesAnswer(solo()));
        const auto stale =
            kAlphaOn + " frozen / 100 / rules.draft_stale /  // " + notice + kPointListed;
        QCOMPARE(saveAt(r) + listAt(r), stale);
        pushList(r);
        QCOMPARE(saveAt(r) + listAt(r), stale);
        QCOMPARE(r.drafts.size(), 1);
        QCOMPARE(r.saves.size(), notice.isEmpty() ? 0 : 1);
    }

    void RulesAL15_unsure() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesPair();
        const auto lost = [&r](const HttpReply &next) {
            const auto offer = std::exchange(r.server.replies, {});
            const bool answered = r.saveAnswer(TransportFailure{});
            r.server.replies = offer;
            r.reconnect.advance(ms(2000));
            return answered && r.timeAnswer(timeReply("G")) && r.rulesAnswer(next);
        };
        QCOMPARE(added(r, false), kPairOpen + ", " + kPointListed);
        QVERIFY(listTried(r, rules, pointAdded(), kPointTrial).endsWith(" // [Save] idle 1"));
        const auto id = savedOf(r, listOrder(rules, pointAdded()));
        QCOMPARE(id.size(), 32);
        QVERIFY(lost(rules));
        QCOMPARE(saveAt(r) + listAt(r), kPairOn + " / 100 /  /  // time.unsure" + kPointListed);
        QCOMPARE(r.drafts.size() + r.saves.size(), 2);
        QVERIFY(listTried(r, rules, pointAdded(), kPointTrial, 2).endsWith(" // [Save] idle 1"));
        QCOMPARE(savedOf(r, listOrder(rules, pointAdded()), 2), id);
        QVERIFY(lost(savedActions(rules, "ce", pointAdded("70"))));
        const auto there = kPairOn + " frozen / 100 /  /  // rules.in_force" + kPointListed;
        QCOMPARE(saveAt(r) + listAt(r), there);
        pushList(r);
        QCOMPARE(saveAt(r) + listAt(r), there);
        QCOMPARE(r.drafts.size() + r.saves.size(), 4);
    }

    // The conditions stay as they are, with their nodes in the order of the server.
    void RulesAL16_nested() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules =
            rulesWithMembers(rulesPair(), "7136", {{0, "common_condition", nestedTree()}});
        QCOMPARE(openedList(r, rules), "");
        QCOMPARE(listAt(r), kPairOpen);
        r.model.removeAction(0);
        const auto trial =
            tried("cf", "100", "missing_fact", {},
                  '[' + decided("61", "condition_unknown") + ',' + decided("62", "disabled") + ']');
        QCOMPARE(listTried(r, rules, {pairPoints()}, acceptedBody(trial)),
                 kPairOn + " / 100 / guided.missing_fact / 1. Alpha: Missing information | 2. "
                           "Beta: Off // [Save] idle");
        const auto sent = draftIn(r.drafts.last())["definition"].toObject();
        QCOMPARE(sent["common_condition"].toArray(), nestedTree());
        QVERIFY(ruleIn(r.drafts.last()).contains(R"({"all":["2","1"]})"));
    }

    void RulesAL17_large() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules =
            rulesWithMembers(solo(), "7138", {{0, "description", QString(2400, '"')}});
        QVERIFY(rules.body.size() < 65536 && 4 * 2400 > 4096);
        QCOMPARE(openedList(r, rules), "");
        QCOMPARE(listAt(r), kSoloOpen);
        r.model.appendAction(true);
        r.model.editAmount(1, "0:00:00.001");
        r.model.edit("100");
        r.model.submit();
        r.model.save();
        QCOMPARE(saveAt(r) + listAt(r),
                 kAlphaOn + " / 100 / time.large /  // page.time +0:01:00 | page.time 0:00:00.001 "
                            "/ closed rules.append_time 0 > 2 [2]");
        QCOMPARE(r.drafts.size() + r.tries.size() + r.saves.size(), 0);
    }

    // #1901: one change of the triggers of a rule, tried and saved. Rows T1-T17 are the brief's
    // table: S is the subscription of tier 1000 and C the cheer of 100 Bits or more.
    void RulesT1_append() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesPair();
        QVERIFY(r.begin() == kRulesOpen && r.notStarted() && r.rulesAnswer(rules));
        QCOMPARE(attempt(r), "");
        QVERIFY(r.tryAnswer(reply(200, triedBody("Pair"))));
        QCOMPARE(tryAt(r), kShownPair + " / 100 /  / " + kPairHit);
        QCOMPARE(begun(r, kTriggers), "");
        QCOMPARE(saveAt(r), kPairDraft);
        QCOMPARE(triggersAt(r), kS + kTier + " | " + kC + " / open");
        r.model.appendTrigger("cheer");
        r.model.select(1);
        QCOMPARE(triggersAt(r), kAppended);
        r.poll.advance(ms(1000));
        QVERIFY(r.rulesAnswer(rules));
        const QJsonArray triggers{tierOf("subscription"), bigCheer(), trigger("cheer")};
        const auto order = orderOf(rules, "replace", 0, triggered(rules, triggers));
        auto sent = order;
        sent["bits"] = "100";
        QCOMPARE(sendDraft(r, 1, 1), "");
        QCOMPARE(orderIn(r.drafts.last()), sent);
        QCOMPARE(pushed(r), "");
        QVERIFY(r.draftAnswer(reply(200, acceptedBody(pairHit("d1")))));
        const QString beta = "offered | Alpha | [Beta] / ";
        QCOMPARE(saveAt(r), beta + "1. Alpha on / 100 /  / " + kPairHit + kToSave);
        QCOMPARE(savedOf(r, order).size(), 32);
        QCOMPARE(pushed(r), "");
        QVERIFY(r.saveAnswer(reply(200, savedBody("d1"))));
        QCOMPARE(saveAt(r), "offered | time.loading / saved / 100 /  /  // time.saved");
        QVERIFY(r.rulesAnswer(savedTriggers(rules, "d1", triggers)));
        QCOMPARE(saveAt(r), beta + "saved / 100 /  /  // time.saved");
        r.model.select(0);
        QCOMPARE(whenOf(r.model), kSoloWhen + " | " + kCheerWhen + " | * Cheer");
        QCOMPARE(ranksOf(r), "20 1 [1] | 20 1 []");
        QCOMPARE(sentBy(r), "1 1 1");
    }

    // Each kind that this server receives, without a condition. Only one of them takes the cheer.
    void RulesT2_kinds_data() {
        QTest::addColumn<QByteArray>("trial");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<QString>("when");
        QTest::newRow("subscription") << soloMiss("d2") << kMiss << "Subscription";
        QTest::newRow("gift_bundle") << soloMiss("d3") << kMiss << "Gift bundle";
        QTest::newRow("cheer") << soloHit("d4") << kHit << "Cheer";
        QTest::newRow("payment_received") << soloMiss("d5") << kMiss << "Payment received";
    }
    void RulesT2_kinds() {
        QFETCH(QByteArray, trial);
        QFETCH(QString, expected);
        QFETCH(QString, when);
        const QString kind = QTest::currentDataTag();
        const auto nameId = kind == u"subscription" ? kS : "rules." + kind;
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = soloWith({tierOf("subscription")});
        QCOMPARE(first(r, rules, kTriggers), "");
        r.model.appendTrigger(kind);
        QCOMPARE(triggersAt(r), kS + kTier + " | " + nameId +
                                    " / closed rules.append_trigger 0 > 2,  > " + nameId);
        QCOMPARE(completed(r, rules, {tierOf("subscription"), trigger(kind)}, trial),
                 expected + kSoloKept + kSoloWhen + " | * " + when);
    }

    // The tier is right for a gift bundle too, so that the condition stays.
    void RulesT3_change() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(first(r, solo(), kTriggers), "");
        QCOMPARE(choicesOf(r, 0), "gift_bundle, cheer ! rules.subscription_tier, payment_received "
                                  "! rules.subscription_tier");
        r.model.changeTrigger(0, "gift_bundle");
        QCOMPARE(triggersAt(r), "rules.gift_bundle" + kTier + " | " + kC +
                                    " / closed rules.change_trigger 1 > 1, " + kS +
                                    " > rules.gift_bundle");
        QCOMPARE(completed(r, solo(), {tierOf("gift_bundle"), bigCheer()}, soloHit("d6")),
                 kHit + kSoloKept + "* Gift bundle | Subscription tier equal to [1000] | " +
                     kCheerWhen);
    }

    void RulesT4_move_data() {
        QTest::addColumn<int>("index");
        QTest::addColumn<int>("by");
        QTest::addColumn<QString>("kind");
        QTest::newRow("rules.move_up 2 > 1") << 1 << -1 << "rules.cheer";
        QTest::newRow("rules.move_down 1 > 2") << 0 << 1 << kS;
    }
    void RulesT4_move() {
        QFETCH(int, index);
        QFETCH(int, by);
        QFETCH(QString, kind);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesPair();
        QCOMPARE(first(r, rules, kTriggers), "");
        r.model.moveTrigger(index, by);
        QCOMPARE(triggersAt(r), kC + " | " + kS + kTier + " / closed " + QTest::currentDataTag() +
                                    ", " + kind + " > " + kind);
        QCOMPARE(completed(r, rules, {bigCheer(), tierOf("subscription")}, pairHit("d7")),
                 kJudged + kPairHit + kToSave +
                     " / offered | [Alpha] | Beta / 20 1 [1] | 20 1 [] / " + kCheerWhen + " | " +
                     kSoloWhen);
    }

    // Without its cheer Alpha no longer wins the group. That both rank the same does not change.
    void RulesT5_winner() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = equalRules();
        QVERIFY(r.begin() == kRulesOpen && r.notStarted() && r.rulesAnswer(rules));
        QCOMPARE(attempt(r), "");
        QVERIFY(r.tryAnswer(reply(200, duel("74", "61 exclusive_group", kTie))));
        QCOMPARE(tryAt(r).section(" / ", 1),
                 kAlphaWins + " | 2. Beta: Group won by 1. Alpha" + kTied);
        QCOMPARE(begun(r, kTriggers), "");
        r.model.removeTrigger(1);
        QCOMPARE(triggersAt(r), kRemoved);
        const auto beta = decided("62", "selected", effect("62", "milliseconds", "17", "17"));
        const auto trial =
            tried("d8", "100", {}, "1 17 3600017 0 false",
                  '[' + decided("61", "condition_no_match") + ',' + beta + ']', kTie);
        QCOMPARE(completed(r, rules, {tierOf("subscription")}, trial, 1),
                 kBetaWins + "Condition not met | 2. Beta: " + kMomentRuns + kTied + kToSave +
                     " / offered | [Alpha] | Beta / 0 1 [] | 0 1 [] / " + kSoloWhen);
    }

    // The last trigger stays, and nothing is sent before there is a change.
    void RulesT6_last() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(first(r, soloWith({tierOf("subscription")}), kTriggers), "");
        const auto open = kS + kTier + " / open";
        r.model.removeTrigger(0);
        r.model.moveTrigger(0, -1);
        r.model.moveTrigger(0, 1);
        r.model.edit("100");
        r.model.submit();
        r.model.save();
        QCOMPARE(triggersAt(r), open);
        QCOMPARE(saveAt(r), kSoloDraft);
        r.model.appendTrigger("cheer");
        const auto listed =
            kS + kTier + " | rules.cheer / closed rules.append_trigger 0 > 2,  > rules.cheer";
        QCOMPARE(triggersAt(r), listed);
        r.model.removeTrigger(1);
        r.model.appendTrigger("cheer");
        QCOMPARE(triggersAt(r), listed);
        r.model.discard();
        QCOMPARE(begun(r, kTriggers), "");
        QCOMPARE(triggersAt(r), open);
        QCOMPARE(sentBy(r), "0 0 0");
    }

    // Kinds that this server does not receive are shown and can go, but never come.
    void RulesT7_unavailable() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = soloWith(allKinds());
        QCOMPARE(first(r, rules, kTriggers), "");
        const QStringList offered{kS, "rules.gift_bundle", "rules.cheer", "rules.payment_received"};
        QStringList others, shown = offered, kinds;
        for (const QJsonValue one : allKinds())
            others << one["kind"].toString();
        QCOMPARE(others.size(), 15);
        others.remove(0, 4);
        for (const auto &kind : others)
            shown << "rules." + kind + '!';
        QCOMPARE(triggersAt(r), shown.join(" | ") + " / open");
        for (const auto &one : r.model.draft()["triggers"].toMap()["kinds"].toList())
            kinds << one.toMap()["kind"].toString() + ' ' + one.toMap()["nameId"].toString();
        QCOMPARE(kinds,
                 (QStringList{"subscription " + kS, "gift_bundle rules.gift_bundle",
                              "cheer rules.cheer", "payment_received rules.payment_received"}));
        QCOMPARE(choicesOf(r, 2), "subscription, gift_bundle, payment_received");
        for (const auto &kind : others) {
            r.model.appendTrigger(kind);
            r.model.changeTrigger(2, kind);
        }
        r.model.changeTrigger(9, "cheer");
        QCOMPARE(choicesOf(r, 9), "");
        QCOMPARE(triggersAt(r), shown.join(" | ") + " / open");
        r.model.removeTrigger(9);
        QCOMPARE(shown.takeAt(9), "rules.schedule!");
        QCOMPARE(triggersAt(r),
                 shown.join(" | ") + " / closed rules.remove_trigger 10 > 0, rules.schedule > ");
        auto left = allKinds();
        left.removeAt(9);
        QCOMPARE(completed(r, rules, left, soloHit("d9")),
                 kHit + kSoloKept +
                     "* Subscription | * Gift bundle | * Cheer | * Payment received | * Payment "
                     "confirmed | * Refund | * Support total changed | * Chat command | * Manual "
                     "adjustment | * Timer expired | * Milestone reached | * Modifier started | * "
                     "Modifier expired | * Named event");
    }

    // The two fields that a subscription and a gift bundle share go with all their spelling.
    void RulesT8_shared() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const QJsonArray tree{QJsonObject{{"all", QJsonArray{"2", "1"}}},
                              money("subscription_valuation", "at_least", "1.20e+03", "EUR"),
                              leaf("text", "subscription_tier", "equal", "1000")};
        const auto rules = soloWith({trigger("gift_bundle", tree), bigCheer()});
        QCOMPARE(first(r, rules, kTriggers), "");
        QCOMPARE(choicesOf(r, 0), "subscription, cheer ! rules.subscription_tier, payment_received "
                                  "! rules.subscription_tier");
        r.model.changeTrigger(0, "subscription");
        QCOMPARE(triggersAt(r), kS +
                                    " (1 rules.all) (1.1 rules.subscription_tier rules.equal 1000) "
                                    "(1.2 rules.subscription_valuation rules.at_least 1.20e+03 "
                                    "EUR) | " +
                                    kC +
                                    " / closed rules.change_trigger 1 > 1, rules.gift_bundle "
                                    "> " +
                                    kS);
        QCOMPARE(completed(r, rules, {trigger("subscription", tree), bigCheer()}, soloHit("da")),
                 kHit + kSoloKept +
                     "* Subscription | 1 All | 1.1 Subscription tier equal to [1000] | 1.2 "
                     "Subscription value at least 1.20e+03 EUR | " +
                     kCheerWhen);
        const auto sent = ruleIn(r.drafts.last());
        QVERIFY(sent.contains(R"({"all":["2","1"]})") && sent.contains(R"("1.20e+03")"));
    }

    // One field at the lowest level keeps the kind, and has a name.
    void RulesT9_blocked_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QJsonObject>("condition");
        QTest::addColumn<QString>("choice");
        QTest::addColumn<QString>("fieldId");
        QTest::newRow("Bits") << "cheer" << leaf("count", "bits", "at_least", "100")
                              << "subscription" << "guided.bits";
        QTest::newRow("Subscription type")
            << "subscription" << leaf("text", "subscription_classification", "equal", "new")
            << "gift_bundle" << "rules.subscription_classification";
        QTest::newRow("Gifts") << "gift_bundle" << leaf("count", "gift_count", "at_least", "1")
                               << "subscription" << "rules.gift_count";
        QTest::newRow("Payment type")
            << "payment_received" << leaf("text", "payment_kind", "equal", "tip") << "cheer"
            << "rules.payment_kind";
        QTest::newRow("Payment status")
            << "payment_received" << state("payment_evidence", "confirmed") << "cheer"
            << "rules.payment_evidence";
        QTest::newRow("Original amount")
            << "payment_received" << money("source_amount", "at_least", "1", "EUR") << "cheer"
            << "rules.source_amount";
    }
    void RulesT9_blocked() {
        QFETCH(QString, kind);
        QFETCH(QJsonObject, condition);
        QFETCH(QString, choice);
        QFETCH(QString, fieldId);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(first(r, soloWith({trigger(kind, notChain(15, condition))}), kTriggers), "");
        const auto open = triggersAt(r);
        QCOMPARE(open.count(" rules.not)"), 15);
        QVERIFY(open.endsWith(" / open"));
        r.model.edit("100");
        r.model.changeTrigger(0, choice);
        r.model.submit();
        r.model.save();
        QCOMPARE(triggersAt(r), open);
        QStringList choices{"subscription", "gift_bundle", "cheer", "payment_received"};
        QVERIFY(choices.contains(choice) && choices.removeOne(kind));
        QCOMPARE(choicesOf(r, 0), choices.join(" ! " + fieldId + ", ") + " ! " + fieldId);
        QCOMPARE(qtTrId(fieldId.toLatin1().constData()), QTest::currentDataTag());
        QCOMPARE(saveAt(r), kSoloDraft);
        QCOMPARE(sentBy(r), "0 0 0");
        r.model.appendTrigger("cheer");
        QVERIFY(triggersAt(r).endsWith(
            " | rules.cheer / closed rules.append_trigger 0 > 2,  > rules.cheer"));
    }

    // What every kind has goes along in all groups. Without figures the change can still be saved.
    void RulesT10_nested() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = soloWith({trigger("payment_received", nestedTree())});
        QCOMPARE(first(r, rules, kTriggers), "");
        QCOMPARE(choicesOf(r, 0), "subscription, gift_bundle, cheer");
        r.model.changeTrigger(0, "cheer");
        QVERIFY(triggersAt(r).endsWith(
            " / closed rules.change_trigger 1 > 1, rules.payment_received > rules.cheer"));
        QCOMPARE(judged(r, rules, 0, triggered(rules, {trigger("cheer", nestedTree())}),
                        tried("db", "100", "missing_fact", {},
                              '[' + decided("61", "condition_unknown") + ']')),
                 "100 / guided.missing_fact / 1. Alpha: Missing information" + kToSave);
        QVERIFY(!r.model.trial().contains("totals"));
        QVERIFY(ruleIn(r.drafts.last()).contains(R"([{"all":["2","1"]},)"));
    }

    // Only one change that is possible, and none of anything else.
    void RulesT11_limits() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(first(r, solo(), kTriggers), "");
        for (const int index : {-1, 2}) {
            r.model.removeTrigger(index);
            r.model.changeTrigger(index, "gift_bundle");
            r.model.moveTrigger(index, 1);
            r.model.moveTrigger(index, -1);
        }
        r.model.moveTrigger(0, -1);
        r.model.moveTrigger(1, 1);
        for (const int by : {0, 2})
            r.model.moveTrigger(0, by);
        r.model.changeTrigger(0, "subscription");
        r.model.changeTrigger(0, "future");
        r.model.appendTrigger("future");
        for (const int index : {0, 1})
            r.model.editText(index, "x");
        r.model.editPriority("7");
        r.model.chooseGroup(1);
        r.model.exclude(1, true);
        r.model.chooseAction(false);
        r.model.editAmount(0, "9");
        r.model.appendAction(true);
        r.model.switchUnit(0);
        r.model.removeAction(0);
        QCOMPARE(triggersAt(r), kS + kTier + " | " + kC + " / open");
        QCOMPARE(saveAt(r), kAlphaOn + " /  /  /  // ");
        r.model.moveTrigger(1, -1);
        const auto listed =
            kC + " | " + kS + kTier + " / closed rules.move_up 2 > 1, rules.cheer > rules.cheer";
        QCOMPARE(triggersAt(r), listed);
        r.model.changeTrigger(1, "gift_bundle");
        QCOMPARE(triggersAt(r), listed);
        const auto alpha = triggered(solo(), {bigCheer(), tierOf("subscription")});
        QCOMPARE(judged(r, solo(), 0, alpha, soloHit("dc")), kHit);
        r.model.edit("99");
        r.model.save();
        QCOMPARE(saveAt(r), kAlphaOn + " / 99 /  /  // ");
        r.model.discard();
        r.model.editAmounts();
        QCOMPARE(listAt(r), kSoloOpen);
        r.model.appendTrigger("cheer");
        r.model.changeTrigger(0, "gift_bundle");
        r.model.removeTrigger(0);
        r.model.moveTrigger(0, 1);
        QCOMPARE(listAt(r), kSoloOpen);
        QCOMPARE(saveAt(r), kAlphaOn + " / 99 /  /  // ");
        QCOMPARE(sentBy(r), "0 1 0");
    }

    // The number is that of the changed list, of a trigger or of an action.
    void RulesT12_refused_data() {
        QTest::addColumn<int>("trigger");
        QTest::addColumn<int>("action");
        QTest::addColumn<QString>("expected");
        QTest::newRow("invalid_value rules.definitions[0].triggers[2].kind")
            << 3 << 0 << "Invalid value.";
        QTest::newRow("author_use rules.definitions[0].actions[0].delta")
            << 0 << 1 << "You do not have the right to this credit.";
        QTest::newRow("author_grant rules.definitions[0].actions[1].delta")
            << 0 << 2 << "You may use this credit yourself, but not put it into a rule.";
    }
    void RulesT12_refused() {
        QFETCH(int, trigger);
        QFETCH(int, action);
        QFETCH(QString, expected);
        const QString why = QTest::currentDataTag();
        const bool saving = why.startsWith("author_grant");
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules = rulesPair();
        QCOMPARE(first(r, rules, kTriggers), "");
        r.model.appendTrigger("cheer");
        const auto alpha =
            triggered(rules, {tierOf("subscription"), bigCheer(), test::trigger("cheer")});
        if (saving) {
            QCOMPARE(judged(r, rules, 0, alpha, pairHit("d1")), kJudged + kPairHit + kToSave);
            QCOMPARE(savedOf(r, orderOf(rules, "replace", 0, alpha)).size(), 32);
            QVERIFY(r.saveAnswer(saveReply(why)) && r.rulesAnswer(rules));
        } else {
            QCOMPARE(triedAs(r, orderOf(rules, "replace", 0, alpha), draftReply(why).body), "");
        }
        QCOMPARE(saveAt(r), kPairOn + " / 100 /  / no selection / " + expected +
                                QString(" @0.%1 // ").arg(action));
        const auto refusal = r.model.trial()["refusal"].toMap();
        QVERIFY(refusal.contains("trigger"));
        QCOMPARE(refusal["trigger"].toInt(), trigger);
        QCOMPARE(triggersAt(r), kAppended);
        r.model.save();
        QCOMPARE(sentBy(r), saving ? "0 1 1" : "0 1 0");
    }

    // Answers that this change cannot have.
    void RulesT13_contradicts_data() {
        QTest::addColumn<bool>("saved");
        QTest::newRow("invalid_value rules.definitions[0].triggers[1].kind") << false;
        QTest::newRow("author_use rules.definitions[0].triggers[0].kind") << false;
        QTest::newRow("saved de") << true;
    }
    void RulesT13_contradicts() {
        QFETCH(bool, saved);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(cheerless(r), "");
        if (saved) {
            QCOMPARE(cheerlessSaved(r).size(), 32);
            QVERIFY(r.saveAnswer(saveReply(QTest::currentDataTag())) && r.rulesPending);
            QVERIFY(r.rulesAnswer(solo()));
        } else {
            QCOMPARE(triedAs(r, orderOf(solo(), "replace", 0, onlyTier()),
                             draftReply(QTest::currentDataTag()).body),
                     "");
        }
        QCOMPARE(saveAt(r), kAlphaOn + (saved ? " / 100 /  /  // time.unsure"
                                              : " / 100 / guided.trial_invalid /  // "));
        QCOMPARE(triggersAt(r), kRemoved);
        QCOMPARE(sentBy(r), saved ? "0 1 1" : "0 1 0");
    }

    void RulesT14_start_data() { RulesAM8_start_data(); }
    void RulesT14_start() {
        QFETCH(QString, expected);
        const bool locked = QTest::currentDataTag() == QByteArray("locked");
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QVERIFY(r.begin() == kRulesOpen && r.rulesAnswer(solo()) && r.timePending);
        QCOMPARE(begun(r, kTriggers), "no draft");
        QVERIFY(r.model.draft().isEmpty() && r.timeAnswer(timeReply("G")));
        QCOMPARE(begun(r, kTriggers), "");
        r.model.removeTrigger(1);
        QCOMPARE(sendDraft(r), "");
        r.timePoll.advance(ms(1000));
        QVERIFY(r.timePending);
        if (locked)
            QVERIFY(r.timeAnswer(timeReply("G locked")));
        else
            r.timePoll.advance(ms(2001));
        QCOMPARE(r.draftsLate.size(), 1);
        r.draftsLate.first()(reply(200, acceptedBody(soloMiss("dd"))));
        QCOMPARE(saveAt(r) + triggersAt(r), kAlphaOn + expected + kRemoved);
        QCOMPARE(pushed(r), "");
        QSignalSpy told(&r.model, &RulesSetupModel::changed);
        if (locked)
            r.timePoll.advance(ms(1000));
        QVERIFY(r.timeAnswer(timeReply("G")));
        if (locked) {
            QCOMPARE(pushed(r), "");
            QCOMPARE(saveAt(r) + triggersAt(r), kAlphaOn + expected + kRemoved);
        } else {
            QVERIFY(told.size() > 0);
            QCOMPARE(saveAt(r) + triggersAt(r), kSoloDraft + kRemoved);
            QCOMPARE(r.drafts.size(), 1);
            QCOMPARE(judged(r, solo(), 0, onlyTier(), soloMiss("dd"), 2), kMiss);
        }
        QCOMPARE(sentBy(r), locked ? "0 1 0" : "0 2 0");
    }

    void RulesT15_changed_data() { RulesAM9_changed_data(); }
    void RulesT15_changed() {
        QFETCH(QString, notice);
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        QCOMPARE(cheerless(r), "");
        if (notice.isEmpty()) {
            QCOMPARE(judged(r, solo(), 0, onlyTier(), soloMiss("dd")), kMiss);
            r.poll.advance(ms(1000));
        } else {
            QCOMPARE(cheerlessSaved(r).size(), 32);
            QVERIFY(r.saveAnswer(saveReply(QTest::currentDataTag())));
        }
        QVERIFY(r.rulesAnswer(rulesPair()));
        QCOMPARE(saveAt(r) + triggersAt(r),
                 kPairOn + " frozen / 100 / rules.draft_stale /  // " + notice + kRemoved);
        QCOMPARE(pushed(r), "");
        QCOMPARE(sentBy(r), notice.isEmpty() ? "0 1 0" : "0 1 1");
    }

    void RulesT16_unsure() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto lost = [&r](const HttpReply &next) {
            const auto offer = std::exchange(r.server.replies, {});
            const bool answered = r.saveAnswer(TransportFailure{});
            r.server.replies = offer;
            r.reconnect.advance(ms(2000));
            return answered && r.timeAnswer(timeReply("G")) && r.rulesAnswer(next);
        };
        QCOMPARE(cheerless(r), "");
        const auto id = cheerlessSaved(r);
        QCOMPARE(id.size(), 32);
        QVERIFY(lost(solo()));
        QCOMPARE(saveAt(r) + triggersAt(r), kSoloDraft + "time.unsure" + kRemoved);
        QCOMPARE(sentBy(r), "0 1 1");
        QCOMPARE(judged(r, solo(), 0, onlyTier(), soloMiss("dd"), 2), kMiss);
        QCOMPARE(savedOf(r, orderOf(solo(), "replace", 0, onlyTier()), 2), id);
        const auto text = ruleIn(r.drafts[0]);
        QVERIFY(text.contains(R"("fixed":"60000")") && text == ruleIn(r.drafts[1]));
        QVERIFY(text == ruleIn(r.saves[0]) && text == ruleIn(r.saves[1]));
        QVERIFY(lost(savedTriggers(solo(), "dd", {tierOf("subscription")})));
        QCOMPARE(saveAt(r) + triggersAt(r),
                 kAlphaOn + " frozen / 100 /  /  // rules.in_force" + kRemoved);
        QCOMPARE(pushed(r), "");
        QCOMPARE(sentBy(r), "0 2 2");
    }

    void RulesT17_large() {
        LanguageModel language("en_US", std::nullopt);
        DraftRig r;
        const auto rules =
            rulesWithMembers(solo(), "7335", {{0, "description", QString(2400, '"')}});
        QVERIFY(rules.body.size() < 65536 && 4 * 2400 > 4096);
        QCOMPARE(first(r, rules, kTriggers), "");
        r.model.appendTrigger("cheer");
        r.model.edit("100");
        r.model.submit();
        r.model.save();
        QCOMPARE(saveAt(r), kAlphaOn + " / 100 / time.large /  // ");
        QCOMPARE(triggersAt(r), kAppended);
        QCOMPARE(sentBy(r), "0 0 0");
    }

    // #1911: one condition of a rule added or changed, tried and saved. Rows FC1-FC18 are the
    // brief's table: B is Bits at least 100 and D Bits at most 500.
    void RulesFC1_first() {
        EnglishRig r;
        const auto rules = soloWith({trigger("cheer")});
        QCOMPARE(first(r, rules, kConditions), "");
        QCOMPARE(conditionsAt(r), "rules.common + | rules.cheer + / open");
        r.model.startCondition(0, -1, kAdd);
        QCOMPARE(formAt(r), kAdd + " 1:1 / " + kCheerFields + " /  /  / waiting");
        r.model.editCondition("field", "bits");
        r.model.editCondition("comparison", "at_least");
        r.model.editCondition("value", "100");
        QCOMPARE(formAt(r), kAdd + " 1:1" + kBitsForm + ordersOf("at_least") + " / 100 / done");
        QCOMPARE(conditionsAt(r),
                 "rules.common | rules.cheer (1 guided.bits rules.at_least 100) / closed");
        QCOMPARE(carried(r, rules, {bigCheer()}, soloHit("e1")), kHit + kSoloKept + kCheerWhen);
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // The second condition puts both under "All", which is there to see before the trial.
    void RulesFC2_second() {
        EnglishRig r;
        QCOMPARE(first(r, solo(), kConditions), "");
        QCOMPARE(conditionsAt(r), kSoloTrees + " / open");
        entered(r, 1, 0, kAdd, "bits", "at_most", "500");
        QCOMPARE(formAt(r), kRangeForm);
        QCOMPARE(conditionsAt(r), kRangeTrees);
        QCOMPARE(sentBy(r), "0 0 0");
        QCOMPARE(carried(r, solo(), cheerWith(rangeOf()), soloHit("e2")),
                 kHit + kSoloKept + kSoloWhen + " | " + kRangeWhen);
    }

    // What is as it was cannot be tried. 100 Bits are fewer than 101.
    void RulesFC3_change() {
        EnglishRig r;
        QCOMPARE(first(r, solo(), kConditions), "");
        r.model.edit("100");
        r.model.startCondition(1, 0, kChange);
        const auto form = kChange + " 2:1" + kBitsForm + ordersOf("at_least");
        QCOMPARE(formAt(r), form + " / 100 / waiting");
        r.model.submit();
        r.model.save();
        QCOMPARE(sentBy(r), "0 0 0");
        r.model.editCondition("value", "101");
        QCOMPARE(formAt(r), form + " / 101 / done");
        QCOMPARE(carried(r, solo(), cheerWith({bitsOf("at_least", "101")}), soloMiss("e3")),
                 kMiss + kSoloKept + kSoloWhen + " | * Cheer | Bits at least 101");
    }

    void RulesFC4_gifts_data() {
        QTest::addColumn<QString>("op");
        QTest::addColumn<QString>("value");
        QTest::addColumn<QString>("when");
        QTest::newRow("least") << "greater" << "0" << "greater than 0";
        QTest::newRow("most") << "at_most" << "18446744073709551615"
                              << "at most 18446744073709551615";
    }
    void RulesFC4_gifts() {
        QFETCH(QString, op);
        QFETCH(QString, value);
        QFETCH(QString, when);
        EnglishRig r;
        const auto rules = soloWith({trigger("gift_bundle")});
        QCOMPARE(first(r, rules, kConditions), "");
        entered(r, 0, -1, kAdd, "gift_count", op, value);
        QCOMPARE(formAt(r), kAdd + " 1:1 / " + marked(kGiftFields, "rules.gift_count") + " / " +
                                ordersOf(op) + " / " + value + " / done");
        QCOMPARE(carried(r, rules,
                         {trigger("gift_bundle", {leaf("count", "gift_count", op, value)})},
                         soloMiss("e4")),
                 kMiss + kSoloKept + "* Gift bundle | Gifts " + when);
    }

    // Only a confirmed payment that came without a pause reaches a rule. So a payment offers
    // neither its status nor Paused, only the name, the arrival and, not for all events, the
    // amount.
    void RulesFC5_payment() {
        EnglishRig r;
        const auto paid = trigger("payment_received", {state("payment_evidence", "confirmed")});
        QCOMPARE(first(r, soloWith({paid}), kConditions), "");
        const QString line = " | rules.payment_received (1 rules.payment_evidence rules.equal "
                             "rules.confirmed",
                      open = "rules.common +" + line + " + !) / open";
        const auto now = [&r] { return conditionsAt(r) + formAt(r); };
        for (const QString place : {" 0:1", " 1:1.2", ""}) { // the last to change it
            const bool add = !place.isEmpty();
            const int at = place == u" 0:1" ? -1 : 0;
            const QString expected = add ? "rules.common" + line + ") / closed" + kAdd + place +
                                               " / " + (at < 0 ? kPaidFields : kPaymentFields) +
                                               " /  /  / waiting"
                                         : open + "an empty form";
            QCOMPARE(conditionsAt(r), open);
            for (const QString field : {"payment_evidence", "paused", "bits"})
                for (const auto &[entry, value] : {std::pair<QString, QString>{"field", field},
                                                   {"comparison", add ? "equal" : "not_equal"},
                                                   {"value", add ? "false" : "unconfirmed"}}) {
                    r.model.startCondition(at, at, add ? kAdd : kChange);
                    QCOMPARE(now(), expected);
                    r.model.editCondition(entry, value);
                    QCOMPARE(now(), expected);
                }
            QCOMPARE(unsent(r), kUnsent);
            QCOMPARE(now(), expected);
            r.model.discard();
            QCOMPARE(begun(r, kConditions), "");
        }
    }

    // Another field takes nothing along, also on the way back.
    void RulesFC6_field() {
        EnglishRig r;
        QCOMPARE(first(r, solo(), kConditions), "");
        r.model.edit("100");
        r.model.startCondition(1, 0, kChange);
        const auto paused = " / " + marked(kCheerFields, kPaused) + " / ";
        const auto empty =
            kChange + " 2:1" + paused + ordersOf("", 2) + " / provider.yes, provider.no / waiting";
        const QList<std::pair<QString, QString>> switches{
            {"paused", empty},
            {"bits", kChange + " 2:1" + kBitsForm + ordersOf("") + " /  / waiting"},
            {"paused", empty}};
        for (const auto &[field, form] : switches) {
            r.model.editCondition("field", field);
            QCOMPARE(formAt(r), form);
            r.model.submit();
        }
        r.model.editCondition("comparison", "equal");
        r.model.submit();
        QCOMPARE(sentBy(r) + saveAt(r), "0 0 0" + kSoloDraft);
        r.model.editCondition("value", "false");
        QCOMPARE(formAt(r), kChange + " 2:1" + paused + ordersOf("equal", 2) +
                                " / provider.yes, [provider.no] / done");
        const auto unknown =
            tried("e6", "100", "missing_fact", {}, '[' + decided("61", "condition_unknown") + ']');
        QCOMPARE(carried(r, solo(), cheerWith({leaf("flag", "paused", "equal", false)}), unknown),
                 "100 / guided.missing_fact / 1. Alpha: Missing information" + kToSave + kSoloKept +
                     kSoloWhen + " | * Cheer | Paused equal to No");
    }

    void RulesFC7_wrong_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("blank") << "";
        QTest::newRow("leading zero") << "01";
        QTest::newRow("sign") << "-1";
        QTest::newRow("decimal point") << "1.5";
        QTest::newRow("one too many") << "18446744073709551616";
    }
    void RulesFC7_wrong() {
        QFETCH(QString, text);
        EnglishRig r;
        QCOMPARE(first(r, solo(), kConditions), "");
        r.model.startCondition(1, 0, kChange);
        r.model.editCondition("value", text);
        r.model.edit("100");
        r.model.submit();
        r.model.save();
        QCOMPARE(formAt(r), kChange + " 2:1" + kBitsForm + ordersOf("at_least") + " / " + text +
                                (text.isEmpty() ? "" : " ! rules.bad_count") + " / waiting");
        QCOMPARE(saveAt(r), kSoloDraft);
        QCOMPARE(sentBy(r), "0 0 0");
    }

    // A trigger offers the fields that its events have. For all events only what every kind of
    // trigger has is offered, whichever ones the rule has. One of them must be able to arrive.
    void RulesFC8_choices() {
        LanguageModel language("en_US", std::nullopt);
        const auto common = [](const QJsonArray &triggers) {
            DraftRig r;
            const auto why = first(r, soloWith(triggers), kConditions);
            r.model.startCondition(-1, -1, kAdd);
            const auto form = formAt(r), offer = form.section(" / ", 1, 1);
            for (const auto &field : {"bits", "gift_count"})
                entered(r, -1, -1, kAdd, field, "at_least", "100");
            r.model.edit("100");
            r.model.submit();
            const auto now = formAt(r) + " / " + sentBy(r);
            return why + (now == form + " / 0 0 0" ? offer : offer + " then " + now);
        };
        DraftRig r;
        auto kinds = allKinds();
        kinds[2] = trigger("cheer", group("all", {bitsOf("at_least", "100")}));
        QCOMPARE(first(r, soloWith(kinds), kConditions), "");
        const auto open = conditionsAt(r);
        QVERIFY(open.contains(" | rules.cheer (1 rules.all +) (1.1 guided.bits rules.at_least 100 "
                              "*) | rules.payment_received + | "));
        QStringList offers;
        for (int tree = -1; tree < kinds.size(); ++tree) {
            r.model.startCondition(tree, tree == 2 ? 0 : -1, kAdd);
            const auto form = formAt(r);
            offers << (form.startsWith(kAdd) ? form.section(" / ", 1, 1) : QString());
            if (tree != 2) { // every other one has no Bits
                r.model.editCondition("field", "bits");
                QCOMPARE(formAt(r), form);
            }
            r.model.discard();
            QCOMPARE(begun(r, kConditions), "");
        }
        QStringList expected{kCommonFields, kSubscriptionFields, kGiftFields, kCheerFields,
                             kPaymentFields};
        expected.resize(16); // all kinds that do not arrive offer nothing
        QCOMPARE(offers, expected);
        const auto cheer = trigger("cheer"), gifts = trigger("gift_bundle");
        const QStringList alike{common({cheer}), common({cheer, cheer}), common({gifts}),
                                common({gifts, gifts})};
        QCOMPARE(alike.join(" | "), QStringList(4, kCommonFields).join(" | "));
        QCOMPARE(common(cheerWith({bitsOf("at_least", "100")})), kCommonFields);

        const QList<std::tuple<int, int, QString>> impossible{
            {-2, -1, kAdd},  {15, -1, kAdd},    {-1, 0, kAdd},         {0, 0, kAdd},
            {2, -1, kAdd},   {2, 1, kAdd},      {2, 2, kAdd},          {2, 0, kChange},
            {2, 2, kChange}, {-1, -1, kChange}, {2, 1, "rules.remove"}};
        for (const auto &[tree, node, what] : impossible)
            entered(r, tree, node, what, "bits", "equal", "1");
        QCOMPARE(conditionsAt(r), open);

        r.model.startCondition(2, 1, kChange);
        const auto form = kChange + " 3:1.1";
        for (const QString op : {"equal", "not_equal", "less", "at_most", "greater", "at_least"}) {
            r.model.editCondition("comparison", op);
            QCOMPARE(formAt(r), form + kBitsForm + ordersOf(op) + " / 100 / " +
                                    (op == u"at_least" ? "waiting" : "done"));
        }
        for (const auto &field : {"gift_count", "chat_vip", "timer_lifecycle", "timer_transition",
                                  "payment_evidence", "source_utc_ms", "future", ""}) {
            r.model.editCondition("field", field);
            QCOMPARE(formAt(r), form + kBitsForm + ordersOf("at_least") + " / 100 / waiting");
        }
        r.model.editCondition("field", "paused");
        for (const QString op : {"equal", "not_equal"}) {
            r.model.editCondition("comparison", op);
            for (const QString value : {"true", "false"}) {
                r.model.editCondition("value", value);
                r.model.editCondition("comparison", "less");
                r.model.editCondition("value", "yes");
                QCOMPARE(formAt(r), form + " / " + marked(kCheerFields, kPaused) + " / " +
                                        ordersOf(op, 2) +
                                        (value == u"true" ? " / [provider.yes], provider.no"
                                                          : " / provider.yes, [provider.no]") +
                                        " / done");
            }
        }
        const auto chosen = conditionsAt(r) + formAt(r);
        QVERIFY(chosen.contains(" / closed"));
        r.model.startCondition(0, -1, kAdd);
        r.model.startCondition(2, 0, kAdd);
        r.model.beginChange(kTriggers);
        r.model.appendTrigger("cheer");
        r.model.removeTrigger(0);
        r.model.chooseAction(false);
        r.model.editText(0, "x");
        r.model.editPriority("7");
        QCOMPARE(conditionsAt(r) + formAt(r), chosen);
        r.model.discard();
        r.model.editAmounts();
        entered(r, 0, -1, kAdd, "paused", "equal", "true");
        QCOMPARE(listAt(r), kSoloOpen);
        QCOMPARE(sentBy(r), "0 0 0");
    }

    // Fourteen "not" above an "all" at level 15: its conditions are at the last level.
    void RulesFC9_deepest() {
        EnglishRig r;
        auto nodes = notChain(14, linked("all", {"15"}));
        nodes << bitsOf("at_least", "100");
        const auto rules = soloWith({trigger("cheer", nodes)});
        const auto path = " 1:1" + QString(".1").repeated(14);
        QCOMPARE(first(r, rules, kConditions), "");
        const auto open = conditionsAt(r);
        r.model.startCondition(0, 15, kAdd);
        QCOMPARE(conditionsAt(r), open);
        entered(r, 0, 14, kAdd, "bits", "at_most", "500");
        QVERIFY(formAt(r).startsWith(kAdd + path + ".2 / ") && formAt(r).endsWith(" / done"));
        auto more = nodes;
        more[14] = linked("all", {"15", "16"});
        more << bitsOf("at_most", "500");
        QCOMPARE(answered(r, rules, 0, triggered(rules, {trigger("cheer", more)}),
                          acceptedBody(soloHit("e9"))),
                 "");
        QCOMPARE(orderAt(r).section(" / ", 2), kHit);
        const auto accepted = conditionsAt(r) + formAt(r) + orderAt(r);
        r.model.startCondition(0, 16, kAdd);
        QCOMPARE(conditionsAt(r) + formAt(r) + orderAt(r), accepted);
        r.model.discard();
        QCOMPARE(begun(r, kConditions), "");
        QCOMPARE(conditionsAt(r), open);
        r.model.startCondition(0, 15, kChange);
        r.model.editCondition("value", "101");
        QVERIFY(formAt(r).startsWith(kChange + path + ".1 / "));
        more = nodes;
        more[15] = bitsOf("at_least", "101");
        QCOMPARE(answered(r, rules, 0, triggered(rules, {trigger("cheer", more)}),
                          acceptedBody(soloMiss("ea")), 2),
                 "");
        QCOMPARE(orderAt(r).section(" / ", 2), kMiss);
    }

    // Two rules, two triggers and 4092 exclusions are 4096 entries. The condition is one too many.
    void RulesFC10_full() {
        EnglishRig r;
        auto alpha = ruleWhen("61", "Alpha", {}, {trigger("cheer")});
        auto beta = ruleWhen("62", "Beta", {}, {trigger("cheer")});
        alpha["actions"] = beta["actions"] = QJsonArray();
        QJsonArray excluded;
        for (int i = 0; i < 4092; ++i)
            excluded << "62";
        alpha["excluded_rule_refs"] = excluded;
        const auto read = QJsonDocument::fromJson(rulesOf("eb", {alpha, beta}).body);
        const auto rules = reply(200, read.toJson(QJsonDocument::Compact));
        QVERIFY(rules.body.size() < 65536);
        QCOMPARE(first(r, rules, kConditions, 1), "");
        entered(r, 0, -1, kAdd, "bits", "at_least", "100");
        const auto form = formAt(r);
        QCOMPARE(form, kAdd + " 1:1" + kBitsForm + ordersOf("at_least") + " / 100 / done");
        beta["triggers"] = QJsonArray{bigCheer()};
        QCOMPARE(answered(r, rules, 1, beta, refusedBody("resource_limit", "rules.definitions")),
                 "");
        QCOMPARE(saveAt(r), "offered | Alpha | [Beta] / 2. Beta on / 100 /  / no selection / The "
                            "change exceeds a server limit. @-1.0 // ");
        QCOMPARE(formAt(r), form);
        QCOMPARE(sentBy(r), "0 1 0");
    }

    void RulesFC11_large() {
        EnglishRig r;
        const auto rules =
            rulesWithMembers(solo(), "7335", {{0, "description", QString(2400, '"')}});
        QVERIFY(rules.body.size() < 65536 && 4 * 2400 > 4096);
        QCOMPARE(first(r, rules, kConditions), "");
        r.model.startCondition(1, 0, kChange);
        r.model.editCondition("value", "101");
        r.model.edit("100");
        r.model.submit();
        r.model.save();
        QCOMPARE(saveAt(r), kAlphaOn + " / 100 / time.large /  // ");
        QCOMPARE(formAt(r), kChange + " 2:1" + kBitsForm + ordersOf("at_least") + " / 101 / done");
        QCOMPARE(sentBy(r), "0 0 0");
    }

    // Everything else of Alpha goes back as it came, also while another rule is read.
    void RulesFC12_browse() {
        EnglishRig r;
        const QJsonArray tree{linked("all", {"2", "1"}),
                              money("subscription_valuation", "at_least", "1.20e+03", "EUR"),
                              leaf("text", "subscription_tier", "equal", "1000")};
        const auto subscribed = trigger("subscription", tree);
        const auto rules = rulesWithTriggers(rulesPair(), "7336", {subscribed, bigCheer()});
        const QJsonArray triggers{subscribed, trigger("cheer", rangeOf())};
        QCOMPARE(first(r, rules, kConditions), "");
        entered(r, 1, 0, kAdd, "bits", "at_most", "500");
        r.model.select(1);
        const auto order = orderOf(rules, "replace", 0, triggered(rules, triggers));
        auto sent = order;
        sent["bits"] = "100";
        QCOMPARE(sendDraft(r), "");
        QCOMPARE(orderIn(r.drafts.last()), sent);
        const auto text = ruleIn(r.drafts.last());
        for (const char *part : {R"({"all":["2","1"]})", R"({"all":["1","2"]})", R"("1.20e+03")",
                                 R"("-0.40")", R"(<b>A</b>\ne)"})
            QVERIFY2(text.contains(part), part);
        QCOMPARE(probed(r), "");
        QVERIFY(r.draftAnswer(reply(200, acceptedBody(pairHit("ec")))));
        const QString beta = "offered | Alpha | [Beta] / ";
        QCOMPARE(saveAt(r), beta + "1. Alpha on / 100 /  / " + kPairHit + kToSave);
        QCOMPARE(savedOf(r, order).size(), 32);
        QCOMPARE(probed(r), "");
        QVERIFY(r.saveAnswer(reply(200, savedBody("ec"))) && r.rulesPending);
        QCOMPARE(saveAt(r), "offered | time.loading / saved / 100 /  /  // time.saved");
        QVERIFY(r.rulesAnswer(savedTriggers(rules, "ec", triggers)));
        QCOMPARE(saveAt(r), beta + "saved / 100 /  /  // time.saved");
        r.model.select(0);
        QCOMPARE(whenOf(r.model), "* Subscription | 1 All | 1.1 Subscription tier equal to [1000] "
                                  "| 1.2 Subscription value at least 1.20e+03 EUR | " +
                                      kRangeWhen);
        QCOMPARE(ranksOf(r), "20 1 [1] | 20 1 []");
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // The number is the one on the page, which need not be the place in the list.
    void RulesFC13_cited_data() {
        QTest::addColumn<QString>("cited");
        QTest::newRow("common_condition[0].flag.op") << "0 true 0 1 rules.comparison";
        QTest::newRow("triggers[1].condition[1].count.value") << "0 false 2 1.2 rules.value";
    }
    void RulesFC13_cited() {
        QFETCH(QString, cited);
        const QByteArray place = QTest::currentDataTag();
        const bool common = place.startsWith("common");
        EnglishRig r;
        auto tree = rangeOf();
        tree[0] = linked("all", {"2", "1"});
        const auto rules = common ? solo() : soloWith(cheerWith(tree));
        QCOMPARE(first(r, rules, kConditions), "");
        auto alpha = listOf(rules)[0].toObject();
        if (common) {
            entered(r, -1, -1, kAdd, "paused", "equal", "true");
            alpha["common_condition"] = QJsonArray{leaf("flag", "paused", "equal", true)};
        } else {
            r.model.startCondition(1, 1, kChange);
            r.model.editCondition("value", "101");
            tree[1] = bitsOf("at_least", "101");
            alpha["triggers"] = cheerWith(tree);
        }
        const auto proposed = conditionsAt(r) + formAt(r);
        QCOMPARE(answered(r, rules, 0, alpha,
                          refusedBody("invalid_value", "rules.definitions[0]." + place)),
                 "");
        QCOMPARE(citedAt(r), cited);
        QCOMPARE(saveAt(r), kAlphaOn + " / 100 /  / no selection / Invalid value. @0.0 // ");
        QCOMPARE(conditionsAt(r) + formAt(r), proposed);
        QCOMPARE(sentBy(r), "0 1 0");
    }

    // FC14 names a condition that is not there, FC15 a right that is missing.
    void RulesFC14_refused_data() {
        QTest::addColumn<bool>("saving");
        QTest::addColumn<QString>("expected");
        const QString place = "invalid_value rules.definitions[0].triggers[1].condition[3].count."
                              "value";
        QTest::addRow("FC14 try %s", qPrintable(place)) << false << "guided.trial_invalid /  // ";
        QTest::addRow("FC14 save %s", qPrintable(place)) << true << " /  // time.unsure";
        const QString right = " / no selection / %1 @0.1 // ";
        QTest::newRow("FC15 try author_use rules.definitions[0].actions[0].delta")
            << false << right.arg("You do not have the right to this credit.");
        QTest::newRow("FC15 save author_grant rules.definitions[0].actions[0].delta")
            << true << right.arg("You may use this credit yourself, but not put it into a rule.");
    }
    void RulesFC14_refused() {
        QFETCH(bool, saving);
        QFETCH(QString, expected);
        const auto why = QString(QTest::currentDataTag()).section(' ', 2);
        EnglishRig r;
        QCOMPARE(ranged(r), "");
        QCOMPARE(answered(r, solo(), 0, rangeRule(),
                          saving ? acceptedBody(soloHit("e2")) : draftReply(why).body),
                 "");
        if (saving) {
            QCOMPARE(orderAt(r).section(" / ", 2), kHit);
            QCOMPARE(savedOf(r, orderOf(solo(), "replace", 0, rangeRule())).size(), 32);
            QVERIFY(r.saveAnswer(saveReply(why)) && r.rulesPending && r.rulesAnswer(solo()));
        }
        QCOMPARE(saveAt(r), kAlphaOn + " / 100 / " + expected);
        QCOMPARE(conditionsAt(r) + formAt(r), kRangeTrees + kRangeForm);
        r.model.save();
        QCOMPARE(sentBy(r), saving ? "0 1 1" : "0 1 0");
    }

    void RulesFC16_start_data() { RulesAM8_start_data(); }
    void RulesFC16_start() {
        QFETCH(QString, expected);
        const bool locked = QTest::currentDataTag() == QByteArray("locked");
        EnglishRig r;
        QVERIFY(r.begin() == kRulesOpen && r.rulesAnswer(solo()) && r.timePending);
        QCOMPARE(begun(r, kConditions), "no draft");
        QVERIFY(r.model.draft().isEmpty() && r.timeAnswer(timeReply("G")));
        QCOMPARE(begun(r, kConditions), "");
        entered(r, 1, 0, kAdd, "bits", "at_most", "500");
        QCOMPARE(sendDraft(r), "");
        r.timePoll.advance(ms(1000));
        QVERIFY(r.timePending);
        if (locked)
            QVERIFY(r.timeAnswer(timeReply("G locked")));
        else
            r.timePoll.advance(ms(2001));
        QCOMPARE(r.draftsLate.size(), 1);
        r.draftsLate.first()(reply(200, acceptedBody(soloHit("e2"))));
        const auto stopped = kAlphaOn + expected + kRangeTrees + kRangeForm;
        QCOMPARE(saveAt(r) + conditionsAt(r) + formAt(r), stopped);
        QCOMPARE(probed(r), "");
        QSignalSpy told(&r.model, &RulesSetupModel::changed);
        if (locked)
            r.timePoll.advance(ms(1000));
        QVERIFY(r.timeAnswer(timeReply("G")));
        if (locked) {
            QCOMPARE(probed(r), "");
            QCOMPARE(saveAt(r) + conditionsAt(r) + formAt(r), stopped);
        } else {
            QVERIFY(told.size() > 0);
            QCOMPARE(saveAt(r) + conditionsAt(r) + formAt(r),
                     kSoloDraft + kRangeTrees + kRangeForm);
            QCOMPARE(r.drafts.size(), 1);
            QCOMPARE(answered(r, solo(), 0, rangeRule(), acceptedBody(soloHit("e2")), 2), "");
            QCOMPARE(orderAt(r).section(" / ", 2), kHit);
        }
        QCOMPARE(sentBy(r), locked ? "0 1 0" : "0 2 0");
    }

    void RulesFC17_changed_data() { RulesAM9_changed_data(); }
    void RulesFC17_changed() {
        QFETCH(QString, notice);
        EnglishRig r;
        QCOMPARE(ranged(r), "");
        QCOMPARE(answered(r, solo(), 0, rangeRule(), acceptedBody(soloHit("e2"))), "");
        QCOMPARE(orderAt(r).section(" / ", 2), kHit);
        if (notice.isEmpty()) {
            r.poll.advance(ms(1000));
        } else {
            QCOMPARE(savedOf(r, orderOf(solo(), "replace", 0, rangeRule())).size(), 32);
            QVERIFY(r.saveAnswer(saveReply(QTest::currentDataTag())));
        }
        QVERIFY(r.rulesAnswer(rulesPair()));
        QCOMPARE(saveAt(r) + conditionsAt(r) + formAt(r),
                 kPairOn + " frozen / 100 / rules.draft_stale /  // " + notice + kRangeTrees +
                     kRangeForm);
        QCOMPARE(probed(r), "");
        QCOMPARE(sentBy(r), notice.isEmpty() ? "0 1 0" : "0 1 1");
    }

    // A third condition of "at least one". An edit after the trial needs another trial.
    void RulesFC18_any() {
        EnglishRig r;
        const auto less = bitsOf("less", "90"), greater = bitsOf("greater", "200");
        const auto rules = soloWith(cheerWith({linked("any", {"2", "1"}), less, greater}));
        QCOMPARE(first(r, rules, kConditions), "");
        entered(r, 1, 0, kAdd, "bits", "at_least", "100");
        const auto form = kAdd + " 2:1.3" + kBitsForm + ordersOf("at_least");
        QCOMPARE(formAt(r), form + " / 100 / done");
        const auto alpha = triggered(rules, cheerWith({linked("any", {"2", "1", "3"}), less,
                                                       greater, bitsOf("at_least", "100")}));
        QCOMPARE(answered(r, rules, 0, alpha, acceptedBody(soloHit("ed"))), "");
        QCOMPARE(orderAt(r).section(" / ", 2), kHit);
        r.model.editCondition("value", "101");
        r.model.save();
        QCOMPARE(saveAt(r), kSoloDraft);
        QCOMPARE(formAt(r), form + " / 101 / done");
        QVERIFY(conditionsAt(r).endsWith(
            " | rules.cheer (1 rules.any) (1.1 guided.bits rules.greater 200) (1.2 guided.bits "
            "rules.less 90) (1.3 guided.bits rules.at_least 101) / closed"));
        QCOMPARE(sentBy(r), "0 1 0");
    }

    // #1912: one condition of a rule removed, tried and saved. Without its last condition the
    // trigger takes every cheer. Nothing changes a removal.
    void RulesFR1_last() {
        EnglishRig r;
        const auto rules = soloWith({bigCheer()});
        QCOMPARE(first(r, rules, kConditions), "");
        QCOMPARE(removableAt(r), "1:1");
        const auto open = conditionsAt(r);
        QCOMPARE(removal(r, -1, -1), "a form: no removed");
        QCOMPARE(conditionsAt(r), open);
        QCOMPARE(removal(r, 0, 1), "a form: no removed");
        QCOMPARE(conditionsAt(r), open);
        const auto removed = removal(r, 0, 0);
        QCOMPARE(removed, kRemove + " 1:1" + kAsked +
                              "1 guided.bits rules.at_least 100 - rules.common | rules.cheer / "
                              "closed");
        const auto held = r.model.draft();
        r.model.startCondition(0, -1, kAdd);
        QCOMPARE(r.model.draft(), held);
        for (const auto &step :
             QList<QStringList>{{"field", "bits"}, {"comparison", "at_least"}, {"value", "5"}}) {
            r.model.editCondition(step[0], step[1]);
            QCOMPARE(r.model.draft(), held);
        }
        QCOMPARE(removal(r, 0, 0), removed);
        QCOMPARE(carried(r, rules, {trigger("cheer")}, soloHit("f1")),
                 kHit + kSoloKept + "* Cheer");
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // "All" of one condition stays, and the link to that one follows it.
    void RulesFR2_range() {
        EnglishRig r;
        const auto rules = soloWith(cheerWith(rangeOf()));
        QCOMPARE(first(r, rules, kConditions), "");
        QCOMPARE(removableAt(r), "1:1 2:1.1 2:1.2");
        const auto open = conditionsAt(r);
        QCOMPARE(removal(r, 1, 0), "a form: no removed");
        QCOMPARE(conditionsAt(r), open);
        QCOMPARE(removal(r, 1, 1),
                 kRemove + " 2:1.1" + kAsked + "1.1 guided.bits rules.at_least 100 - " + kSoloLeft +
                     " (1 rules.all) (1.1 guided.bits rules.at_most 500) / closed");
        QCOMPARE(carried(r, rules, cheerWith({linked("all", {"1"}), bitsOf("at_most", "500")}),
                         soloHit("f2")),
                 kHit + kSoloKept + kSoloWhen + " | * Cheer | 1 All | 1.1 Bits at most 500");
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // An empty "not" goes too, but "at least one" still has a condition.
    void RulesFR3_not() {
        EnglishRig r;
        const auto least = bitsOf("at_least", "100");
        const auto rules =
            soloWith(cheerWith({linked("any", {"2", "1"}), least, QJsonObject{{"not", "3"}},
                                bitsOf("at_most", "500")}));
        QCOMPARE(first(r, rules, kConditions), "");
        QCOMPARE(removableAt(r), "1:1 2:1.1.1 2:1.2");
        QCOMPARE(removal(r, 1, 3),
                 kRemove + " 2:1.1.1" + kAsked +
                     "1.1 rules.not, 1.1.1 guided.bits rules.at_most 500 - " + kSoloLeft +
                     " (1 rules.any) (1.1 guided.bits rules.at_least 100) / closed");
        QCOMPARE(carried(r, rules, cheerWith({linked("any", {"1"}), least}), soloHit("f3")),
                 kHit + kSoloKept + kSoloWhen +
                     " | * Cheer | 1 At least one | 1.1 Bits at least "
                     "100");
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // The conditions behind it in the list move up, and with them every link, also where the walk
    // of the page takes them in another order than the list. No order changes. The cheer says
    // neither who sent it nor whether there was a pause.
    void RulesFR4_nested() {
        EnglishRig r;
        const auto rules = soloWith(cheerWith(nestedTree()));
        QCOMPARE(first(r, rules, kConditions), "");
        QCOMPARE(removableAt(r), "1:1 2:1.1.1.1 2:1.1.2 2:1.2");
        QCOMPARE(removal(r, 1, 3),
                 kRemove + " 2:1.1.2" + kAsked + "1.1.2 rules.provider rules.equal  - " +
                     kSoloLeft +
                     " (1 rules.all) (1.1 rules.any) (1.1.1 rules.not) (1.1.1.1 "
                     "rules.actor_not_equal rules.provider p rules.source_account a rules.actor_id "
                     "u) (1.2 timer.status.paused rules.equal provider.no) / closed");
        const auto left =
            cheerWith({linked("all", {"2", "1"}), leaf("flag", "paused", "equal", false),
                       linked("any", {"3"}), QJsonObject{{"not", "4"}}, person("not_equal", "u")});
        const auto unknown =
            tried("f4", "100", "missing_fact", {}, '[' + decided("61", "condition_unknown") + ']');
        QCOMPARE(carried(r, rules, left, unknown),
                 "100 / guided.missing_fact / 1. Alpha: Missing information" + kToSave + kSoloKept +
                     kSoloWhen +
                     " | * Cheer | 1 All | 1.1 At least one | 1.1.1 Not | 1.1.1.1 Not equal to "
                     "Provider [p] Source account [a] Person ID [u] | 1.2 Paused equal to No");
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // What can neither be added nor changed can be removed.
    void RulesFR5_readonly() {
        EnglishRig r;
        const auto rules = rulesWithMembers(
            solo(), "7336",
            {{0, "common_condition", QJsonArray{state("timer_lifecycle", "active")}}});
        const QString lone = "1 rules.timer_lifecycle rules.equal scene.timer.lifecycle.active";
        QCOMPARE(first(r, rules, kConditions), "");
        const auto open = conditionsAt(r);
        QVERIFY(open.startsWith("rules.common (" + lone + " + !) | "));
        QCOMPARE(removableAt(r), "0:1 1:1 2:1");
        r.model.startCondition(-1, 0, kChange);
        QCOMPARE(conditionsAt(r), open);
        r.model.startCondition(-1, 0, kAdd);
        r.model.editCondition("field", "timer_lifecycle");
        QCOMPARE(formAt(r), kAdd + " 0:1.2 / " + kCommonFields + " /  /  / waiting");
        r.model.edit("100");
        r.model.submit();
        QCOMPARE(sentBy(r) + saveAt(r), "0 0 0" + kSoloDraft);
        r.model.discard();
        QCOMPARE(begun(r, kConditions), "");
        QCOMPARE(removal(r, -1, 0), kRemove + " 0:1" + kAsked + lone + " - " + kSoloLeft +
                                        " (1 guided.bits rules.at_least 100) / closed");
        const auto alpha = ruleWith(rules, 0, {{0, "common_condition", QJsonArray()}});
        QCOMPARE(answered(r, rules, 0, alpha, acceptedBody(soloHit("f5"))), "");
        QCOMPARE(orderAt(r).section(" / ", 2), kHit);
        const auto saved = kept(r, rules, 0, alpha, "f5");
        QCOMPARE(" / " + saved + " / " + whenOf(r.model),
                 kSoloKept + kSoloWhen + " | " + kCheerWhen);
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // #1955: one condition with a name, a person, a tier or a type of a subscription, tried and
    // saved.
    void RulesFT1_saved_data() {
        QTest::addColumn<QString>("tag");
        for (const auto *tag : {"FT1 change", "FT1 gifts", "FT2 new", "FT2 resub", "FT5 tip",
                                "FT5 empty", "FT6 add", "FT6 change"})
            QTest::newRow(tag) << QString(tag);
    }
    void RulesFT1_saved() {
        QFETCH(QString, tag);
        struct Row {
            QJsonArray triggers; // or Solo
            QString fields, had; // what can be compared, and how it was
            QJsonObject leaf;
            // The form once the field is chosen, the entries of which only the last completes it,
            // the form and the conditions then, what the trial says, and what is in force.
            QString open, steps, done, shown, said, when;
        };
        const QString tier = "subscription_tier", type = "subscription_classification";
        const QString wait = " / waiting", done = " / done", name = "actor_display_name";
        QMap<QString, Row> rows;
        rows["FT1 change"] =
            Row({}, kSubscriptionFields, "equal", textOf(tier, "equal", "2000"),
                marked(kTiers, "rules.tier_1") + wait + " / ", "value=2000",
                marked(kTiers, "rules.tier_2") + done + " / ",
                QString(kSoloClosed).replace("1000", "2000"), kHit,
                "* Subscription | Subscription tier equal to [2000] | " + kCheerWhen);
        rows["FT1 gifts"] =
            Row({trigger("gift_bundle")}, kGiftFields, "", textOf(tier, "not_equal", "3000"),
                kTiers + wait + " / ", "comparison=not_equal\tvalue=3000",
                marked(kTiers, "rules.tier_3") + done + " / ", kTierField + " rules.not_equal 3000",
                kMiss, "* Gift bundle | Subscription tier not equal to [3000]");
        rows["FT2 new"] =
            Row({trigger("subscription")}, kSubscriptionFields, "", textOf(type, "equal", "new"),
                kTypes + wait + " / ", "comparison=equal\tvalue=new",
                marked(kTypes, "rules.new_subscription") + done + " / ",
                kTypeField + " rules.equal new", kMiss,
                "* Subscription | Subscription type equal to [new]");
        rows["FT2 resub"] = Row(
            {trigger("subscription")}, kSubscriptionFields, "", textOf(type, "not_equal", "resub"),
            kTypes + wait + " / ", "comparison=not_equal\tvalue=resub",
            marked(kTypes, "rules.resub") + done + " / ", kTypeField + " rules.not_equal resub",
            kMiss, "* Subscription | Subscription type not equal to [resub]");
        rows["FT5 tip"] =
            Row({trigger("payment_received")}, kPaymentFields, "", textOf(name, "equal", ownText()),
                wait + nameWith(""), "comparison=equal\tvalue=" + ownText(),
                done + nameWith(ownText()), kNamed + " rules.equal " + ownText(), kMiss,
                "* Payment received | Display name equal to [" + ownText() + ']');
        rows["FT5 empty"] = Row(
            {trigger("cheer", {textOf(name, "equal", ownText())})}, kCheerFields, "equal",
            textOf(name, "not_equal", ""), wait + nameWith(ownText()),
            "value=\tcomparison=not_equal\tempty=true", done + nameWith("", "on"),
            kNamed + " rules.not_equal ", kUnknownFact, "* Cheer | Display name not equal to []");
        rows["FT6 add"] =
            Row({}, kCommonFields, "", senderOf("equal", "7"), wait + personWith("", ""),
                "source_account=42\tactor_id=7\tcomparison=equal", done + personWith("42", "7"),
                kPersonTrees, kUnknownFact,
                "Equal to Provider [twitch] Source account [42] Person ID [7] | " + kSoloWhen +
                    " | " + kCheerWhen);
        rows["FT6 change"] = Row(
            {trigger("cheer", {senderOf("not_equal", "7")})}, kCheerFields, "not_equal",
            senderOf("not_equal", "8"), wait + personWith("42", "7"), "actor_id=8",
            done + personWith("42", "8"), "rules.actor_not_equal" + kPersonLine + '8', kUnknownFact,
            "* Cheer | Not equal to Provider [twitch] Source account [42] Person ID [8]");
        const auto row = rows[tag];
        const bool person = row.leaf.contains("actor"), add = row.had.isEmpty();
        const int tree = row.shown == kPersonTrees ? -1 : 0;
        const auto part = row.leaf[person ? "actor" : "text"];
        const auto field = person ? QString("actor") : part["field"].toString();
        const auto form = [&](const QString &op, const QString &rest) {
            return formWith((add ? kAdd : kChange) + (tree < 0 ? " 0:1" : " 1:1"), row.fields,
                            person ? kActor : "rules." + field, op) +
                   rest;
        };
        EnglishRig r;
        const auto rules = row.triggers.isEmpty() ? solo() : soloWith(row.triggers);
        QCOMPARE(first(r, rules, kConditions), "");
        r.model.startCondition(tree, add ? -1 : 0, add ? kAdd : kChange);
        r.model.editCondition("field", field);
        QCOMPARE(textsAt(r), form(row.had, row.open));
        QString choices;
        for (const QString in : {"de", "en"}) {
            r.language.setLanguage(in);
            for (const auto &one :
                 r.model.draft()["conditions"].toMap()["form"].toMap()["values"].toList())
                choices += qtTrId(one.toMap()["nameId"].toByteArray().constData()) + '.';
        }
        QCOMPARE(choices, field == tier   ? "Stufe 1 (1000).Stufe 2 (2000).Stufe 3 (3000)."
                                            "Tier 1 (1000).Tier 2 (2000).Tier 3 (3000)."
                          : field == type ? "Neues Abonnement.Im Chat geteilte Verlängerung."
                                            "New subscription.Renewal shared in chat."
                                          : "");
        for (const auto &step : row.steps.split('\t')) {
            const auto before = textsAt(r);
            QCOMPARE(unsentWith(r, textsAt), before + kUnsent);
            r.model.editCondition(step.section('=', 0, 0), step.section('=', 1));
        }
        QCOMPARE(textsAt(r), form(part["op"].toString(), row.done));
        auto alpha = listOf(rules)[0].toObject();
        auto triggers = alpha["triggers"].toArray();
        const auto kind = triggers[0].toObject()["kind"].toString();
        const auto nameId = kind == u"subscription" ? kS : "rules." + kind;
        QCOMPARE(conditionsAt(r), row.triggers.isEmpty() ? row.shown
                                                         : "rules.common | " + nameId + " (1 " +
                                                               row.shown + ") / closed");
        if (tree < 0)
            alpha["common_condition"] = QJsonArray{row.leaf};
        else
            triggers[0] = trigger(kind, {row.leaf});
        alpha["triggers"] = triggers;
        const auto trial = row.said == kHit    ? soloHit("a1")
                           : row.said == kMiss ? soloMiss("a1")
                                               : soloUnknown("a1");
        QCOMPARE(answered(r, rules, 0, alpha, acceptedBody(trial)), "");
        auto said = orderAt(r).section(" / ", 2); // before it is saved
        said += " / " + kept(r, rules, 0, alpha, "a1");
        QCOMPARE(said + " / " + whenOf(r.model), row.said + kSoloKept + row.when);
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // 2048 times "é" are the 4096 bytes that a text can have, but the request is then too large.
    void RulesFT7_limits_data() {
        QTest::addColumn<QString>("part");
        for (const auto *part : {"value", "source_account", "actor_id"})
            QTest::newRow(part) << QString(part);
    }
    void RulesFT7_limits() {
        QFETCH(QString, part);
        const QString most(2048, QChar(0xE9));
        const bool name = part == u"value", account = part == u"source_account";
        EnglishRig r;
        QCOMPARE(first(r, soloWith({trigger("cheer")}), kConditions), "");
        entered(r, 0, -1, kAdd, name ? "actor_display_name" : "actor", "", "");
        r.model.editCondition(account ? "actor_id" : "source_account", "7");
        // With this input, whether it can be tried, and what is wrong with it.
        const auto form = [&](const QString &op, const QString &text, const QString &problem = "") {
            return formWith(kAdd + " 1:1", kCheerFields, name ? kNamed : kActor, op) +
                   (problem == u"done" ? " / done" : " / waiting") +
                   (name      ? nameWith("#")
                    : account ? personWith("#", "7")
                              : personWith("7", "#"))
                       .replace("#]", text + ']' + (problem == u"done" ? "" : problem));
        };
        QCOMPARE(unsentWith(r, textsAt), form("", "") + kUnsent);
        r.model.editCondition("comparison", "equal");
        QCOMPARE(unsentWith(r, textsAt), form("equal", "") + kUnsent);
        for (const auto &[text, problem] : {std::pair<QString, QString>{"x", "done"},
                                            {"", name ? "" : "rules.invalid_value"},
                                            {QChar(0xD800), "rules.invalid_value"},
                                            {most, "done"},
                                            {most + 'x', "rules.resource_limit"}}) {
            r.model.editCondition(part, text);
            QCOMPARE(saveAt(r), kSoloDraft); // nothing is left of a trial
            QVERIFY2(textsAt(r) == form("equal", text, problem),
                     "the input, and what is wrong with it");
            if (text != u"x") {
                QCOMPARE(unsent(r),
                         text == most ? kAlphaOn + " / 100 / time.large /  // 0 0 0" : kUnsent);
                QVERIFY2(textsAt(r) == form("equal", text, problem), "the input stays");
            }
        }
    }

    // Another field takes nothing along but the service of a person, also on the way back.
    void RulesFT8_switch() {
        EnglishRig r;
        QCOMPARE(first(r, solo(), kConditions), "");
        r.model.startCondition(1, 0, kChange);
        const auto blank = [](const QString &name, const QString &rest) {
            return formWith(kChange + " 2:1", kCheerFields, name, "") + rest + kUnsent;
        };
        const auto person = blank(kActor, " / waiting" + personWith("", ""));
        r.model.editCondition("field", "actor");
        QCOMPARE(unsentWith(r, textsAt), person);
        r.model.editCondition("source_account", "42");
        r.model.editCondition("actor_id", "7");
        r.model.editCondition("comparison", "equal");
        QVERIFY(textsAt(r).endsWith(" / done" + personWith("42", "7")));
        r.model.editCondition("field", "actor_display_name");
        QCOMPARE(unsentWith(r, textsAt), blank(kNamed, " / waiting" + nameWith("")));
        r.model.editCondition("field", "actor");
        QCOMPARE(unsentWith(r, textsAt), person);
        r.model.editCondition("field", "bits");
        const auto bits = kChange + " 2:1" + kBitsForm;
        QCOMPARE(unsentWith(r, formAt), bits + ordersOf("") + " /  / waiting" + kUnsent);
        r.model.editCondition("comparison", "at_least");
        r.model.editCondition("value", "100");
        QCOMPARE(unsentWith(r, formAt), bits + ordersOf("at_least") + " / 100 / waiting" + kUnsent);
    }

    // The fields of every place, that for all events first. Whatever else is refused at once.
    void RulesFT9_offers() {
        LanguageModel language("en_US", std::nullopt);
        // What is taken at each place, which is what the form shows.
        const auto offers = [](const QJsonArray &triggers) {
            DraftRig r;
            QStringList said{first(r, soloWith(triggers), kConditions)};
            const auto now = [&r] { return conditionsAt(r) + formAt(r) + sentBy(r); };
            for (int tree = -1; tree < triggers.size(); ++tree) {
                const bool bare = tree < 0 || triggers[tree]["condition"].toArray().isEmpty();
                QStringList taken, shown;
                for (const QString field :
                     {"bits", "gift_count", "paused", "actor_display_name", "actor",
                      "subscription_tier", "subscription_classification", "arrival_utc_ms",
                      "source_amount", "provider", "source_account", "connection_ref",
                      "payment_evidence", "source_utc_ms", "chat_vip", "future"}) {
                    r.model.startCondition(tree, bare ? -1 : 0, kAdd);
                    const auto form = r.model.draft()["conditions"].toMap()["form"].toMap();
                    shown = form.isEmpty() ? QStringList{"none"} : QStringList();
                    for (const auto &one : form["fields"].toList())
                        shown << one.toMap()["word"].toString();
                    const auto open = now();
                    r.model.editCondition("field", field);
                    if (now() != open)
                        taken << field;
                    r.model.discard();
                    said.first() += begun(r, kConditions);
                }
                if (taken.isEmpty())
                    taken << "none";
                said << (taken == shown ? taken.join(' ') : "shown: " + shown.join(' '));
            }
            return said.join(" | ");
        };
        const QString shared = " paused actor_display_name actor", arrival = " arrival_utc_ms",
                      all = " |" + shared + arrival, cheer = " | bits" + shared + arrival,
                      paid = " | actor_display_name" + arrival, tip = paid + " source_amount",
                      gifts = " | gift_count" + shared + " subscription_tier" + arrival,
                      subscribed = " |" + shared +
                                   " subscription_tier subscription_classification" + arrival;
        QCOMPARE(offers(allKinds()),
                 all + subscribed + gifts + cheer + tip + QString(" | none").repeated(11));
        QCOMPARE(offers({trigger("cheer"), trigger("payment_received")}), all + cheer + tip);
        QCOMPARE(offers(cheerWith({bitsOf("at_least", "100")})), all + subscribed + cheer);
        QCOMPARE(offers({trigger("cheer"), trigger("cheer")}), all + cheer + cheer);
        QCOMPARE(offers({trigger("payment_received")}), paid + tip);
        QCOMPARE(offers({trigger("schedule")}), " | none | none");

        // Saved conditions with the three that are not offered can only be read.
        DraftRig old;
        const auto three =
            group("all", {textOf("provider", "equal", "p"), textOf("source_account", "equal", "a"),
                          textOf("connection_ref", "equal", "c")});
        QCOMPARE(first(old, soloWith({trigger("cheer", three)}), kConditions), "");
        const QString shown = "rules.common + | rules.cheer (1 rules.all +) (1.1 rules.provider "
                              "rules.equal p !) (1.2 rules.source_account "
                              "rules.equal a !) (1.3 provider.connection rules.equal c !) / open";
        for (int node = 0; node <= 3; ++node) {
            old.model.startCondition(0, node, kChange);
            QCOMPARE(conditionsAt(old) + formAt(old), shown + "an empty form");
        }

        // What is no choice of the field, or no entry of it, is refused. Another comparison keeps
        // the rest.
        for (const auto &[field, entry, value, wrong] :
             {std::tuple<QString, QString, QString, QString>{"subscription_tier", "value", "3000",
                                                             "4000"},
              {"subscription_classification", "value", "resub", "gift"},
              {"actor_display_name", "value", "x", "x"},
              {"actor", "actor_id", "7", "x"}}) {
            DraftRig r;
            QCOMPARE(first(r, solo(), kConditions), "");
            entered(r, 0, 0, kAdd, field, "", "");
            r.model.editCondition("source_account", "42");
            r.model.editCondition(entry, value);
            const auto now = [&r] { return conditionsAt(r) + textsAt(r) + sentBy(r); };
            for (const QString op : {"equal", "not_equal"}) {
                r.model.editCondition("comparison", op);
                const auto done = now();
                QVERIFY(done.contains(ordersOf(op, 2)) && done.contains(" / done") &&
                        done.contains(value + ") | rules.cheer"));
                for (const auto &[other, text] :
                     {std::pair<QString, QString>{"comparison", "less"},
                      {"comparison", ""},
                      {"value", wrong},
                      {"provider", "p"},
                      {field == u"actor" ? "empty" : "actor_id", "true"},
                      {"future", "x"}}) {
                    r.model.editCondition(other, text);
                    QCOMPARE(now(), done);
                }
            }
        }
    }

    // A tier that is no choice stays with another comparison, and so does everything else of Alpha.
    // It is the only choice that has no name of the catalog.
    void RulesFT10_legacy() {
        EnglishRig r;
        const auto triggers = [](const QString &op) {
            return QJsonArray{trigger("subscription", {linked("all", {"2", "1"}),
                                                       money("subscription_valuation", "at_least",
                                                             "1.20e+03", "EUR"),
                                                       textOf("subscription_tier", op, "old")}),
                              bigCheer()};
        };
        const auto rules = rulesWithTriggers(rulesPair(), "7336", triggers("equal"));
        QCOMPARE(first(r, rules, kConditions), "");
        r.model.startCondition(0, 2, kChange);
        const auto form = [](const QString &op) {
            return formWith(kChange + " 1:1.1", kSubscriptionFields, kTierField, op) + kTiers +
                   ", [literal old]";
        };
        QCOMPARE(formAt(r), form("equal") + " / waiting");
        r.model.editCondition("comparison", "not_equal");
        QCOMPARE(formAt(r), form("not_equal") + " / done");
        r.model.select(1);
        auto order = orderOf(rules, "replace", 0, triggered(rules, triggers("not_equal")));
        QCOMPARE(sendDraft(r), "");
        QCOMPARE(probed(r), "");
        QVERIFY(ruleIn(r.drafts.last()).contains(R"({"all":["2","1"]})") &&
                ruleIn(r.drafts.last()).contains(R"("1.20e+03")"));
        QVERIFY(r.draftAnswer(reply(200, acceptedBody(pairHit("aa")))));
        const QString beta = "offered | Alpha | [Beta] / ";
        QCOMPARE(saveAt(r), beta + "1. Alpha on / 100 /  / " + kPairHit + kToSave);
        QCOMPARE(savedOf(r, order).size(), 32);
        order["bits"] = "100";
        QVERIFY(orderIn(r.drafts.last()) == order);
        QCOMPARE(probed(r), "");
        QVERIFY(r.saveAnswer(reply(200, savedBody("aa"))) && r.rulesPending &&
                r.rulesAnswer(savedTriggers(rules, "aa", triggers("not_equal"))));
        QCOMPARE(saveAt(r), beta + "saved / 100 /  /  // time.saved");
        r.model.select(0);
        QCOMPARE(whenOf(r.model), "* Subscription | 1 All | 1.1 Subscription tier not equal to "
                                  "[old] | 1.2 Subscription value at least 1.20e+03 EUR | " +
                                      kCheerWhen);
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // FT11 names the entry of a person that is wrong. FT12 names one that no person has, which is
    // not believed. All that was entered stays.
    void RulesFT11_cited_data() {
        QTest::addColumn<bool>("saving");
        QTest::addColumn<QString>("said"); // the entry, or what is said instead
        QTest::newRow("FT11 provider") << false << "rules.provider";
        QTest::newRow("FT11 source_account") << false << "rules.source_account";
        QTest::newRow("FT11 actor_id") << true << "rules.actor_id";
        QTest::newRow("FT11 op") << true << "rules.comparison";
        QTest::newRow("FT12 try value") << false << "guided.trial_invalid /  // ";
        QTest::newRow("FT12 save value") << true << " /  // time.unsure";
    }
    void RulesFT11_cited() {
        QFETCH(bool, saving);
        QFETCH(QString, said);
        const auto tag = QByteArray(QTest::currentDataTag());
        const bool known = tag.startsWith("FT11");
        const auto refused =
            refusedBody("invalid_value",
                        "rules.definitions[0].common_condition[0].actor." + tag.split(' ').last());
        const auto alpha =
            ruleWith(solo(), 0, {{0, "common_condition", QJsonArray{senderOf("equal", "7")}}});
        const auto form = formWith(kAdd + " 0:1", kCommonFields, kActor, "equal") + " / done" +
                          personWith("42", "7");
        EnglishRig r;
        QCOMPARE(first(r, solo(), kConditions), "");
        entered(r, -1, -1, kAdd, "actor", "equal", "");
        r.model.editCondition("source_account", "42");
        r.model.editCondition("actor_id", "7");
        QCOMPARE(textsAt(r), form);
        QCOMPARE(answered(r, solo(), 0, alpha, saving ? acceptedBody(soloUnknown("ab")) : refused),
                 "");
        if (saving) {
            QCOMPARE(savedOf(r, orderOf(solo(), "replace", 0, alpha)).size(), 32);
            QVERIFY(r.saveAnswer(reply(200, refused)) && r.rulesPending && r.rulesAnswer(solo()));
        }
        if (known)
            QCOMPARE(citedAt(r), "0 true 0 1 " + said);
        QCOMPARE(saveAt(r), kAlphaOn + " / 100 / " +
                                (known ? " / no selection / Invalid value. @0.0 // " : said));
        QCOMPARE(conditionsAt(r) + textsAt(r), kPersonTrees + form);
        QCOMPARE(sentBy(r), saving ? "0 1 1" : "0 1 0");
    }

    // R1911-2. Nothing that is no choice ends an accepted trial, but another choice does.
    void RulesFT13_kept() {
        EnglishRig r;
        QCOMPARE(first(r, solo(), kConditions), "");
        entered(r, 1, 0, kChange, "paused", "equal", "false");
        QCOMPARE(answered(r, solo(), 0,
                          triggered(solo(), cheerWith({leaf("flag", "paused", "equal", false)})),
                          acceptedBody(soloUnknown("ad"))),
                 "");
        const auto now = [&r] {
            return conditionsAt(r) + formAt(r) + orderAt(r).section(" / ", 2) + sentBy(r);
        };
        const auto accepted = now();
        QVERIFY(accepted.contains(" / done") && accepted.endsWith(kUnknownFact + "0 1 0"));
        for (const auto &entry : {"comparison", "value"}) {
            r.model.editCondition(entry, "");
            QCOMPARE(now(), accepted);
        }
        r.model.editCondition("value", "true");
        QCOMPARE(saveAt(r) + sentBy(r), kSoloDraft + "0 1 0");
    }

    // #1956: one condition with the arrival or the amount of a tip, tried and saved.
    void RulesFA1_moment_data() {
        QTest::addColumn<QTimeZone>("zone");
        QTest::addColumn<QString>("typed"); // the date and the time of day
        QTest::addColumn<QString>("utc");
        QTest::addColumn<QString>("moment"); // in English and in German
        QTest::addColumn<QString>("listed");
        QTest::newRow("equal") << QTimeZone(QTimeZone::UTC) << "1970-01-01 00:00" << "0"
                               << "1 January 1970, 00:00 (UTC+0)|1. Januar 1970, 00:00 (UTC+0)"
                               << "1970-01-01 00:00:00.000 UTC";
        QTest::newRow("not_equal")
            << berlin() << "2024-10-27 02:30" << "1729989000000"
            << "27 October 2024, 02:30 (UTC+2)|27. Oktober 2024, 02:30 (UTC+2)"
            << "2024-10-27 00:30:00.000 UTC";
        QTest::newRow("less") << berlin() << "2024-03-31 02:30" << "1711848600000"
                              << "31 March 2024, 03:30 (UTC+2)|31. März 2024, 03:30 (UTC+2)"
                              << "2024-03-31 01:30:00.000 UTC";
        QTest::newRow("at_most")
            << quarterToSix() << "1970-01-01 05:45:00,123" << "123"
            << "1 January 1970, 05:45:00.123 (UTC+5:45)|1. Januar 1970, 05:45:00.123 (UTC+5:45)"
            << "1970-01-01 00:00:00.123 UTC";
        QTest::newRow("greater")
            << QTimeZone(QTimeZone::UTC) << "9999-12-31 23:59:59.999" << "253402300799999"
            << "31 December 9999, 23:59:59.999 (UTC+0)|31. Dezember 9999, 23:59:59.999 (UTC+0)"
            << "9999-12-31 23:59:59.999 UTC";
        QTest::newRow("at_least")
            << QTimeZone::fromSecondsAheadOfUtc(-3600) << "9999-12-31 23:00" << "253402300800000"
            << "31 December 9999, 23:00 (UTC-1)|31. Dezember 9999, 23:00 (UTC-1)"
            << "253402300800000";
    }
    void RulesFA1_moment() {
        QFETCH(QTimeZone, zone);
        QFETCH(QString, typed);
        QFETCH(QString, utc);
        QFETCH(QString, moment);
        QFETCH(QString, listed);
        const QString op = QTest::currentDataTag();
        const auto at = kOrders.indexOf(op);
        const bool add = at < 3, number = listed == utc;
        const auto rules = cheerOnly(add ? QJsonArray() : QJsonArray{arrivalOf("equal", "1000")});
        const auto date = typed.section(' ', 0, 0), clock = typed.section(' ', 1);
        EnglishRig r;
        r.zone = zone;
        QCOMPARE(firstTo(r, rules, kArrival, add), "");
        r.model.editCondition("comparison", op);
        r.model.editCondition("date", date);
        r.model.editCondition("clock", clock);
        for (const QString in : {"de", "en"}) {
            r.language.setLanguage(in);
            QCOMPARE(
                pairAt(r),
                pairWith(
                    "cheer", kArrived + (number ? "_number" : "") + " rules." + op + ' ' + listed,
                    add, kCheerFields, kArrived, op,
                    kDone + arrivalWith(date, clock,
                                        ": " + moment.section('|', in == u"de", in == u"de"))));
        }
        QCOMPARE(carried(r, rules, {trigger("cheer", {arrivalOf(op, utc)})}, soloUnknown("b1")),
                 kUnknownFact + kSoloKept + "* Cheer | Arrival time " +
                     (number ? "(UTC ms) " : "") + kOrderWords[at] + ' ' + listed);
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // M6 (#501): the moment that an arrival means, while it is being entered.
    void RulesFA1_format() {
        EnglishRig r;
        QCOMPARE(firstTo(r, cheerOnly(), kArrival, true), "");
        r.model.editCondition("comparison", "equal");
        r.model.editCondition("date", "1970-01-01");
        r.model.editCondition("clock", "00:00");
        const auto form = [](const QString &moment) {
            return pairWith("cheer", kArrived + " rules.equal 1970-01-01 00:00:00.000 UTC", true,
                            kCheerFields, kArrived, "equal",
                            kDone + arrivalWith("1970-01-01", "00:00", ": " + moment));
        };
        chooseFormat(r.language, "de_DE");
        QCOMPARE(pairAt(r), form("1. Januar 1970, 00:00 (UTC+0)"));
        QCOMPARE(carried(r, cheerOnly(), {trigger("cheer", {arrivalOf("equal", "0")})},
                         soloUnknown("b1")),
                 kUnknownFact + kSoloKept +
                     "* Cheer | Arrival time equal to 1970-01-01 00:00:00.000 UTC");
    }

    // Blank inputs that nobody touched only wait. The first one that is wrong says so.
    void RulesFA2_wrong_data() {
        QTest::addColumn<QTimeZone>("zone");
        QTest::newRow("UTC") << QTimeZone(QTimeZone::UTC);
        QTest::newRow("UTC+5:45") << quarterToSix();
        QTest::newRow("no zone") << QTimeZone();
    }
    void RulesFA2_wrong() {
        QFETCH(QTimeZone, zone);
        const QString day = "1970-01-01";
        EnglishRig r;
        r.zone = zone;
        QCOMPARE(first(r, cheerOnly(), kConditions), "");
        QCOMPARE(goTo(r, -1, -1, kAdd, kArrival), "");
        r.model.editCondition("comparison", "equal");
        const auto form = [](const QString &shown, const QString &rest) {
            return "rules.common" + shown + " | rules.cheer / closed - " + kAdd + " 0:1 / " +
                   marked(kCommonFields, kArrived) + " / " + ordersOf("equal") + " / " + rest;
        };
        QCOMPARE(unsentWith(r, pairAt), form("", kWaiting + arrivalWith("", "")) + kUnsent);
        QList<std::pair<QString, QString>> steps{{day, "05:44:59.999" + kBadArrival}};
        if (!zone.isValid())
            steps = {{day, "12:00]time.zone_error"}};
        if (zone == QTimeZone(QTimeZone::UTC)) {
            steps = {{day, kBadArrival},
                     {kBadArrival, "00:00"},
                     {day, "00:00"}, // the only right one
                     {kBadArrival, ""},
                     {"1969-12-31" + kBadArrival, "23:59:59.999"},
                     {"10000-01-01" + kBadArrival, "00:00"},
                     {"2023-02-29" + kBadArrival, "12:00"}};
            for (const QString clock :
                 {"1:00", "24:00", "00:60", "00:00:60", "00:00:00.1", "00:00:00.0001"})
                steps << std::pair(day, clock + kBadArrival);
        }
        for (const auto &[date, clock] : steps) {
            r.model.editCondition("date", date.section(']', 0, 0));
            r.model.editCondition("clock", clock.section(']', 0, 0));
            if (date + clock == day + "00:00")
                QCOMPARE(pairAt(r),
                         form(" (1 " + kArrived + " rules.equal 1970-01-01 00:00:00.000 UTC)",
                              kDone + arrivalWith(day, clock, ": 1 January 1970, 00:00 (UTC+0)")));
            else
                QVERIFY2(unsentWith(r, pairAt) ==
                             form("", kWaiting + arrivalWith(date, clock)) + kUnsent,
                         "a wrong moment, or what is said of it");
        }
        QCOMPARE(sentBy(r), "0 0 0");
    }

    // The second of two equal hours stays the second one, also when the computer gets another zone.
    void RulesFA3_repeated() {
        EnglishRig r;
        r.zone = berlin();
        const auto rules = cheerOnly({arrivalOf("equal", "1729992600123")});
        QCOMPARE(firstTo(r, rules, kArrival, false), "");
        const auto form = [](const QString &op, const QString &rest) {
            return pairWith("cheer", kArrived + " rules." + op + " 2024-10-27 01:30:00.123 UTC",
                            false, kCheerFields, kArrived, op,
                            rest + arrivalWith("2024-10-27", "02:30:00.123",
                                               ": 27 October 2024, 02:30:00.123 (UTC+1)"));
        };
        QCOMPARE(pairAt(r), form("equal", kWaiting));
        r.model.editCondition("comparison", "not_equal");
        QCOMPARE(pairAt(r), form("not_equal", kDone));
        r.zone = quarterToSix();
        QCOMPARE(r.next(rules), "offered | [Alpha]");
        r.language.setLanguage("de");
        r.language.setLanguage("en");
        QCOMPARE(pairAt(r), form("not_equal", kDone));
        QCOMPARE(carried(r, rules, {trigger("cheer", {arrivalOf("not_equal", "1729992600123")})},
                         soloUnknown("b3")),
                 kUnknownFact + kSoloKept +
                     "* Cheer | Arrival time not equal to 2024-10-27 01:30:00.123 UTC");
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // A moment that the inputs cannot show stands there as its number and stays exactly that.
    void RulesFA4_outside() {
        const auto shown = [](const QString &op, const QString &value) {
            return kArrived + "_number rules." + op + ' ' + value;
        };
        for (const QString value :
             {"-9223372036854775808", "-1", "253402300800000", "9223372036854775807"}) {
            EnglishRig r;
            const auto rules = cheerOnly({arrivalOf("equal", value)});
            const auto rest = arrivalWith("", "", kArrived + "_number: " + value);
            QCOMPARE(firstTo(r, rules, kArrival, false), "");
            QCOMPARE(pairAt(r), pairWith("cheer", shown("equal", value), false, kCheerFields,
                                         kArrived, "equal", kWaiting + rest));
            r.model.editCondition("comparison", "greater");
            QCOMPARE(pairAt(r), pairWith("cheer", shown("greater", value), false, kCheerFields,
                                         kArrived, "greater", kDone + rest));
            QCOMPARE(carried(r, rules, {trigger("cheer", {arrivalOf("greater", value)})},
                             soloUnknown("b4")),
                     kUnknownFact + kSoloKept + "* Cheer | Arrival time (UTC ms) greater than " +
                         value);
            QCOMPARE(sentBy(r), "0 1 1");
        }
        EnglishRig r;
        const auto rules = cheerOnly({arrivalOf("equal", "-1")});
        QCOMPARE(firstTo(r, rules, kArrival, false), "");
        r.model.editCondition("date", "1970-01-01");
        QCOMPARE(unsentWith(r, pairAt),
                 pairWith("cheer", shown("equal", "-1"), false, kCheerFields, kArrived, "equal",
                          kWaiting + arrivalWith("1970-01-01", kBadArrival)) +
                     kUnsent);
        r.model.editCondition("clock", "00:00");
        QCOMPARE(
            carried(r, rules, {trigger("cheer", {arrivalOf("equal", "0")})}, soloUnknown("b5")),
            kUnknownFact + kSoloKept +
                "* Cheer | Arrival time equal to 1970-01-01 00:00:00.000 UTC");
        QCOMPARE(sentBy(r), "0 1 1");
    }

    void RulesFA5_amount_data() {
        QTest::addColumn<QString>("in");
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("wire");
        const auto most = '1' + QString(255, '0');
        QTest::newRow("equal") << "en" << "1.000" << "1.000";
        QTest::newRow("not_equal") << "en" << "0.40" << "0.40";
        QTest::newRow("less") << "en" << "0" << "0";
        QTest::newRow("at_most") << "de" << "1,000" << "1.000";
        QTest::newRow("greater") << "de" << "12,340" << "12.340";
        QTest::newRow("at_least") << "de" << most << most;
    }
    void RulesFA5_amount() {
        QFETCH(QString, in);
        QFETCH(QString, typed);
        QFETCH(QString, wire);
        const QString op = QTest::currentDataTag();
        const auto at = kOrders.indexOf(op);
        const bool add = at < 3;
        const auto rules = tipOnly(add ? QJsonArray() : QJsonArray{tipOf("equal", "2", "USD")});
        EnglishRig r;
        QCOMPARE(firstTo(r, rules, kTip, add), "");
        r.language.setLanguage(in);
        r.model.editCondition("comparison", op);
        r.model.editCondition("amount", typed);
        r.model.editCondition("currency", "EUR");
        const auto form = [&](const QString &text) {
            return pairWith("payment_received", kTipped + " rules." + op + ' ' + wire + " EUR", add,
                            kPaymentFields, kTipped, op, kDone + tipWith(text, "EUR"));
        };
        QCOMPARE(pairAt(r), form(typed));
        r.language.setLanguage("en");
        QCOMPARE(pairAt(r), form(wire));
        QCOMPARE(carried(r, rules, {trigger("payment_received", {tipOf(op, wire, "EUR")})},
                         soloMiss("b6")),
                 kMiss + kSoloKept + "* Payment received | Original amount " + kOrderWords[at] +
                     ' ' + wire + " EUR");
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // M5 (#501): the amount of a tip gets the sign of the format where it is read, and keeps its
    // digits. The input and what is sent stay as they are.
    void RulesFA5_format() {
        EnglishRig r;
        QCOMPARE(firstTo(r, tipOnly(), kTip, true), "");
        r.model.editCondition("comparison", "equal");
        r.model.editCondition("amount", "12.340");
        r.model.editCondition("currency", "CHF");
        const auto form = [&](const QString &amount) {
            return pairWith("payment_received", kTipped + " rules.equal " + amount + " CHF", true,
                            kPaymentFields, kTipped, "equal", kDone + tipWith("12.340", "CHF"));
        };
        for (const auto &[name, amount] : {std::pair("de_DE", "12,340"), {"en_US", "12.340"}}) {
            chooseFormat(r.language, name);
            QCOMPARE(pairAt(r), form(amount));
        }
        QCOMPARE(carried(r, tipOnly(),
                         {trigger("payment_received", {tipOf("equal", "12.340", "CHF")})},
                         soloMiss("b6")),
                 kMiss + kSoloKept + "* Payment received | Original amount equal to 12.340 CHF");
    }

    // The sign of the other language is wrong and stays so in both. Nothing that is wrong is sent.
    void RulesFA6_wrong_data() {
        QTest::addColumn<QString>("sign");
        QTest::newRow("en") << ".";
        QTest::newRow("de") << ",";
    }
    void RulesFA6_wrong() {
        QFETCH(QString, sign);
        const QString in = QTest::currentDataTag(), other = in == u"en" ? "de" : "en";
        const QString foreign = sign == u"." ? "1,000" : "1.000";
        EnglishRig r;
        QCOMPARE(firstTo(r, tipOnly(), kTip, true), "");
        r.language.setLanguage(in);
        const auto form = [](const QString &op, const QString &amount, const QString &currency) {
            return pairWith("payment_received", "", true, kPaymentFields, kTipped, op,
                            kWaiting + tipWith(amount, currency)) +
                   kUnsent;
        };
        QCOMPARE(unsentWith(r, pairAt), form("", "", ""));
        r.model.editCondition("comparison", "equal");
        r.model.editCondition("currency", "EUR");
        QCOMPARE(unsentWith(r, pairAt), form("equal", "", "EUR"));
        r.model.editCondition("amount", foreign);
        for (const auto &now : {in, other, in}) {
            r.language.setLanguage(now);
            QVERIFY2(unsentWith(r, pairAt) == form("equal", foreign + kBadTip, "EUR"),
                     "the sign of the other language");
        }
        for (const QString &text :
             {QString("1,000.5"), '1' + sign + '0' + sign + '0', QString(" 1"), QString("1 "),
              QString("+1"), QString("-1"), QString("01"), QString("-"), sign,
              QString(QChar(0x661)), sign + '5', '5' + sign, QString("1e3"), QString("1e256"),
              QString("1e257"), QString()}) {
            r.model.editCondition("amount", text);
            QVERIFY2(unsentWith(r, pairAt) == form("equal", text + kBadTip, "EUR"),
                     "a wrong amount");
        }
        const auto digits = '0' + sign + QString(256, '0');
        r.model.editCondition("amount", digits);
        QVERIFY2(unsentWith(r, pairAt) == form("equal", digits + "]rules.amount_limit", "EUR"),
                 "257 digits");
        r.model.editCondition("amount", "1");
        for (const QString text : {"", "EU", "EURO", "eur", "E1R", "ÉUR", "EUR "}) {
            r.model.editCondition("currency", text);
            QVERIFY2(unsentWith(r, pairAt) == form("equal", "1", text + "]rules.bad_currency"),
                     "a wrong currency");
        }
    }

    // What is not edited goes back byte for byte, also where it could not be typed.
    void RulesFA7_saved() {
        const QString code(64, 'X'), zeros = "1e" + QString(510, '0');
        struct Row {
            QString amount, currency, entry, value;
        };
        for (const auto &[amount, currency, entry, value] :
             {Row{"1.20e+03", code, "comparison", "not_equal"},
              {"-0.40", "X", "currency", "EUR"},
              {"1e-256", "X", "amount", "3.00"},
              {"1e256", "X", "comparison", "not_equal"},
              {zeros, "X", "comparison", "not_equal"}}) {
            EnglishRig r;
            const auto rules = tipOnly({tipOf("equal", amount, currency)});
            QCOMPARE(firstTo(r, rules, kTip, false), "");
            const auto form = [](const QString &op, const QString &sum, const QString &unit,
                                 const QString &text, const QString &rest) {
                return pairWith("payment_received",
                                kTipped + " rules." + op + ' ' + sum + ' ' + unit, false,
                                kPaymentFields, kTipped, op, rest + tipWith(text, unit));
            };
            r.language.setLanguage("de");
            QCOMPARE(pairAt(r),
                     form("equal", amount, currency, QString(amount).replace('.', ','), kWaiting));
            r.language.setLanguage("en");
            r.model.editCondition(entry, value);
            const auto op = entry == u"comparison" ? value : "equal";
            const auto sum = entry == u"amount" ? value : amount;
            const auto unit = entry == u"currency" ? value : currency;
            QCOMPARE(pairAt(r), form(op, sum, unit, sum, kDone));
            QCOMPARE(carried(r, rules, {trigger("payment_received", {tipOf(op, sum, unit)})},
                             soloMiss("b7")),
                     kMiss + kSoloKept + "* Payment received | Original amount " +
                         (op == u"equal" ? "" : "not ") + "equal to " + sum + ' ' + unit);
            QCOMPARE(sentBy(r), "0 1 1");
        }
        EnglishRig r;
        QCOMPARE(firstTo(r, tipOnly({tipOf("equal", "2", "USD")}), kTip, false), "");
        for (const auto &[text, currency] :
             {std::pair<QString, QString>{zeros + '0' + kBadTip, "USD"},
              {"1e257" + kBadTip, "USD"},
              {"1e-257" + kBadTip, "USD"},
              {"3", code + "X]rules.bad_currency"}}) {
            r.model.editCondition("amount", text.section(']', 0, 0));
            r.model.editCondition("currency", currency.section(']', 0, 0));
            QVERIFY2(unsentWith(r, pairAt) == pairWith("payment_received",
                                                       kTipped + " rules.equal 2 USD", false,
                                                       kPaymentFields, kTipped, "equal",
                                                       kWaiting + tipWith(text, currency)) +
                                                  kUnsent,
                     "an edit that a saved condition could hold");
        }
    }

    // The currency of the settings is filled in once, if it is known then.
    void RulesFA8_currency() {
        const QStringList both{kTime, "api.setup-status.v1"};
        const auto form = [](const QString &shown, const QString &op, const QString &rest) {
            return pairWith("payment_received", shown, true, kPaymentFields, kTipped, op, rest);
        };
        EnglishRig r(both);
        QCOMPARE(first(r, tipOnly(), kConditions), "");
        r.model.setLanguageModel(r.language);
        QVERIFY(r.get.deliver(setupSample()));
        QCOMPARE(goTo(r, 0, -1, kAdd, kTip), "");
        QCOMPARE(pairAt(r), form("", "", kWaiting + tipWith("", "EUR")));
        r.model.editCondition("comparison", "equal");
        r.model.editCondition("amount", "12.50");
        const auto alpha =
            triggered(tipOnly(), {trigger("payment_received", {tipOf("equal", "12.50", "EUR")})});
        QCOMPARE(answered(r, tipOnly(), 0, alpha, acceptedBody(soloMiss("b8"))), "");
        QCOMPARE(orderAt(r).section(" / ", 2), kMiss);
        QCOMPARE(r.get.sent, 1);
        r.language.setLanguage("de");
        r.statusPoll.advance(ms(3001));
        QVERIFY(r.guide.status().isEmpty() && r.model.canSave());
        QCOMPARE(pairAt(r), form(kTipped + " rules.equal 12.50 EUR", "equal",
                                 kDone + tipWith("12,50", "EUR")));
        QCOMPARE(" / " + kept(r, tipOnly(), 0, alpha, "b8") + " / ", kSoloKept);
        QCOMPARE(whenOf(r.model), "* Zahlung eingegangen | Ursprungsbetrag gleich 12.50 EUR");
        QCOMPARE(sentBy(r), "0 1 1");
        QCOMPARE(r.get.sent, 2);

        const auto blank = form("", "", kWaiting + tipWith("", ""));
        EnglishRig absent;
        QCOMPARE(firstTo(absent, tipOnly(), kTip, true), "");
        QCOMPARE(pairAt(absent), blank);
        QCOMPARE(absent.get.sent, 0);

        EnglishRig late(both);
        QCOMPARE(first(late, tipOnly(), kConditions), "");
        QVERIFY(late.get.deliver(setupSample()));
        late.statusPoll.advance(ms(3001));
        QVERIFY(late.guide.status().isEmpty());
        QCOMPARE(goTo(late, 0, -1, kAdd, kTip), "");
        QCOMPARE(pairAt(late), blank);
        QVERIFY(late.get.deliver(setupSample()));
        QCOMPARE(late.guide.status()["currency"].toString(), "EUR");
        QCOMPARE(pairAt(late), blank);
        QCOMPARE(late.get.sent, 2);
    }

    // The arrival takes nothing of the amount along, and nothing comes back with the amount.
    void RulesFA9_switch() {
        EnglishRig r;
        const auto rules = tipOnly({tipOf("equal", "1.20e+03", "EUR")});
        const auto form = [](const QString &shown, const QString &field, const QString &op,
                             const QString &rest) {
            return pairWith("payment_received", shown, false, kPaymentFields, field, op, rest);
        };
        const QString saved = kTipped + " rules.equal 1.20e+03 EUR";
        QCOMPARE(firstTo(r, rules, kTip, false), "");
        QCOMPARE(goTo(r, 0, 0, kChange, kArrival), "");
        QCOMPARE(pairAt(r), form(saved, kArrived, "", kWaiting + arrivalWith("", "")));
        r.model.editCondition("comparison", "equal");
        r.model.editCondition("date", "1970-01-01");
        r.model.editCondition("clock", "00:00");
        QCOMPARE(
            answered(r, rules, 0,
                     triggered(rules, {trigger("payment_received", {arrivalOf("equal", "0")})}),
                     acceptedBody(soloMiss("b9"))),
            "");
        const auto now = [&r] { return pairAt(r) + orderAt(r).section(" / ", 2) + sentBy(r); };
        const auto accepted =
            form(kArrived + " rules.equal 1970-01-01 00:00:00.000 UTC", kArrived, "equal",
                 kDone + arrivalWith("1970-01-01", "00:00", ": 1 January 1970, 00:00 (UTC+0)")) +
            kMiss + "0 1 0";
        QCOMPARE(now(), accepted);
        for (const auto &[entry, value] : {std::pair<QString, QString>{"amount", "1"},
                                           {"currency", "EUR"},
                                           {"value", "5"},
                                           {"empty", "true"},
                                           {"actor_id", "7"},
                                           {"comparison", ""},
                                           {"comparison", "under"},
                                           {"field", "bits"},
                                           {"field", ""},
                                           {"future", "x"},
                                           {"clock", "00:00"}}) {
            r.model.editCondition(entry, value);
            QCOMPARE(now(), accepted);
        }
        r.model.editCondition("field", kTip);
        QCOMPARE(pairAt(r), form(saved, kTipped, "", kWaiting + tipWith("", "")));
        r.model.save();
        QCOMPARE(saveAt(r) + sentBy(r), kSoloDraft + "0 1 0");
    }

    // A refusal names the entry that is wrong. A place that is not there is not believed.
    void RulesFA10_cited_data() {
        QTest::addColumn<bool>("saving");
        QTest::addColumn<QString>("said"); // the entry, or what is said instead
        QTest::newRow("integer.value") << false << kArrived;
        QTest::newRow("money.amount") << false << "rules.tip_amount";
        QTest::newRow("money.currency") << true << "rules.currency";
        QTest::newRow("money.value try") << false << "guided.trial_invalid /  // ";
        QTest::newRow("money.value save") << true << " /  // time.unsure";
    }
    void RulesFA10_cited() {
        QFETCH(bool, saving);
        QFETCH(QString, said);
        const auto place = QByteArray(QTest::currentDataTag()).split(' ').first();
        const bool arrival = place.startsWith("integer"), known = said.startsWith("rules.");
        const auto refused =
            refusedBody("invalid_value", "rules.definitions[0].triggers[0].condition[0]." + place);
        const auto rules = arrival ? cheerOnly() : tipOnly();
        const QString kind = arrival ? "cheer" : "payment_received";
        EnglishRig r;
        QCOMPARE(firstTo(r, rules, arrival ? kArrival : kTip, true), "");
        r.model.editCondition("comparison", "equal");
        r.model.editCondition(arrival ? "date" : "amount", arrival ? "1970-01-01" : "12.50");
        r.model.editCondition(arrival ? "clock" : "currency", arrival ? "00:00" : "EUR");
        const auto form = pairWith(
            kind,
            arrival ? kArrived + " rules.equal 1970-01-01 00:00:00.000 UTC"
                    : kTipped + " rules.equal 12.50 EUR",
            true, arrival ? kCheerFields : kPaymentFields, arrival ? kArrived : kTipped, "equal",
            kDone + (arrival ? arrivalWith("1970-01-01", "00:00", ": 1 January 1970, 00:00 (UTC+0)")
                             : tipWith("12.50", "EUR")));
        const auto alpha = triggered(
            rules,
            {trigger(kind, {arrival ? arrivalOf("equal", "0") : tipOf("equal", "12.50", "EUR")})});
        QCOMPARE(answered(r, rules, 0, alpha, saving ? acceptedBody(soloMiss("ba")) : refused), "");
        if (saving) {
            QCOMPARE(orderAt(r).section(" / ", 2), kMiss);
            QCOMPARE(savedOf(r, orderOf(rules, "replace", 0, alpha)).size(), 32);
            QVERIFY(r.saveAnswer(reply(200, refused)) && r.rulesPending && r.rulesAnswer(rules));
        }
        if (known)
            QCOMPARE(citedAt(r), "0 false 1 1 " + said);
        QCOMPARE(saveAt(r), kAlphaOn + " / 100 / " +
                                (known ? " / no selection / Invalid value. @0.0 // " : said));
        QCOMPARE(pairAt(r), form);
        QCOMPARE(sentBy(r), saving ? "0 1 1" : "0 1 0");
    }

    // #1764: one place of a condition arranged: grouped, switched, negated, ungrouped or moved. The
    // links and the lines are written by hand. What can be done stands there before the choice.
    void RulesFG_arranged_data() {
        for (const auto *column :
             {"given", "offers", "word", "from", "to", "expected", "lines", "outcome"})
            QTest::addColumn<QString>(column);
        QTest::addColumn<int>("node");
        const auto row = [](const char *name, const QString &given, int node, const QString &offers,
                            const QString &word, const QString &from, const QString &to,
                            const QString &expected, const QString &lines, const QString &outcome) {
            QTest::newRow(name) << given << "wrap_all, wrap_not" + offers << word << from << to
                                << expected << lines << outcome << node;
        };
        const auto &hit = kHit, &miss = kMiss, &unknown = kUnknownFact;
        row("FG1 alone", "A", 0, "", "wrap_all", "1", "1.1", "L1 A", "1 L|1.1 A", hit);
        row("FG1 member", "Y1,2 B A", 2, ", move_up", "wrap_all", "1.2", "1.2.1", "Y1,2 B L3 A",
            "1 Y|1.1 B|1.2 L|1.2.1 A", hit);
        row("FG2 outer", "L1,2 A B", 0, ", use_any", "use_any", "1", "1", "Y1,2 A B",
            "1 Y|1.1 A|1.2 B", hit);
        row("FG2 inner", "L1,2 A Y3,4 B U", 2, ", use_all, move_up", "use_all", "1.2", "1.2",
            "L1,2 A L3,4 B U", "1 L|1.1 A|1.2 L|1.2.1 B|1.2.2 U", miss);
        row("FG3 alone", "B", 0, "", "wrap_not", "1", "1.1", "!1 B", "1 !|1.1 B", hit);
        row("FG3 group", "L1,2 A U", 0, ", use_any", "wrap_not", "1", "1.1", "!1 L2,3 A U",
            "1 !|1.1 L|1.1.1 A|1.1.2 U", unknown);
        row("FG3 member", "Y1,2 B A", 2, ", move_up", "wrap_not", "1.2", "1.2.1", "Y1,2 B !3 A",
            "1 Y|1.1 B|1.2 !|1.2.1 A", miss);
        row("FG4 alone", "!1 A", 0, ", remove_not", "remove_not", "1", "1", "A", "1 A", hit);
        row("FG4 group", "L1,2 A !3 Y4,5 B U", 2, ", remove_not, move_up", "remove_not", "1.2",
            "1.2", "L1,2 A Y3,4 B U", "1 L|1.1 A|1.2 Y|1.2.1 B|1.2.2 U", unknown);
        row("FG5 alone", "Y1 A", 0, ", use_all, ungroup", "ungroup", "1", "1", "A", "1 A", hit);
        row("FG5 alike", "L1,2 A L3,4 B U", 2, ", use_any, ungroup, move_up", "ungroup", "1.2",
            QString("1.2") + QChar(0x2013) + "1.3", "L1,2,3 A B U", "1 L|1.1 A|1.2 B|1.3 U", miss);
        row("FG5 in Not", "!1 Y2 U", 1, ", use_all, ungroup", "ungroup", "1.1", "1.1", "!1 U",
            "1 !|1.1 U", unknown);
        const QString moves = ", move_up, move_down", into = moves + ", into/0 1 rules.all";
        row("FG7 up", "L1,2,3 A B U", 2, moves, "move_up", "1.2", "1.1", "L1,2,3 B A U",
            "1 L|1.1 B|1.2 A|1.3 U", miss);
        row("FG7 down", "L1,2,3 A B U", 2, moves, "move_down", "1.2", "1.3", "L1,2,3 A U B",
            "1 L|1.1 A|1.2 U|1.3 B", miss);
        row("FG7 inner up", "L1,2 A Y3,4,5 A B U", 4, into, "move_up", "1.2.2", "1.2.1",
            "L1,2 A Y3,4,5 B A U", "1 L|1.1 A|1.2 Y|1.2.1 B|1.2.2 A|1.2.3 U", hit);
        row("FG7 inner down", "L1,2 A Y3,4,5 A B U", 4, into, "move_down", "1.2.2", "1.2.3",
            "L1,2 A Y3,4,5 A U B", "1 L|1.1 A|1.2 Y|1.2.1 A|1.2.2 U|1.2.3 B", hit);
        row("FG8 sibling", "L1,2 A Y3 B", 1, ", move_down, into/2 1.2 rules.any", "into/2", "1.1",
            "1.1.2", "L1 Y2,3 B A", "1 L|1.1 Y|1.1.1 B|1.1.2 A", hit);
        row("FG8 nested", "L1,3 Y2 A L4,5 B U", 2, ", into/0 1 rules.all, into/3 1.2 rules.all",
            "into/3", "1.1.1", "1.1.3", "L1 L2,3,4 B U A", "1 L|1.1 L|1.1.1 B|1.1.2 U|1.1.3 A",
            miss);
        row("FG8 group", "Y1,4 L2,3 A B L5 U", 1, ", use_any, move_down, into/4 1.2 rules.all",
            "into/4", "1.1", "1.1.2", "Y1 L2,3 U L4,5 A B",
            "1 Y|1.1 L|1.1.1 U|1.1.2 L|1.1.2.1 A|1.1.2.2 B", miss);
        const auto below = QString(".1").repeated(12), to = "1.1" + below;
        row("FG11 wrapped", nots(14, 0).sliced(1) + " A", 0, ", remove_not", "wrap_all", "1", "1.1",
            "L1" + nots(14, 1) + " A", "1 L" + nots(14, "1.1") + "|1.1.1.1" + below + " A", hit);
        row("FG11 moved", "L1,3 L2 A" + nots(12, 3) + " L16 B", 1,
            ", use_any, ungroup, move_down, into/15 1.2" + below + " rules.all", "into/15", "1.1",
            to + ".2", "L1" + nots(12, 1) + " L14,15 B L16 A",
            "1 L" + nots(12, "1.1") + QString("|%1 L|%1.1 B|%1.2 L|%1.2.1 A").arg(to), miss);
    }
    void RulesFG_arranged() {
        QFETCH(QString, given);
        QFETCH(QString, offers);
        QFETCH(QString, word);
        QFETCH(QString, from);
        QFETCH(QString, to);
        QFETCH(QString, expected);
        QFETCH(QString, lines);
        QFETCH(QString, outcome);
        QFETCH(int, node);
        EnglishRig r;
        const auto rules = cheerOnly(nodes(given));
        QCOMPARE(first(r, rules, kConditions), "");
        const auto was = conditionsAt(r).remove(QRegularExpression(" [*+!](?=[ )])"));
        QCOMPARE(arranging(r, 0, node), "");
        QCOMPARE(unsentWith(r, waysAt), waysOf(from, offers) + kUnsent);
        QCOMPARE(conditionsAt(r), QString(was).replace("/ open", "/ closed"));
        r.model.editCondition("arrange", word);
        const auto chosen = offers.sliced(offers.indexOf(word)).section(", ", 0, 0);
        const auto what = "rules." + word.section('/', 0, 0) + chosen.sliced(word.size());
        QCOMPARE(waysAt(r), wayDone(from, what, to));
        QCOMPARE(conditionsAt(r), cheerLines(lines));
        const auto answer = outcome == kHit    ? soloHit("f7")
                            : outcome == kMiss ? soloMiss("f7")
                                               : soloUnknown("f7");
        QCOMPARE(carried(r, rules, {trigger("cheer", nodes(expected))}, answer),
                 outcome + kSoloKept + "* Cheer | " + lined(lines, true));
        QCOMPARE(sentBy(r), "0 1 1");
    }

    // Without its own kind around it a group of two stays: all of A and (A or B) is not A, A and B.
    void RulesFG6_unsafe() {
        QCOMPARE(offered("L1,2 A B", 0, "ungroup"),
                 waysOf("1", "wrap_all, wrap_not, use_any") + "0 0 0");
        QCOMPARE(offered("L1,2 A Y3,4 A B", 2, "ungroup"),
                 waysOf("1.2", "wrap_all, wrap_not, use_all, move_up") + "0 0 0");
        QCOMPARE(offered("!1 L2,3 A B", 1, "ungroup"),
                 waysOf("1.1", "wrap_all, wrap_not, use_any") + "0 0 0");
    }

    // What cannot be edited moves whole, and stays as it was, in a trigger and for all events.
    void RulesFG9_readonly() {
        EnglishRig r;
        const auto rules = cheerOnly(nodes("L2,1 B Y4,3 U P"));
        const QString moved = "1 L|1.1 B|1.2 Y|1.2.1 P|1.2.2 U";
        QCOMPARE(arrangingFirst(r, rules, 0, 2), "");
        QCOMPARE(waysAt(r), waysOf("1.1", "wrap_all, wrap_not, use_all, move_down"));
        QCOMPARE(conditionsAt(r), cheerLines("1 L|1.1 Y|1.1.1 P|1.1.2 U|1.2 B"));
        r.model.editCondition("arrange", "move_down");
        QCOMPARE(waysAt(r), wayDone("1.1", "rules.move_down", "1.2"));
        QCOMPARE(conditionsAt(r), cheerLines(moved));
        const auto after = trigger("cheer", nodes("L1,2 B Y3,4 P U"));
        QCOMPARE(carried(r, rules, {after}, soloMiss("f8")),
                 kMiss + kSoloKept + "* Cheer | " + lined(moved, true));
        QCOMPARE(sentBy(r), "0 1 1");
        QCOMPARE(begun(r, kConditions), "");
        QVERIFY(conditionsAt(r).contains(" (1.2.1 rules.provider rules.equal twitch !) "));

        EnglishRig shared;
        const auto common =
            rulesWithMembers(cheerOnly(), "7333", {{0, "common_condition", nodes("L1,2 U Y3 P")}});
        const auto alpha = ruleWith(common, 0, {{0, "common_condition", nodes("L1,2 U P")}});
        QCOMPARE(arrangingFirst(shared, common, -1, 3), "");
        shared.model.editCondition("arrange", "into/0");
        QCOMPARE(waysAt(shared),
                 wayDone("1.2.1", "rules.into 1 rules.all", "1.2").replace(" 1:", " 0:"));
        QCOMPARE(conditionsAt(shared),
                 "rules.common" + lined("1 L|1.1 U|1.2 P") + " | rules.cheer / closed");
        QCOMPARE(answered(shared, common, 0, alpha, acceptedBody(soloUnknown("f9"))), "");
        QCOMPARE(orderAt(shared).section(" / ", 2), kUnknownFact);
        const auto saved = kept(shared, common, 0, alpha, "f9");
        QCOMPARE(" / " + saved + " / " + whenOf(shared.model),
                 kSoloKept + lined("1 L|1.1 U|1.2 P", true) + " | * Cheer");
        QCOMPARE(sentBy(shared), "0 1 1");
    }

    // Nothing goes into itself, past an end, out of "not" or to another place than one offered.
    void RulesFG10_impossible() {
        EnglishRig r;
        const auto rules = cheerOnly(nodes("L1,4,6 Y2,3 A B !5 U L7 A"));
        const QString was = "1 L|1.1 Y|1.1.1 A|1.1.2 B|1.2 !|1.2.1 U|1.3 L|1.3.1 A";
        const QList<std::tuple<int, QString, QString>> rows{
            {1, waysOf("1.1", "wrap_all, wrap_not, use_all, move_down, into/6 1.3 rules.all"),
             "into/1 into/2 into/0 into/4 into/1/2 into/8 into/-1 into/06 into/ into  move_up "
             "ungroup remove_not use_any future"},
            {6,
             waysOf("1.3", "wrap_all, wrap_not, use_any, ungroup, move_up, into/1 1.1 rules.any"),
             "into/6 into/7 into/0 move_down"},
            {5, waysOf("1.2.1", "wrap_all, wrap_not"),
             "into/0 into/1 into/6 into/4 move_up move_down"},
            {0, waysOf("1", "wrap_all, wrap_not, use_any"),
             "into/0 into/1 into/6 move_up move_down"}};
        QCOMPARE(first(r, rules, kConditions), "");
        const auto open = conditionsAt(r);
        for (const auto &[node, ways, words] : rows) {
            QCOMPARE(arranging(r, 0, node), "");
            QCOMPARE(waysAt(r), ways);
            QCOMPARE(refusedWays(r, words), "");
            QCOMPARE(refusedWays(r, "wrap_all", "value"), "");
            r.model.discard();
            QCOMPARE(begun(r, kConditions), "");
        }
        const QList<std::pair<int, int>> places{{0, -1}, {0, 8},   {1, 0},
                                                {-1, 0}, {-1, -1}, {-2, 0}};
        for (const auto &[tree, node] : places) {
            r.model.startCondition(tree, node, kArrange);
            QCOMPARE(conditionsAt(r) + formAt(r), open + "an empty form");
        }
        QCOMPARE(offered("L1,4 L2 Y3 A B", 1, "into/2"),
                 waysOf("1.1", "wrap_all, wrap_not, use_any, ungroup, move_down") + "0 0 0");

        QCOMPARE(arranging(r, 0, 1), "");
        r.model.editCondition("arrange", "move_down");
        QCOMPARE(waysAt(r), wayDone("1.1", "rules.move_down", "1.2"));
        QCOMPARE(conditionsAt(r),
                 cheerLines("1 L|1.1 !|1.1.1 U|1.2 Y|1.2.1 A|1.2.2 B|1.3 L|1.3.1 A"));
        const auto after = trigger("cheer", nodes("L1,3,6 !2 U Y4,5 A B L7 A"));
        QCOMPARE(answered(r, rules, 0, triggered(rules, {after}), acceptedBody(soloUnknown("fa"))),
                 "");
        const auto held = r.model.draft();
        const auto said = orderAt(r);
        QCOMPARE(said.section(" / ", 2), kUnknownFact);
        for (int i = 0; i < 3; ++i) {
            if (i == 0)
                r.model.startCondition(0, 1, kArrange);
            else
                r.model.editCondition(i == 1 ? "value" : "arrange", i == 1 ? "101" : "move_up");
            QVERIFY(r.model.draft() == held && orderAt(r) == said);
        }
        r.model.discard();
        QCOMPARE(begun(r, kConditions), "");
        QCOMPARE(conditionsAt(r), open);
        QCOMPARE(arranging(r, 0, 1), "");
        QCOMPARE(conditionsAt(r), cheerLines(was));
        QCOMPARE(saveAt(r), kSoloDraft);
        QCOMPARE(sentBy(r), "0 1 0");
    }

    // One level more than sixteen is said at the place, and never sent.
    void RulesFG11_deeper_data() {
        QTest::addColumn<QString>("given");
        QTest::addColumn<int>("node");
        QTest::addColumn<QString>("words");
        QTest::addColumn<QString>("ways");
        QTest::newRow("wrapped") << nots(15, 0).sliced(1) + " A" << 0 << "wrap_all wrap_not"
                                 << waysOf("1", "remove_not", "rules.group_depth");
        QTest::newRow("moved") << "L1,3 L2 A" + nots(13, 3) + " L17 B" << 1 << "into/16"
                               << waysOf("1.1", "wrap_all, wrap_not, use_any, ungroup, move_down",
                                         "rules.group_depth");
    }
    void RulesFG11_deeper() {
        QFETCH(QString, given);
        QFETCH(int, node);
        QFETCH(QString, words);
        QFETCH(QString, ways);
        QCOMPARE(offered(given, node, words), ways + "0 0 0");
    }

    // Two rules, two triggers, one condition and 4089 exclusions are 4094 entries. L(A) adds two.
    void RulesFG12_full_data() {
        QTest::addColumn<int>("exclusions");
        QTest::newRow("4096") << 4089;
        QTest::newRow("4097") << 4090;
    }
    void RulesFG12_full() {
        QFETCH(int, exclusions);
        const bool fits = exclusions == 4089;
        EnglishRig r;
        auto alpha = ruleWhen("61", "Alpha", {}, {trigger("cheer")});
        auto beta = ruleWhen("62", "Beta", {}, {trigger("cheer", nodes("A"))});
        alpha["actions"] = beta["actions"] = QJsonArray();
        alpha["enabled"] = beta["enabled"] = false;
        QJsonArray excluded;
        for (int i = 0; i < exclusions; ++i)
            excluded << "62";
        alpha["excluded_rule_refs"] = excluded;
        const auto read = QJsonDocument::fromJson(rulesOf("eb", {alpha, beta}).body);
        const auto rules = reply(200, read.toJson(QJsonDocument::Compact));
        QVERIFY(rules.body.size() < 65536);
        QCOMPARE(arrangingFirst(r, rules, 0, 0, 1), "");
        r.model.editCondition("arrange", "wrap_all");
        const auto held = conditionsAt(r) + waysAt(r);
        QCOMPARE(held, cheerLines("1 L|1.1 A") + wayDone("1", "rules.wrap_all", "1.1"));
        beta["triggers"] = QJsonArray{trigger("cheer", nodes("L1 A"))};
        QCOMPARE(
            answered(r, rules, 1, beta,
                     fits ? idle("ec", decided("61", "disabled") + ',' + decided("62", "disabled"))
                          : refusedBody("resource_limit", "rules.definitions")),
            "");
        QCOMPARE(saveAt(r),
                 QString("offered | Alpha | [Beta] / 2. Beta off / 100 /  / ") +
                     (fits ? "100 0 0:00:00 1:00:00 0 No | 1. Alpha: Off | 2. Beta: Off // [Save]"
                           : "no selection / The change exceeds a server limit. @-1.0 // "));
        QCOMPARE(conditionsAt(r) + waysAt(r), held);
        QCOMPARE(sentBy(r), "0 1 0");
    }

    // The largest trial and the largest save that the server reads, and one byte more of each.
    // Everything but the description is 784 bytes of the one and 844 of the other.
    void RulesFG13_large_data() {
        QTest::addColumn<int>("size");
        QTest::addColumn<QString>("sent"); // then
        QTest::addColumn<QString>("notice");
        QTest::newRow("draft 4096") << 3312 << "0 1 0" << " / guided.running /  // ";
        QTest::newRow("draft 4097") << 3313 << "0 0 0" << " / time.large /  // ";
        const auto hit = kHit.sliced(3).chopped(6);
        QTest::newRow("save 4096") << 3252 << "0 1 1" << hit + "time.saving";
        QTest::newRow("save 4097") << 3253 << "0 1 0" << hit + "time.large[Save]";
    }
    void RulesFG13_large() {
        QFETCH(int, size);
        QFETCH(QString, sent);
        QFETCH(QString, notice);
        const bool saving = QString(QTest::currentDataTag()).startsWith("save");
        const auto length = size - timerAuthorization().size();
        EnglishRig r;
        const auto rules = rulesWithMembers(cheerOnly(nodes("A")), "7332",
                                            {{0, "description", QString(length, 'x')}});
        QCOMPARE(arrangingFirst(r, rules, 0, 0), "");
        r.model.editCondition("arrange", "wrap_all");
        const auto held = conditionsAt(r) + waysAt(r);
        QCOMPARE(held, cheerLines("1 L|1.1 A") + wayDone("1", "rules.wrap_all", "1.1"));
        const auto alpha = triggered(rules, {trigger("cheer", nodes("L1 A"))});
        if (saving) {
            QCOMPARE(answered(r, rules, 0, alpha, acceptedBody(soloHit("fb"))), "");
            QCOMPARE(orderAt(r).section(" / ", 2), kHit);
            r.model.save();
        } else {
            r.model.edit("100");
            r.model.submit();
        }
        QCOMPARE(sentBy(r), sent);
        QCOMPARE(bool(r.draftPending), sent == u"0 1 0" && !saving);
        QCOMPARE(bool(r.savePending), sent == u"0 1 1");
        QCOMPARE(saveAt(r), kAlphaOn + " / 100" + notice);
        QCOMPARE(conditionsAt(r) + waysAt(r), held);
    }

    // The place in a refusal is that of the new tree, a link the condition it leads to. A link that
    // is not there is not believed. Every second one is an answer to the save.
    void RulesFG14_cited_data() {
        QTest::addColumn<QString>("cited");
        QTest::newRow("[0].all") << "1";
        QTest::newRow("[0].all[1]") << "1.2";
        QTest::newRow("[1].not") << "1.1.1";
        QTest::newRow("[3].any[1]") << "1.2.2";
        QTest::newRow("[0].all[2]") << "guided.trial_invalid /  // ";
        QTest::newRow("[3].any[2]") << " /  // time.unsure";
    }
    void RulesFG14_cited() {
        QFETCH(QString, cited);
        const QByteArray place = QTest::currentDataTag();
        const bool saving = place == "[0].all[1]" || place.startsWith("[3]"),
                   known = cited.startsWith('1');
        const auto refused =
            refusedBody("invalid_value", "rules.definitions[0].triggers[0].condition" + place);
        EnglishRig r;
        const auto rules = cheerOnly(nodes("Y1,3 !2 A Y4,5 B U"));
        const auto alpha = triggered(rules, {trigger("cheer", nodes("L1,3 !2 A Y4,5 B U"))});
        QCOMPARE(arrangingFirst(r, rules, 0, 0), "");
        r.model.editCondition("arrange", "use_all");
        const auto held = conditionsAt(r) + waysAt(r);
        QCOMPARE(held, cheerLines("1 L|1.1 !|1.1.1 A|1.2 Y|1.2.1 B|1.2.2 U") +
                           wayDone("1", "rules.use_all", "1"));
        QCOMPARE(answered(r, rules, 0, alpha, saving ? acceptedBody(soloMiss("fc")) : refused), "");
        if (saving) {
            QCOMPARE(orderAt(r).section(" / ", 2), kMiss);
            QCOMPARE(savedOf(r, orderOf(rules, "replace", 0, alpha)).size(), 32);
            QVERIFY(r.saveAnswer(reply(200, refused)) && r.rulesPending && r.rulesAnswer(rules));
        }
        if (known)
            QCOMPARE(citedAt(r), "0 false 1 " + cited);
        QCOMPARE(saveAt(r),
                 kAlphaOn + " / 100 / " +
                     (known ? QString(" / no selection / Invalid value. @0.0 // ") : cited));
        QCOMPARE(conditionsAt(r) + waysAt(r), held);
        QCOMPARE(sentBy(r), saving ? "0 1 1" : "0 1 0");
    }
};

QTEST_GUILESS_MAIN(DesktopClientTests)
#include "desktop_client_tests.moc"
