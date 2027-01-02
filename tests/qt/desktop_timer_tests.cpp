// SPDX-License-Identifier: GPL-3.0-or-later
// #1178 fixture-only examples and oracles: tests/fixtures/desktop/timer/README.md.
#include "desktop_restore_fixture.hpp"
#include "desktop_sign_out_fixture.hpp"
#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/timer_command_preview_model.hpp"
#include "subathon/desktop/timer_status_model.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaEnum>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

#include <initializer_list>

using namespace subathon::desktop;
using namespace std::chrono_literals;
using test::TimerRig;

namespace {

QJsonObject fixture(const char *name) {
    QFile file(QStringLiteral(SUBATHON_DESKTOP_TIMER_FIXTURES "/") + QString::fromLatin1(name));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Cannot read fixture %s: %s", name, qPrintable(file.errorString()));
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    if (!document.isObject())
        qFatal("Invalid fixture %s: %s", name, qPrintable(error.errorString()));
    return document.object();
}

QJsonObject example(const QJsonObject &fixtures, const QString &tag) {
    const auto value = fixtures.value(tag);
    if (!value.isObject())
        qFatal("Missing fixture example %s", qPrintable(tag));
    return value.toObject();
}

// Fixture tags spell the enum members in declaration order. These decoders belong to the
// fake, and the product models receive typed values only.
template <class Enum>
Enum named(const QJsonValue &value, std::initializer_list<const char *> names) {
    int index = 0;
    for (const char *name : names) {
        if (value.toString() == QString::fromLatin1(name))
            return static_cast<Enum>(index);
        ++index;
    }
    qFatal("Unknown enum in timer fixture: %s", qPrintable(value.toString()));
}

template <class Convert>
auto optional(const QJsonObject &object, const char *key, Convert convert)
    -> std::optional<decltype(convert(QJsonValue{}))> {
    const auto value = object.value(QLatin1StringView(key));
    if (value.isUndefined())
        return std::nullopt;
    return convert(value);
}

TimerDuration duration(const QJsonValue &value) { return TimerDuration(value.toInteger()); }
bool boolean(const QJsonValue &value) { return value.toBool(); }

template <class Convert>
auto limit(const QJsonObject &object, const char *key, Convert convert)
    -> TimerLimit<decltype(convert(QJsonValue{}))> {
    using Value = decltype(convert(QJsonValue{}));
    return optional(object, key, [&](const auto &value) -> std::variant<DisabledTimerLimit, Value> {
        if (value.isNull())
            return DisabledTimerLimit{};
        return convert(value);
    });
}

QDateTime utc(const QJsonValue &value) {
    const auto time = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
    if (!time.isValid() || time.timeSpec() != Qt::UTC)
        qFatal("Invalid UTC time in timer fixture: %s", qPrintable(value.toString()));
    return time;
}

TimerDisconnectStatus disconnect(const QJsonObject &object) {
    return {
        optional(object, "signal",
                 [](const auto &v) {
                     return named<TimerSignalState>(v, {"Available", "Unavailable", "Unknown"});
                 }),
        optional(object, "configured", duration),
        optional(object, "pending", duration),
        optional(object, "established", boolean),
    };
}

TimerSchedule schedule(const QJsonValue &value) {
    const auto object = value.toObject();
    return {
        optional(
            object, "localTime",
            [](const auto &v) { return QTime::fromString(v.toString(), QStringLiteral("HH:mm")); }),
        optional(object, "timeZone", [](const auto &v) { return v.toString(); }),
        optional(object, "gap",
                 [](const auto &v) { return named<TimerGapPolicy>(v, {"Shift", "Skip"}); }),
        optional(object, "repeat",
                 [](const auto &v) { return named<TimerRepeatPolicy>(v, {"Once", "Twice"}); }),
        optional(object, "occurrences",
                 [](const auto &v) {
                     QList<QDateTime> instants;
                     for (const auto entry : v.toArray())
                         instants.append(utc(entry));
                     return instants;
                 }),
    };
}

TimerSnapshot snapshot(const QJsonObject &object) {
    return {
        optional(object, "observation", utc),
        optional(object, "clock", duration),
        optional(object, "lifecycle",
                 [](const auto &v) {
                     return named<TimerLifecycle>(v, {"Ready", "Active", "Finished"});
                 }),
        optional(object, "phase",
                 [](const auto &v) { return named<TimerPhase>(v, {"Main", "Grace"}); }),
        optional(object, "waiting", boolean),
        optional(object, "main", duration),
        optional(object, "grace", duration),
        optional(object, "holds",
                 [](const auto &v) {
                     std::set<TimerHold> holds;
                     for (const auto entry : v.toArray())
                         holds.insert(
                             named<TimerHold>(entry, {"Manual", "Scheduled", "Offline",
                                                      "ClientDisconnect", "Recovery", "Other"}));
                     return holds;
                 }),
        limit(object, "cap", duration),
        limit(object, "hardEnd", utc),
        optional(object, "endMode",
                 [](const auto &v) {
                     return named<TimerEndMode>(v, {"Immediate", "Grace", "Confirm"});
                 }),
        optional(object, "graceDuration", duration),
        optional(object, "graceBudget",
                 [](const auto &v) { return named<TimerGraceBudget>(v, {"Fresh", "Shared"}); }),
        optional(object, "unusedShared", duration),
        disconnect(object.value("offline").toObject()),
        disconnect(object.value("clientDisconnect").toObject()),
        optional(object, "unknownTimeout", duration),
        optional(object, "schedule", schedule),
        optional(object, "downtime",
                 [](const auto &v) {
                     return named<TimerDowntime>(v, {"CountElapsed", "Freeze", "Review"});
                 }),
        optional(object, "checkpointInterval", duration),
        optional(object, "recoveryGap", duration),
    };
}

TimerCapConsequence consequence(const QJsonValue &value) {
    const auto fields = value.toArray();
    return {duration(fields.at(0)), duration(fields.at(1)), fields.at(2).toBool(),
            fields.at(3).toBool()};
}

TimerCommandPreview scriptedPreview(const QJsonObject &object) {
    return {
        snapshot(example(object, QStringLiteral("current"))),
        snapshot(example(object, QStringLiteral("proposed"))),
        optional(object, "currentDebt", duration),
        optional(object, "proposedDebt", duration),
        optional(object, "groups",
                 [](const auto &v) {
                     QList<TimerGroupPreview> groups;
                     for (const auto entry : v.toArray()) {
                         const auto fields = entry.toArray();
                         groups.append({fields.at(0).toString(),
                                        named<TimerGroupState>(fields.at(1),
                                                               {"Pending", "Resumed", "Deferred",
                                                                "Skipped", "Held", "Performed"})});
                     }
                     return groups;
                 }),
        optional(object, "recovery",
                 [](const auto &v) {
                     const auto fields = v.toArray();
                     return TimerRecoveryPreview{duration(fields.at(0)), duration(fields.at(1)),
                                                 duration(fields.at(2))};
                 }),
        optional(object, "capWarning",
                 [](const auto &v) {
                     const auto fields = v.toArray();
                     return TimerCapPreview{consequence(fields.at(0)), consequence(fields.at(1)),
                                            consequence(fields.at(2))};
                 }),
        optional(object, "adjustmentHeld", boolean),
    };
}

TimerCommandResult scriptedResult(const QJsonObject &object) {
    return {
        named<TimerCommandOutcome>(object.value("outcome"), {"Current", "Stale", "Rejected"}),
        optional(object, "code", [](const auto &v) { return v.toInt(); }),
        object.value("detail").toString(),
    };
}

struct FakeClock {
    TimerDuration now = 3000ms;
    void advance(TimerDuration by) { now += by; }
};

class ScriptedCommands : public TimerCommandSource {
  public:
    ScriptedCommands(QList<TimerCommandPreview> replies, TimerCommandResult result)
        : replies_(std::move(replies)), result_(std::move(result)) {}

    TimerCommandPreview preview(const TimerCommandRequest &request) override {
        previews.append(request);
        if (replies_.isEmpty())
            return {};
        return replies_.takeFirst();
    }

    TimerCommandResult result(const TimerCommandRequest &request) override {
        results.append(request);
        return result_;
    }

    QList<TimerCommandRequest> previews;
    QList<TimerCommandRequest> results;

  private:
    QList<TimerCommandPreview> replies_;
    TimerCommandResult result_;
};

struct StatusStep {
    // A null tag keeps refreshing the previously accepted sample.
    const char *sample;
    TimerDuration elapsed;
    std::optional<TimerStatus> status;
    std::optional<TimerDuration> main;
    std::optional<TimerDuration> grace;
};

void statusRows() { QTest::addColumn<QList<StatusStep>>("steps"); }

void statusRow(const char *tag, std::initializer_list<StatusStep> steps) {
    QTest::newRow(tag) << QList<StatusStep>(steps);
}

void previewRow(const char *tag, TimerCommand command, quint64 revision = 7) {
    QTest::newRow(tag) << TimerCommandRequest{
        QStringLiteral("demo/ Preview ") + QString::fromLatin1(tag), revision, std::move(command)};
}

TimerPendingGroupChoice groupA(TimerPendingChoice choice) {
    return {QStringLiteral("group-a"), choice};
}

// #1600. A read of api.timer-adjustment.v1: what the lifecycle reply says, and a revision. Its
// first byte is the mask of the pauses, 01 for a manual one.
const QByteArray kRevision(66, '0'), kNewer = "00" + QByteArray(64, '1');
const QByteArray kHeld = "01" + QByteArray(64, '0'), kHeldNewer = "01" + QByteArray(64, '1');
HttpReply adjusted(const HttpReply &timer = test::active(),
                   const QByteArray &revision = kRevision) {
    return test::reply(200, "{\"timer\":" + timer.body + ",\"revision\":\"" + revision + "\"}");
}
HttpReply held(const char *mainMs, const QByteArray &revision = kHeld, const char *phase = "main") {
    const QJsonArray manual{"manual"};
    return adjusted(
        test::active({{"main_ms", mainMs}, {"phase", phase}, {"pause_reasons", manual}}), revision);
}
// An answer with requested, Main, repaid, added, limited by the cap and unapplied.
HttpReply corrected(const QString &amounts, const char *disposition = "accepted",
                    const char *prerequisite = "none") {
    const auto n = amounts.split(' ');
    const QJsonObject adjustment{{"requested_ms", n[0]},   {"main_adjustment_ms", n[1]},
                                 {"debt_repaid_ms", n[2]}, {"debt_added_ms", n[3]},
                                 {"cap_limited_ms", n[4]}, {"unapplied_ms", n[5]}};
    const QJsonObject body{{"disposition", disposition},
                           {"prerequisite", prerequisite},
                           {"adjustment", adjustment},
                           {"warning", QJsonValue::Null}};
    return test::reply(200, QJsonDocument(body).toJson());
}

// The number format until the end of a row.
[[nodiscard]] auto useLocale(QLocale::Language language) {
    auto restore = qScopeGuard([before = QLocale()] { QLocale::setDefault(before); });
    QLocale::setDefault(language);
    return restore;
}

// The password once more while signed in, which is another sign-in.
bool enterAgain(TimerRig &f, char digit = '1') {
    f.server.loginReplies = {test::loginAgain(digit)};
    f.wire.bearer = test::bearerAgain(digit);
    return f.login.renew(QString(8, 'p')) == LoginModel::Renewal::Renewed;
}

HttpReply conflict() { return test::reply(409, test::example("failure-conflict.json")); }

// The corrections by name, so that the rows compile without them. A reason is never printed.
struct CorrectionRig : TimerRig {
    explicit CorrectionRig(QStringList offers = {"api.timer-adjustment.v1"})
        : TimerRig(test::negotiatedWith(offers << "api.login.v1" << "api.timer-lifecycle.v1")) {}
    // Answers the read that is out, on whichever route.
    bool read(const HttpReply &reply) {
        return wire.pending && !wire.overlap && wire.calls.last().authorized &&
               wire.calls.last().body.isEmpty() && wire.answer(reply);
    }
    bool open(const HttpReply &reply = adjusted()) {
        signIn();
        return read(reply);
    }
    bool act(const char *name) { return QMetaObject::invokeMethod(&timer, name); }
    bool confirm(TimerViewModel::RemovalPolicy choice) {
        return QMetaObject::invokeMethod(&timer, "confirmRemoval", choice);
    }
    // The choice by its name.
    bool confirm(const char *name) {
        using Policy = TimerViewModel::RemovalPolicy;
        bool known = false;
        const auto value = QMetaEnum::fromType<Policy>().keyToValue(name, &known);
        return known && confirm(Policy(value));
    }
    bool ask(const char *name, const QString &duration, const QString &reason = {}) {
        return QMetaObject::invokeMethod(&timer, name, Q_ARG(QString, duration),
                                         Q_ARG(QString, reason));
    }
    bool add(const QString &duration) { return ask("addTime", duration); }
    bool can(const char *what) const { return timer.property(what).toBool(); }
    bool free() const { return can("canCorrect") && !can("canRetryCorrection"); }
    // The state, the catalog ID and what is shown: requested, Main, repaid, limited, unapplied.
    QString shown() const {
        QStringList all{timer.property("correctionState").toString()};
        all << timer.property("correctionMessageId").toString();
        const auto amounts = timer.property("correctionAmounts").toMap();
        for (const auto &name : {"requested", "main", "repaid", "limited", "unapplied"})
            all << (amounts.isEmpty() ? QString() : amounts.value(name, "-").toString());
        return all.join(' ').simplified();
    }
    // The new time debt that is shown.
    QString added() const {
        return timer.property("correctionAmounts").toMap().value("added", "-").toString();
    }
    // What the last request says of a removal of more than is left.
    QString policy() const {
        const auto request = QJsonDocument::fromJson(wire.calls.last().body);
        return request["payload"]["negative_policy"].toString();
    }
    // The operation of the correction that is out, if it asks for exactly this.
    QString sent(const QString &ms, const QByteArray &revision = kRevision,
                 const QByteArray &reason = {}, const QString &policy = "stop_at_zero") const {
        const auto &[kind, authorized, body] = wire.calls.last();
        const auto id = QJsonDocument::fromJson(body)["operation_id"].toString();
        QJsonObject payload{{"kind", "signed_delta"}, {"requested_ms", ms}};
        if (ms.startsWith('-'))
            payload["negative_policy"] = policy;
        QJsonObject expected{{"operation_id", id},
                             {"expected_revision", QString::fromLatin1(revision)},
                             {"payload", payload}};
        if (!reason.isEmpty())
            expected["reason"] = QString::fromLatin1(reason);
        const bool exact = QJsonDocument::fromJson(body).object() == expected &&
                           body.count(':') == expected.size() + payload.size();
        static const QRegularExpression hex(QRegularExpression::anchoredPattern("[0-9a-f]{32}"));
        return wire.pending && !wire.overlap && authorized && exact && hex.match(id).hasMatch() &&
                       kind > TimerTransport::Kind::ManualPause
                   ? id
                   : QString();
    }
};

// #2069. A read of api.timer-debt.v1: a correction read with the outstanding balance.
HttpReply owing(const QByteArray &debt, const HttpReply &timer = test::active(),
                const QByteArray &revision = kRevision) {
    auto answer = adjusted(timer, revision);
    answer.body.insert(answer.body.size() - 1, ",\"time_debt_ms\":\"" + debt + '"');
    return answer;
}

// Signed in, with English numbers. The sign-out is a base, as the login uses it at its own end.
struct DebtRig : test::SignOutPeer, CorrectionRig {
    decltype(useLocale(QLocale::English)) locale = useLocale(QLocale::English);
    QStringList lines; // what was shown about the debt after each answer
    explicit DebtRig(const QStringList &offers = {"api.timer-adjustment.v1", "api.timer-debt.v1"})
        : CorrectionRig(offers) {
        login.bindSignOut(*this);
        signIn();
    }
    // The state in the shape of the last read. Only the new one holds the debt.
    HttpReply state(const QByteArray &debt, const HttpReply &sample = test::active(),
                    const QByteArray &revision = kRevision) const {
        const auto kind = wire.calls.last().kind;
        return kind == TimerTransport::Kind::Read             ? sample
               : kind == TimerTransport::Kind::AdjustmentRead ? adjusted(sample, revision)
                                                              : owing(debt, sample, revision);
    }
    // Answers the read that is out or that of the next poll.
    bool tell(const QByteArray &debt, const HttpReply &sample = test::active(),
              const QByteArray &revision = kRevision) {
        if (!wire.pending)
            wake.advance(1s);
        const bool done = wire.pending && read(state(debt, sample, revision));
        lines << owed();
        return done;
    }
    void rejoin(const QStringList &offers) {
        server.replies = {test::negotiatedWith(offers)};
        connection.transportLost();
    }
    // The amount or that it is unknown, and whether the event is over.
    QString owed() const {
        const auto debt = timer.property("debt").toMap();
        QStringList all{debt["duration"].toString()};
        for (const auto *flag : {"unknown", "finished"})
            all << (debt[flag].toBool() ? flag : "");
        return all.join(' ').simplified();
    }
};

// #501, F1 and F2: lets the model follow the chosen format, and says whether it can.
template <class Model> bool follow(Model &model, LanguageModel &language) {
    if constexpr (requires { model.setLanguageModel(language); }) {
        model.setLanguageModel(language);
        return true;
    }
    return false;
}
// What tells a page that this property has changed.
QMetaMethod signalOf(const QObject &model, const char *property) {
    const auto *meta = model.metaObject();
    return meta->property(meta->indexOfProperty(property)).notifySignal();
}

} // namespace

class DesktopTimerTests : public QObject {
    Q_OBJECT

  private slots:
    void T01_capabilityAndSession() {
        for (const auto &id : {"api.timer-lifecycle.v10", "api.timer-editorial.v1"}) {
            TimerRig off(test::timerCapabilities(id));
            off.signIn();
            QCOMPARE(off.login.state(), LoginModel::State::SignedIn);
            off.timer.start();
            off.wake.advance(1s);
            QVERIFY(!off.timer.visible() && off.noCommands() && off.wire.calls.isEmpty());
        }
        TimerRig f;
        f.timer.start();
        f.wake.advance(1s);
        QVERIFY(!f.timer.visible() && f.noCommands() && f.wire.calls.isEmpty());
        f.signIn();
        QCOMPARE(f.wire.calls.size(), 1);
        QVERIFY(f.wire.read(test::ready()));
        QVERIFY(f.timer.visible() && f.timer.canStart());
        QVERIFY(!f.timer.canPause() && !f.timer.canResume() && !f.timer.canRetry());
        QCOMPARE(f.timer.statusId(), "timer.status.ready");
        QVERIFY(f.timer.countdownText().isEmpty() && !f.timer.view().displayedMain);
    }

    void T02_localProjectionAndPollDeadline() {
        TimerRig f;
        f.signIn();
        QCOMPARE(f.wire.calls.size(), 1);
        QVERIFY(f.wire.read(test::active()));
        QCOMPARE(f.timer.countdownText(), "1:00:00");
        f.wake.advance(250ms);
        QCOMPARE(f.timer.view().displayedMain, 3599750ms);
        QCOMPARE(f.timer.countdownText(), "0:59:59");
        f.wake.advance(749ms);
        QCOMPARE(f.timer.view().displayedMain, 3599001ms);
        QCOMPARE(f.timer.view().displayedGrace, 120000ms);
        QCOMPARE(f.timer.countdownText(), "0:59:59");
        QCOMPARE(f.wire.calls.size(), 1);
        f.wake.advance(1ms);
        QCOMPARE(f.wire.calls.size(), 2);
        QVERIFY(f.wire.reading());
    }

    void T03_sameObservationKeepsAnchor() {
        TimerRig f;
        QVERIFY(f.observe(test::active()));
        f.wake.advance(1s);
        QVERIFY(f.wire.read(test::active()));
        f.wake.advance(500ms);
        QCOMPARE(f.timer.view().displayedMain, 3598500ms);
        QCOMPARE(f.timer.countdownText(), "0:59:58");
        f.wake.advance(3500ms);
        QCOMPARE(f.wire.calls.size(), 3);
        QVERIFY(f.wire.read(test::active({{"main_ms", "3595000"}, {"observed_utc_ms", "6000"}})));
        QCOMPARE(f.timer.view().displayedMain, 3595000ms);
        QCOMPARE(f.timer.countdownText(), "0:59:55");
        f.wake.advance(250ms);
        QCOMPARE(f.timer.view().displayedMain, 3594750ms);
        QCOMPARE(f.timer.countdownText(), "0:59:54");
    }

    void T04_onlyServerChangesPhaseAndLifecycle() {
        TimerRig f;
        QVERIFY(f.observe(test::active({{"main_ms", "200"}, {"grace_ms", "1000"}})));
        f.wake.advance(400ms);
        QCOMPARE(f.timer.view().displayedMain, 0ms);
        QCOMPARE(f.timer.view().displayedGrace, 1000ms);
        QCOMPARE(f.timer.statusId(), "timer.status.running");
        QCOMPARE(f.timer.phaseId(), "timer.phase.main");
        QCOMPARE(f.timer.countdownText(), "0:00:00");
        f.wake.advance(600ms);
        QVERIFY(f.wire.read(test::active({{"main_ms", "0"}, {"phase", "grace"},
                                          {"grace_ms", "1000"}, {"observed_utc_ms", "2000"}})));
        QCOMPARE(f.timer.countdownText(), "0:00:01");
        f.wake.advance(250ms);
        QCOMPARE(f.timer.view().displayedGrace, 750ms);
        QCOMPARE(f.timer.statusId(), "timer.status.grace");
        QCOMPARE(f.timer.phaseId(), "timer.phase.grace");
        QCOMPARE(f.timer.countdownText(), "0:00:00");
        f.wake.advance(750ms);
        QVERIFY(f.wire.read(test::finished()));
        QCOMPARE(f.timer.statusId(), "timer.status.finished");
        QVERIFY(f.noCommands());
    }

    void T05_reasonsAndConfirmationFreeze() {
        TimerRig f;
        const QJsonArray reasons{"manual", "schedule", "stream_offline",
                                 "designated_client_disconnected", "recovery_review",
                                 "stream_status_unknown"};
        QVERIFY(f.observe(test::active({{"pause_reasons", reasons}})));
        f.wake.advance(1s);
        QCOMPARE(f.timer.view().displayedMain, 3600000ms);
        QCOMPARE(f.timer.statusId(), "timer.status.paused");
        const QStringList labels{"timer.reason.manual", "timer.reason.schedule",
                                 "timer.reason.stream_offline",
                                 "timer.reason.designated_client_disconnected",
                                 "timer.reason.recovery_review", "timer.reason.stream_status_unknown"};
        QCOMPARE(f.timer.reasonIds(), labels);
        QVERIFY(f.wire.read(test::active({{"main_ms", "0"}, {"awaiting_confirmation", true},
                                          {"observed_utc_ms", "2000"}})));
        f.wake.advance(500ms);
        QCOMPARE(f.timer.statusId(), "timer.status.awaiting_confirmation");
        QVERIFY(f.timer.reasonIds().isEmpty());
        QCOMPARE(f.timer.view().displayedMain, 0ms);
        QCOMPARE(f.timer.view().displayedGrace, 120000ms);
        QVERIFY(f.timer.metaObject()->indexOfMethod("confirmFinish()") < 0);
    }

    void T06_strictReadAndExactMaximum() {
        auto duplicate = test::active();
        duplicate.body.insert(1, R"("main_ms":"1",)");
        auto missingPhase = test::active();
        auto state = QJsonDocument::fromJson(missingPhase.body).object();
        state.remove("phase");
        missingPhase.body = QJsonDocument(state).toJson(QJsonDocument::Compact);
        const QList<HttpReply> invalid{
            duplicate, test::active({{"extra", true}}),
            missingPhase,
            test::active({{"main_ms", 1}}), test::active({{"grace_ms", QJsonValue::Null}}),
            test::active({{"main_ms", "01"}}), test::active({{"main_ms", "-1"}}),
            test::active({{"main_ms", "9223372036854775808"}}), test::active({{"phase", "main2"}}),
            test::active({{"pause_reasons", QJsonArray{"manual2"}}}),
            test::active({{"pause_reasons", QJsonArray{"manual", "manual"}}}),
            test::active({{"pause_reasons", QJsonArray{"schedule", "manual"}}})};
        for (const auto &bad : invalid) {
            TimerRig f;
            QVERIFY(f.observe(test::active({{"main_ms", "9223372036854775807"}})));
            QCOMPARE(f.timer.view().displayedMain, TimerDuration::max());
            QCOMPARE(f.timer.countdownText(), "2562047788015:12:55");
            QVERIFY(f.timer.canPause());
            f.wake.advance(1s);
            QVERIFY(f.wire.read(bad));
            QCOMPARE(f.timer.readErrorId(), "timer.error.protocol");
            QVERIFY(f.timer.countdownText().isEmpty() && !f.timer.view().sample && f.noCommands());
            f.timer.pause();
            QCOMPARE(f.wire.calls.size(), 2);
        }
    }

    void T07_startOnceThenRead() {
        TimerRig f;
        QVERIFY(f.observe(test::ready()));
        f.timer.start();
        f.timer.start();
        QCOMPARE(f.wire.calls.size(), 2);
        QVERIFY(f.timer.busy() && !f.wire.command().isEmpty());
        QCOMPARE(f.timer.view().status, TimerStatus::Ready);
        QVERIFY(f.wire.answer(test::disposition("started")));
        QCOMPARE(f.timer.commandMessageId(), "timer.command.started");
        QCOMPARE(f.timer.view().status, TimerStatus::Ready);
        QVERIFY(f.wire.read(test::active()));
        QCOMPARE(f.timer.view().status, TimerStatus::Running);
        QCOMPARE(f.timer.view().displayedMain, 3600000ms);
        QCOMPARE(f.wire.calls.size(), 3);
    }

    void T08_manualTargetsAndDistinctIds() {
        TimerRig f;
        QVERIFY(f.observe(test::active()));
        QVERIFY(f.timer.canPause() && !f.timer.canResume() && !f.timer.canStart());
        f.timer.pause();
        const auto pause = f.wire.command(true);
        QVERIFY(!pause.isEmpty());
        QVERIFY(f.wire.answer(test::disposition("applied")));
        QVERIFY(f.wire.read(test::paused()));
        QCOMPARE(f.timer.view().status, TimerStatus::Paused);
        QCOMPARE(f.timer.view().displayedMain, 3598000ms);
        QVERIFY(f.timer.canResume() && !f.timer.canPause());
        f.timer.resume();
        const auto resume = f.wire.command(false);
        QVERIFY(!resume.isEmpty() && resume != pause);
        QVERIFY(f.wire.answer(test::disposition("applied")));
        QVERIFY(f.wire.read(test::resumed()));
        QCOMPARE(f.timer.view().status, TimerStatus::Running);
        QCOMPARE(f.timer.view().displayedMain, 3598000ms);
        QCOMPARE(f.wire.calls.size(), 5);
    }

    void T09_resumeLeavesSchedule() {
        TimerRig f;
        QVERIFY(f.observe(test::active({{"pause_reasons", QJsonArray{"manual", "schedule"}}})));
        QVERIFY(f.timer.canResume());
        f.timer.resume();
        QVERIFY(!f.wire.command(false).isEmpty());
        QVERIFY(f.wire.answer(test::disposition("applied")));
        QVERIFY(f.wire.read(test::active({{"pause_reasons", QJsonArray{"schedule"}},
                                          {"observed_utc_ms", "2000"}})));
        f.wake.advance(500ms);
        QCOMPARE(f.timer.reasonIds(), QStringList{"timer.reason.schedule"});
        QCOMPARE(f.timer.view().status, TimerStatus::Paused);
        QCOMPARE(f.timer.view().displayedMain, 3600000ms);
        QVERIFY(!f.timer.canResume());
        f.timer.resume();
        QCOMPARE(f.wire.calls.size(), 3);
    }

    void T10_deadlineRefusal() {
        TimerRig f;
        QVERIFY(f.observe(test::ready()));
        f.timer.start();
        QVERIFY(!f.wire.command().isEmpty());
        const auto refused = test::example("timer-lifecycle-start-deadline-reached.json");
        QVERIFY(f.wire.answer(test::reply(200, refused)));
        QVERIFY(f.wire.read(test::ready()));
        QCOMPARE(f.timer.commandMessageId(), "timer.command.deadline_reached");
        QCOMPARE(f.timer.view().status, TimerStatus::Ready);
        QVERIFY(!f.timer.canRetry() && f.timer.countdownText().isEmpty());
        f.wake.advance(1s);
        QCOMPARE(f.wire.calls.size(), 4);
        QVERIFY(f.wire.reading());
    }

    void T11_overtakenCommands() {
        struct Case {
            QString disposition;
            QString message;
            HttpReply next;
            TimerStatus status;
        };
        const QList<Case> cases{
            {"already_started", "timer.command.already_started", test::active(), TimerStatus::Running},
            {"unchanged", "timer.command.unchanged", test::paused(), TimerStatus::Paused},
            {"not_started", "timer.command.not_started", test::ready(), TimerStatus::Ready},
            {"finished", "timer.command.finished", test::finished(), TimerStatus::Finished}};
        for (const auto &row : cases) {
            TimerRig f;
            const bool start = row.disposition == "already_started";
            QVERIFY(f.observe(start ? test::ready() : test::active()));
            if (start)
                f.timer.start();
            else
                f.timer.pause();
            QVERIFY(!(start ? f.wire.command() : f.wire.command(true)).isEmpty());
            QVERIFY(f.wire.answer(test::disposition(row.disposition)));
            QCOMPARE(f.timer.view().status, start ? TimerStatus::Ready : TimerStatus::Running);
            QVERIFY(f.wire.read(row.next));
            QCOMPARE(f.timer.view().status, row.status);
            QCOMPARE(f.timer.commandMessageId(), row.message);
            QVERIFY(!f.timer.canRetry());
        }
    }

    void T12_unavailableRequiresReadAndExplicitRetry() {
        TimerRig f;
        QVERIFY(f.observe(test::ready()));
        f.timer.start();
        const auto id = f.wire.command();
        QVERIFY(!id.isEmpty());
        const auto body = f.wire.calls.last().body;
        QVERIFY(f.wire.answer(test::unavailable()));
        QCOMPARE(f.timer.commandMessageId(), "timer.command.unconfirmed");
        QVERIFY(!f.timer.canRetry());
        f.timer.retry();
        f.timer.start();
        QVERIFY(f.wire.read(test::unavailable()));
        QVERIFY(!f.timer.canRetry());
        QCOMPARE(f.timer.readErrorId(), "timer.error.unavailable");
        QCOMPARE(f.timer.commandMessageId(), "timer.command.unconfirmed");
        f.timer.retry();
        QCOMPARE(f.wire.calls.size(), 3);
        f.wake.advance(1s);
        QVERIFY(f.wire.read(test::ready()));
        QVERIFY(f.timer.canRetry());
        QCOMPARE(f.wire.calls.size(), 4);
        f.timer.retry();
        QCOMPARE(f.wire.calls.size(), 5);
        QVERIFY(f.wire.command() == id && f.wire.calls.last().body == body);
    }

    void T13_observedPauseRetiresUnknownAttempt() {
        TimerRig f;
        QVERIFY(f.observe(test::active()));
        f.timer.pause();
        QVERIFY(!f.wire.command(true).isEmpty());
        QVERIFY(f.wire.answer(test::unknownOutcome()));
        QCOMPARE(f.timer.commandMessageId(), "timer.command.unconfirmed");
        QVERIFY(f.wire.read(test::paused()));
        QVERIFY(!f.timer.canRetry() && f.timer.canResume());
        QVERIFY(f.timer.commandMessageId() != "timer.command.applied");
        f.timer.retry();
        QCOMPARE(f.wire.calls.size(), 3);
        f.wake.advance(1s);
        QVERIFY(f.wire.read(test::resumed()));
        QVERIFY(!f.timer.canRetry());
        QCOMPARE(f.wire.calls.size(), 4);
    }

    void T14_lostReplyRetryAfterReconnect() {
        TimerRig f;
        QVERIFY(f.observe(test::active()));
        f.timer.pause();
        const auto id = f.wire.command(true);
        QVERIFY(!id.isEmpty());
        const auto body = f.wire.calls.last().body;
        QVERIFY(f.wire.answer(TransportFailure{}));
        QCOMPARE(f.server.calls.size(), 3);
        QCOMPARE(f.server.calls.last().path, "/api/v1/negotiate");
        QCOMPARE(f.timer.commandMessageId(), "timer.command.unconfirmed");
        QVERIFY(!f.timer.canRetry());
        QVERIFY(f.wire.read(test::active()));
        QCOMPARE(f.wire.calls.size(), 3);
        QVERIFY(f.timer.canRetry());
        f.timer.retry();
        QVERIFY(f.wire.command(true) == id && f.wire.calls.last().body == body);
        QVERIFY(f.wire.answer(test::disposition("applied")));
        QVERIFY(f.wire.read(test::paused()));
        QCOMPARE(f.timer.view().status, TimerStatus::Paused);
        QVERIFY(!f.timer.canRetry());
        QCOMPARE(f.wire.calls.size(), 5);
    }

    void T15_commandAndReadDeniedSeparately() {
        TimerRig f;
        const auto denied = test::reply(403, test::example("failure-not-authorized.json"));
        QVERIFY(f.observe(test::ready()));
        f.timer.start();
        QVERIFY(!f.wire.command().isEmpty());
        QVERIFY(f.wire.answer(denied));
        QCOMPARE(f.timer.view().status, TimerStatus::Ready);
        QVERIFY(f.wire.read(test::active()));
        QCOMPARE(f.timer.commandMessageId(), "timer.command.denied");
        QCOMPARE(f.timer.view().status, TimerStatus::Running);
        QVERIFY(f.timer.readErrorId().isEmpty() && !f.timer.canRetry());
        f.wake.advance(1s);
        QVERIFY(f.wire.read(denied));
        QCOMPARE(f.timer.readErrorId(), "timer.error.denied");
        QVERIFY(f.timer.countdownText().isEmpty() && !f.timer.view().sample && f.noCommands());
        QCOMPARE(f.login.state(), LoginModel::State::SignedIn);
        f.timer.pause();
        QCOMPARE(f.wire.calls.size(), 4);
    }

    void T16_revokedSessionStopsPolling() {
        TimerRig f;
        QVERIFY(f.observe(test::active()));
        QVERIFY(f.timer.visible() && !f.login.authorizationValue().isEmpty());
        f.wake.advance(1s);
        const auto body = test::example("failure-not-authorized.json");
        QVERIFY(f.wire.read(test::reply(401, body, "application/json",
                                        {R"(WWW-Authenticate: Bearer realm="subathon")"})));
        QVERIFY(!f.timer.visible() && f.noCommands() && !f.timer.view().sample);
        QVERIFY(f.login.authorizationValue().isEmpty() && f.login.canSignIn());
        QVERIFY(!f.wake.scheduled());
        f.wake.advance(5s);
        QCOMPARE(f.wire.calls.size(), 2);
        f.signIn();
        QCOMPARE(f.wire.calls.size(), 3);
        QVERIFY(f.wire.reading());
    }

    void T17_transportGraceAndRecovery() {
        TimerRig f;
        QVERIFY(f.observe(test::active()));
        f.server.replies.clear();
        f.wake.advance(1s);
        QVERIFY(f.wire.read(TransportFailure{}));
        QCOMPARE(f.connection.state(), ConnectionState::Offline);
        f.wake.advance(2000ms);
        f.reconnect.advance(2s);
        QCOMPARE(f.connection.state(), ConnectionState::Reconnecting);
        QVERIFY(f.timer.visible() && f.noCommands());
        QCOMPARE(f.timer.view().displayedMain, 3597000ms);
        QCOMPARE(f.timer.countdownText(), "0:59:57");
        f.timer.pause();
        f.wake.advance(1ms);
        QVERIFY(f.timer.countdownText().isEmpty() && f.noCommands());
        QCOMPARE(f.wire.calls.size(), 2);
        f.server.replies = {test::timerCapabilities()};
        f.reconnect.advance(2s);
        QCOMPARE(f.connection.state(), ConnectionState::Connected);
        QVERIFY(f.wire.read(test::paused()));
        QCOMPARE(f.timer.view().status, TimerStatus::Paused);
        QCOMPARE(f.timer.view().displayedMain, 3598000ms);
        QCOMPARE(f.timer.countdownText(), "0:59:58");
        QCOMPARE(f.wire.calls.size(), 3);
    }

    void T18_slowReadAndLateOldSession() {
        TimerRig f;
        QVERIFY(f.observe(test::active()));
        f.wake.advance(1s);
        QVERIFY(f.wire.read(test::active()));
        f.wake.advance(1s);
        QVERIFY(f.wire.reading());
        f.wake.advance(1s);
        f.wake.advance(1s);
        QCOMPARE(f.timer.countdownText(), "0:59:56");
        f.wake.advance(1ms);
        QVERIFY(f.timer.countdownText().isEmpty() && f.noCommands());
        QCOMPARE(f.wire.calls.size(), 3);
        QVERIFY(f.wire.reading());
        f.login.invalidateSession();
        f.connection.transportLost();
        f.signIn();
        QVERIFY(f.wire.late && f.wire.reading());
        std::exchange(f.wire.late, {})(test::paused());
        QVERIFY(!f.timer.view().sample && f.noCommands());
        QVERIFY(f.wire.read(test::ready()));
        QCOMPARE(f.timer.view().status, TimerStatus::Ready);
        QCOMPARE(f.wire.calls.size(), 4);
    }

    // #1666, M1-M3: Main as its share of a maximum, on the dial's 270 degrees.
    void M1_shareOfTheLongestTimes() {
        TimerRig f;
        const QString twice = "9223372036854775806";
        QVERIFY(f.observe(test::active({{"main_ms", "4611686018427387903"}})));
        for (const auto &[wait, degrees] :
             {std::pair(0ms, 135), {1ms, 134}, {2999ms, 134}, {1ms, -1}}) {
            f.wake.advance(wait);
            QCOMPARE(f.timer.sweepOf(twice), degrees);
        }
    }

    void M2_shareAtItsEnds() {
        for (const auto &[main, degrees] :
             {std::pair(0, 0), {1, 1}, {3599999, 269}, {3600000, 270}, {3600001, 270}}) {
            TimerRig f;
            QVERIFY(f.observe(test::active({{"main_ms", QString::number(main)}})));
            QCOMPARE(f.timer.sweepOf("3600000"), degrees);
            QCOMPARE(f.timer.view().displayedMain, TimerDuration(main));
        }
    }

    void M3_shareOfEveryState() {
        const QJsonObject half{{"main_ms", "1800000"}, {"pause_reasons", QJsonArray{"schedule"}}};
        const QJsonObject ended{{"main_ms", "1800000"}, {"lifecycle", "finished"}};
        QJsonObject grace{{"main_ms", "0"}, {"phase", "grace"}};
        const auto running = test::active(grace);
        grace.insert("pause_reasons", QJsonArray{"schedule"});
        const auto waiting = test::active({{"main_ms", "0"}, {"awaiting_confirmation", true}});
        using Row = std::pair<HttpReply, int>;
        for (const auto &[sample, degrees] :
             {Row(test::ready(), -1), Row(test::active(half), 135), Row(running, 0),
              Row(test::active(grace), 0), Row(test::finished(), 0), Row(waiting, 0),
              Row(test::active(ended), 135)}) {
            TimerRig f;
            QVERIFY(f.observe(sample));
            QCOMPARE(f.timer.sweepOf("3600000"), degrees);
            f.wake.advance(500ms);
            QCOMPARE(f.timer.sweepOf("3600000"), degrees);
        }
    }

    void status_data() {
        using enum TimerStatus;
        statusRows();
        statusRow("ready", {{"ready", 900ms, Ready, 8000ms, 4000ms}});
        statusRow("running", {{"running", 1250ms, Running, 6750ms, 4000ms}});
        statusRow("main-at-zero", {{"running", 8000ms, Running, 0ms, 4000ms}});
        statusRow("main-past-zero", {{"running", 9000ms, Running, 0ms, 4000ms}});
        statusRow("grace", {{"grace", 1250ms, Grace, 0ms, 2750ms}});
        statusRow("grace-at-zero", {{"grace", 4000ms, Grace, 0ms, 0ms}});
        statusRow("grace-past-zero", {{"grace", 5000ms, Grace, 0ms, 0ms}});
        statusRow("finished", {{"finished", 900ms, Finished, 0ms, 1750ms}});
        statusRow("waiting", {{"waiting", 900ms, AwaitingConfirmation, 0ms, 4000ms}});
        statusRow("paused-main", {{"two-holds", 900ms, Paused, 8000ms, 4000ms}});
        statusRow("paused-grace", {{"recovery-held", 900ms, Paused, 0ms, 3200ms}});
        statusRow("hard-end-paused", {{"hard-end", 900ms, Paused, 8000ms, 4000ms}});
        statusRow("hard-end-grace", {{"grace-hard-end", 900ms, Grace, 0ms, 3100ms}});
        statusRow("offline-pending", {{"offline-pending", 900ms, Running, 7100ms, 4000ms}});
        statusRow("disconnect-pending", {{"client-pending", 900ms, Running, 7100ms, 4000ms}});
        statusRow("unknown-offline-held",
                  {{"unknown-offline-held", 900ms, Paused, 8000ms, 4000ms}});
        statusRow("unknown-snapshot", {{"unavailable", 900ms, {}, {}, {}}});
        statusRow("missing-main", {{"missing-main", 900ms, Running, {}, 4000ms}});
        statusRow("missing-grace", {{"missing-grace", 900ms, Grace, 0ms, {}}});
        statusRow("missing-holds", {{"missing-holds", 900ms, {}, 8000ms, 4000ms}});
        statusRow("missing-wait", {{"missing-wait", 900ms, {}, 8000ms, 4000ms}});
        statusRow("missing-phase", {{"missing-phase", 900ms, {}, 8000ms, 4000ms}});
        statusRow("settings", {{"settings", 900ms, Ready, 8000ms, 4000ms}});
        statusRow("alternate-settings", {{"alternate-settings", 900ms, Ready, 8000ms, 4000ms}});
        statusRow("immediate-freeze", {{"immediate-freeze", 900ms, Ready, 8000ms, 4000ms}});
    }

    void status() {
        QFETCH(QList<StatusStep>, steps);
        compareStatus(steps);
    }

    void transitions_data() {
        using enum TimerStatus;
        statusRows();
        statusRow("start-and-expire", {{"ready", 0ms, Ready, 8000ms, 4000ms},
                                       {"running", 9000ms, Running, 0ms, 4000ms},
                                       {"grace", 5000ms, Grace, 0ms, 0ms},
                                       {"finished", 900ms, Finished, 0ms, 1750ms}});
        statusRow("overlapping-holds", {{"two-holds", 900ms, Paused, 8000ms, 4000ms},
                                        {"scheduled-only", 900ms, Paused, 8000ms, 4000ms},
                                        {"running", 900ms, Running, 7100ms, 4000ms}});
        statusRow("recovery-hold", {{"recovery-held", 900ms, Paused, 0ms, 3200ms},
                                    {"client-held", 900ms, Paused, 0ms, 3200ms},
                                    {"grace", 900ms, Grace, 0ms, 3100ms}});
        statusRow("confirmation", {{"waiting", 900ms, AwaitingConfirmation, 0ms, 4000ms},
                                   {"waiting", 900ms, AwaitingConfirmation, 0ms, 4000ms},
                                   {"credited", 900ms, Running, 1600ms, 4000ms}});
        statusRow("grace-to-main", {{"grace", 1250ms, Grace, 0ms, 2750ms},
                                    {"credited", 900ms, Running, 1600ms, 4000ms}});
        statusRow("finish-and-reopen", {{"hard-end", 900ms, Paused, 8000ms, 4000ms},
                                        {"finished", 900ms, Finished, 0ms, 1750ms},
                                        {"reopened", 900ms, Running, 5100ms, 1750ms}});
        statusRow("resample-running", {{"running", 3500ms, Running, 4500ms, 4000ms},
                                       {"corrected-running", 900ms, Running, 5100ms, 4000ms}});
        statusRow("repeated-refresh", {{"running", 900ms, Running, 7100ms, 4000ms},
                                       {nullptr, 600ms, Running, 6500ms, 4000ms},
                                       {nullptr, 0ms, Running, 6500ms, 4000ms},
                                       {nullptr, 7000ms, Running, 0ms, 4000ms}});
    }

    void transitions() {
        QFETCH(QList<StatusStep>, steps);
        compareStatus(steps);
    }

    void previews_data() {
        QTest::addColumn<TimerCommandRequest>("request");
        previewRow("start", TimerAction::Start);
        previewRow("pause", TimerAction::PauseManually);
        previewRow("resume", TimerAction::ResumeManually);
        previewRow("confirm", TimerAction::ConfirmFinish);
        previewRow("reopen-retain", ReopenTimer{6000ms,
                                                TimerGraceChoice::Retain,
                                                {},
                                                {groupA(TimerPendingChoice::KeepDeferred)},
                                                {}});
        previewRow(
            "reopen-reset",
            ReopenTimer{
                9000ms, TimerGraceChoice::Reset, -200ms, {groupA(TimerPendingChoice::Resume)}, {}});
        previewRow("reopen-skip", ReopenTimer{5000ms,
                                              TimerGraceChoice::Retain,
                                              100ms,
                                              {groupA(TimerPendingChoice::Skip)},
                                              ClearTimerSetting{}});
        previewRow("recovery-count", ReviewTimerRecovery{TimerRecoveryChoice::CountElapsed, {}});
        previewRow("recovery-freeze", ReviewTimerRecovery{TimerRecoveryChoice::Freeze, {}});
        previewRow("recovery-correct", ReviewTimerRecovery{TimerRecoveryChoice::Freeze, -500ms});
        previewRow("refund-stop", TimerRefundChoice::StopAtZero);
        previewRow("refund-debt", TimerRefundChoice::CarryDebt);
        previewRow("refund-review", TimerRefundChoice::RequireReview);
        previewRow("editorial-time", EditTimer{1500ms, {}, {}, {}}, 19);
        previewRow("editorial-deadline",
                   EditTimer{{}, utc(QStringLiteral("2030-01-02T03:04:05.000Z")), {}, {}});
        previewRow("editorial-clear", EditTimer{{}, ClearTimerSetting{}, ClearTimerSetting{}, {}});
        previewRow("editorial-choices", EditTimer{{}, {}, 5000ms, {}});
        previewRow("editorial-keep", EditTimer{{}, {}, 5000ms, TimerCapChoice::Keep});
        previewRow("editorial-reduce", EditTimer{{}, {}, 5000ms, TimerCapChoice::Reduce});
        previewRow("editorial-abort", EditTimer{{}, {}, 5000ms, TimerCapChoice::Abort});
        previewRow("editorial-time-capped", EditTimer{3500ms, {}, {}, {}});
        previewRow("editorial-reduce-after-countdown",
                   EditTimer{{}, {}, 5000ms, TimerCapChoice::Reduce});
        previewRow("reopen-deadline-blocked",
                   ReopenTimer{5000ms,
                               TimerGraceChoice::Retain,
                               100ms,
                               {groupA(TimerPendingChoice::KeepDeferred)},
                               {}});
        previewRow("recovery-count-capped",
                   ReviewTimerRecovery{TimerRecoveryChoice::CountElapsed, 3000ms});
        previewRow("editorial-time-unreported-cap", EditTimer{3500ms, {}, {}, {}});
        previewRow("editorial-reduce-fresh-observation",
                   EditTimer{{}, {}, 5000ms, TimerCapChoice::Reduce});
        previewRow("reopen-server-deadline", ReopenTimer{5000ms,
                                                         TimerGraceChoice::Retain,
                                                         100ms,
                                                         {groupA(TimerPendingChoice::KeepDeferred)},
                                                         {}});
        previewRow("recovery-count-unreported-debt",
                   ReviewTimerRecovery{TimerRecoveryChoice::CountElapsed, 3000ms});
        previewRow("recovery-freeze-unreported-debt",
                   ReviewTimerRecovery{TimerRecoveryChoice::Freeze, 3000ms});
    }

    void previews() {
        QFETCH(TimerCommandRequest, request);
        const auto script = fixture("commands.json");
        const auto expected =
            scriptedPreview(example(script, QString::fromLatin1(QTest::currentDataTag())));
        ScriptedCommands fake({expected},
                              scriptedResult(example(script, QStringLiteral("current"))));
        TimerCommandPreviewModel model(fake);
        model.showPreview(request);
        QCOMPARE(model.preview(), std::optional{expected});
        QCOMPARE(fake.previews, QList{request});
        QCOMPARE(fake.results, QList<TimerCommandRequest>{});
    }

    void feedback_data() {
        QTest::addColumn<QString>("resultTag");
        QTest::addColumn<bool>("replacePreview");
        QTest::newRow("current") << QStringLiteral("current") << false;
        QTest::newRow("stale") << QStringLiteral("stale") << false;
        QTest::newRow("rejected") << QStringLiteral("rejected") << false;
        QTest::newRow("latest-preview") << QStringLiteral("stale") << true;
    }

    void feedback() {
        QFETCH(QString, resultTag);
        QFETCH(bool, replacePreview);
        const auto script = fixture("commands.json");
        const auto startPreview = scriptedPreview(example(script, QStringLiteral("start")));
        const auto pausePreview = scriptedPreview(example(script, QStringLiteral("pause")));
        const auto response = scriptedResult(example(script, resultTag));
        ScriptedCommands fake({startPreview, pausePreview}, response);
        TimerCommandPreviewModel model(fake);
        const TimerCommandRequest start{QStringLiteral("demo/Start"), 7, TimerAction::Start};
        const TimerCommandRequest pause{QStringLiteral("demo/Pause 2"), 19,
                                        TimerAction::PauseManually};
        QList requests{start};
        model.showPreview(start);
        if (replacePreview) {
            requests.append(pause);
            model.showPreview(pause);
        }
        const auto prematureResults = fake.results;
        const auto previewBeforeResult = model.preview();
        model.requestResult();
        QCOMPARE(model.result(), std::optional{response});
        QCOMPARE(previewBeforeResult, std::optional{replacePreview ? pausePreview : startPreview});
        QCOMPARE(prematureResults, QList<TimerCommandRequest>{});
        QCOMPARE(fake.previews, requests);
        QCOMPARE(fake.results, QList{requests.back()});
    }

    void feedbackReplaced() {
        const auto script = fixture("commands.json");
        const auto startPreview = scriptedPreview(example(script, QStringLiteral("start")));
        const auto pausePreview = scriptedPreview(example(script, QStringLiteral("pause")));
        const auto response = scriptedResult(example(script, QStringLiteral("current")));
        ScriptedCommands fake({startPreview, pausePreview}, response);
        TimerCommandPreviewModel model(fake);
        const TimerCommandRequest start{QStringLiteral("demo/Start"), 7, TimerAction::Start};
        const TimerCommandRequest pause{QStringLiteral("demo/Pause 2"), 19,
                                        TimerAction::PauseManually};

        model.showPreview(start);
        model.requestResult();
        const auto firstResult = model.result();
        model.showPreview(pause);

        QCOMPARE(model.result(), std::optional<TimerCommandResult>{});
        QCOMPARE(firstResult, std::optional{response});
        QCOMPARE(model.preview(), std::optional{pausePreview});
        const QList expectedPreviews{start, pause};
        QCOMPARE(fake.previews, expectedPreviews);
        QCOMPARE(fake.results, QList{start});
    }

    // #1878 part A: the review of a restored event and Continue (http-api-restore-v1).
    void RestoreA0_ordinaryServer() {
        test::RestoreRig rig("api.restore-review.v10");
        rig.model.enter();
        QCOMPARE(rig.pushed(), "0 0 1 1");
    }

    void RestoreA1_beforeStart() {
        test::RestoreRig rig;
        QVERIFY(rig.enter());
        QVERIFY(rig.answer(200, test::example("restore-review.json")));
        const QVariantMap facts{{"restored", "1 January 1970, 05:45:02 (UTC+5:45)"}};
        QCOMPARE(rig.model.facts(), facts);
        rig.model.confirm();
        rig.model.ask();
        QCOMPARE(rig.state(), "facts asking check offered 1 0 1 1");
        rig.model.dismiss();
        rig.model.confirm();
        QCOMPARE(rig.state(), "facts ask check offered 1 0 1 1");
        QVERIFY(rig.send());
        QVERIFY(rig.wire.writes[0] == test::compactExample("restore-continue.json"));
        QCOMPARE(rig.state(), "overlay.running offered pending 1 1 1 1");
        QString during;
        rig.base.server.onPost = [&] { during = rig.model.statusId(); };
        rig.base.server.replies = {test::negotiatedLogin()};
        QVERIFY(rig.answer(200, test::example("restore-continued.json")));
        QCOMPARE(during, "restore.done");
        QCOMPARE(rig.pushed(), "1 1 2 1");
    }

    void RestoreA2_clock_data() {
        QTest::addColumn<QByteArrayList>("changes");
        QTest::addColumn<QString>("facts");
        const QByteArray holds = R"("manual","schedule")", main = R"("main",)",
                         grace = R"("grace",)";
        const QByteArray waits = R"("awaiting_confirmation":)";
        const QString inGrace = "active grace 0:00:00 0:00:01.250 waiting false";
        QTest::newRow("M") << QByteArrayList{} << test::restoreFacts();
        QTest::newRow("Grace") << QByteArrayList{main, grace, "90000", "0", "120000", "1250"} +
                                      QByteArrayList{holds, "", R"("60000")", "null"}
                               << test::restoreFacts(inGrace, "", " false");
        QTest::newRow("finished")
            << QByteArrayList{"active", "finished", main, grace, "90000", "0", "120000", "0"} +
                   test::kReached
            << test::restoreFacts("finished grace 0:00:00 0:00:00 waiting false").chopped(5) +
                   "true";
        QTest::newRow("awaiting confirmation")
            << QByteArrayList{"90000", "0", holds, "", waits + "false", waits + "true"}
            << test::restoreFacts("active main 0:00:00 0:02:00 waiting true", "");
        QTest::newRow("probe: largest")
            << QByteArrayList{"90000", "9223372036854775807", R"("schedule")",
                              R"("schedule","stream_offline","designated_client_disconnected",)"
                              R"("recovery_review","stream_status_unknown")"}
            << test::restoreFacts(
                   "active main 2562047788015:12:55.807 0:02:00 waiting false",
                   "timer.reason.manual,timer.reason.schedule,timer.reason.stream_offline,"
                   "timer.reason.designated_client_disconnected,timer.reason.recovery_review,"
                   "timer.reason.stream_status_unknown");
    }
    void RestoreA2_clock() {
        QFETCH(QByteArrayList, changes);
        QFETCH(QString, facts);
        test::RestoreRig rig;
        QVERIFY(rig.enter());
        QVERIFY(rig.answer(200, test::restoreM(changes)));
        QCOMPARE(test::restoreLine(rig.model.facts()), facts);
        for (auto *clock : {&rig.base.wake, &rig.base.session, &rig.base.reconnect})
            clock->advance(45s);
        QCOMPARE(test::restoreLine(rig.model.facts()), facts);
        rig.model.ask();
        QCOMPARE(rig.state(), "facts asking check offered 1 0 1 1");
    }

    void RestoreA3_damaged_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QByteArray>("type");
        const QByteArray json = "application/json", M = test::restoreM();
        const auto row = [&](const char *name, const QByteArray &from, const QByteArray &to) {
            QTest::newRow(name) << test::restoreM({from, to}) << json;
        };
        row("unknown state", R"("waiting")", R"("paused")");
        row("uppercase revision", QByteArray(64, '0'), QByteArray(64, 'A'));
        row("extra member", R"("timer":)", R"("extra":null,"timer":)");
        row("duplicate member", R"("phase":"main",)", R"("phase":"main","phase":"main",)");
        const auto timer = M.indexOf(R"(,"timer")");
        row("no timer", M.sliced(timer, M.size() - timer - 1), {});
        row("numeric Main", R"("90000")", "90000");
        row("negative Grace", "120000", "-1");
        row("UTC above Signed64", R"("2000")", R"("9223372036854775808")");
        row("saved -0", R"("1000")", R"("-0")");
        row("saved -1", R"("1000")", R"("-1")");
        row("reached as text", R"("hard_end_reached":false)", R"("hard_end_reached":"false")");
        row("unknown reason", "schedule", "weather");
        row("repeated reason", "schedule", "manual");
        row("reversed reasons", R"("manual","schedule")", R"("schedule","manual")");
        row("no end but reached", R"("60000","hard_end_reached":false)",
            R"(null,"hard_end_reached":true)");
        QTest::newRow("wrong type") << M << QByteArray("text/plain");
        QTest::newRow("too large") << M.leftJustified(65537) << json;
    }
    void RestoreA3_damaged() {
        QFETCH(QByteArray, body);
        QFETCH(QByteArray, type);
        test::RestoreRig rig;
        QVERIFY(rig.enter());
        QVERIFY(rig.answer(200, body, type));
        QCOMPARE(rig.pushed(), "restore.unreadable check offered 1 0 1 1");
        if (type != "application/json") {
            rig.model.check();
            QCOMPARE(rig.state(), "overlay.running offered pending 2 0 2 1");
            QVERIFY(rig.answer(200, test::restoreM()));
            QCOMPARE(test::restoreLine(rig.model.facts()), test::restoreFacts());
            QCOMPARE(rig.state(), "facts ask check offered 2 0 2 1");
        }
    }

    void RestoreA4_endPasses() {
        test::RestoreRig rig;
        QVERIFY(rig.enter());
        QVERIFY(rig.answer(200, test::restoreM()) && rig.send());
        QVERIFY(rig.answer(409, test::example("failure-conflict.json")));
        QCOMPARE(rig.state(), "overlay.running restore.changed offered pending 2 1 1 1");
        QVERIFY(
            rig.answer(200, test::restoreM(test::kReached + QByteArrayList{QByteArray(64, '0'),
                                                                           QByteArray(64, 'a')})));
        QVERIFY(rig.model.facts()["reached"].toBool());
        rig.model.confirm();
        QCOMPARE(rig.state(), "restore.changed facts ask check offered 2 1 1 1");
        QVERIFY(rig.send('a'));
        QVERIFY(rig.answer(200, test::example("restore-continued.json")));
        QCOMPARE(rig.pushed(), "restore.done check offered 2 2 2 1");
    }

    // A5 is an answer without a body, A6 one with the code.
    void RestoreA5A6_refused_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("code"); // of the answer to a Continue
        QTest::addColumn<QString>("state");
        QTest::newRow("A5 401 read") << 401 << QByteArray() << "out 1 0 1 1";
        QTest::newRow("A5 403 read")
            << 403 << QByteArray() << "elements.denied check offered 1 0 1 1";
        QTest::newRow("A5 401 Continue") << 401 << QByteArray("-") << "out 1 1 1 1";
        QTest::newRow("A5 403 Continue")
            << 403 << QByteArray("-") << "elements.denied check offered 1 1 1 1";
        QTest::newRow("A6 400") << 400 << QByteArray("invalid_primitive")
                                << "time.invalid check offered 1 1 1 1";
        QTest::newRow("A6 413") << 413 << QByteArray("resource_limit")
                                << "time.invalid check offered 1 1 1 1";
    }
    void RestoreA5A6_refused() {
        QFETCH(int, status);
        QFETCH(QByteArray, code);
        test::RestoreRig rig;
        QVERIFY(rig.enter());
        if (!code.isEmpty())
            QVERIFY(rig.answer(200, test::restoreM()) && rig.send());
        QVERIFY(code.size() < 2
                    ? rig.answer(status, {}, {})
                    : rig.answer(status, "{\"code\":\"" + code + "\",\"correlation_id\":null}"));
        QTEST(rig.pushed(), "state");
    }

    void RestoreA7_lostDecision_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("lost") << 0 << QByteArray();
        QTest::newRow("503") << 503 << test::example("failure-unavailable.json");
        QTest::newRow("probe: extra") << 200 << QByteArray(R"({"state":"continued","at":null})");
        QTest::newRow("probe: broken 409") << 409 << QByteArray(R"({"code":"conflict"})");
        QTest::newRow("oversized")
            << 200 << test::example("restore-continued.json").leftJustified(65537);
    }
    void RestoreA7_lostDecision() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        test::RestoreRig rig;
        QVERIFY(rig.enter());
        QVERIFY(rig.answer(200, test::restoreM()) && rig.send());
        QVERIFY(rig.answer(status, body));
        QCOMPARE(rig.pushed(), "overlay.running timer.command.unconfirmed offered pending 2 1 2 1");
        QVERIFY(rig.answer(200, test::restoreM()));
        QCOMPARE(test::restoreLine(rig.model.facts()), test::restoreFacts());
        rig.model.confirm();
        rig.model.ask();
        QCOMPARE(rig.state(), "facts asking check offered 2 1 2 1");
    }

    void RestoreA8_restart() {
        test::RestoreRig rig;
        QVERIFY(rig.enter());
        QVERIFY(rig.answer(200, test::restoreM()) && rig.send());
        rig.base.server.replies.clear();
        QVERIFY(rig.answer(0));
        rig.base.server.replies = {test::negotiatedLogin()};
        rig.base.reconnect.advance(1999ms);
        QCOMPARE(rig.base.connection.state(), ConnectionState::Offline);
        QCOMPARE(rig.pushed(), "timer.command.unconfirmed offered 1 1 2 1");
        QStringList said;
        connect(&rig.model, &RestoreModel::changed, this, [&] { said << rig.model.statusId(); });
        rig.base.reconnect.advance(1ms);
        QVERIFY(!said.isEmpty() && !said.contains("restore.done"));
        QCOMPARE(rig.pushed(), "1 1 3 1");
    }

    void RestoreA9_signedInAgain() {
        test::RestoreRig rig;
        QVERIFY(rig.enter());
        rig.base.login.signOut();
        QVERIFY(rig.signOut.answerSignOut(test::reply(200, "{}")));
        QCOMPARE(rig.pushed(), "out 1 0 1 1");
        rig.base.server.loginReplies = {test::loginAgain()};
        rig.wire.bearer = rig.signOut.signOutBearer = test::bearerAgain();
        rig.base.signIn();
        rig.model.enter();
        QVERIFY(rig.wire.cancelled == 1 && rig.wire.late);
        rig.wire.late(test::reply(401, {}, {}));
        QCOMPARE(rig.state(), "overlay.running offered pending 2 0 1 2");
        QVERIFY(rig.answer(200, test::restoreM()));
        QCOMPARE(test::restoreLine(rig.model.facts()), test::restoreFacts());
        // A sign-out takes the question back, which stays closed without a clear end.
        rig.model.ask();
        QVERIFY(rig.model.asking());
        rig.base.login.signOut();
        QCOMPARE(rig.pushed(), "facts offered 2 0 1 2");
        QVERIFY(rig.signOut.answerSignOut(test::reply(500, {})));
        QCOMPARE(rig.pushed(), "facts check offered 2 0 1 2");
    }
    void RestoreA9_detached() {
        test::RestoreRig rig;
        QVERIFY(rig.enter());
        QVERIFY(rig.answer(200, test::restoreM()) && rig.send());
        rig.model.detach();
        QVERIFY(rig.wire.cancelled == 1 && rig.wire.late);
        rig.wire.late(test::reply(200, test::example("restore-continued.json")));
        QCOMPARE(rig.pushed(), "1 1 1 1");
    }

    void RestoreA10_shutdown_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("503") << 503 << test::example("failure-unavailable.json");
        QTest::newRow("lost") << 0 << QByteArray();
        QTest::newRow("continued") << 200 << test::restoreM({R"("waiting")", R"("continued")"});
    }
    void RestoreA10_shutdown() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        test::RestoreRig rig;
        QVERIFY(rig.enter());
        QVERIFY(rig.answer(status, body));
        if (status == 200) {
            QCOMPARE(rig.pushed(), "restore.done check offered 1 0 2 1");
            rig.base.server.replies = {test::negotiatedLogin()};
            rig.model.check();
            QCOMPARE(rig.pushed(), "1 0 3 1");
            return;
        }
        QCOMPARE(rig.state(), "overlay.running offered pending 2 0 2 1");
        QVERIFY(rig.answer(status, body));
        QCOMPARE(rig.pushed(), "restore.unreadable check offered 2 0 3 1");
        rig.model.check();
        QCOMPARE(rig.state(), "overlay.running offered pending 3 0 4 1");
    }

    // #1600, A1-A12: time that is added or removed by hand.
    void A1_olderServersKeepTheDial() {
        for (const QStringList &offers :
             {QStringList{}, {"api.timer-editorial.v1", "api.timer-adjustment.v10"}}) {
            CorrectionRig f(offers);
            f.signIn();
            QVERIFY(f.wire.read(test::active()));
            QVERIFY(f.timer.canPause() && !f.can("correctionOffered") && !f.can("canCorrect"));
            f.add("0:01");
            QCOMPARE(f.wire.calls.size(), 1);
            f.wake.advance(1s);
            QVERIFY(f.wire.read(test::active()));
            f.timer.pause();
            QVERIFY(!f.wire.command(true).isEmpty());
        }
    }

    void A2_theLatestReadIsTheAuthority() {
        CorrectionRig f;
        QVERIFY(f.open(adjusted(test::ready())));
        QVERIFY(f.timer.canStart());
        QVERIFY(f.can("correctionOffered") && !f.can("canCorrect"));
        for (const auto &revision : {kRevision, kNewer}) {
            f.wake.advance(1s);
            QVERIFY(f.read(adjusted(test::active(), revision)) && f.free());
        }
        QCOMPARE(f.timer.view().displayedMain, 3599000ms);
        f.wake.advance(1s);
        f.wake.advance(2s);
        QVERIFY(f.free());
        f.wake.advance(1ms);
        QVERIFY(!f.can("canCorrect") && f.add("0:01"));
        QCOMPARE(f.wire.calls.size(), 4);
        QVERIFY(f.read(adjusted(test::active(), kNewer)) && f.add("0:01"));
        QVERIFY(!f.sent("60000", kNewer).isEmpty());

        auto twice = adjusted();
        twice.body.insert(1, R"("timer":{},)");
        for (const auto &bad : {twice, test::active(), adjusted(test::active(), kNewer.chopped(2)),
                                adjusted(test::active(), QByteArray(66, 'A'))}) {
            CorrectionRig g;
            QVERIFY(g.open());
            g.wake.advance(1s);
            QVERIFY(g.read(bad) && g.timer.readErrorId() == "timer.error.protocol");
            QVERIFY(!g.can("canCorrect") && g.noCommands() && g.add("0:01"));
            QCOMPARE(g.wire.calls.size(), 2);
        }
    }

    void A3_wrongEntriesStayLocal() {
        CorrectionRig f;
        QVERIFY(f.open());
        QVERIFY(f.timer.canPause());
        const auto check = [&f](const QString &shown, const QString &text,
                                const QString &why = {}) {
            return f.ask("addTime", text, why) && f.shown() == shown &&
                   f.ask("removeTime", text, why) && f.shown() == shown && f.free();
        };
        for (const auto &text : {"", "+0:01", "-0:01", " 0:01", "0:01\n", "60", "1:60", "1:00:60",
                                 "1:00:00.01", "00000000000001:00"})
            QVERIFY2(check("Invalid time.grace_format", text), text);
        QVERIFY(check("NotPositive", "0:00") && check("NotPositive", "0:00:00.000"));
        QVERIFY(check("Invalid rules.amount_limit", "9999999999999:00"));
        for (const auto &why : {QString(QChar(0xD800)), QString(128, QChar(0xE4)) + "x"})
            QVERIFY(check("Invalid review.reason_invalid", "0:01", why));
        QVERIFY(f.confirm("StopAtZero"));
        QCOMPARE(f.wire.calls.size(), 1);
    }

    void A4_theCapLimitsACredit() {
        const auto english = useLocale(QLocale::English);
        CorrectionRig f;
        QVERIFY(f.open(adjusted(test::active({{"main_ms", "81998"}}))));
        QVERIFY(f.timer.canPause());
        QVERIFY(f.ask("addTime", "0:00:00.008", QChar(0xE4)));
        const auto first = f.sent("8", kRevision, "c3a4");
        QVERIFY(!first.isEmpty() && f.wire.answer(corrected("8 2 0 0 6 0")));
        QCOMPARE(f.shown(), "Recorded +0:00:00.008 +0:00:00.002 - 0:00:00.006 -");
        QVERIFY(f.timer.view().displayedMain == 81998ms && !f.can("canCorrect"));
        QVERIFY(f.read(adjusted(test::active({{"main_ms", "82000"}}), kNewer)));
        QVERIFY(f.free() && f.add("0:00:00.008"));
        const auto second = f.sent("8", kNewer);
        QVERIFY(!second.isEmpty() && second != first && f.wire.answer(corrected("8 0 0 0 8 0")));
        QCOMPARE(f.shown(), "Recorded +0:00:00.008 0:00:00 - 0:00:00.008 -");
    }

    void A5_aRemovalStopsAtZero() {
        const auto english = useLocale(QLocale::English);
        CorrectionRig f;
        QVERIFY(f.open(held("100")));
        QVERIFY(f.timer.canResume());
        const QString why(128, QChar(0xE4));
        const auto remove = [&] { return f.ask("removeTime", "0:00:00,150", why); };
        QVERIFY(remove() && f.act("cancelRemoval") && f.confirm("StopAtZero"));
        QVERIFY(f.shown() == "None" && remove());
        QCOMPARE(f.shown(), "Question -0:00:00.150 - - - -");
        QCOMPARE(f.wire.calls.size(), 1);
        // The question keeps the revision that it was asked with.
        f.wake.advance(1s);
        QVERIFY(f.read(held("100", kHeldNewer)) && f.confirm("StopAtZero"));
        const auto hex = QByteArray("c3a4").repeated(128);
        QVERIFY(!f.sent("-150", kHeld, hex).isEmpty());
        QVERIFY(f.confirm("StopAtZero") && remove() && f.add("0:01"));
        QCOMPARE(f.wire.calls.size(), 3);
        QVERIFY(f.wire.answer(corrected("-150 -100 0 0 0 -50")));
        QCOMPARE(f.shown(), "Recorded -0:00:00.150 -0:00:00.100 - - -0:00:00.050");
        QCOMPARE(f.timer.phaseId(), "timer.phase.main");
        QVERIFY(f.read(held("0", kHeldNewer, "grace")) && f.free());
        QCOMPARE(f.timer.phaseId(), "timer.phase.grace");
    }

    void A6_theTwoLimitsDiffer() {
        const auto english = useLocale(QLocale::English);
        const QString most = "2562047788015:12:55.807", least = "2562047788015:12:55.808";
        CorrectionRig f;
        QVERIFY(f.open());
        QVERIFY(f.timer.canPause());
        QVERIFY(f.add(least) && f.shown() == "Invalid rules.amount_limit" && f.add(most));
        QVERIFY(!f.sent("9223372036854775807").isEmpty());
        QVERIFY(f.wire.answer(corrected("9223372036854775807 0 0 0 9223372036854775807 0")));
        QCOMPARE(f.shown(), "Recorded +" + most + " 0:00:00 - " + most + " -");
        QVERIFY(f.read(adjusted()) && f.ask("removeTime", "2562047788015:12:55.809"));
        QVERIFY(f.shown() == "Invalid rules.amount_limit" && f.ask("removeTime", least));
        QVERIFY(f.confirm("StopAtZero") && !f.sent("-9223372036854775808").isEmpty());
        QVERIFY(
            f.wire.answer(corrected("-9223372036854775808 -3600000 0 0 0 -9223372036851175808")));
        QCOMPARE(f.shown(), "Recorded -" + least + " -1:00:00 - - -2562047788014:12:55.808");
    }

    void A7_aConflictOrDenialChangesNothing() {
        CorrectionRig f;
        QVERIFY(f.open());
        QVERIFY(f.timer.canPause());
        const std::pair<HttpReply, QString> refusals[]{
            {conflict(), "Conflict"},
            {test::reply(400, test::example("failure-invalid-json.json")),
             "Refused timer.command.failed"},
            {test::reply(403, {}), "Refused timer.command.denied"}};
        for (const auto &[refusal, shown] : refusals) {
            QVERIFY(f.free() && f.add("0:00:00.004") && !f.sent("4").isEmpty());
            QVERIFY(f.wire.answer(refusal));
            QCOMPARE(f.shown(), shown);
            QCOMPARE(f.timer.view().displayedMain, 3600000ms);
            QVERIFY(f.act("retryCorrection") &&
                    f.read(refusal.status == 403 ? refusal : adjusted()));
        }
        QVERIFY(f.timer.readErrorId() == "timer.error.denied" && !f.timer.view().sample);
        QVERIFY(f.noCommands() && !f.can("canCorrect") && f.add("0:01"));
        QCOMPARE(f.wire.calls.size(), 7);
    }

    void A8_aLostAnswerSurvivesAReconnect() {
        const auto english = useLocale(QLocale::English);
        CorrectionRig f;
        QVERIFY(f.open(held("3600000")));
        QVERIFY(f.timer.canResume());
        QVERIFY(f.add("0:00:00.007"));
        const auto id = f.sent("7", kHeld);
        const auto body = f.wire.calls.last().body;
        QVERIFY(!id.isEmpty() && f.wire.answer(TransportFailure{}));
        QCOMPARE(f.server.calls.last().path, "/api/v1/negotiate");
        QCOMPARE(f.shown(), "Unconfirmed +0:00:00.007 - - - -");
        QVERIFY(f.act("retryCorrection") && f.read(held("3600000", kHeldNewer)));
        QVERIFY(f.timer.canResume() && !f.can("canCorrect") && f.add("0:01"));
        QCOMPARE(f.wire.calls.size(), 3);
        QVERIFY(f.can("canRetryCorrection") && f.act("retryCorrection"));
        QVERIFY(f.sent("7", kHeld) == id && f.wire.calls.last().body == body);
        QVERIFY(f.wire.answer(corrected("7 7 0 0 0 0")));
        QCOMPARE(f.shown(), "Recorded +0:00:00.007 +0:00:00.007 - - -");

        // A conflict of a repeat says that the first one was not stored either (1600.1).
        QVERIFY(f.read(held("3600007")) && f.free() && f.add("0:00:00.007"));
        const auto lost = f.sent("7", kHeld);
        QVERIFY(!lost.isEmpty() && lost != id && f.wire.answer(TransportFailure{}));
        QVERIFY(f.read(held("3600007", kHeldNewer)) && f.act("retryCorrection"));
        QVERIFY(f.sent("7", kHeld) == lost && f.wire.answer(conflict()));
        QVERIFY(f.shown() == "Conflict" && f.timer.view().displayedMain == 3600007ms);
        QVERIFY(f.read(held("3600007", kHeldNewer)) && f.free() && f.add("0:00:00.007"));
        const auto next = f.sent("7", kHeldNewer);
        QVERIFY(!next.isEmpty() && next != lost && next != id);
    }

    void A9_anUnclearAnswerProvesNothing() {
        const auto english = useLocale(QLocale::English);
        CorrectionRig f;
        QVERIFY(f.open());
        QVERIFY(f.timer.canPause());
        QVERIFY(f.add("0:00:00.007"));
        const auto id = f.sent("7");
        const auto body = f.wire.calls.last().body;
        const QString open = "Unconfirmed +0:00:00.007 - - - -";
        const std::pair<HttpReply, QString> answers[]{
            {test::unknownOutcome(), open},
            {test::unavailable(), open},
            {corrected("6 6 0 0 0 0"), open},
            {corrected("7 6 0 0 0 0"), open},
            {test::reply(403, {}), "Unconfirmed timer.command.denied +0:00:00.007 - - - -"},
            {corrected("7 7 0 0 0 0"), "Recorded +0:00:00.007 +0:00:00.007 - - -"}};
        for (const auto &[answer, shown] : answers) {
            QVERIFY(!id.isEmpty() && f.sent("7") == id && f.wire.calls.last().body == body);
            QVERIFY(f.wire.answer(answer));
            QCOMPARE(f.shown(), shown);
            QVERIFY(f.read(adjusted()) && f.timer.canPause());
            QCOMPARE(f.can("canCorrect"), shown.startsWith("Recorded"));
            QVERIFY(f.act("retryCorrection"));
        }
        QCOMPARE(f.wire.calls.size(), 13);
    }

    void A10_noSecondSendWithoutAuthority() {
        const auto english = useLocale(QLocale::English);
        CorrectionRig f;
        QVERIFY(f.open());
        QVERIFY(f.timer.canPause());
        QVERIFY(f.add("0:00:00.007"));
        const auto id = f.sent("7");
        // Back first without the corrections, then without the timer, then with both.
        const auto both = std::exchange(f.server.replies, {test::timerCapabilities()});
        f.connection.transportLost();
        const auto late = std::exchange(f.wire.late, {});
        QVERIFY(!id.isEmpty() && late && f.wire.read(test::active()));
        QCOMPARE(f.shown(), "Unconfirmed +0:00:00.007 - - - -");
        QVERIFY(!f.can("correctionOffered") && !f.can("canRetryCorrection") && f.timer.canPause());
        QVERIFY(f.act("retryCorrection") && f.add("0:01"));
        f.server.replies = {test::negotiatedLogin()};
        f.connection.transportLost();
        QVERIFY(!f.timer.visible() && f.act("retryCorrection"));
        QCOMPARE(f.wire.calls.size(), 3);
        f.server.replies = both;
        f.connection.transportLost();
        QVERIFY(f.read(adjusted(test::finished(), kNewer)) && !f.can("canCorrect"));
        QVERIFY(f.can("canRetryCorrection") && f.act("retryCorrection") && f.sent("7") == id);
        QVERIFY(f.wire.answer(test::reply(401, {})));
        QCOMPARE(f.login.state(), LoginModel::State::SignedOut);
        late(corrected("7 7 0 0 0 0"));
        QVERIFY(f.shown() == "None" && f.open() && f.free() && f.shown() == "None");

        // The password again is another sign-in too.
        QVERIFY(f.add("0:00:00.007") && f.wire.answer(test::unavailable()) && f.read(adjusted()));
        f.server.loginReplies = {test::loginAgain()};
        QVERIFY(f.can("canRetryCorrection"));
        QCOMPARE(f.login.renew(QString(8, 'p')), LoginModel::Renewal::Renewed);
        QVERIFY(f.free() && f.shown() == "None");
    }

    void A11_aFullAnswerCanRefuse() {
        CorrectionRig f, full;
        QVERIFY(f.open());
        QVERIFY(f.timer.canPause());
        QVERIFY(f.add("0:00:00.001") && !f.sent("1").isEmpty());
        QVERIFY(
            f.wire.answer(corrected("1 0 0 0 0 1", "prerequisite_not_ready", "finished_policy")));
        QCOMPARE(f.shown(), "Refused timer.command.finished");
        QVERIFY(f.read(adjusted(test::finished())));
        QVERIFY(!f.can("canCorrect") && !f.can("canRetryCorrection"));

        QVERIFY(full.open(held("9223372036854775807")));
        QVERIFY(full.add("0:00:00.001") && !full.sent("1", kHeld).isEmpty());
        QVERIFY(full.wire.answer(corrected("1 0 0 0 0 1", "numeric_overflow_review")));
        QCOMPARE(full.shown(), "Refused timer.command.failed");
        QVERIFY(full.read(held("9223372036854775807")) && full.free());
    }

    void A12_debtCanAbsorbTheChange() {
        const QLocale before;
        const auto restore = qScopeGuard([&] { QLocale::setDefault(before); });
        QLocale::setDefault(QLocale::German);
        CorrectionRig f;
        QVERIFY(f.open(adjusted(test::active({{"main_ms", "100"}}))));
        QVERIFY(f.timer.canPause());
        QVERIFY(f.add("0:00:00.008") && !f.sent("8").isEmpty());
        QVERIFY(
            f.wire.answer(test::reply(200, test::example("timer-result-accepted-credit.json"))));
        QCOMPARE(f.shown(), "Recorded +0:00:00,008 0:00:00 0:00:00,005 0:00:00,003 -");
        QCOMPARE(f.timer.view().displayedMain, 100ms);
    }

    // #2068: A13, A13P and A14.
    void A13_aNewSignInReplacesTheRead() {
        TimerRig plain;
        CorrectionRig full;
        for (TimerRig *f : {&plain, static_cast<TimerRig *>(&full)}) {
            f->signIn();
            QVERIFY(f->wire.pending && enterAgain(*f));
            QVERIFY(f->wire.late);
            const auto late = std::exchange(f->wire.late, {});
            const auto &calls = f->wire.calls;
            QCOMPARE(calls.size(), 2);
            QVERIFY(f->wire.pending && !f->wire.overlap && calls[1].authorized);
            QVERIFY(calls[1].kind == calls[0].kind && calls[1].body.isEmpty());
            if (f == &full) {
                late(adjusted());
                QVERIFY(!f->timer.view().sample && f->noCommands() && !full.can("canCorrect"));
                QVERIFY(full.read(adjusted()) && full.free());
            } else {
                QVERIFY(f->wire.read(test::active()));
                late(test::reply(403, {}));
            }
            QVERIFY(f->timer.readErrorId().isEmpty() && f->timer.canPause());
            QCOMPARE(f->timer.view().displayedMain, 3600000ms);
            // Without a read that is out the next poll is the first with the new sign-in.
            QVERIFY(enterAgain(*f, '2'));
            QCOMPARE(calls.size(), 2);
            f->wake.advance(1s);
            QVERIFY(calls.size() == 3 && calls[2].authorized && calls[2].kind == calls[0].kind);
        }
    }

    void A13P_anAnswerToPauseSurvivesANewSignIn() {
        TimerRig f;
        QVERIFY(f.observe(test::active()));
        f.timer.pause();
        QVERIFY(!f.wire.command(true).isEmpty() && enterAgain(f));
        QVERIFY(f.wire.pending && !f.wire.late);
        QCOMPARE(f.wire.calls.size(), 2);
        QVERIFY(f.wire.answer(test::disposition("applied")));
        QCOMPARE(f.timer.commandMessageId(), "timer.command.applied");
        // The answer holds no state, so the read that follows it shows the pause.
        QVERIFY(f.wire.read(test::paused()) && f.timer.canResume());
        QCOMPARE(f.timer.statusId(), "timer.status.paused");
        QCOMPARE(f.wire.calls.size(), 3);
    }

    void A14_anImpossibleChangeConfirmsNothing() {
        const auto english = useLocale(QLocale::English);
        const QString n = "-9223372036854775808", least = "2562047788015:12:55.808";
        CorrectionRig f;
        QVERIFY(f.open(held("9223372036854775807")) && f.timer.canResume());
        QVERIFY(f.ask("removeTime", least) && f.confirm("StopAtZero"));
        const auto id = f.sent(n, kHeld);
        const auto body = f.wire.calls.last().body;
        QVERIFY(!id.isEmpty() && f.wire.answer(corrected(n + ' ' + n + " 0 0 0 0")));
        QCOMPARE(f.shown(), "Unconfirmed -" + least + " - - - -");
        QVERIFY(f.read(held("9223372036854775807")) && f.act("retryCorrection"));
        QVERIFY(f.sent(n, kHeld) == id && f.wire.calls.last().body == body);
        QVERIFY(f.wire.answer(corrected(n + " -9223372036854775807 0 0 0 -1")));
        QCOMPARE(f.shown(), "Recorded -" + least + " -2562047788015:12:55.807 - - -0:00:00.001");
    }

    // #1600 part B, M1-M4: what is left of a removal can become time debt (S B03, S B04).
    void M1_onlyTheExcessBecomesDebt() {
        const auto english = useLocale(QLocale::English);
        CorrectionRig f;
        QVERIFY(f.open(held("100")) && f.timer.canResume());
        QVERIFY(f.ask("removeTime", "0:00:00.150"));
        QVERIFY(f.confirm(TimerViewModel::RemovalPolicy(2)) && f.wire.calls.size() == 1);
        QVERIFY(f.shown().startsWith("Question") && f.confirm("CarryTimeDebt"));
        QCOMPARE(f.wire.calls.size(), 2);
        QCOMPARE(f.policy(), "carry_time_debt");
        QVERIFY(!f.sent("-150", kHeld, {}, "carry_time_debt").isEmpty());
        QVERIFY(f.wire.answer(corrected("-150 -100 0 50 0 0")));
        QCOMPARE(f.shown(), "Recorded -0:00:00.150 -0:00:00.100 - - -");
        QCOMPARE(f.added(), "0:00:00.050");
    }

    void M2_aStopMakesNoDebt() {
        const auto english = useLocale(QLocale::English);
        CorrectionRig f;
        QVERIFY(f.open(held("100")) && f.timer.canResume());
        QVERIFY(f.ask("removeTime", "0:00:00.150") && f.confirm("StopAtZero"));
        QVERIFY(!f.sent("-150", kHeld, {}, "stop_at_zero").isEmpty());
        QVERIFY(f.wire.answer(corrected("-150 -100 0 50 0 0")));
        QCOMPARE(f.shown(), "Unconfirmed -0:00:00.150 - - - -");
        QVERIFY(f.added() == "-" && !f.can("canRetryCorrection"));
        QVERIFY(f.read(held("100")) && f.can("canRetryCorrection") && !f.can("canCorrect"));
    }

    void M3_theLargestDebt() {
        const auto english = useLocale(QLocale::English);
        const QString n = "-9223372036854775808", least = "2562047788015:12:55.808";
        CorrectionRig f;
        QVERIFY(f.open(held("1")) && f.timer.canResume());
        QVERIFY(f.ask("removeTime", least) && f.confirm("CarryTimeDebt"));
        QVERIFY(f.wire.pending && f.wire.calls.size() == 2 && f.wire.calls.last().authorized);
        QCOMPARE(f.wire.calls.last().kind, TimerTransport::Kind::Correction);
        const auto policy = f.policy(), id = f.sent(n, kHeld, {}, "carry_time_debt");
        QVERIFY(f.wire.answer(corrected(n + " -1 0 9223372036854775807 0 0")));
        QCOMPARE(f.shown(), "Recorded -" + least + " -0:00:00.001 - - -");
        QCOMPARE(f.added(), "2562047788015:12:55.807");
        QCOMPARE(policy, "carry_time_debt");
        QVERIFY(!id.isEmpty());
    }

    void M4_aRepeatKeepsTheChoice() {
        const auto english = useLocale(QLocale::English);
        CorrectionRig f;
        QVERIFY(f.open(held("100")) && f.timer.canResume());
        QVERIFY(f.ask("removeTime", "0:00:00.150", QChar(0xE4)) && f.confirm("CarryTimeDebt"));
        QVERIFY(f.wire.pending && f.wire.calls.size() == 2);
        const auto body = f.wire.calls.last().body;
        const auto id = f.sent("-150", kHeld, "c3a4", "carry_time_debt");
        QVERIFY(f.wire.answer(TransportFailure{}));
        QCOMPARE(f.server.calls.last().path, "/api/v1/negotiate");
        QVERIFY(f.read(held("100", kHeldNewer)) && f.wire.calls.size() == 3);
        QVERIFY(f.can("canRetryCorrection") && f.act("retryCorrection"));
        QVERIFY(f.wire.calls.size() == 4 && f.wire.calls.last().body == body);
        QCOMPARE(f.policy(), "carry_time_debt");
        QVERIFY(!id.isEmpty() && f.sent("-150", kHeld, "c3a4", "carry_time_debt") == id);
        QVERIFY(f.wire.answer(corrected("-150 -100 0 50 0 0")));
        QCOMPARE(f.shown(), "Recorded -0:00:00.150 -0:00:00.100 - - -");
        QVERIFY(f.added() == "0:00:00.050" && !f.can("canRetryCorrection"));
    }

    // #2069, D1-D11: the time debt that is left, from the reads alone.
    void D1_onlyADebtIsShown() {
        DebtRig f;
        QVERIFY(f.tell("0", test::ready()) && f.tell("0") && f.tell("1"));
        QCOMPARE(f.lines, (QStringList{"", "", "0:00:00.001"}));
    }

    // A credit of 17 repays only. The timer, its time and the revision stay as they were.
    void D2_theSameTimerWithLessDebt() {
        DebtRig f;
        QVERIFY(f.tell("50") && f.tell("33") && f.free());
        QCOMPARE(f.timer.view().displayedMain, 3599000ms);
        QCOMPARE(f.lines.last(), "0:00:00.033");
        QCOMPARE(f.lines.first(), "0:00:00.050");
    }

    // 100 - 150 leaves 50, and 7 + 50 is 57. Only the read says so.
    void D3_theReceiptIsNoBalance() {
        const auto paused = [](const char *mainMs) {
            return test::active({{"main_ms", mainMs}, {"pause_reasons", QJsonArray{"manual"}}});
        };
        DebtRig f;
        QVERIFY(f.tell("7", paused("100"), kHeld) && f.ask("removeTime", "0:00:00.150"));
        QVERIFY(f.confirm("CarryTimeDebt"));
        QVERIFY(!f.sent("-150", kHeld, {}, "carry_time_debt").isEmpty());
        QVERIFY(f.wire.answer(corrected("-150 -100 0 50 0 0")) && f.wire.pending);
        QCOMPARE(f.shown(), "Recorded -0:00:00.150 -0:00:00.100 - - -");
        QCOMPARE(f.added(), "0:00:00.050");
        const auto waiting = f.owed();
        QVERIFY(f.tell("57", paused("0"), kHeldNewer) && f.wire.calls.size() == 3);
        QCOMPARE(QStringList{waiting} + f.lines.mid(1),
                 (QStringList{"0:00:00.007", "0:00:00.057"}));
    }

    // 33 + 7 is 40. The refund takes back a repayment of 10 and carries 5, which makes 55.
    void D4_othersChangeItAndItSurvivesARestart() {
        DebtRig f, again;
        QVERIFY(f.tell("33") && f.tell("40") && f.tell("55"));
        QVERIFY(again.tell("55") && again.tell("0") && again.free());
        QCOMPARE(f.lines.mid(1) + again.lines,
                 (QStringList{"0:00:00.040", "0:00:00.055", "0:00:00.055", ""}));
    }

    void D5_aLostServerKeepsTheLineForThreeSeconds() {
        QStringList shown;
        for (const QStringList &offers :
             {QStringList{"api.timer-adjustment.v1", "api.timer-debt.v1"},
              {"api.timer-adjustment.v1"}}) {
            DebtRig f(offers);
            QVERIFY(f.tell("50") && f.free());
            f.server.replies.clear();
            f.connection.transportLost();
            f.wake.advance(3000ms);
            QCOMPARE(f.timer.countdownText(), "0:59:57");
            QVERIFY(f.noCommands() && !f.can("canCorrect") && f.timer.readErrorId().isEmpty());
            shown << f.owed();
            f.wake.advance(1ms);
            QCOMPARE(f.timer.readErrorId(), "timer.error.unavailable");
            QVERIFY(f.timer.countdownText().isEmpty() && f.wire.calls.size() == 1);
            shown << f.owed();
        }
        QCOMPARE(shown, (QStringList{"0:00:00.050", "", "unknown", ""}));
    }

    void D6_aNewSignInKeepsTheLineUntilTheNextRead() {
        QStringList shown;
        for (const int status : {200, 401}) {
            DebtRig f;
            QVERIFY(f.tell("50") && enterAgain(f) && f.wire.calls.size() == 1);
            QCOMPARE(f.timer.countdownText(), "1:00:00");
            f.lines << f.owed();
            QVERIFY(f.tell("33") && f.tell("50"));
            // Once more while a read is out. Its answer belongs to the sign-in before.
            f.wake.advance(1s);
            QVERIFY(enterAgain(f, '2') && f.wire.late);
            f.wire.late(status == 200 ? f.state("77") : test::reply(status, {}));
            QCOMPARE(f.login.state(), LoginModel::State::SignedIn);
            f.lines << f.owed();
            QVERIFY(f.tell("33") && f.wire.calls.size() == 5);
            f.login.signOut();
            QVERIFY(f.answerSignOut(test::reply(200, "{}")));
            QCOMPARE(f.login.state(), LoginModel::State::SignedOut);
            QVERIFY(f.timer.countdownText().isEmpty());
            shown << f.lines.mid(1) << f.owed();
        }
        const QStringList each{"0:00:00.050", "0:00:00.033", "0:00:00.050",
                               "0:00:00.050", "0:00:00.033", ""};
        QCOMPARE(shown, each + each);
    }

    void D7_theNextServerKnowsNoDebt() {
        using Kind = TimerTransport::Kind;
        DebtRig f;
        QVERIFY(f.tell("50") && f.add("0:00:00.007") && f.wire.answer(test::unavailable()));
        QVERIFY(f.tell("50") && f.can("canRetryCorrection"));
        f.lines.clear();
        QStringList offers{"api.login.v1", "api.timer-lifecycle.v1", "api.timer-adjustment.v1"};
        for (const auto kind : {Kind::AdjustmentRead, Kind::Read}) {
            const bool corrects = kind == Kind::AdjustmentRead;
            f.rejoin(offers);
            f.wake.advance(1s);
            f.lines << f.owed();
            QCOMPARE(f.wire.calls.last().kind, kind);
            QVERIFY(f.tell("50") && f.timer.canPause());
            QVERIFY(f.can("correctionOffered") == corrects && !f.can("canCorrect"));
            QCOMPARE(f.can("canRetryCorrection"), corrects);
            offers.removeLast();
        }
        f.rejoin({"api.login.v1"});
        QVERIFY(!f.timer.visible() && f.timer.countdownText().isEmpty());
        f.lines << f.owed();
        QCOMPARE(f.lines, (QStringList{"0:00:00.050", "unknown", "unknown", "unknown", ""}));
    }

    void D8_aFailedReadTakesItAway() {
        const std::pair<HttpReply, QString> failures[]{
            {test::reply(403, {}), "timer.error.denied"},
            {test::unavailable(), "timer.error.unavailable"},
            {test::reply(401, {}), ""}};
        QStringList before, restored;
        for (const auto &[failure, error] : failures) {
            DebtRig f;
            QVERIFY(f.tell("50"));
            f.wake.advance(1s);
            QVERIFY(f.read(failure) && f.timer.countdownText().isEmpty() && f.owed().isEmpty());
            QCOMPARE(f.timer.readErrorId(), error);
            QCOMPARE(f.login.state() == LoginModel::State::SignedOut, error.isEmpty());
            QCOMPARE(f.wire.calls.size(), 2);
            if (error.isEmpty())
                f.signIn();
            QVERIFY(f.tell("1") && f.wire.calls.size() == 3);
            QCOMPARE(f.wire.calls[2].kind, f.wire.calls[0].kind);
            before << f.lines[0];
            restored << f.lines[1];
        }
        QCOMPARE(restored, QStringList(3, "0:00:00.001"));
        QCOMPARE(before, QStringList(3, "0:00:00.050"));
    }

    void D9_onlyTheExactShapeCounts() {
        const auto with = [](const char *from, const char *to) {
            auto answer = owing("1");
            answer.body.replace(from, to);
            return answer;
        };
        const HttpReply damaged[]{adjusted(),
                                  with(R"("1"})", "null}"),
                                  with(R"("1"})", "1}"),
                                  owing("01"),
                                  owing("-1"),
                                  owing("9223372036854775808"),
                                  with(R"("1"})", R"("1","time_debt_ms":"1"})"),
                                  with(R"("1"})", R"("1","extra":null})"),
                                  owing("1", test::active(), kRevision.chopped(2)),
                                  with(R"("lifecycle")", R"("extra":null,"lifecycle")"),
                                  owing("1", test::ready())};
        for (const auto &answer : damaged) {
            DebtRig f;
            QVERIFY(f.tell("1") && f.free());
            f.wake.advance(1s);
            QVERIFY(f.read(answer));
            QCOMPARE(f.timer.readErrorId(), "timer.error.protocol");
            QVERIFY(f.owed().isEmpty() && f.timer.countdownText().isEmpty() && f.noCommands());
            QVERIFY(!f.can("canCorrect") && f.add("0:01") && f.wire.calls.size() == 2);
            f.wake.advance(1s);
            QVERIFY(f.wire.calls.size() == 3 && f.wire.calls[2].kind == f.wire.calls[0].kind);
        }
        for (const QStringList &offers : {QStringList{}, {"api.timer-adjustment.v1"}}) {
            DebtRig f(offers);
            auto answer = f.state({});
            answer.body.insert(answer.body.size() - 1, R"(,"time_debt_ms":"0")");
            QVERIFY(f.read(answer) && f.timer.readErrorId() == "timer.error.protocol");
        }
    }

    void D10_anOlderServerSaysThatItIsUnknown() {
        using Kind = TimerTransport::Kind;
        for (const bool corrects : {false, true}) {
            DebtRig f(QStringList{"api.timer-debt.v10"} +
                      QStringList(corrects, "api.timer-adjustment.v1"));
            QVERIFY(f.tell("50", test::ready()) && f.tell("50") && f.timer.canPause());
            QCOMPARE(f.can("canCorrect"), corrects);
            QVERIFY(f.tell("50", test::finished()));
            QCOMPARE(f.lines, (QStringList{"", "unknown", "unknown finished"}));
            for (const auto &call : f.wire.calls)
                QCOMPARE(call.kind, corrects ? Kind::AdjustmentRead : Kind::Read);
        }
    }

    // 2562047788015 h, 12 min and 55.807 s are 9223372036854775807 ms.
    void D11_theLargestDebtIsExact() {
        DebtRig f;
        const auto german = useLocale(QLocale::German);
        QVERIFY(f.tell("9223372036854775807"));
        QVERIFY(f.tell("1000", test::active({{"phase", "grace"}, {"main_ms", "0"}})));
        QCOMPARE(f.timer.statusId(), "timer.status.grace");
        QVERIFY(f.tell("1", test::active({{"main_ms", "0"}, {"awaiting_confirmation", true}})));
        QCOMPARE(f.timer.statusId(), "timer.status.awaiting_confirmation");
        QCOMPARE(f.lines, (QStringList{"2562047788015:12:55,807", "0:00:01", "0:00:00,001"}));
    }

    // #501 part B2a, F1 and F2: a format chosen while something is shown changes only its spelling.
    void F1_theChosenFormatOfACorrection() {
        const auto paused = [](const char *mainMs) {
            return test::active({{"main_ms", mainMs}, {"pause_reasons", QJsonArray{"manual"}}});
        };
        DebtRig f;
        LanguageModel language("en_US", std::nullopt);
        const bool bound = follow(f.timer, language);
        QVERIFY(f.tell("7", paused("100"), kHeld) && f.ask("removeTime", "0:00:00.150"));
        QCOMPARE(f.owed() + ' ' + f.shown(), "0:00:00.007 Question -0:00:00.150 - - - -");
        const auto countdown = f.timer.countdownText();
        QSignalSpy debt(&f.timer, signalOf(f.timer, "debt"));
        QSignalSpy amounts(&f.timer, signalOf(f.timer, "correctionAmounts"));
        language.setFormatChoice("de_DE");
        QCOMPARE(f.owed(), "0:00:00,007");
        QVERIFY(bound && debt.count() && amounts.count());
        QCOMPARE(f.shown(), "Question -0:00:00,150 - - - -");
        QCOMPARE(f.timer.countdownText(), countdown);
        QVERIFY(f.wire.calls.size() == 1 && f.confirm("CarryTimeDebt"));
        const auto id = f.sent("-150", kHeld, {}, "carry_time_debt");
        const auto body = f.wire.calls.last().body;
        QVERIFY(!id.isEmpty() && f.wire.calls.size() == 2);
        QVERIFY(f.wire.answer(test::unknownOutcome()));
        QVERIFY(f.tell("7", paused("100"), kHeldNewer));
        language.setFormatChoice("en_US");
        QCOMPARE(f.shown(), "Unconfirmed -0:00:00.150 - - - -");
        QVERIFY(f.wire.calls.size() == 3 && f.act("retryCorrection"));
        QVERIFY(f.wire.calls.size() == 4 && f.wire.calls.last().body == body);
        QVERIFY(f.wire.answer(corrected("-150 -100 0 50 0 0")));
        language.setFormatChoice("de_DE");
        QCOMPARE(f.shown(), "Recorded -0:00:00,150 -0:00:00,100 - - -");
        QCOMPARE(f.added() + ' ' + f.owed(), "0:00:00,050 0:00:00,007");
        QVERIFY(f.tell("57", paused("0"), kHeldNewer) && f.wire.calls.size() == 5);
        QCOMPARE(f.owed(), "0:00:00,057");
        language.setFormatChoice("");
        QCOMPARE(f.shown(), "Recorded -0:00:00.150 -0:00:00.100 - - -");
        QCOMPARE(f.added() + ' ' + f.owed(), "0:00:00.050 0:00:00.057");
        // Without a choice the debt is spelled as it is read, and the receipt as it came.
        const auto german = useLocale(QLocale::German);
        QCOMPARE(f.added() + ' ' + f.owed(), "0:00:00.050 0:00:00,057");
    }

    void F2_theChosenFormatOfARestoredEvent() {
        test::RestoreRig rig;
        LanguageModel language("en_US", std::nullopt);
        const bool bound = follow(rig.model, language);
        const auto english =
            test::restoreFacts("active main 0:01:30.500 0:02:00.250 waiting false");
        const QString german =
            "1. Januar 1970, 05:45:02 (UTC+5:45) active main 0:01:30,500 "
            "0:02:00,250 waiting false timer.reason.manual,timer.reason.schedule "
            "1. Januar 1970, 05:45:01 (UTC+5:45) "
            "1. Januar 1970, 05:46 (UTC+5:45) false";
        QVERIFY(rig.enter());
        QVERIFY(rig.answer(200, test::restoreM({"90000", "90500", "120000", "120250"})));
        rig.model.ask();
        QCOMPARE(test::restoreLine(rig.model.facts()), english);
        QSignalSpy facts(&rig.model, signalOf(rig.model, "facts"));
        language.setFormatChoice("de_DE");
        QCOMPARE(test::restoreLine(rig.model.facts()), german);
        QVERIFY(bound && facts.count());
        // Without a choice it is again as the system had it at the reply.
        QLocale::setDefault(QLocale(QLocale::German));
        language.setFormatChoice("");
        QCOMPARE(test::restoreLine(rig.model.facts()), english);
        QCOMPARE(rig.state(), "facts asking check offered 1 0 1 1");
        QVERIFY(rig.send());
        language.setFormatChoice("de_DE");
        QCOMPARE(rig.state(), "overlay.running offered pending 1 1 1 1");
    }

  private:
    static void compareStatus(const QList<StatusStep> &steps) {
        FakeClock clock;
        TimerStatusModel model([&clock] { return clock.now; });
        const auto fixtures = fixture("snapshots.json");
        QList<TimerStatusView> actual;
        QList<TimerStatusView> expected;
        std::optional<TimerSnapshot> sample;
        for (const auto &step : steps) {
            if (step.sample) {
                sample = snapshot(example(fixtures, QString::fromLatin1(step.sample)));
                model.acceptSnapshot(*sample);
            }
            clock.advance(step.elapsed);
            model.refresh();
            actual.append(model.view());
            expected.append({sample, step.status, step.main, step.grace});
        }
        QCOMPARE(actual, expected);
    }
};

QTEST_GUILESS_MAIN(DesktopTimerTests)
#include "desktop_timer_tests.moc"
