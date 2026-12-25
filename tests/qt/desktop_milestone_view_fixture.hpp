// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/milestone_view_model.hpp"

namespace subathon::desktop::test {

inline HttpReply progressCapabilities() {
    return negotiatedWith({"api.login.v1", "api.milestone-progress.v1"});
}

inline HttpReply bothCapabilities() {
    return negotiatedWith({"api.login.v1", "api.timer-lifecycle.v1", "api.milestone-progress.v1"});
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

inline HttpReply challenge() {
    return reply(401, example("failure-not-authorized.json"), "application/json",
                 {R"(WWW-Authenticate: Bearer realm="subathon")"});
}

// Retain cancelled callbacks so tests can deliver them after another sign-in.
struct ProgressPeer : MilestoneTransport {
    int calls = 0;
    bool valid = true;
    QByteArray bearer = timerAuthorization();
    Completion pending;
    Completion late;

    void readProgress(const QByteArray &authorization, Completion completion) override {
        ++calls;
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
