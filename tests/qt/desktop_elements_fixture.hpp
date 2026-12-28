// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/elements_setup_model.hpp"

namespace subathon::desktop::test {

inline const QString kElements = QStringLiteral("api.streamelements-setup.v1");

// `spec` is the token's state and the revision, "none 7", or "channel" without a channel ID.
inline HttpReply elementsState(const QString &spec) {
    const bool channel = spec != u"channel";
    const QJsonObject body{{"configured", channel},
                           {"revision", channel ? spec.section(' ', 1) : "1"},
                           {"token", channel ? spec.section(' ', 0, 0) : "unknown"}};
    return reply(200, QJsonDocument(body).toJson(QJsonDocument::Compact));
}
inline HttpReply elementsStored(const QByteArray &revision) {
    return reply(200, "{\"revision\":\"" + revision + "\"}");
}
inline HttpReply elementsFailure(int status, const QByteArray &code,
                                 const QByteArrayList &headers = {}) {
    return reply(status, "{\"code\":\"" + code + "\",\"correlation_id\":null}", "application/json",
                 headers);
}
// The refusal of a sign-in that is too old, as finishProtected passes it on.
inline HttpReply elementsTooOld() { return {403, {{"x-subathon-reauthenticate", "1"}}, {}}; }
inline QByteArray elementsBody(const QByteArray &revision, const QByteArray &token) {
    return "{\"expected_revision\":\"" + revision + "\",\"token\":\"" + token + "\"}";
}

// #1817: what the server says about a check. "pending a" has a handle of 32 times this digit,
// "accepted B A 7" the channel, the one in force ("-" for null) and the revision, "stored 8" the
// revision; other states stand alone. "again" is a sign-in that is too old, "silence" no answer,
// and "409 conflict" or "413" a status with or without its code.
inline TransportResult elementsCheck(const QString &spec) {
    const auto words = spec.split(' ');
    if (spec == u"again")
        return elementsTooOld();
    if (spec == u"silence")
        return TransportFailure{};
    if (const int status = words[0].toInt())
        return words.size() > 1 ? elementsFailure(status, words[1].toLatin1()) : reply(status, {});
    QJsonObject body{{"state", words[0]}};
    if (words[0] == u"pending")
        body["check_id"] = QString(32, words[1][0]);
    if (words[0] == u"accepted") {
        body["channel_id"] = words[1];
        body["current_channel_id"] = words[2] == u"-" ? QJsonValue() : QJsonValue(words[2]);
    }
    if (words[0] == u"accepted" || words[0] == u"stored")
        body["revision"] = words.last();
    return reply(200, QJsonDocument(body).toJson(QJsonDocument::Compact));
}
// What a command says if it is exactly that, and "other" without its text otherwise: "token",
// "save B 7", "check a" and "cancel a", or "old 7" for the entry that needs an Account ID.
inline QString elementsSaid(const QByteArray &body, const QByteArray &token) {
    const auto said = QJsonDocument::fromJson(body).object();
    const auto text = [&said](const char *name) { return said[name].toString().toLatin1(); };
    const auto channel = text("channel_id"), revision = text("expected_revision");
    const auto begin = "{\"token\":\"" + token + '"';
    if (body == begin + '}')
        return "token";
    if (body ==
        begin + ",\"channel_id\":\"" + channel + "\",\"expected_revision\":\"" + revision + "\"}")
        return "save " + channel + ' ' + revision;
    if (body == elementsBody(revision, token))
        return "old " + revision;
    for (const char *name : {"check_id", "cancel"}) {
        const auto handle = text(name);
        if (handle.size() == 32 && handle.count(handle[0]) == 32 &&
            body == "{\"" + QByteArray(name) + "\":\"" + handle + "\"}")
            return QByteArray(name).replace("_id", "") + ' ' + handle[0];
    }
    return "other";
}

// Holds each completion until the test answers it. Every name is its own (see the port).
struct ElementsPeer : ElementsSetupTransport {
    QList<QByteArray> elementCalls; // the bodies; a read has none
    Completion elementPending, elementLate;
    bool elementValid = true;
    QByteArray elementBearer = timerAuthorization(); // of the next request

    void requestElements(const QByteArray &authorization, const QByteArray &body,
                         Completion completion) override {
        elementValid &= !elementPending && authorization == elementBearer;
        // A copy of its own, so that the model cannot wipe what the test looks at.
        elementCalls.append(QByteArray(body.constData(), body.size()));
        elementPending = std::move(completion);
    }
    void cancelElements() override {
        if (elementPending)
            elementLate = std::exchange(elementPending, {});
    }

    bool elementOpen(bool command) const {
        return elementValid && elementPending && elementCalls.last().isEmpty() != command;
    }
    bool elementAnswer(TransportResult result) {
        if (!elementPending)
            return false;
        std::exchange(elementPending, {})(std::move(result));
        return true;
    }
    int elementPosts() const { return int(elementCalls.size() - elementCalls.count(QByteArray())); }
};

struct ElementsRig : TimerRig, ElementsPeer {
    FakeClock poll;
    ElementsSetupModel model{poll, [this] { return poll.now(); }};

    explicit ElementsRig(const QString &capability = kElements)
        : TimerRig(negotiatedWith({"api.login.v1", capability})) {
        sessionTime = [this] { return poll.now(); };
        model.bind(connection, login, *this);
    }

    // The card in short: the state, the button ("on", or "off" while it waits) or "form", then
    // the messages. "question" is the one for the password, with its button and its own message.
    // "asks A B" is the one for the channel, from A or "-" to B, and "id A" the channel shown.
    QString at() const {
        if (!model.offered())
            return "absent";
        QStringList parts{model.stateId()};
        if (model.open())
            parts << "form";
        else if (model.confirming())
            parts << "question" << (model.ready() ? "on" : "off");
        else if (model.asking())
            parts << "asks" << (model.currentId().isEmpty() ? "-" : model.currentId());
        else if (model.enterable())
            parts << (model.ready() ? "on" : "off");
        parts << model.messageIds() << model.confirmId();
        if (!model.channelId().isEmpty())
            parts << (model.asking() ? "" : "id") << model.channelId();
        parts.removeAll("");
        return parts.join(' ').remove("elements.").remove("overlay.");
    }
    // Answers the next read, which starts at the latest one second later.
    bool read(TransportResult result) {
        if (!elementPending)
            poll.advance(std::chrono::seconds(1));
        return elementOpen(false) && elementAnswer(std::move(result));
    }
    bool read(const QString &spec) {
        shown = spec.section(' ', 1);
        return read(elementsState(spec));
    }
    QString shown; // the last revision read
    // Answers the command that is out. A check is read again one second after the last answer.
    bool answer(const QString &spec) {
        if (!elementPending)
            poll.advance(std::chrono::seconds(1));
        return elementOpen(true) && elementAnswer(elementsCheck(spec));
    }
    // Every command so far.
    QString posts(const QByteArray &token = QByteArray(40, 'x')) const {
        QStringList said;
        for (const auto &body : elementCalls)
            if (!body.isEmpty())
                said << elementsSaid(body, token);
        return said.join(", ");
    }
    void type(const QString &token = QString(40, 'x')) {
        model.enter();
        model.save(token);
    }
    bool first(const QString &spec) {
        signIn();
        return read(spec);
    }
    // Presses the button four minutes after the sign-in, and says where the card is then.
    QString ask(const QString &spec = "none 7") {
        bool current = first(spec);
        for (int i = 0; i < 2; ++i) {
            poll.advance(std::chrono::minutes(2));
            current = current && read(spec);
        }
        model.enter();
        return current ? at() : "failed";
    }
    // Answers the question with `typed`, and the server says `answer`. True when it was asked once.
    bool password(const QString &answer = "accepted", const QString &typed = QString(8, 'p')) {
        const int before = logins(server);
        server.loginReplies = {loginAnswer(answer)};
        if (answer == u"accepted")
            elementBearer = bearerAgain();
        model.confirm(typed);
        return logins(server) == before + 1;
    }
    // The same password was entered on another card.
    bool renew() {
        server.loginReplies = {loginAgain()};
        elementBearer = bearerAgain();
        return login.renew(QString(8, 'p')) == LoginModel::Renewal::Renewed;
    }
    // Signed in with this state, and a token for the channel A in force on its way: `request` 1 is
    // the token, 2 the read of its check, 3 the token with the channel, 4 the read that stores.
    bool sent(const QString &spec = "none 7", int request = 4) {
        return first(spec) && send(request);
    }
    bool send(int request = 4) {
        const QStringList wanted{"token", "check a", "save A " + shown, "check b"};
        const QStringList answers{"pending a", "accepted A A " + shown, "pending b"};
        const int before = elementPosts();
        type();
        for (int i = 0; i < request; ++i) {
            if (i && !answer(answers[i - 1]))
                return false;
            if (!elementPending)
                poll.advance(std::chrono::seconds(1));
            const auto said = posts().split(", ").last();
            if (!elementOpen(true) || elementPosts() != before + i + 1 || said != wanted[i]) {
                qWarning("Request %d is \"%s\"", i + 1, qPrintable(said));
                return false;
            }
        }
        return true;
    }
};

} // namespace subathon::desktop::test
