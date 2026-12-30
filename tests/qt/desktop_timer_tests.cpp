// SPDX-License-Identifier: GPL-3.0-or-later
// #1178 fixture-only examples and oracles: tests/fixtures/desktop/timer/README.md.
#include "desktop_restore_fixture.hpp"
#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/timer_command_preview_model.hpp"
#include "subathon/desktop/timer_status_model.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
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
