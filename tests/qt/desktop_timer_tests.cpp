// SPDX-License-Identifier: GPL-3.0-or-later
// #1178 fixture-only examples and oracles: tests/fixtures/desktop/timer/README.md.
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
