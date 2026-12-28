// SPDX-License-Identifier: GPL-3.0-or-later
// #1179 examples and fixed data: tests/fixtures/desktop/milestone/README.md.
#include "../../desktop/src/milestone_progress_json.hpp"
#include "desktop_guided_setup_fixture.hpp"
#include "desktop_milestone_view_fixture.hpp"
#include "desktop_time_setup_fixture.hpp"
#include "subathon/desktop/milestone_command_preview_model.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QTest>

#include <array>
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

namespace {

// Public read examples P §6. Whole points have no decimals in either language.
MilestoneDisplay expectedCard(int row) {
    const QString a = "1000";
    const QString b = "2000";
    switch (row) {
    case 1:
        return {"scene.track.position.before_first", "250", "0/2", {}, a, "750", {},
                MilestoneFill{250000000, 1000000000, 250000, "25%"}};
    case 2:
        return {"scene.track.position.between_targets", "1500", "1/2", a, b, "500", {},
                MilestoneFill{500000000, 1000000000, 500000, "50%"}};
    case 3:
        return {"scene.track.position.all_completed", b, "2/2", b, {}, {}, {}, {}};
    case 4:
        return {"scene.track.position.between_targets", "800", "1/2", a, b, "1200", "200",
                MilestoneFill{0, 1000000000, 0, "0%"}};
    case 5:
        return {"scene.track.position.empty", "500", "0/0", {}, {}, {}, {}, {}};
    default:
        qFatal("Unknown progress example");
    }
}

// The same with every target and how many of them are reached (#1667).
MilestoneDisplay expectedProgress(int row) {
    auto expected = expectedCard(row);
    if (row != 5)
        expected.targets = {"1000", "2000"};
    expected.reached = std::array{0, 1, 2, 1, 0}.at(row - 1);
    return expected;
}

QJsonObject sampleBody(int row = 2) {
    return QJsonDocument::fromJson(test::progressExample(row).body).object();
}

HttpReply success(const QJsonObject &body) {
    return test::reply(200, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

std::optional<MilestoneDisplay> decoded(const QJsonObject &body, const QLocale &locale = QLocale()) {
    return milestone_json::decode(success(body), locale);
}

QJsonObject changed(QJsonObject body, const QString &key, const QJsonValue &value) {
    body.insert(key, value);
    return body;
}

QJsonObject entry(const QString &ref, const QString &target) {
    return {{"milestone_ref", ref}, {"target_micro_points", target}};
}

QJsonObject interval(const QString &earned, const QString &span) {
    return {{"earned_micro_points", earned}, {"span_micro_points", span}};
}

// #1794: the example of the details read, "Karaoke <3" reached at 1100 and then an unnamed target.
HttpReply detailsExample() { return test::reply(200, test::example("milestone-details.json")); }

// The example with one member of an entry changed; an undefined value removes it.
QJsonObject detailsWith(int index, const QString &key, const QJsonValue &value) {
    const auto body = QJsonDocument::fromJson(detailsExample().body).object();
    auto entries = body.value("milestones").toArray();
    entries[index] = changed(entries.at(index).toObject(), key, value);
    return changed(body, "milestones", entries);
}

// #1515: what the page shows of the saved milestones; one without a name has an empty one.
QVariantMap saved(const QStringList &targets, const QStringList &names) {
    return {{"targets", targets}, {"names", names}};
}
// The i-th of many such milestones in an answer.
QByteArray entry(int i, const QByteArray &points, const QByteArray &name) {
    return QByteArray(R"({"milestone_ref":"REF","target_micro_points":"POINTS","name":NAME})")
        .replace("REF", QByteArray::number(i + 15, 16))
        .replace("POINTS", points)
        .replace("NAME", name);
}

// #1515: the page with a draft, numbers as in this place, and the three other reads that can say
// that the event has started. Every row of B is a list of steps.
struct EditRig : test::TargetsRig, test::TimePeer, test::SetupPeer {
    QLocale before;
    test::FakeClock clock;
    TimeSetupModel time{clock, [this] { return clock.now(); }, [] { return QTimeZone::utc(); }};
    test::FakeClock other;
    GuidedSetupModel guide{other, [this] { return other.now(); }};
    const QList<TransportResult> offer = server.replies;
    QStringList ids; // of every save

    explicit EditRig(const QLocale &numbers)
        : TargetsRig("api.setup-milestones.v1",
                     {"api.timer-lifecycle.v1", test::kTime, "api.setup-status.v1"}) {
        QLocale::setDefault(numbers);
        time.bind(connection, login, *this);
        guide.bind(connection, login, *this);
        model.bind(connection, login, *this, {&timer, nullptr, &time, &guide});
    }
    ~EditRig() {
        model.detach();
        QLocale::setDefault(before);
    }
    // Says what is missing before a draft can begin, or nothing.
    QString opened(const QString &read) {
        const auto missing = begin();
        const bool answered = targetsAnswer(test::targetsAt(read)) && wire.read(test::ready()) &&
                              timeAnswer(test::timeReply("G")) && get.deliver(test::setupSample());
        return !missing.isEmpty() ? missing
               : !answered        ? "no answer"
               : !model.canEdit() ? "no edit is offered"
                                  : "";
    }
    // What can begin, and the draft with what can be done with it. Then every message and what is
    // wrong. Then the milestones, the chosen one with a star, or why there are none.
    QString said() const {
        const auto draft = model.draft(), shown = model.display();
        const auto text = [&draft](const char *key) { return draft[key].toString(); };
        QStringList words{login.canSignIn() ? "signed out"
                          : model.canAdd()  ? "canAdd"
                          : model.canEdit() ? "canEdit"
                                            : ""};
        if (!draft.isEmpty())
            words << text("kind") + " [" + text("points") + "][" + text("name") + ']';
        for (auto state : {"saving", "compared", "canSave"})
            words << (draft[state].toBool() ? state : "");
        words << model.messageIds() << text("field") << text("problem")
              << (model.stateId() == u"time.locked" ? "locked" : "") << "/" << model.statusId();
        const auto points = shown["targets"].toStringList(), names = shown["names"].toStringList();
        for (int i = 0; i < points.size(); ++i)
            words << (i == model.selected() ? "*" : "") + points[i] << names[i];
        words.removeAll("");
        return words.join(' ');
    }
    // Presses Save twice. True if that sent one save with a new ID, or the last one `again`, and
    // these members: the configuration, the revision, the kind, the reference, points and a name.
    bool sends(const QString &members, bool again) {
        model.save();
        model.save();
        if (!targetsSavePending || targetsSaves.size() != ids.size() + 1)
            return false;
        const QStringList keys{"configuration_ref", "expected_revision", "kind", "milestone_ref",
                               "target_micro_points"};
        const auto words = members.split(' ');
        QJsonObject expected;
        for (int i = 0; i < std::min(words.size(), keys.size()); ++i)
            expected[keys[i]] = words[i];
        if (words[2] == u"set")
            expected["name"] = words.size() > 5 ? members.section(' ', 5) : QJsonValue();
        // Qt drops a raw U+FEFF at the start of a string. No name here has a colon, so a member
        // that is there twice shows as one too many.
        const auto last = targetsSaves.last();
        const auto object =
            QJsonDocument::fromJson(QByteArray(last).replace("\xEF\xBB\xBF", "\\uFEFF")).object();
        const auto id = object["operation_id"].toString();
        expected["operation_id"] = id;
        const bool good = again ? last == targetsSaves[ids.size() - 1] : !ids.contains(id);
        ids << id;
        static const QRegularExpression hex("^[0-9a-f]{32}\\z");
        return good && object == expected && last.count(':') == expected.size() &&
               hex.match(id).hasMatch();
    }
    // What the owner does or the server answers, and then said(). Nothing else may be sent.
    QString perform(const QString &step) {
        using Model = MilestoneSetupModel;
        static const QHash<QString, void (Model::*)()> presses{
            {"edit", &Model::edit},      {"add", &Model::add},     {"remove", &Model::remove},
            {"save", &Model::save},      {"leave", &Model::leave}, {"enter", &Model::enter},
            {"discard", &Model::discard}};
        const auto word = step.section(' ', 0, 0), rest = step.section(' ', 1);
        const auto press = presses.value(word);
        bool done = press || word == u"change";
        if (press)
            (model.*press)();
        if (rest.contains('|')) {
            model.change(rest.section('|', 0, 0), rest.section('|', 1));
        } else if (word == u"sends" || word == u"again") {
            done = sends(rest, word == u"again");
        } else if (word == u"answer") {
            done = targetsSaveAnswer(rest == u"401"   ? test::challenge()
                                     : rest == u"403" ? test::reply(403, {})
                                     : rest == u"409" ? test::timeRefused(409, "conflict")
                                     : rest == u"503" ? test::unavailable()
                                                      : test::targetsSaved(rest));
        } else if (word == u"later" || word == u"read") {
            if (word == u"later") // otherwise the read is out already
                poll.advance(1s);
            done = targetsAnswer(test::targetsAt(rest));
        } else if (word == u"after") {
            // The press comes 3 s after a read, which expires once the model has looked at the
            // clock so many times, or directly after the press.
            ahead += 3000ms;
            looks = rest.section(' ', 0, 0).toInt();
            (model.*presses.value(rest.section(' ', 1)))();
            if (std::exchange(looks, 0) > 0)
                ahead += 1ms;
            done = true;
        } else if (word == u"lost") {
            server.replies.clear();
            done = targetsSaveAnswer(TransportFailure{});
        } else if (word == u"back") {
            server.replies = offer;
            reconnect.advance(2000ms);
            done = true;
        } else if (word == u"started") {
            for (auto *wakes : {&wake, &clock, &other})
                wakes->advance(1s);
            done = rest == u"timer"  ? wire.read(test::active())
                   : rest == u"Time" ? timeAnswer(test::timeReply("G locked"))
                                     : get.deliver(test::setupSample(true));
        }
        return done && targetsValid && targetsSaves.size() == ids.size() ? said() : "failed";
    }
};

} // namespace

class DesktopMilestoneTests : public QObject {
    Q_OBJECT

  private slots:
    void progress_data() {
        QTest::addColumn<int>("row");
        for (int i = 1; i <= 19; ++i)
            QTest::addRow("M%02d", i) << i;
    }

    void progress() {
        QFETCH(int, row);
        test::ProgressRig f(test::bothCapabilities());
        const auto initial = test::progressExample(row <= 5 ? row : 2);
        QVERIFY(f.begin());
        QVERIFY(f.wire.read(test::paused()));
        if (row != 11) {
            QVERIFY(f.progress.answer(initial));
            QCOMPARE(f.model.view(), expectedProgress(row <= 5 ? row : 2));
            QVERIFY(f.model.statusId().isEmpty());
            if (row <= 5)
                return;
            f.poll.advance(row == 9 ? 300001ms : 1s);
        }
        if (row == 9) {
            QVERIFY(f.deliver(2));
            QCOMPARE(f.model.view(), expectedProgress(2));
            QCOMPARE(f.login.state(), LoginModel::State::SignedIn);
            QCOMPARE(f.server.calls.size(), 2);
            return;
        }
        if (row == 6) {
            QVERIFY(f.progress.answer(test::challenge()));
            QVERIFY(f.login.canSignIn() && f.login.authorizationValue().isEmpty());
            QVERIFY(!f.model.visible() && !f.model.view());
            QVERIFY(!f.timer.visible() && !f.timer.view().sample);
            f.poll.advance(5s);
            f.wake.advance(5s);
            QCOMPARE(f.progress.calls, 2);
            QCOMPARE(f.wire.calls.size(), 1);
            return;
        }

        auto response = test::unavailable();
        QString status = "milestone.unavailable";
        if (row == 7 || row == 8) {
            response = test::reply(403, test::example("failure-not-authorized.json"));
            status = "milestone.denied";
        } else if (row >= 16 && row <= 18) {
            response = test::reply(row == 16 ? 400 : row == 17 ? 405 : 406,
                                   R"({"code":"invalid_primitive","correlation_id":null})");
            if (row == 17)
                response.headers.append(std::pair<QByteArray, QByteArray>{"Allow", "GET"});
            status = "milestone.protocol";
        }
        QVERIFY(f.progress.answer(response));
        QVERIFY(f.model.visible() && !f.model.view());
        QCOMPARE(f.model.statusId(), status);
        QCOMPARE(f.login.state(), LoginModel::State::SignedIn);
        QVERIFY(f.timer.visible() && f.timer.view().sample);
        QCOMPARE(f.server.calls.size(), 2);
        f.poll.advance(999ms);
        QVERIFY(!f.progress.pending);
        f.poll.advance(1ms);
        QVERIFY(f.deliver(1));
        QCOMPARE(f.model.view(), expectedProgress(1));
        QVERIFY(f.model.statusId().isEmpty());
        if (row == 16 || row == 17) {
            // The current host's fixed 400 also clears a good sample.
            QVERIFY(f.next(HttpReply{400, {}, {}}));
            QVERIFY(!f.model.view());
            QCOMPARE(f.model.statusId(), status);
        }
    }

    void G1_exactOptionalCapability() {
        test::FakeServer server;
        server.replies = {test::negotiatedWith({"api.login.v1", "api.future.v1",
                                                "api.milestone-progress.v10",
                                                "api.milestone-progress.v1"})};
        const auto result = NegotiateClient(server, {}).negotiate();
        QCOMPARE(result.state, ConnectionState::Connected);
        QCOMPARE(server.calls.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(server.calls.first().body),
                 QJsonDocument::fromJson(test::example("negotiate-minimum.json")));
        QCOMPARE(result.capabilities, (QStringList{"api.login.v1", "api.milestone-progress.v1"}));
    }

    void G2_bothGatesWithoutTimer() {
        test::ProgressRig f(test::negotiatedLogin());
        f.signIn();
        QCOMPARE(f.login.state(), LoginModel::State::SignedIn);
        QVERIFY(!f.model.visible() && !f.progress.calls);
        f.server.replies = {test::negotiatedWith({"api.login.v1", "api.milestone-progress.v10"})};
        f.connection.transportLost();
        f.poll.advance(1s);
        QVERIFY(!f.model.visible() && !f.progress.calls);
        f.server.replies.clear();
        f.connection.transportLost();
        QCOMPARE(f.connection.state(), ConnectionState::Offline);
        QVERIFY(!f.model.visible() && !f.progress.calls);
        f.login.invalidateSession();
        f.server.replies = {test::progressCapabilities()};
        f.connection.retry();
        QVERIFY(!f.model.visible() && !f.progress.calls);
        QVERIFY(f.begin());
        QVERIFY(f.deliver(1));
        QVERIFY(f.wire.calls.isEmpty());
    }

    void G4_pollAndReplace() {
        test::ProgressRig f;
        QVERIFY(f.begin());
        QVERIFY(f.deliver(1));
        QCOMPARE(f.model.view(), expectedProgress(1));
        f.poll.advance(999ms);
        QCOMPARE(f.progress.calls, 1);
        f.poll.advance(1ms);
        QCOMPARE(f.progress.calls, 2);
        QVERIFY(f.deliver(2));
        QCOMPARE(f.model.view(), expectedProgress(2));
        f.poll.advance(2500ms);
        QCOMPARE(f.progress.calls, 3);
        QVERIFY(f.deliver(3));
        QCOMPARE(f.model.view(), expectedProgress(3));
        QCOMPARE(f.progress.calls, 3);
    }

    void G5_independentOfTimerCommand() {
        test::ProgressRig f(test::bothCapabilities());
        QVERIFY(f.begin());
        QVERIFY(f.wire.read(test::paused()));
        f.wake.advance(50ms);
        f.timer.resume();
        const auto command = f.wire.command(false);
        QVERIFY(!command.isEmpty());
        QCOMPARE(f.progress.calls, 1);
        QVERIFY(f.deliver(2));
        QCOMPARE(f.model.view(), expectedProgress(2));
        f.poll.advance(1s);
        QCOMPARE(f.wire.command(false), command);
        QVERIFY(f.progress.pending);
        QVERIFY(f.wire.answer(test::challenge()));
        QVERIFY(f.login.canSignIn() && !f.timer.visible());
        QVERIFY(!f.model.visible() && !f.model.view() && !f.progress.pending);
        f.poll.advance(5s);
        QCOMPARE(f.progress.calls, 2);
    }

    void G6_offlineExpiryAndRecovery() {
        test::ProgressRig f;
        QVERIFY(f.begin());
        QVERIFY(f.deliver(2));
        f.server.replies.clear();
        QVERIFY(f.next(TransportFailure{}));
        QCOMPARE(f.connection.state(), ConnectionState::Offline);
        f.poll.advance(2s);
        f.reconnect.advance(2s);
        QCOMPARE(f.connection.state(), ConnectionState::Reconnecting);
        QVERIFY(f.model.visible());
        QCOMPARE(f.model.view(), expectedProgress(2));
        f.poll.advance(1ms);
        QVERIFY(!f.model.view());
        QCOMPARE(f.model.statusId(), "milestone.unavailable");
        QCOMPARE(f.progress.calls, 2);
        f.server.replies = {test::progressCapabilities()};
        f.reconnect.advance(2s);
        QCOMPARE(f.connection.state(), ConnectionState::Connected);
        QVERIFY(f.deliver(3));
        QCOMPARE(f.model.view(), expectedProgress(3));
        QCOMPARE(f.progress.calls, 3);
    }

    void G7_slowOutstandingRead() {
        test::ProgressRig f;
        QVERIFY(f.begin());
        QVERIFY(f.deliver(2));
        QVERIFY(f.next(test::progressExample(2)));
        f.poll.advance(1s);
        QVERIFY(f.progress.pending);
        f.poll.advance(2s);
        QCOMPARE(f.model.view(), expectedProgress(2));
        f.poll.advance(1ms);
        QVERIFY(!f.model.view());
        QCOMPARE(f.model.statusId(), "milestone.unavailable");
        QCOMPARE(f.progress.calls, 3);
        QVERIFY(f.deliver(4));
        QCOMPARE(f.model.view(), expectedProgress(4));
        QCOMPARE(f.progress.calls, 3);
        f.poll.advance(5s);
        QCOMPARE(f.progress.calls, 4);
        QVERIFY(f.progress.valid && f.progress.pending);
    }

    void G8_capabilityRemoved() {
        test::ProgressRig f;
        QVERIFY(f.begin());
        QVERIFY(f.deliver(2));
        f.poll.advance(1s);
        QVERIFY(f.progress.pending);
        f.server.replies = {test::negotiatedLogin()};
        f.connection.transportLost();
        QVERIFY(!f.model.visible() && !f.model.view() && !f.progress.pending);
        f.poll.advance(5s);
        QCOMPARE(f.progress.calls, 2);
        f.server.replies = {test::progressCapabilities()};
        f.connection.transportLost();
        QVERIFY(!f.model.view() && f.model.visible());
        QVERIFY(f.deliver(1));
        QCOMPARE(f.model.view(), expectedProgress(1));
    }

    void G9_cancelAndIgnoreLateCallbacks() {
        test::TimerRig f(test::progressCapabilities());
        test::FakeClock wake;
        test::ProgressPeer wire;
        {
            MilestoneViewModel model(wake, [&] { return wake.now(); });
            model.bind(f.connection, f.login, wire);
            f.signIn();
            QVERIFY(wire.answer(test::progressExample(2)));
            for (const auto &late : {test::progressExample(3), test::challenge()}) {
                wake.advance(1s);
                QVERIFY(wire.pending);
                f.login.invalidateSession();
                QVERIFY(!model.view() && !wire.pending && wire.late);
                f.signIn();
                QVERIFY(wire.pending);
                std::exchange(wire.late, {})(late);
                QCOMPARE(f.login.state(), LoginModel::State::SignedIn);
                QVERIFY(!model.view());
                QVERIFY(wire.answer(test::progressExample(1)));
                QCOMPARE(model.view(), expectedProgress(1));
            }
            wake.advance(1s);
            QVERIFY(wire.pending);
        }
        QVERIFY(!wire.pending && wire.late && !wake.scheduled());
        wire.late(test::challenge());
        QCOMPARE(f.login.state(), LoginModel::State::SignedIn);
    }

    void V1_opaqueReferences() {
        const auto base = sampleBody();
        const auto withRefs = [&](const QString &track, const QString &first) {
            auto body = base;
            body["track_ref"] = track;
            body["milestones"] = QJsonArray{entry(first, "1000000000"), entry("62", "2000000000")};
            return decoded(body);
        };
        const QString limit(512, 'f');
        QCOMPARE(withRefs("00", limit), expectedProgress(2));
        QCOMPARE(withRefs(limit, "00"), expectedProgress(2));
        for (const auto &bad : QStringList{QString(514, 'a'), "AA", "a", ""}) {
            QVERIFY(!withRefs(bad, "61"));
            QVERIFY(!withRefs("74", bad));
        }
    }

    void V2_targetCount() {
        auto body = sampleBody(3);
        QJsonArray targets;
        for (int i = 1; i <= 64; ++i)
            targets.append(entry(QString::number(i, 16).rightJustified(2, '0'), QString::number(i)));
        body["milestones"] = targets;
        body["completed_count"] = "64";
        const auto full = decoded(body);
        QVERIFY(full);
        QCOMPARE(full->count, "64/64");
        QCOMPARE(full->positionId, "scene.track.position.all_completed");
        QVERIFY(!full->fill && full->next.isEmpty() && full->remaining.isEmpty());
        QCOMPARE(full->reached, 64);
        // Every target in its order, with the language's decimal point and no zeros at the end.
        for (const auto &[locale, zero] :
             {std::pair(QLocale::c(), "0.0000"), std::pair(QLocale(QLocale::German), "0,0000")}) {
            QStringList all;
            for (int i = 1; i <= 64; ++i)
                all << zero + (i % 10 ? QString::number(i).rightJustified(2, '0')
                                      : QString::number(i / 10));
            QCOMPARE(decoded(body, locale).value().targets, all);
        }
        QVERIFY(!decoded(changed(body, "completed_count", "65")));
        QVERIFY(!decoded(changed(sampleBody(), "completed_count", "01")));
        QVERIFY(!decoded(changed(sampleBody(3), "completed_count", "3")));
        targets.append(entry("41", "2000000001"));
        body["remaining_micro_points"] = "1";
        body["interval"] = interval("1999999936", "1999999937");
        QVERIFY(!decoded(changed(body, "milestones", targets)));
    }

    void V3_exactLimits() {
        auto body = sampleBody(1);
        body["score_micro_points"] = "-9223372036854775808";
        body["milestones"] = QJsonArray{entry("61", "9223372036854775807")};
        body["remaining_micro_points"] = "18446744073709551615";
        const auto edge = decoded(body, QLocale::c());
        QVERIFY(edge);
        QCOMPARE(edge->score, "-9223372036854.775808");
        QCOMPARE(edge->next, "9223372036854.775807");
        QCOMPARE(edge->remaining, "18446744073709.551615");
        QVERIFY(edge->fill);
        QCOMPARE(edge->fill->fillMillionths, 0);
        QCOMPARE(edge->fill->percent, "0%");
        for (const auto &bad : {"-9223372036854775809", "9223372036854775808", "+1", "-0", "01"}) {
            QVERIFY(!decoded(changed(sampleBody(5), "score_micro_points", bad)));
            QVERIFY(!decoded(changed(sampleBody(3), "milestones",
                                     QJsonArray{entry("61", "0"), entry("62", bad)})));
        }
        QVERIFY(!decoded(changed(sampleBody(5), "score_micro_points", 0)));
        for (const auto &bad : {"18446744073709551616", "-1", "+1", "01", "-0"})
            QVERIFY(!decoded(changed(body, "remaining_micro_points", bad)));
        QVERIFY(!decoded(changed(sampleBody(5), "deficit_micro_points", 0)));
    }

    void V4_closedReplies() {
        const auto body = sampleBody();
        auto missing = sampleBody(1);
        QVERIFY(missing.value("interval").isNull());
        missing.remove("interval");
        QVERIFY(!missing.contains("interval"));
        const auto bytes = success(body).body;
        const auto extra = changed(body.value("interval").toObject(), "extra", true);
        auto entries = body.value("milestones").toArray();
        entries[0] = changed(entries.at(0).toObject(), "extra", 0);
        const QList<HttpReply> invalid{
            success(missing), success(changed(body, "extra", 0)),
            success(changed(body, "interval", extra)), success(changed(body, "milestones", entries)),
            test::reply(200, R"({"track_ref":"74",)" + bytes.mid(1)),
            test::reply(200, bytes.chopped(1)), test::reply(200, "\xEF\xBB\xBF" + bytes),
            success(changed(body, "milestones", QJsonObject{})),
            success(changed(body, "completed_count", 1)),
            success(changed(body, "score_micro_points", QJsonValue::Null)),
            test::reply(200, bytes, "text/plain"),
            test::reply(200, bytes, "application/json", {"content-type: application/json"}),
            test::reply(200, bytes.leftJustified(65537, ' ')), HttpReply{}};
        test::ProgressRig f;
        QVERIFY(f.begin());
        QVERIFY(f.deliver(2));
        for (const auto &bad : invalid) {
            QCOMPARE(f.model.view(), expectedProgress(2));
            QVERIFY(f.next(bad));
            QVERIFY(!f.model.view());
            QCOMPARE(f.model.statusId(), "milestone.protocol");
            QVERIFY(f.next(test::reply(200, bytes.leftJustified(65536, ' '))));
        }
        QCOMPARE(f.model.view(), expectedProgress(2));
    }

    void V5_projectionIdentities() {
        auto final = sampleBody(4);
        final["milestones"] = QJsonArray{entry("61", "1000000000")};
        final["interval"] = QJsonValue::Null;
        final["remaining_micro_points"] = QJsonValue::Null;
        MilestoneDisplay expected{
            "scene.track.position.all_completed", "800", "1/1", "1000", {}, {}, "200", {}};
        expected.targets = {"1000"};
        expected.reached = 1;
        QCOMPARE(decoded(final, QLocale::c()), expected);
        const auto base = sampleBody();
        for (const auto &bad : {interval("0", "0"), interval("1000000000", "1000000000"),
                                interval("1000000001", "1000000000"),
                                interval("500000001", "1000000000"),
                                interval("500000000", "1000000001")})
            QVERIFY(!decoded(changed(base, "interval", bad)));
        QVERIFY(!decoded(changed(base, "milestones",
                                 QJsonArray{entry("61", "1000000000"), entry("61", "2000000000")})));
        for (const auto &target : {"1000000000", "999999999"})
            QVERIFY(!decoded(changed(sampleBody(3), "milestones",
                                     QJsonArray{entry("61", "1000000000"), entry("62", target)})));
        QVERIFY(!decoded(changed(base, "deficit_micro_points", "1")));
        QVERIFY(!decoded(changed(base, "remaining_micro_points", "499999999")));
        QVERIFY(!decoded(changed(base, "remaining_micro_points", QJsonValue::Null)));
        QVERIFY(!decoded(changed(base, "interval", QJsonValue::Null)));
        QVERIFY(!decoded(changed(final, "remaining_micro_points", "0")));
        QVERIFY(!decoded(changed(sampleBody(1), "interval", interval("250000000", "1000000000"))));
        auto reached = changed(sampleBody(1), "score_micro_points", "1000000000");
        QVERIFY(!decoded(changed(reached, "remaining_micro_points", "0")));
    }

    void V6_otherResponses() {
        test::ProgressRig f;
        QVERIFY(f.begin());
        QVERIFY(f.deliver(2));
        const QList<HttpReply> failures{
            test::reply(404, test::example("failure-not-found.json")),
            test::reply(431, test::example("failure-resource-limit.json")),
            test::reply(201, test::progressExample(2).body), test::reply(503, "{}"),
            test::reply(503, test::unavailable().body.leftJustified(1025, ' ')),
            test::unknownOutcome(), HttpReply{403, {}, {}}};
        for (const auto &bad : failures) {
            QCOMPARE(f.model.view(), expectedProgress(2));
            QVERIFY(f.next(bad));
            QVERIFY(!f.model.view());
            QCOMPARE(f.model.statusId(), bad.status == 403 ? "milestone.denied" : "milestone.protocol");
            QCOMPARE(f.login.state(), LoginModel::State::SignedIn);
            QVERIFY(f.next(test::progressExample(2)));
        }
        QCOMPARE(f.model.view(), expectedProgress(2));
        QVERIFY(f.next(HttpReply{401, {}, {}}));
        QVERIFY(f.login.canSignIn() && !f.model.visible() && !f.model.view());
    }

    void V7_fillAndWholePercent() {
        struct Case {
            const char *previous;
            const char *score;
            const char *next;
            const char *remaining;
            const char *earned;
            const char *span;
            int fill;
            const char *percent;
        };
        const Case cases[]{
            {"0", "1", "3", "2", "1", "3", 333333, "33%"},
            {"0", "1", "8", "7", "1", "8", 125000, "12%"},
            {"0", "3", "8", "5", "3", "8", 375000, "38%"},
            {"-9223372036854775808", "9223372036854775806", "9223372036854775807", "1",
             "18446744073709551614", "18446744073709551615", 999999, "100%"}};
        for (const auto &c : cases) {
            auto body = sampleBody();
            body["milestones"] = QJsonArray{entry("61", c.previous), entry("62", c.next)};
            body["score_micro_points"] = c.score;
            body["remaining_micro_points"] = c.remaining;
            body["interval"] = interval(c.earned, c.span);
            const auto view = decoded(body);
            QVERIFY(view && view->fill);
            QCOMPARE(view->count, "1/2");
            QCOMPARE(view->fill->fillMillionths, c.fill);
            QCOMPARE(view->fill->percent, c.percent);
            if (QString::fromLatin1(c.previous) == "0") {
                // DO also applies before a positive first target, with a null wire interval.
                body["milestones"] = QJsonArray{entry("62", c.next)};
                body["completed_count"] = "0";
                body["interval"] = QJsonValue::Null;
                const auto first = decoded(body);
                QVERIFY(first && first->fill);
                QCOMPARE(first->fill->fillMillionths, c.fill);
                QCOMPARE(first->fill->percent, c.percent);
            }
        }
        auto before = sampleBody(1);
        before["score_micro_points"] = "-2";
        for (const auto &target : {"0", "-1", "1"}) {
            before["milestones"] = QJsonArray{entry("61", target)};
            const auto t = QString::fromLatin1(target);
            before["remaining_micro_points"] = t == "0" ? "2" : t == "-1" ? "1" : "3";
            const auto first = decoded(before, QLocale("de"));
            QVERIFY(first && first->previous.isEmpty());
            QCOMPARE(first->score, "-0,000002");
            QCOMPARE(first->positionId, "scene.track.position.before_first");
            if (t == "1") {
                QVERIFY(first->fill);
                QCOMPARE(first->fill->fillMillionths, 0);
                QCOMPARE(first->fill->percent, "0%");
            } else {
                QVERIFY(!first->fill);
            }
        }
    }

    // Zero loses its decimals, while the smallest step keeps all six.
    void V8_zeroAndSmallestStep() {
        auto body = sampleBody(1);
        body["score_micro_points"] = "-1";
        body["milestones"] = QJsonArray{entry("61", "0")};
        body["remaining_micro_points"] = "1";
        const auto english = decoded(body, QLocale("en"));
        const auto german = decoded(body, QLocale("de"));
        QVERIFY(english && german);
        QCOMPARE((QStringList{english->next, english->score, english->remaining}),
                 (QStringList{"0", "-0.000001", "0.000001"}));
        QCOMPARE((QStringList{german->next, german->score, german->remaining}),
                 (QStringList{"0", "-0,000001", "0,000001"}));
    }

    // #1794: the read with names and times, wherever the server offers it.
    void N1_detailsAlone() {
        test::ProgressRig f(test::negotiatedWith(
            {"api.login.v1", "api.milestone-details.v10", "api.milestone-details.v1"}));
        QCOMPARE(QJsonDocument::fromJson(f.server.calls.first().body),
                 QJsonDocument::fromJson(test::example("negotiate-minimum.json")));
        QCOMPARE(f.connection.capabilities(),
                 (QStringList{"api.login.v1", "api.milestone-details.v1"}));
        QVERIFY(f.begin());
        QCOMPARE(f.progress.routes, QByteArrayList{"details"});
        QVERIFY(f.progress.answer(detailsExample()));
        const auto view = f.model.view();
        QVERIFY(view && f.model.statusId().isEmpty());
        const MilestoneDisplay numbers{
            view->positionId, view->score,   view->count, view->previous, view->next,
            view->remaining,  view->deficit, view->fill,  view->targets,  view->reached};
        QCOMPARE(numbers, expectedProgress(2));
        QCOMPARE(f.progress.calls, 1);
    }

    void N3_expiryAndOtherRoute() {
        test::ProgressRig f(test::detailsCapabilities());
        QVERIFY(f.begin());
        QCOMPARE(f.progress.routes, QByteArrayList{"details"});
        QVERIFY(f.progress.answer(detailsExample()));
        f.poll.advance(1s);
        QVERIFY(f.progress.pending);
        f.poll.advance(2s);
        QVERIFY(f.model.view());
        f.poll.advance(1ms);
        QVERIFY(!f.model.view());
        QCOMPARE(f.model.statusId(), "milestone.unavailable");
        f.server.replies = {test::progressCapabilities()};
        f.connection.transportLost();
        QVERIFY(f.progress.pending && f.progress.late);
        std::exchange(f.progress.late, {})(detailsExample());
        QVERIFY(!f.model.view() && f.progress.pending);
        QVERIFY(f.deliver(2));
        QCOMPARE(f.model.view(), expectedProgress(2)); // and nothing of the details
        QCOMPARE(f.progress.routes, (QByteArrayList{"details", "details", "progress"}));
    }

    void N4_refusedDetails_data() {
        QTest::addColumn<HttpReply>("refusal");
        QTest::addColumn<QString>("status");
        QTest::newRow("403") << test::reply(403, test::example("failure-not-authorized.json"))
                             << "milestone.denied";
        QTest::newRow("503") << test::unavailable() << "milestone.unavailable";
        QTest::newRow("401") << test::challenge() << "";
    }

    void N4_refusedDetails() {
        QFETCH(HttpReply, refusal);
        QFETCH(QString, status);
        test::ProgressRig f(test::detailsCapabilities());
        QVERIFY(f.begin());
        QCOMPARE(f.progress.routes, QByteArrayList{"details"});
        QVERIFY(f.progress.answer(detailsExample()));
        QVERIFY(f.model.view());
        QVERIFY(f.next(refusal));
        QVERIFY(!f.model.view());
        QCOMPARE(f.model.statusId(), status);
        const bool over = refusal.status == 401;
        QCOMPARE(f.login.canSignIn(), over);
        QCOMPARE(f.model.visible(), !over);
        f.poll.advance(1s);
        QCOMPARE(f.progress.routes, QByteArrayList(over ? 2 : 3, "details"));
    }

    void N5_invalidDetails_data() {
        QTest::addColumn<QJsonObject>("body");
        const auto name = [](const char *tag, const QJsonValue &value) {
            QTest::newRow(tag) << detailsWith(0, "name", value);
        };
        const auto time = [](const char *tag, const QJsonValue &value, int index = 0) {
            QTest::newRow(tag) << detailsWith(index, "reached_utc_ms", value);
        };
        name("name missing", QJsonValue::Undefined);
        time("time missing", QJsonValue::Undefined);
        QTest::newRow("extra field") << detailsWith(0, "extra", true);
        name("name empty", "");
        name("name of spaces", QString(QChar(0x00A0)));
        name("name of 162 bytes", QString(81, QChar(0x00E9)));
        name("name with LF", "a\nb");
        name("name with DEL", "a\177b");
        for (const int mark : {0x0085, 0x2028, 0x2029})
            name(qPrintable("name with U+" + QString::number(mark, 16)),
                 QString("a%1b").arg(QChar(mark)));
        name("name a number", 1);
        time("time a number", 1100);
        time("time 01", "01");
        time("time too large", "9223372036854775808");
        time("time of the next", "1100", 1);
        QTest::newRow("progress body") << sampleBody(2);
        const auto partly = test::detailed(test::progressExample(3), {"Karaoke <3", QJsonValue()},
                                           {"1100", QJsonValue()});
        QTest::newRow("one of two times") << QJsonDocument::fromJson(partly.body).object();
    }

    void N5_invalidDetails() {
        QFETCH(QJsonObject, body);
        test::ProgressRig f(test::detailsCapabilities());
        QVERIFY(f.begin());
        QCOMPARE(f.progress.routes, QByteArrayList{"details"});
        QVERIFY(f.progress.answer(detailsExample()));
        QVERIFY(f.model.view());
        QVERIFY(f.next(success(body)));
        QVERIFY(f.model.visible() && !f.model.view());
        QCOMPARE(f.model.statusId(), "milestone.protocol");
    }

    // An older server: a capability that only looks like the one of the details changes nothing.
    void N6_progressStaysClosed() {
        test::ProgressRig f(test::negotiatedWith(
            {"api.login.v1", "api.milestone-details.v10", "api.milestone-progress.v1"}));
        QVERIFY(f.begin());
        QVERIFY(f.deliver(2));
        QCOMPARE(f.model.view(), expectedProgress(2));
        QVERIFY(f.next(detailsExample()));
        QVERIFY(!f.model.view());
        QCOMPARE(f.model.statusId(), "milestone.protocol");
        QCOMPARE(f.progress.routes, QByteArrayList(2, "progress"));
    }

    // #1515 A1 to A5: the saved milestones before the first Start.
    void A1_setupAlone() {
        const QLocale before;
        QLocale::setDefault(QLocale::c());
        const auto restore = qScopeGuard([&] { QLocale::setDefault(before); });
        test::TargetsRig other("api.setup-milestones.v10");
        QCOMPARE(other.begin(), "the setup is not offered");
        other.model.enter();
        QCOMPARE(other.targetsReads, 0);

        test::TargetsRig f;
        QCOMPARE(f.begin(), "");
        QCOMPARE(f.connection.capabilities(),
                 (QStringList{"api.login.v1", "api.setup-milestones.v1"}));
        QCOMPARE(f.model.statusId(), "time.loading");
        QVERIFY(f.targetsAnswer(test::targetsReply("G")));
        const auto expected = saved({"100", "250.5"}, {"First", ""});
        QCOMPARE(f.model.display(), expected);
        QCOMPARE(f.model.statusId(), "");
        QCOMPARE(f.model.stateId(), "milestone.before");
        QCOMPARE(f.model.selected(), 0);
        f.model.select(1);
        QVERIFY(f.next(test::targetsReply("G")));
        QCOMPARE(f.model.display(), expected);
        QCOMPARE(f.model.selected(), 1);
        // The chosen one stays chosen where another save put it first.
        auto moved = test::targetsReply("G");
        moved.body.replace("6d31", "x").replace("6d32", "6d31").replace("x", "6d32");
        QVERIFY(f.next(moved));
        QCOMPARE(f.model.selected(), 0);
        QVERIFY(f.wire.calls.isEmpty());
    }

    void A2_broken_data() {
        QTest::addColumn<QByteArray>("from");
        QTest::addColumn<QByteArray>("to");
        const auto row = [](const char *tag, const QByteArray &from, const QByteArray &to) {
            QTest::newRow(tag) << from << to;
        };
        row("duplicate ref", "6d32", "6d31");
        row("equal targets", "250500000", "100000000");
        row("0 points", "100000000", "0");
        row("revision 01", R"("revision":"0")", R"("revision":"01")");
        row("name missing", R"(,"name":null)", "");
        row("name of 161 bytes", "First", QByteArray(161, 'a'));
        row("editable a string", "true", R"("true")");
        QByteArray more; // 63 below the two of G
        for (int i = 1; i <= 63; ++i)
            more += entry(i, QByteArray::number(i), "null") + ',';
        row("65 targets", R"("targets":[)", R"("targets":[)" + more);
    }
    void A2_broken() {
        QFETCH(QByteArray, from);
        QFETCH(QByteArray, to);
        test::TargetsRig f;
        QCOMPARE(f.begin(), "");
        QVERIFY(f.targetsAnswer(test::targetsReply("G")));
        QVERIFY(!f.model.display().isEmpty());
        auto broken = test::targetsReply("G");
        QCOMPARE(broken.body.count(from), 1);
        broken.body.replace(from, to);
        QVERIFY(f.next(broken));
        QCOMPARE(f.model.display(), QVariantMap());
        QCOMPARE(f.model.selected(), -1);
        QCOMPARE(f.model.statusId(), "time.protocol");
    }

    void A3_slow() {
        test::TargetsRig f;
        QCOMPARE(f.begin(), "");
        QVERIFY(f.targetsAnswer(test::targetsReply("G")));
        f.poll.advance(1000ms);
        QVERIFY(f.targetsPending);
        f.poll.advance(2000ms);
        QVERIFY(!f.model.display().isEmpty());
        f.poll.advance(1ms);
        QCOMPARE(f.model.display(), QVariantMap());
        QCOMPARE(f.model.statusId(), "time.unavailable");
        QCOMPARE(f.targetsReads, 2);
        f.model.leave();
        QVERIFY(!f.targetsPending && f.targetsLate);
        f.model.enter();
        QCOMPARE(f.targetsReads, 3);
        std::exchange(f.targetsLate, {})(test::targetsReply("G"));
        QCOMPARE(f.model.display(), QVariantMap());
        QCOMPARE(f.model.statusId(), "time.loading");
        QVERIFY(f.targetsAnswer(test::targetsReply("none")));
        QCOMPARE(f.model.statusId(), "scene.track.position.empty");
        QCOMPARE(f.model.stateId(), "milestone.before");
    }

    void A4_refused_data() {
        QTest::addColumn<HttpReply>("refusal");
        QTest::addColumn<QString>("status");
        QTest::newRow("403") << test::reply(403, {}) << "time.denied";
        QTest::newRow("503") << test::unavailable() << "time.unavailable";
        QTest::newRow("401") << test::challenge() << "";
    }
    void A4_refused() {
        QFETCH(HttpReply, refusal);
        QFETCH(QString, status);
        test::TargetsRig f;
        QCOMPARE(f.begin(), "");
        QVERIFY(f.targetsAnswer(test::targetsReply("G")));
        QVERIFY(!f.model.display().isEmpty());
        QVERIFY(f.next(refusal));
        QCOMPARE(f.model.display(), QVariantMap());
        QCOMPARE(f.model.statusId(), status);
        QCOMPARE(f.model.offered(), refusal.status != 401);
        QCOMPARE(f.login.canSignIn(), refusal.status == 401);
    }

    void A5_largeThenStarted() {
        QByteArrayList entries;
        QStringList points, names;
        for (int i = 1; i <= 64; ++i) {
            points << QString::number(i);
            names << QString(80, QChar(0x00E9));
            entries << entry(i, points.last().toLatin1() + "000000",
                             '"' + names.last().toUtf8() + '"');
        }
        auto open = test::targetsReply("none"), locked = test::targetsReply("none locked");
        for (auto *reply : {&open, &locked})
            reply->body.replace("[]", "[" + entries.join(',') + "]");
        test::TargetsRig f;
        QCOMPARE(f.begin(), "");
        QVERIFY(f.targetsAnswer(open));
        QCOMPARE(f.model.display(), saved(points, names));
        f.model.select(63);
        for (const auto &reply : {locked, open}) {
            QVERIFY(f.next(reply));
            QCOMPARE(f.model.display(), saved(points, names));
            QCOMPARE(f.model.selected(), 63);
            QCOMPARE(f.model.stateId(), "time.locked");
        }
    }

    // #1515 B1 to B15: one draft of one milestone, and its save. After "=>" stands what is said.
    void B_edit_data() {
        QTest::addColumn<QStringList>("steps");
        QTest::addColumn<QString>("read");
        QTest::addColumn<QLocale>("numbers");
        const QString two = "6d31 100000000 First;6d32 250500000", G = "61 0 " + two,
                      g = " / *100 First 250.5", first = "sends 61 0 set 6d31 ",
                      typed = "edit 2|First => edit [2][First] canSave" + g,
                      save = first + "2000000 First", saved = "answer true 1 62";
        const auto row = [&](const QString &tag, const QStringList &steps, const QString &read,
                             const QLocale &numbers = QLocale::c()) {
            QTest::newRow(qPrintable(tag)) << steps << read << numbers;
        };
        for (const auto &[place, entered, half, again] :
             {std::array{"de", "251.25", "250,5", "251,25"}, {"en", "251,25", "250.5", "251.25"}}) {
            const auto shown = QString(" / %1 *%2 First").arg(half, again);
            row(QString("B1 ") + place,
                {QString("edit %1|First => edit [%1][First] canSave / *100 First %2")
                     .arg(entered, half),
                 first + "251250000 First => edit [" + entered + "][First] saving / time.saving",
                 saved + " => time.saved / time.loading",
                 "read 62 1 6d32 250500000;6d31 251250000 First => canAdd time.saved" + shown,
                 QString("edit => edit [%1][First]").arg(again) + shown},
                G, QLocale(place));
        }
        const auto literal = QChar(0xFEFF) + QStringLiteral(" <b>猫</b> ");
        row("B2 literal",
            {"edit 100|" + literal, first + "100000000 " + literal, saved,
             "read 62 1 6d31 100000000 " + literal +
                 ";6d32 250500000 => canAdd time.saved / *100 " + literal + " 250.5",
             "edit => edit [100][" + literal + "] / *100 " + literal + " 250.5"},
            G);
        row("B2 none",
            {"edit 100|", first + "100000000", saved,
             "read 62 1 6d31 100000000;6d32 250500000 => canAdd time.saved / *100 250.5",
             "edit => edit [100][] / *100 250.5"},
            G);
        for (const auto &[entered, sent, points, list, shown] :
             {std::array{"0,000001", "1", "0.000001", "%1;6d32 250500000", "*%1 250.5"},
              {"9223372036854.775807", "9223372036854775807", "9223372036854.775807",
               "6d32 250500000;%1", "250.5 *%1"},
              {"1,000", "1000000", "1", "%1;6d32 250500000", "*%1 250.5"}}) {
            const auto target = QString("6d31 ") + sent + ' ', now = QString(points) + ' ';
            const auto a = " / " + QString(shown).arg(now + "First"),
                       b = " / " + QString(shown).arg(now + "B");
            row(QString("B3 ") + entered,
                {QString("edit %1|First").arg(entered), first + sent + " First", saved,
                 "read 62 1 " + QString(list).arg(target + "First") + " => canAdd time.saved" + a,
                 QString("edit => edit [%1][First]").arg(points) + a,
                 QString("change %1|B").arg(points), "sends 62 1 set " + target + "B",
                 "answer true 2 63",
                 "read 63 2 " + QString(list).arg(target + "B") + " => canAdd time.saved" + b},
                G);
        }
        for (const QString entered : {"0", "9223372036854.775808", "1.0000000", "250,500000"})
            row("B4 " + entered,
                {QString("edit %1|First").arg(entered),
                 QString("save => edit [%1][First] canSave milestonePoints %2")
                         .arg(entered, entered.contains(',') ? "milestone.duplicate"
                                                             : "rules.invalid_value") +
                     g},
                G);
        const QString longest(80, QChar(0x00E9));
        for (const auto &name :
             {longest + 'x', QString(QChar(0x00A0)), 'A' + QString(QChar(0x2028)) + 'B'})
            row("B5 " + QString::number(name.size()),
                {"edit 2|" + name,
                 "save => edit [2][" + name + "] canSave milestoneName rules.invalid_value" + g,
                 "change 2|" + longest + " => edit [2][" + longest + "] canSave" + g,
                 first + "2000000 " + longest},
                G);
        const QString one = "6d696c6573746f6e652f302f31 ", next = "6d696c6573746f6e652f302f32 ";
        row("B6 to none",
            {"add 2| => add [2][] canSave / scene.track.position.empty",
             "sends 61 0 set " + one + "2000000", saved,
             "read 62 1 " + one + "2000000 => canAdd time.saved / *2"},
            "61 0");
        row("B6 beside the first",
            {"add 2| => add [2][] canSave / *1", "sends 61 0 set " + next + "2000000", saved,
             "read 62 1 " + one + "1000000;" + next + "2000000 => canAdd time.saved / 1 *2"},
            "61 0 " + one + "1000000");
        row("B7",
            {"remove => remove [100][First] canSave / *100 First", "sends 61 0 remove 6d31", saved,
             "read 62 1 => canAdd time.saved / scene.track.position.empty"},
            "61 0 6d31 100000000 First");
        for (const QString answer :
             {"lost", "answer 503", "answer true 2 62", "answer false invalid_value targets"})
            row("B8 " + answer,
                {typed, save,
                 answer + " => edit [2][First] time.unsure / time." +
                     (answer == u"lost" ? "unavailable" : "loading"),
                 "back", "read " + G + " => edit [2][First] canSave time.unsure" + g,
                 "after 1 save => edit [2][First] time.unsure / time.unavailable",
                 "later " + G + " => edit [2][First] canSave time.unsure" + g,
                 "again" + save.mid(5), saved,
                 "read 62 1 6d31 2000000 First;6d32 250500000 => canAdd time.saved / *2 First "
                 "250.5"},
                G);
        const QString conflict = "answer 409 => edit [2][First] time.conflict / time.loading",
                      changed = " => edit [2][First] compared time.changed" + g,
                      locked = " => edit [2][First] compared locked" + g;
        row("B9 another change",
            {typed, "after 1 save => edit [2][First] / time.unavailable",
             "later " + G + " => edit [2][First] canSave" + g, save, conflict,
             "read 62 0 " + two + changed, "save"},
            G);
        row("B9 the Start",
            {typed, save, conflict, "read locked " + G + locked, "save", "discard => locked" + g},
            G);
        row("B10 401", {typed, save, "answer 401 => signed out /", "save"}, G);
        row("B10 403",
            {typed, save, "answer 403 => edit [2][First] time.forbidden / time.loading", "save",
             "read " + G, save},
            G);
        // Edit and Remove also when the read expires between two looks at the clock.
        for (const auto &[version, edits, removes] :
             {std::array<QString, 3>{"62 0 ", "2", "3"}, {"61 1 ", "3", "2"}})
            row("B11 " + version,
                {typed, "later " + version + two + changed, "save", "discard => canAdd" + g,
                 "edit => edit [100][First]" + g, "discard",
                 "after " + edits + " edit => edit [100][First] / time.unavailable", "discard",
                 "later " + version + two + " => canAdd" + g,
                 "after " + removes + " remove => remove [100][First] / time.unavailable"},
                G);
        for (const QString answer : {"resource_limit milestones", "invalid_value name"})
            row("B12 " + answer,
                {typed, save, "answer false " + answer,
                 "read " + G + " => edit [2][First] canSave " +
                     (answer.endsWith("name") ? "milestoneName rules.invalid_value"
                                              : "rules.resource_limit") +
                     g},
                G);
        row("B13",
            {"edit 002,00| A ", "leave", "save", "enter",
             "save => edit [002,00][ A ] / time.loading",
             "read " + G + " => edit [002,00][ A ] canSave" + g, first + "2000000  A "},
            G);
        QStringList many, all;
        for (int i = 1; i <= 64; ++i) {
            many << QString("%1 %2 %3").arg(i + 15, 0, 16).arg(i * 1000000).arg(longest);
            all << QString::number(i) + ' ' + longest;
        }
        const auto full = " / *" + all.join(' ');
        row("B14",
            {"add => canEdit" + full, "edit => edit [1][" + longest + "]" + full, "discard",
             "later " + QString(514, '6') + " 0 " + two + " => canAdd" + g, "edit 2|First",
             "save => edit [2][First] canSave time.large" + g},
            "61 0 " + many.join(';'));
        for (const QString sign : {"timer", "Time", "setup"})
            row("B15 " + sign,
                {typed, "started " + sign + locked, "save", "later " + G + locked, "save"}, G);
    }
    void B_edit() {
        QFETCH(QStringList, steps);
        QFETCH(QString, read);
        QFETCH(QLocale, numbers);
        EditRig f(numbers);
        QCOMPARE(f.opened(read), "");
        for (const auto &step : steps) {
            const auto todo = step.section(" => ", 0, 0), said = f.perform(todo);
            QVERIFY2(said != u"failed", qPrintable(todo));
            if (todo != step)
                QCOMPARE(todo + " => " + said, step);
        }
    }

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
