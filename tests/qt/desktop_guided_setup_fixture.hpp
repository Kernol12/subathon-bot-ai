// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_provider_fixture.hpp"
#include "subathon/desktop/guided_setup_model.hpp"

namespace subathon::desktop::test {

inline HttpReply setupCapabilities(bool status = true, bool trial = true, bool panels = false) {
    QStringList ids{"api.login.v1"};
    if (status)
        ids << "api.setup-status.v1";
    if (trial)
        ids << "api.setup-trial.v1";
    if (panels)
        ids << "api.timer-lifecycle.v1" << "api.provider-status.v1";
    return negotiatedWith(ids);
}

inline HttpReply setupSample(bool done = false) {
    return reply(200, example(done ? "setup-status-after.json" : "setup-status-before.json"));
}

inline HttpReply blockedSetup(QJsonArray codes = {"hard_end_reached", "start_not_permitted"}) {
    auto body = QJsonDocument::fromJson(setupSample().body).object();
    body["start_blockers"] = codes;
    return reply(200, QJsonDocument(body).toJson());
}

inline HttpReply trialSample() { return reply(200, example("setup-trial-result.json")); }

inline HttpReply refusedTrial(const QString &reason) {
    return reply(200, QJsonDocument(QJsonObject{{"simulated", true},
                                                {"disposition", "not_simulated"},
                                                {"reason", reason}})
                          .toJson());
}

struct SetupPeer : GuidedSetupTransport {
    struct Route {
        Completion pending, late;
        int sent = 0;
        bool deliver(TransportResult result) {
            if (!pending)
                return false;
            std::exchange(pending, {})(std::move(result));
            return true;
        }
    } get, postTrial;
    QStringList submitted;
    bool validSetup = true;
    QByteArray setupBearer = timerAuthorization();
    void readSetup(const QByteArray &auth, Completion done) override {
        validSetup &= auth == setupBearer && !get.pending;
        ++get.sent;
        get.pending = std::move(done);
    }
    void runTrial(const QByteArray &auth, const QString &bits, Completion done) override {
        validSetup &= auth == setupBearer && !postTrial.pending;
        submitted << bits;
        ++postTrial.sent;
        postTrial.pending = std::move(done);
    }
    void cancelSetup() override { get.late = std::exchange(get.pending, {}); }
    void cancelTrial() override { postTrial.late = std::exchange(postTrial.pending, {}); }
};

struct SetupRig : TimerRig, SetupPeer {
    FakeClock poll;
    LanguageModel language{"en", std::nullopt};
    GuidedSetupModel guide{poll, [this] { return poll.now(); }};
    explicit SetupRig(HttpReply caps = setupCapabilities()) : TimerRig(std::move(caps)) {
        guide.setLanguageModel(language);
        guide.bind(connection, login, *this);
    }
    bool first(HttpReply sample = setupSample()) {
        signIn();
        return get.deliver(std::move(sample)) && !guide.status().isEmpty();
    }
    bool next(HttpReply sample) {
        poll.advance(std::chrono::seconds(1));
        return get.deliver(std::move(sample));
    }
    bool trial(HttpReply sample = trialSample()) {
        guide.edit("100");
        guide.submit();
        return postTrial.deliver(std::move(sample));
    }
    bool cleared() const {
        return guide.status().isEmpty() && guide.result().isEmpty() && guide.bits().isEmpty() &&
               guide.blockerIds().isEmpty() && !guide.pending();
    }
};

} // namespace subathon::desktop::test
