// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_elements_fixture.hpp"
#include "desktop_sign_out_fixture.hpp"
#include "subathon/desktop/twitch_setup_model.hpp"

#include <algorithm>

namespace subathon::desktop::test {

inline const QString kTwitch = QStringLiteral("api.twitch-setup.v1");
// Twitch's address of an attempt, as in the committed example, and the one of the next attempt.
inline const QString kAttempt =
    QStringLiteral("https://id.twitch.tv/oauth2/authorize?client_id=example&state=example");
inline const QString kAttempt2 = kAttempt + u'2';
// What the browser shows after the approval.
inline const QString kPasted =
    QStringLiteral("https://timer.example/twitch?code=example&state=example");

// The committed example before the setup, changed by `spec`: the application and the revision, then
// the last command and "running", "done" or its refusal, as in "ready 8 application done". Or
// "missing": the server file has no return address. After " with " comes another link: its state,
// its reason and its login, "-" for null, as in "ready 7 with linked - example_login". Last, after
// " try ", comes an attempt: "own" or "own2" with one of the addresses above, "other" without, or
// "expired".
inline QByteArray twitchSetup(const QString &whole) {
    const auto spec = whole.section(" try ", 0, 0), attempt = whole.section(" try ", 1);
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
    if (!attempt.isEmpty())
        body["attempt"] = QJsonObject{{"state", attempt == u"expired" ? "expired" : "waiting"},
                                      {"address", attempt == u"own"    ? QJsonValue(kAttempt)
                                                  : attempt == u"own2" ? QJsonValue(kAttempt2)
                                                                       : null}};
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
inline QByteArray startBody(const QByteArray &revision, bool replace) {
    return "{\"expected_revision\":\"" + revision +
           "\",\"replace_account\":" + (replace ? "true}" : "false}");
}
// `address` as it stands in JSON.
inline QByteArray finishBody(const QByteArray &revision, const QByteArray &address) {
    return "{\"expected_revision\":\"" + revision + "\",\"address\":\"" + address + "\"}";
}

// ElementsPeer holds the requests of this port too: `twitch` has their bodies and completions. It
// is the browser as well, which only notes what it was to open.
struct TwitchPeer : TwitchSetupTransport, TwitchBrowser {
    ElementsPeer twitch;
    QList<TwitchRequest> twitchKinds; // of each request in `twitch`
    QStringList opened;
    bool browserWorks = true;
    void requestTwitch(TwitchRequest kind, const QByteArray &authorization, const QByteArray &body,
                       Completion completion) override {
        twitchKinds << kind;
        twitch.elementValid &= (kind == TwitchRequest::Read) == body.isEmpty();
        twitch.requestElements(authorization, body, std::move(completion));
    }
    void cancelTwitch() override { twitch.cancelElements(); }
    bool open(const QUrl &address) override {
        opened << address.toString(QUrl::FullyEncoded);
        return browserWorks;
    }
};

struct TwitchRig : TimerRig, TwitchPeer {
    const QString id = QString(30, 'i'), secret = QString(40, 'x');
    FakeClock poll;
    TwitchSetupModel model{poll, [this] { return poll.now(); }};
    QByteArray revision; // of the last state
    QString own;         // Twitch's address in it
    QString pasted = kPasted;
    QList<TransportResult> offer;
    SignOutPeer leaving;

    TwitchRig() : TimerRig(negotiatedWith({"api.login.v1", kTwitch})) {
        sessionTime = [this] { return poll.now(); };
        model.bind(connection, login, *this, this);
    }

    // The card in short: the state, the button ("on", or "off" while it waits) or "form", then
    // the messages. "paste" and "ask" are the other two editors, with their button, and
    // "question" is the one for the password, which also has a message of its own.
    QString at() const {
        if (!model.offered())
            return "absent";
        QStringList parts{model.stateId()};
        if (model.open())
            parts << "form";
        else if (model.confirming())
            parts << "question" << (model.ready() ? "on" : "off");
        else if (model.pasting() || model.asking())
            parts << (model.pasting() ? "paste" : "ask") << (model.ready() ? "on" : "off");
        else if (model.enterable())
            parts << (model.ready() ? "on" : "off");
        parts << model.messageIds() << model.confirmId();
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
    // The attempt, then "usable" with an address to open and copy and "linkable".
    QString attempt() const {
        QStringList parts{model.attemptId().remove("twitch."),
                          model.attemptUsable() ? "usable" : "",
                          model.linkable() ? "linkable" : ""};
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
        own = spec.endsWith(" try own") ? kAttempt : spec.endsWith(" try own2") ? kAttempt2 : "";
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
    // Answers the question for the password, as in loginAnswer, or with one that cannot be sent
    // ("empty" or "long"). True when it was sent once, or not at all with those and with `idle`.
    bool password(const QString &answer, bool idle) {
        const bool empty = answer == u"empty", tooLong = answer == u"long";
        const int due = logins(server) + !(empty || tooLong || idle);
        server.loginReplies = {loginAnswer(answer)};
        if (answer == u"accepted" && !idle)
            twitch.elementBearer = bearerAgain();
        model.confirm(QString(empty ? 0 : tooLong ? 1025 : 8, 'p'));
        return logins(server) == due;
    }
    // The same password was entered on another card.
    bool renew() {
        server.loginReplies = {loginAgain()};
        twitch.elementBearer = bearerAgain();
        return login.renew(QString(8, 'p')) == LoginModel::Renewal::Renewed;
    }
    // Presses one action at the link. True when it did exactly this once, or with `idle` nothing.
    bool press(const QString &action, bool idle) {
        const int sent = twitch.elementPosts() + (action != u"open" && !idle);
        const auto shown = opened + QStringList(action == u"open" && !idle ? 1 : 0, own);
        if (action == u"open" && model.attemptAddress() != (idle ? QString() : own))
            return false;
        action == u"start"     ? model.start()
        : action == u"finish"  ? model.finish(pasted)
        : action == u"replace" ? model.replaceAccount()
                               : model.openAttempt();
        const bool finish = action == u"finish";
        return opened == shown && twitch.elementPosts() == sent &&
               (idle || action == u"open" ||
                (twitchKinds.last() == (finish ? TwitchRequest::Complete : TwitchRequest::Start) &&
                 twitch.elementCalls.last() == (finish
                                                    ? finishBody(revision, pasted.toLatin1())
                                                    : startBody(revision, action == u"replace"))));
    }
    // One step: "+999" milliseconds, "= " what the card says, "@ " what it says about the link and
    // "@" for nothing, "# " and "#" the same for the attempt, "> " the answer to the command,
    // "late " the answer to the last request that was cancelled, one of the words below, or else
    // the answer to the next read. "password" alone is accepted, "password 403" is not; "no
    // password" sends nothing. "log-out" is the owner's, "sign-out" a 401. "no " before start,
    // finish, replace or open: it does nothing.
    bool step(const QString &text) {
        const auto rest = text.section(' ', 1);
        const auto act = [](auto &&action) { return action(), true; };
        if (text.startsWith('+'))
            return act([&] { poll.advance(std::chrono::milliseconds(text.toInt())); });
        if (text.startsWith('='))
            return at() == rest;
        if (text.startsWith('@'))
            return link() == rest;
        if (text.startsWith('#'))
            return attempt() == rest;
        if (text.startsWith('>'))
            return twitch.elementOpen(true) && twitch.elementAnswer(twitchReply(rest));
        if (text.startsWith("late"))
            return twitch.elementLate && act([&] { twitch.elementLate(twitchReply(rest)); });
        if (text.startsWith("dialled"))
            return rest.toInt() ==
                   std::ranges::count(server.calls, "/api/v1/negotiate", &FakeServer::Call::path);
        const bool idle = text.startsWith("no ");
        if (const auto action = idle ? rest : text;
            QStringList{"start", "finish", "replace", "open"}.contains(action))
            return press(action, idle);
        if ((idle ? rest : text).startsWith("password"))
            return password(idle || rest.isEmpty() ? "accepted" : rest, idle);
        const std::pair<const char *, std::function<bool()>> words[]{
            {"idle", [&] { return !twitch.elementPending; }},
            {"reading", [&] { return twitch.elementOpen(false); }},
            {"ended", [&] { return login.canSignIn(); }},
            {"enter", [&] { return act([&] { model.enter(); }); }},
            {"leave", [&] { return act([&] { model.dismiss(); }); }},
            {"save", [&] { return save(); }},
            {"paste", [&] { return act([&] { model.paste(); }); }},
            {"send", [&] { return model.enter(), model.open() && save(); }},
            {"loss", [&] { return act([&] { connection.transportLost(); }); }},
            {"offline", [&] { return offer = std::exchange(server.replies, {}), step("loss"); }},
            {"online",
             [&] {
                 return server.replies = offer,
                        act([&] { reconnect.advance(std::chrono::seconds(2)); });
             }},
            {"withdrawn",
             [&] { return server.replies = {negotiatedWith({"api.login.v1"})}, step("loss"); }},
            {"renew", [&] { return renew(); }},
            {"log-out",
             [&] {
                 login.bindSignOut(leaving);
                 login.signOut();
                 return leaving.answerSignOut(leaving.signOutReply(200));
             }},
            {"sign-out", [&] { return act([&] { login.invalidateSession(); }); }},
            {"sign-in", [&] { return act([&] { signIn(); }); }},
            {"detach", [&] { return act([&] { model.detach(); }); }},
            {"bind", [&] { return act([&] { model.bind(connection, login, *this, this); }); }}};
        for (const auto &[word, action] : words)
            if (text == QLatin1String(word))
                return action();
        return read(text);
    }
    // Plays the steps, with ", " between them, and says where the card is then or what went wrong.
    QString play(const QString &steps) {
        for (const auto &text : steps.split(", "))
            if (!step(text))
                return "failed: " + text + ", at " + at() + " @ " + link() + " # " + attempt();
        return at();
    }
};

} // namespace subathon::desktop::test
