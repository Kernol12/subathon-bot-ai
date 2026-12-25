// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_elements_fixture.hpp"
#include "subathon/desktop/twitch_setup_model.hpp"

#include <algorithm>

namespace subathon::desktop::test {

inline const QString kTwitch = QStringLiteral("api.twitch-setup.v1");

// The committed example before the setup, changed by `spec`: the application and the revision, then
// the last command and "running", "done" or its refusal, as in "ready 8 application done". Or
// "missing": the server file has no return address. After " with " comes another link: its state,
// its reason and its login, "-" for null, as in "ready 7 with linked - example_login".
inline QByteArray twitchSetup(const QString &spec) {
    const auto words = spec.section(" with ", 0, 0).split(' '),
               link = spec.section(" with ", 1).split(' ');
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
    if (link.size() > 2) {
        const auto part = [&](const QString &text) {
            return text == u"-" ? null : QJsonValue(text);
        };
        body["link"] = QJsonObject{{"state", link[0]},
                                   {"reason", part(link[1])},
                                   {"login", part(link.sliced(2).join(' '))}};
    }
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}
// The answer to a request: "lost", "accepted 8", "example empty", a status with the code of its
// failure and the values of X-Subathon-Reauthenticate, as in "403 not_authorized 1+1", or a state.
// A bare status has the body of a good state, which must not count.
inline TransportResult twitchReply(const QString &text) {
    const auto words = text.toLatin1().split(' ');
    bool failure = false;
    const int status = words[0].toInt(&failure);
    if (text == u"lost")
        return TransportFailure{};
    if (words[0] == "accepted")
        return elementsStored(words[1]);
    if (words[0] == "example")
        return reply(200, example("twitch-setup-" + words[1] + ".json"));
    if (!failure || words.size() == 1)
        return reply(failure ? status : 200, twitchSetup(failure ? "ready 8" : text));
    QByteArrayList headers;
    if (words.size() > 2)
        for (const auto &value : words[2].split('+'))
            headers << "X-Subathon-Reauthenticate: " + value;
    return elementsFailure(status, words[1], headers);
}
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
    const QString id = QString(30, 'i'), secret = QString(40, 'x');
    FakeClock poll;
    TwitchSetupModel model{poll, [this] { return poll.now(); }};
    QByteArray revision; // of the last state
    QList<TransportResult> offer;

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
    // What the card says about the link: the state, the reason and the login, without empty ones.
    QString link() const {
        QStringList parts;
        for (const char *name : {"linkId", "reasonId", "linkLogin"})
            parts << model.property(name).toString();
        parts.removeAll("");
        return parts.join(' ');
    }
    // Answers the next read, which starts at the latest one second later.
    bool read(TransportResult result) {
        if (!twitch.elementPending)
            poll.advance(std::chrono::seconds(1));
        return twitch.elementOpen(false) && twitch.elementAnswer(std::move(result));
    }
    bool read(const QString &spec) {
        revision = spec.section(' ', 1, 1).toLatin1();
        return read(twitchReply(spec));
    }
    // Only an open form that is ready sends, once and exactly this.
    bool save() {
        const int due = twitch.elementPosts() + (model.open() && model.ready());
        const auto body = twitchBody(revision, id.toLatin1(), secret.toLatin1());
        const bool sends = due > twitch.elementPosts();
        model.save(id, secret);
        return twitch.elementPosts() == due && (!sends || twitch.elementCalls.last() == body);
    }
    // One step: "+999" milliseconds, "= " what the card says, "@ " what it says about the link and
    // "@" for nothing, "> " the answer to the command, "late " the answer to the last request that
    // was cancelled, one of the words below, or else the answer to the next read.
    bool step(const QString &text) {
        const auto rest = text.section(' ', 1);
        const auto act = [](auto &&action) { return action(), true; };
        if (text.startsWith('+'))
            return act([&] { poll.advance(std::chrono::milliseconds(text.toInt())); });
        if (text.startsWith('='))
            return at() == rest;
        if (text.startsWith('@'))
            return link() == rest;
        if (text.startsWith('>'))
            return twitch.elementOpen(true) && twitch.elementAnswer(twitchReply(rest));
        if (text.startsWith("late"))
            return twitch.elementLate && act([&] { twitch.elementLate(twitchReply(rest)); });
        if (text.startsWith("dialled"))
            return rest.toInt() ==
                   std::ranges::count(server.calls, "/api/v1/negotiate", &FakeServer::Call::path);
        const std::pair<const char *, std::function<bool()>> words[]{
            {"idle", [&] { return !twitch.elementPending; }},
            {"reading", [&] { return twitch.elementOpen(false); }},
            {"ended", [&] { return login.canSignIn(); }},
            {"enter", [&] { return act([&] { model.enter(); }); }},
            {"leave", [&] { return act([&] { model.dismiss(); }); }},
            {"save", [&] { return save(); }},
            {"send", [&] { return model.enter(), model.open() && save(); }},
            {"loss", [&] { return act([&] { connection.transportLost(); }); }},
            {"offline", [&] { return offer = std::exchange(server.replies, {}), step("loss"); }},
            {"online",
             [&] {
                 return server.replies = offer,
                        act([&] { reconnect.advance(std::chrono::seconds(2)); });
             }},
            {"sign-out", [&] { return act([&] { login.invalidateSession(); }); }},
            {"sign-in", [&] { return act([&] { signIn(); }); }},
            {"detach", [&] { return act([&] { model.detach(); }); }},
            {"bind", [&] { return act([&] { model.bind(connection, login, *this); }); }}};
        for (const auto &[word, action] : words)
            if (text == QLatin1String(word))
                return action();
        return read(text);
    }
    // Plays the steps, with ", " between them, and says where the card is then or what went wrong.
    QString play(const QString &steps) {
        for (const auto &text : steps.split(", "))
            if (!step(text))
                return "failed: " + text + ", at " + at() + " @ " + link();
        return at();
    }
};

} // namespace subathon::desktop::test
