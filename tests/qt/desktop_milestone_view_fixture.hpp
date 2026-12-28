// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/milestone_setup_model.hpp"
#include "subathon/desktop/milestone_view_model.hpp"

namespace subathon::desktop::test {

inline HttpReply progressCapabilities() {
    return negotiatedWith({"api.login.v1", "api.milestone-progress.v1"});
}

inline HttpReply bothCapabilities() {
    return negotiatedWith({"api.login.v1", "api.timer-lifecycle.v1", "api.milestone-progress.v1"});
}

// #1794: a server with both reads.
inline HttpReply detailsCapabilities() {
    return negotiatedWith(
        {"api.login.v1", "api.milestone-progress.v1", "api.milestone-details.v1"});
}

inline HttpReply progressExample(int row) {
    static const char *const names[]{"milestone-progress-before-first.json",
                                     "milestone-progress-between.json",
                                     "milestone-progress-all-completed.json",
                                     "milestone-progress-deficit.json",
                                     "milestone-progress-empty-track.json"};
    const auto bytes = example(names[row - 1]);
    if (!QJsonDocument::fromJson(bytes).isObject())
        qFatal("Invalid progress example M%02d", row);
    return reply(200, bytes);
}

// The same numbers as the details route sends them, with a name and a time in every entry.
inline HttpReply detailed(HttpReply progress, const QJsonArray &names, const QJsonArray &times) {
    auto body = QJsonDocument::fromJson(progress.body).object();
    auto entries = body["milestones"].toArray();
    for (qsizetype i = 0; i < entries.size(); ++i) {
        auto entry = entries[i].toObject();
        entry["name"] = names.at(i);
        entry["reached_utc_ms"] = times.at(i);
        entries[i] = entry;
    }
    body["milestones"] = entries;
    progress.body = QJsonDocument(body).toJson(QJsonDocument::Compact);
    return progress;
}

inline HttpReply challenge() {
    return reply(401, example("failure-not-authorized.json"), "application/json",
                 {R"(WWW-Authenticate: Bearer realm="subathon")"});
}

// Retain cancelled callbacks so tests can deliver them after another sign-in.
struct ProgressPeer : MilestoneTransport {
    int calls = 0;
    QByteArrayList routes; // of every call
    bool valid = true;
    QByteArray bearer = timerAuthorization();
    Completion pending;
    Completion late;

    void readProgress(const QByteArray &authorization, Completion completion) override {
        read("progress", authorization, std::move(completion));
    }
    void readDetails(const QByteArray &authorization, Completion completion) override {
        read("details", authorization, std::move(completion));
    }
    void read(const char *route, const QByteArray &authorization, Completion completion) {
        ++calls;
        routes.append(route);
        valid = valid && !pending && authorization == bearer;
        pending = std::move(completion);
    }
    void cancelProgress() override {
        if (pending)
            late = std::exchange(pending, {});
    }
    bool answer(TransportResult result) {
        if (!valid || !pending)
            return false;
        std::exchange(pending, {})(std::move(result));
        return true;
    }
};

// #1515: the saved milestones by hand: two in "G" and none in "none", " locked" after the Start.
inline HttpReply targetsReply(const QString &name) {
    const QByteArray two =
        R"({"milestone_ref":"6d31","target_micro_points":"100000000","name":"First"},)"
        R"({"milestone_ref":"6d32","target_micro_points":"250500000","name":null})";
    return reply(200, R"({"configuration_ref":"61","revision":"0","editable":)" +
                          QByteArray(name.endsWith(" locked") ? "false" : "true") +
                          R"(,"track_ref":"74","targets":[)" +
                          (name.startsWith(u"none") ? QByteArray() : two) + "]}");
}
// The progress of G at the first Start, as the details route has it.
inline HttpReply startedDetails() {
    return reply(
        200,
        R"({"track_ref":"74","score_micro_points":"0","milestones":[)"
        R"({"milestone_ref":"6d31","target_micro_points":"100000000","name":"First","reached_utc_ms":null},)"
        R"({"milestone_ref":"6d32","target_micro_points":"250500000","name":null,"reached_utc_ms":null}],)"
        R"("completed_count":"0","deficit_micro_points":"0","remaining_micro_points":"100000000","interval":null})");
}

// Settings as "62 1 6d32 250500000;6d31 251250000 First": the configuration, the revision and the
// entries, each with its points and its name, if it has one. "locked " can stand in front.
inline HttpReply targetsAt(const QString &text) {
    const auto rest = text.mid(text.startsWith(u"locked ") ? 7 : 0);
    QJsonArray entries;
    for (const auto &entry : rest.section(' ', 2).split(';', Qt::SkipEmptyParts))
        entries << QJsonObject{
            {"milestone_ref", entry.section(' ', 0, 0)},
            {"target_micro_points", entry.section(' ', 1, 1)},
            {"name", entry.count(' ') > 1 ? QJsonValue(entry.section(' ', 2)) : QJsonValue()}};
    auto body = QJsonDocument::fromJson(targetsReply("none").body).object();
    body["configuration_ref"] = rest.section(' ', 0, 0);
    body["revision"] = rest.section(' ', 1, 1);
    body["editable"] = rest == text;
    body["targets"] = entries;
    return reply(200, QJsonDocument(body).toJson().replace("\xEF\xBB\xBF", "\\uFEFF"));
}
// The answer to a save: "true" with the revision and the configuration, or "false" with the code
// and the place.
inline HttpReply targetsSaved(const QString &text) {
    const QString body = text.startsWith(u"true")
                             ? R"({"accepted":true,"revision":"%1","configuration_ref":"%2"})"
                             : R"({"accepted":false,"code":"%1","place":"%2"})";
    return reply(200, body.arg(text.section(' ', 1, 1), text.section(' ', 2)).toLatin1());
}

// Answers a read at once with `targetsAlways`, or holds it until the test does. A save always waits
// for the test.
struct TargetsPeer : MilestoneSetupTransport {
    int targetsReads = 0;
    bool targetsValid = true; // every request came alone and from the session
    std::optional<HttpReply> targetsAlways;
    QByteArrayList targetsGiven; // the body of every answer
    Completion targetsPending, targetsLate;
    QByteArrayList targetsSaves;
    Completion targetsSavePending;

    void readTargets(const QByteArray &authorization, Completion completion) override {
        ++targetsReads;
        targetsValid &= !targetsPending && !targetsSavePending;
        targetsValid &= authorization == timerAuthorization();
        targetsPending = std::move(completion);
        if (targetsAlways)
            targetsAnswer(*targetsAlways);
    }
    void saveTargets(const QByteArray &authorization, const QByteArray &body,
                     Completion completion) override {
        targetsValid &= !targetsPending && !targetsSavePending;
        targetsValid &= authorization == timerAuthorization();
        targetsSaves << QByteArray(body.constData(), body.size());
        targetsSavePending = std::move(completion);
    }
    QByteArray targetsHost() const override { return "127.0.0.1"; }
    void cancelTargets() override {
        targetsLate = std::exchange(targetsPending, {});
        targetsSavePending = {};
    }
    bool targetsSaveAnswer(TransportResult result) {
        if (!targetsValid || !targetsSavePending)
            return false;
        std::exchange(targetsSavePending, {})(std::move(result));
        return true;
    }
    bool targetsAnswer(HttpReply result) {
        if (!targetsValid || !targetsPending)
            return false;
        targetsGiven << result.body;
        std::exchange(targetsPending, {})(std::move(result));
        return true;
    }
};

struct TargetsRig : TimerRig, TargetsPeer {
    FakeClock poll;
    // How far the time is ahead of the wakes, and 1 ms more after so many looks at the clock.
    std::chrono::milliseconds ahead{0};
    int looks = 0;
    MilestoneSetupModel model{poll, [this] {
                                  const auto now = poll.now() + ahead;
                                  if (looks > 0 && --looks == 0)
                                      ahead += std::chrono::milliseconds(1);
                                  return now;
                              }};

    explicit TargetsRig(const QString &capability = "api.setup-milestones.v1",
                        const QStringList &more = {})
        : TimerRig(negotiatedWith(QStringList{"api.login.v1", capability} + more)) {
        model.bind(connection, login, *this);
    }
    // Opens the page after the sign-in. Says what is missing, or nothing.
    QString begin() {
        signIn();
        if (login.state() != LoginModel::State::SignedIn || targetsReads)
            return "no sign-in, or a read before the page";
        if (!model.offered())
            return "the setup is not offered";
        model.enter();
        return targetsReads == 1 && targetsPending && targetsValid ? "" : "no read of the setup";
    }
    bool next(HttpReply result) {
        poll.advance(std::chrono::seconds(1));
        return targetsAnswer(std::move(result));
    }
};

struct ProgressRig : TimerRig {
    FakeClock poll;
    ProgressPeer progress;
    MilestoneViewModel model{poll, [this] { return poll.now(); }};

    explicit ProgressRig(HttpReply negotiated = progressCapabilities())
        : TimerRig(std::move(negotiated)) {
        model.bind(connection, login, progress);
    }

    bool begin() {
        signIn();
        return login.state() == LoginModel::State::SignedIn && model.visible() &&
               progress.calls == 1 && progress.valid && progress.pending;
    }
    bool deliver(int row) { return progress.answer(progressExample(row)); }
    bool next(TransportResult result) {
        poll.advance(std::chrono::seconds(1));
        return progress.answer(std::move(result));
    }
};

} // namespace subathon::desktop::test
