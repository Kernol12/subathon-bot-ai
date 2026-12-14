// SPDX-License-Identifier: GPL-3.0-or-later
// #1179 examples and fixed data: tests/fixtures/desktop/milestone/README.md.
#include "subathon/desktop/milestone_command_preview_model.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include <initializer_list>
#include <utility>

using namespace subathon::desktop;
using namespace std::chrono_literals;

namespace {

QJsonObject fixture(const char *name) {
    QFile file(QStringLiteral(SUBATHON_DESKTOP_MILESTONE_FIXTURES "/") + QString::fromLatin1(name));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Cannot read milestone fixture %s: %s", name, qPrintable(file.errorString()));
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    if (!document.isObject())
        qFatal("Invalid milestone fixture %s: %s", name, qPrintable(error.errorString()));
    return document.object();
}

QJsonValue example(const QJsonObject &examples, const QString &tag) {
    const auto value = examples.value(tag);
    if (value.isUndefined())
        qFatal("Missing milestone fixture example %s", qPrintable(tag));
    return value;
}

// These decoders only unpack the fake's named, authored values.
#define FIXTURE_ENUM(Type, ...)                                                                    \
    Type named(const QJsonValue &value, Type) {                                                    \
        const QString name = value.toString();                                                     \
        const QStringList names{__VA_ARGS__};                                                      \
        const auto index = names.indexOf(name);                                                    \
        if (index >= 0)                                                                            \
            return static_cast<Type>(index);                                                       \
        qFatal("Unknown milestone fixture " #Type ": %s", qPrintable(name));                       \
    }

FIXTURE_ENUM(MilestoneActionKind, "Time", "Animation", "Audio", "Chat", "Modifier")
FIXTURE_ENUM(MilestoneActionState, "Unstarted", "Started", "Completed", "Cancelled", "Interrupted")
FIXTURE_ENUM(MilestoneGroupState, "Queued", "Deferred", "Skipped", "Performed", "Held",
             "Interrupted")
FIXTURE_ENUM(MilestoneSender, "Default", "Bot", "Broadcaster")
FIXTURE_ENUM(MilestoneRelease, "Run", "Defer", "Skip")
FIXTURE_ENUM(MilestoneReplay, "KeepPerformed", "ReplayWhenEarned")
FIXTURE_ENUM(MilestoneStop, "Continue", "Hold")
FIXTURE_ENUM(MilestoneRefund, "Continue", "Review", "Skip")
FIXTURE_ENUM(MilestonePlaybackStop, "Requested", "Unsupported")
FIXTURE_ENUM(MilestoneCommandOutcome, "Accepted", "Rejected")
#undef FIXTURE_ENUM

template <typename Enum> Enum named(const QJsonValue &value) { return named(value, Enum{}); }

template <typename Convert>
auto sequence(const QJsonValue &value, Convert convert) -> QList<decltype(convert(QJsonValue{}))> {
    QList<decltype(convert(QJsonValue{}))> values;
    for (const QJsonValue &entry : value.toArray())
        values.append(convert(entry));
    return values;
}

template <typename Convert>
auto optional(const QJsonValue &value, Convert convert)
    -> std::optional<decltype(convert(QJsonValue{}))> {
    if (value.isNull() || value.isUndefined())
        return std::nullopt;
    return convert(value);
}

QString string(const QJsonValue &value) { return value.toString(); }
QStringList strings(const QJsonValue &value) { return sequence(value, string); }
MilestoneDuration duration(const QJsonValue &value) { return MilestoneDuration(value.toInteger()); }

MilestoneTargetChange targetChange(const QJsonValue &value) {
    const auto fields = value.toArray();
    return {string(fields.at(0)), string(fields.at(1)), string(fields.at(2))};
}

MilestoneTiming timingPair(const QJsonValue &value) {
    const auto fields = value.toArray();
    return {duration(fields.at(0)), duration(fields.at(1))};
}

class FixtureSamples {
  public:
    MilestoneProgress progress(const QJsonValue &tag) const {
        const auto f = lookup("progress", tag).toArray();
        return {string(f.at(0)), strings(f.at(1)), optional(f.at(2), string), string(f.at(3)),
                string(f.at(4))};
    }

    MilestoneTrackSnapshot track(const QString &tag) const {
        const auto history =
            data_.value("track").toObject().value(tag).toObject().value("targetHistory");
        const auto changes = sequence(history, targetChange);
        auto targets = sequence(data_.value("targets"), [&](const auto &entry) {
            const auto f = entry.toArray();
            return MilestoneTarget{
                string(f.at(0)), string(f.at(1)), string(f.at(2)),
                sequence(f.at(3), [&](const auto &id) { return definition(id); })};
        });
        for (const auto &change : changes)
            for (auto &target : targets)
                if (target.milestone == change.milestone)
                    target.threshold = change.revised;
        return {targets, progress(tag), changes};
    }

    MilestoneTimingSettings timing(const QJsonValue &tag) const {
        const auto f = lookup("timing", tag).toArray();
        return {timingPair(f.at(0)), sequence(f.at(1), [](const auto &entry) {
                    const auto fields = entry.toArray();
                    return MilestoneTimingOverride{string(fields.at(0)), timingPair(fields.at(1))};
                })};
    }

    MilestoneQueueControls controls(const QJsonValue &tag) const {
        const auto f = lookup("controls", tag).toArray();
        const auto holds = sequence(f.at(4), [](const auto &entry) {
            const auto fields = entry.toArray();
            return MilestoneReviewHold{string(fields.at(0)), string(fields.at(1))};
        });
        return {
            f.at(0).toBool(), f.at(1).toBool(), f.at(2).toBool(), optional(f.at(3), string), holds,
            strings(f.at(5))};
    }

    MilestoneActionGroup group(const QJsonValue &tag) const {
        const auto f = lookup("groups", tag).toArray();
        const auto actions = sequence(f.at(3), [&](const auto &entry) {
            const auto fields = entry.toArray();
            return MilestoneQueuedAction{definition(fields.at(0)),
                                         named<MilestoneActionState>(fields.at(1))};
        });
        const auto effects = optional(f.at(4), [&](const auto &id) {
            return sequence(lookup("effects", id), [](const auto &entry) {
                const auto fields = entry.toArray();
                return MilestonePerformedEffect{string(fields.at(0)),
                                                named<MilestoneActionKind>(fields.at(1)),
                                                string(fields.at(2))};
            });
        });
        return {string(f.at(0)), string(f.at(1)), named<MilestoneGroupState>(f.at(2)), actions,
                effects.value_or(QList<MilestonePerformedEffect>{})};
    }

    QList<MilestoneActionGroup> groups(const QJsonValue &tags) const {
        return sequence(tags, [&](const auto &tag) { return group(tag); });
    }

    MilestoneTimelineSnapshot timeline(const QString &tag) const {
        const auto f = lookup("timeline", tag).toArray();
        return {duration(f.at(0)), optional(f.at(1), string), timing(f.at(2)), controls(f.at(3)),
                groups(f.at(4))};
    }

  private:
    QJsonValue lookup(const char *section, const QJsonValue &tag) const {
        return example(data_.value(QLatin1StringView(section)).toObject(), string(tag));
    }

    MilestoneActionDefinition definition(const QJsonValue &tag) const {
        const auto f = lookup("definitions", tag).toArray();
        return {string(f.at(0)), named<MilestoneActionKind>(f.at(1)), string(f.at(2)),
                optional(f.at(3), named<MilestoneSender>)};
    }

    QJsonObject data_ = fixture("snapshots.json");
};

class FixturePreviews {
  public:
    MilestoneCommandPreview preview(const char *section, const QString &tag) const {
        const auto row = example(data_.value(QLatin1StringView(section)).toObject(), tag);
        const auto object = row.toObject();
        const auto f = row.toArray();
        const QLatin1StringView kind(section);
        if (kind == "target-edit")
            return MilestoneTargetEditPreview{targetChange(object.value("target")),
                                              change(object.value("progress").toArray()),
                                              release(object.value("release").toArray())};
        if (kind == "manual")
            return MilestoneManualPreview{change(f), string(data_.value("manualActor")),
                                          string(data_.value("manualReason")),
                                          release(QJsonArray{f.at(2)})};
        if (kind == "reset") {
            const auto details = data_.value("resetDetails").toObject();
            return MilestoneResetPreview{change(object.value("progress").toArray()),
                                         string(details.value("first")),
                                         string(details.value("threshold")),
                                         strings(details.value("affected")),
                                         object.value("below").toBool(),
                                         optional(object.value("correction"), string),
                                         strings(details.value("cancel")),
                                         samples_.groups(details.value("retain")),
                                         sequence(details.value("choices"), named<MilestoneReplay>),
                                         optional(object.value("replay"), named<MilestoneReplay>)};
        }
        if (kind == "timing")
            return MilestoneTimingPreview{samples_.timing(f.at(0)), samples_.timing(f.at(1))};
        if (kind == "controls")
            return MilestoneQueueControlsPreview{samples_.controls(f.at(0)),
                                                 samples_.controls(f.at(1))};
        if (kind == "replace")
            return MilestoneReplacementPreview{samples_.group(f.at(0)), samples_.group(f.at(1))};
        if (kind == "stop") {
            const auto details = data_.value("stopDetails").toObject();
            const auto playback = sequence(details.value("playback"), [](const auto &entry) {
                const auto fields = entry.toArray();
                return MilestonePlaybackStopPreview{string(fields.at(0)),
                                                    named<MilestonePlaybackStop>(fields.at(1))};
            });
            return MilestoneStopPreview{samples_.group(details.value("current")),
                                        samples_.group(details.value("proposed")),
                                        samples_.controls(f.at(0)),
                                        playback,
                                        sequence(details.value("choices"), named<MilestoneStop>),
                                        named<MilestoneStop>(details.value("default")),
                                        optional(f.at(1), named<MilestoneStop>)};
        }
        if (kind == "refund") {
            const auto details = data_.value("refundDetails").toObject();
            return MilestoneRefundPreview{
                samples_.progress(details.value("progress")),
                samples_.groups(details.value("current")),
                samples_.groups(f.at(2)),
                samples_.controls(f.at(1)),
                sequence(details.value("choices"), named<MilestoneRefund>),
                named<MilestoneRefund>(details.value("default")),
                named<MilestoneRefund>(f.at(0))};
        }
        qFatal("Unknown milestone preview section %s", section);
    }

    MilestoneCommandResult feedback(const QString &tag) const {
        const auto f = example(data_.value("feedback").toObject(), tag).toArray();
        return {named<MilestoneCommandOutcome>(f.at(0)),
                optional(f.at(1), [](const auto &value) { return value.toInt(); }),
                string(f.at(2))};
    }

  private:
    MilestoneProgressChange change(const QJsonArray &references) const {
        return {samples_.progress(references.at(0)), samples_.progress(references.at(1))};
    }

    MilestoneReleasePreview release(const QJsonArray &references) const {
        if (references.isEmpty())
            return {};
        const auto f =
            example(data_.value("release").toObject(), string(references.first())).toArray();
        const auto groups = sequence(f.at(3), [](const auto &entry) {
            const auto fields = entry.toArray();
            return MilestoneGroupDisposition{string(fields.at(0)),
                                             named<MilestoneGroupState>(fields.at(1))};
        });
        return {strings(f.at(0)), sequence(f.at(1), named<MilestoneRelease>),
                optional(f.at(2), named<MilestoneRelease>), groups};
    }

    FixtureSamples samples_;
    QJsonObject data_ = fixture("commands.json");
};

class ScriptedCommands : public MilestoneCommandSource {
  public:
    ScriptedCommands(MilestoneCommandPreview preview, MilestoneCommandResult response)
        : ScriptedCommands(QList{std::move(preview)}, std::move(response)) {}

    ScriptedCommands(QList<MilestoneCommandPreview> replies, MilestoneCommandResult response)
        : replies_(std::move(replies)), response_(std::move(response)) {}

    MilestoneCommandPreview preview(const MilestoneCommandRequest &request) override {
        previews.append(request);
        if (replies_.isEmpty())
            return {};
        return replies_.takeFirst();
    }

    MilestoneCommandResult result(const MilestoneCommandRequest &request) override {
        submissions.append(request);
        return response_;
    }

    QList<MilestoneCommandRequest> previews;
    QList<MilestoneCommandRequest> submissions;

  private:
    QList<MilestoneCommandPreview> replies_;
    MilestoneCommandResult response_;
};

struct Observation {
    const char *track;
    const char *timeline;
};

void observationRow(const char *tag, std::initializer_list<Observation> observations) {
    QTest::newRow(tag) << QList<Observation>(observations);
}

void commandRow(const char *tag, const char *section, MilestoneCommand command,
                const char *result = "accepted", quint64 revision = 17) {
    QTest::newRow(tag) << QString::fromLatin1(section)
                       << MilestoneCommandRequest{QStringLiteral("demo/ Milestone ") +
                                                      QString::fromLatin1(tag),
                                                  revision, std::move(command)}
                       << (result ? QString::fromLatin1(result) : QString{});
}

CompleteMilestones manual(QStringList ids, std::optional<MilestoneRelease> release) {
    return {std::move(ids), QStringLiteral("Example operator"),
            QStringLiteral("Résumé after the showcase."), release};
}

ReplaceMilestoneActions revisedChat(MilestoneSender sender) {
    return {
        "ga",
        {{"chat-a", MilestoneActionKind::Chat, QStringLiteral("Encore, les étoiles !"), sender}}};
}

} // namespace

class DesktopMilestoneTests : public QObject {
    Q_OBJECT

  private slots:
    void snapshots_data() {
        QTest::addColumn<QList<Observation>>("sequence");
        observationRow("track-progress",
                       {{"before-first", nullptr}, {"before-edit", nullptr}, {"full", nullptr}});
        observationRow("refund-deficit-recovery", {{"before-refund-a", "only-a-performed"},
                                                   {"refunded-a", "only-a-performed"},
                                                   {"before-refund-a", "only-a-later"}});
        observationRow("supplied-text", {{"refunded-a-server-text", "only-a-performed"}});
        observationRow("corrected-history",
                       {{"before-refund-a", "only-a-performed"}, {"corrected-a", "only-a-later"}});
        observationRow("sequential-releases", {{"crossed-three", "first-a"},
                                               {"crossed-three", "gap-a"},
                                               {"crossed-three", "first-b"},
                                               {"crossed-three", "gap-b"},
                                               {"crossed-three", "first-c"},
                                               {"crossed-three", "all-performed"}});
        observationRow("countdown-independent", {{"crossed-three", "countdown-paused"},
                                                 {"crossed-three", "countdown-followed"}});
        observationRow("independent-holds", {{"crossed-three", "pause-held"},
                                             {"crossed-three", "resume-held"},
                                             {"crossed-three", "review-still-held"}});
        observationRow("refund-review-resolve-b",
                       {{"refund-shortfall", "refund-review-held"},
                        {"refund-shortfall", "refund-review-b-resolved"}});
        observationRow("interrupted-playback",
                       {{"crossed-three", "first-a"}, {"crossed-three", "interrupted"}});
    }

    void snapshots() {
        QFETCH(QList<Observation>, sequence);
        FixtureSamples samples;
        MilestoneTrackModel track;
        MilestoneActionQueueModel timeline;
        using Track = std::optional<MilestoneTrackSnapshot>;
        using Timeline = std::optional<MilestoneTimelineSnapshot>;
        QList<std::pair<Track, Timeline>> shown;
        QList<std::pair<Track, Timeline>> expected;
        for (const auto &step : sequence) {
            auto trackSample = samples.track(QString::fromLatin1(step.track));
            Timeline timelineSample;
            track.acceptSnapshot(trackSample);
            if (step.timeline) {
                timelineSample = samples.timeline(QString::fromLatin1(step.timeline));
                timeline.acceptSnapshot(*timelineSample);
            }
            shown.append(std::make_pair(track.view(), timeline.view()));
            expected.append(
                std::make_pair(Track{std::move(trackSample)}, std::move(timelineSample)));
        }
        QCOMPARE(shown, expected);
    }

    void commands_data() {
        using Release = MilestoneRelease;
        QTest::addColumn<QString>("section");
        QTest::addColumn<MilestoneCommandRequest>("request");
        QTest::addColumn<QString>("resultTag");
        commandRow("edit-preview", "target-edit", EditMilestoneTarget{"b", "1450.125", {}},
                   nullptr);
        commandRow("edit-run", "target-edit", EditMilestoneTarget{"b", "1450.125", Release::Run});
        commandRow("edit-defer", "target-edit",
                   EditMilestoneTarget{"b", "1450.125", Release::Defer});
        commandRow("edit-skip", "target-edit", EditMilestoneTarget{"b", "1450.125", Release::Skip});
        commandRow("edit-no-crossing", "target-edit", EditMilestoneTarget{"b", "2250.25", {}});
        commandRow("edit-completed", "target-edit", EditMilestoneTarget{"a", "900", {}});
        commandRow("edit-order-rejected", "target-edit", EditMilestoneTarget{"b", "3100", {}},
                   "edit-order-rejected");
        commandRow("manual-preview", "manual", manual({"b", "c"}, {}), nullptr);
        commandRow("manual-next-run", "manual", manual({"b"}, Release::Run));
        commandRow("manual-next-defer", "manual", manual({"b"}, Release::Defer));
        commandRow("manual-next-skip", "manual", manual({"b"}, Release::Skip));
        commandRow("manual-sequence-run", "manual", manual({"b", "c"}, Release::Run));
        commandRow("manual-sequence-defer", "manual", manual({"b", "c"}, Release::Defer));
        commandRow("manual-sequence-skip", "manual", manual({"b", "c"}, Release::Skip));
        commandRow("reset-score-blocked", "reset", ResetMilestones{"b", {}}, nullptr);
        commandRow("reset-keep", "reset", ResetMilestones{"b", MilestoneReplay::KeepPerformed});
        commandRow("reset-replay", "reset",
                   ResetMilestones{"b", MilestoneReplay::ReplayWhenEarned});
        commandRow("global-timing", "timing", SetMilestoneTiming{{}, {12000ms, 1500ms}});
        commandRow("milestone-timing", "timing",
                   SetMilestoneTiming{QStringLiteral("b"), {6500ms, 2000ms}});
        commandRow("pause", "controls", MilestoneQueueAction::Pause);
        commandRow("resume", "controls", MilestoneQueueAction::Resume);
        commandRow("follow", "controls", SetMilestoneCountdownFollow{true});
        commandRow("unfollow", "controls", SetMilestoneCountdownFollow{false});
        commandRow("replace-default", "replace", revisedChat(MilestoneSender::Default));
        commandRow("replace-bot", "replace", revisedChat(MilestoneSender::Bot));
        commandRow("replace-broadcaster", "replace", revisedChat(MilestoneSender::Broadcaster));
        commandRow("stop-preview", "stop", StopMilestoneGroup{"ga", {}}, nullptr);
        commandRow("stop-continue", "stop", StopMilestoneGroup{"ga", MilestoneStop::Continue});
        commandRow("stop-hold", "stop", StopMilestoneGroup{"ga", MilestoneStop::Hold});
        commandRow("refund-continue", "refund",
                   ReviewMilestoneRefund{"gb", MilestoneRefund::Continue});
        commandRow("refund-review", "refund", ReviewMilestoneRefund{"gb", MilestoneRefund::Review});
        commandRow("refund-skip", "refund", ReviewMilestoneRefund{"gb", MilestoneRefund::Skip});
        commandRow("scripted-403", "manual", manual({"b"}, Release::Run), "scripted-403", 43);
    }

    void commands() {
        QFETCH(QString, section);
        QFETCH(MilestoneCommandRequest, request);
        QFETCH(QString, resultTag);
        const FixturePreviews script;
        const auto tag = QString::fromLatin1(QTest::currentDataTag());
        const auto reply = script.preview(section.toLatin1().constData(), tag);
        const auto feedback =
            script.feedback(resultTag.isNull() ? QStringLiteral("accepted") : resultTag);
        ScriptedCommands fake(reply, feedback);
        MilestoneCommandPreviewModel model(fake);
        const FixtureSamples samples;
        const auto trackSample = samples.track(QStringLiteral("before-edit"));
        const auto timelineSample = samples.timeline(QStringLiteral("only-a-performed"));
        MilestoneTrackModel track;
        MilestoneActionQueueModel timeline;
        track.acceptSnapshot(trackSample);
        timeline.acceptSnapshot(timelineSample);

        model.showPreview(request);
        const auto preview = model.preview();
        const auto beforeResult = model.result();
        const auto submissionsAfterPreview = fake.submissions;
        const auto trackAfterPreview = track.view();
        const auto timelineAfterPreview = timeline.view();
        if (!resultTag.isNull())
            model.requestResult();

        using Result = std::optional<MilestoneCommandResult>;
        if (feedback.outcome == MilestoneCommandOutcome::Rejected)
            QCOMPARE(model.result(), Result{feedback});
        QCOMPARE(preview, std::optional{reply});
        QCOMPARE(beforeResult, Result{});
        QCOMPARE(fake.previews, QList{request});
        QCOMPARE(submissionsAfterPreview, QList<MilestoneCommandRequest>{});
        QCOMPARE(model.result(), resultTag.isNull() ? Result{} : Result{feedback});
        QCOMPARE(fake.submissions,
                 resultTag.isNull() ? QList<MilestoneCommandRequest>{} : QList{request});
        QCOMPARE(model.preview(), std::optional{reply});
        QCOMPARE(trackAfterPreview, std::optional{trackSample});
        QCOMPARE(timelineAfterPreview, std::optional{timelineSample});
        QCOMPARE(track.view(), std::optional{trackSample});
        QCOMPARE(timeline.view(), std::optional{timelineSample});

        if (tag == u"manual-next-defer" || tag == u"manual-next-skip") {
            const auto nextTrack = samples.track(QStringLiteral("manual-next"));
            const auto nextTimeline = samples.timeline(tag);
            track.acceptSnapshot(nextTrack);
            timeline.acceptSnapshot(nextTimeline);
            QCOMPARE(track.view(), std::optional{nextTrack});
            QCOMPARE(timeline.view(), std::optional{nextTimeline});
        }
    }

    void previewReplacement_data() {
        QTest::addColumn<bool>("submitFirst");
        QTest::newRow("latest-preview") << false;
        QTest::newRow("preview-clears-result") << true;
    }

    void previewReplacement() {
        QFETCH(bool, submitFirst);
        const FixturePreviews script;
        const auto noChoiceReply = script.preview("target-edit", QStringLiteral("edit-preview"));
        const auto runReply = script.preview("target-edit", QStringLiteral("edit-run"));
        const auto accepted = script.feedback(QStringLiteral("accepted"));
        const MilestoneCommandRequest noChoice{QStringLiteral("demo/ Edit preview"), 17,
                                               EditMilestoneTarget{"b", "1450.125", {}}};
        const MilestoneCommandRequest run{
            QStringLiteral("demo/ Edit run"), 19,
            EditMilestoneTarget{"b", "1450.125", MilestoneRelease::Run}};
        const auto &first = submitFirst ? run : noChoice;
        const auto &second = submitFirst ? noChoice : run;
        QList replies{noChoiceReply, runReply};
        if (submitFirst)
            replies.swapItemsAt(0, 1);
        const auto expectedPreview = replies.back();
        ScriptedCommands fake(std::move(replies), accepted);
        MilestoneCommandPreviewModel model(fake);

        model.showPreview(first);
        if (submitFirst)
            model.requestResult();
        const auto firstResult = model.result();
        model.showPreview(second);
        const auto afterReplacement = model.result();
        if (!submitFirst)
            model.requestResult();

        using Result = std::optional<MilestoneCommandResult>;
        QCOMPARE(firstResult, submitFirst ? Result{accepted} : Result{});
        QCOMPARE(afterReplacement, Result{});
        QCOMPARE(model.preview(), std::optional{expectedPreview});
        QCOMPARE(fake.previews, (QList{first, second}));
        QCOMPARE(fake.submissions, QList{run});
    }
};

QTEST_GUILESS_MAIN(DesktopMilestoneTests)
#include "desktop_milestone_tests.moc"
