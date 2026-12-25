// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_elements_fixture.hpp"
#include "subathon/desktop/twitch_setup_model.hpp"

namespace subathon::desktop::test {

inline const QString kTwitch = QStringLiteral("api.twitch-setup.v1");

// The committed example before the setup, changed by `spec`: the application and the revision, then
// the last command and "running", "done" or its refusal, as in "ready 8 application done". Or
// "missing": the server file has no return address.
inline QByteArray twitchSetup(const QString &spec) {
    const auto words = spec.split(' ');
    const QJsonValue null;
    auto body = QJsonDocument::fromJson(example("twitch-setup-empty.json")).object();
    if (spec == u"missing") {
        body["link"] = QJsonObject{{"state", "uncertain"}, {"reason", null}, {"login", null}};
        body["callback_address"] = null;
    }
    body["application"] = spec == u"missing" ? "unknown" : words[0];
    body["revision"] = spec == u"missing" ? "1" : words[1];
    if (words.size() > 2) {
        const bool refused = words[3] != u"running" && words[3] != u"done";
        body["last_command"] = QJsonObject{{"kind", words[2]},
                                           {"state", refused ? "done" : words[3]},
                                           {"refusal", refused ? QJsonValue(words[3]) : null}};
    }
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}
// The answer to a read: "lost", a bare status or a state.
inline TransportResult twitchReply(const QString &spec) {
    if (spec == u"lost")
        return TransportFailure{};
    const int status = spec.toInt();
    return status ? reply(status, {}) : reply(200, twitchSetup(spec));
}
inline HttpReply twitchAccepted(const QByteArray &revision) { return elementsStored(revision); }
// `id` and `secret` as they stand in JSON.
inline QByteArray twitchBody(const QByteArray &revision, const QByteArray &id,
                             const QByteArray &secret) {
    return "{\"expected_revision\":\"" + revision + "\",\"client_id\":\"" + id +
           "\",\"client_secret\":\"" + secret + "\"}";
}

// ElementsPeer holds the requests of this port too: `twitch` has their bodies and completions.
struct TwitchPeer : TwitchSetupTransport {
    ElementsPeer twitch;
    void requestTwitch(const QByteArray &authorization, const QByteArray &body,
                       Completion completion) override {
        twitch.requestElements(authorization, body, std::move(completion));
    }
    void cancelTwitch() override { twitch.cancelElements(); }
};

struct TwitchRig : TimerRig, TwitchPeer {
    FakeClock poll;
    TwitchSetupModel model{poll, [this] { return poll.now(); }};

    TwitchRig() : TimerRig(negotiatedWith({"api.login.v1", kTwitch})) {
        model.bind(connection, login, *this);
    }

    // The card in short: the state, the button ("on", or "off" while it waits) or "form", then
    // the messages.
    QString at() const {
        if (!model.offered())
            return "absent";
        QStringList parts{model.stateId()};
        if (model.open())
            parts << "form";
        else if (model.enterable())
            parts << (model.ready() ? "on" : "off");
        parts << model.messageIds();
        parts.removeAll("");
        return parts.join(' ').remove("twitch.").remove("elements.").remove("overlay.");
    }
    // Answers the next read, which starts at the latest one second later.
    bool read(TransportResult result) {
        if (!twitch.elementPending)
            poll.advance(std::chrono::seconds(1));
        return twitch.elementOpen(false) && twitch.elementAnswer(std::move(result));
    }
    bool read(const QString &spec) { return read(twitchReply(spec)); }
    bool first(const QString &spec) {
        signIn();
        return read(spec);
    }
    bool send(const QString &id = QString(30, 'i'), const QString &secret = QString(40, 'x')) {
        const int before = twitch.elementPosts();
        model.enter();
        model.save(id, secret);
        return twitch.elementOpen(true) && twitch.elementPosts() == before + 1;
    }
    // Signed in with this state, and one application on its way.
    bool sent(const QString &spec = "none 7") { return first(spec) && send(); }
};

} // namespace subathon::desktop::test
