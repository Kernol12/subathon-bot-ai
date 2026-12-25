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

// Holds each completion until the test answers it. Every name is its own (see the port).
struct ElementsPeer : ElementsSetupTransport {
    QList<QByteArray> elementCalls; // the bodies; a read has none
    Completion elementPending, elementLate;
    bool elementValid = true;

    void requestElements(const QByteArray &authorization, const QByteArray &body,
                         Completion completion) override {
        elementValid &= !elementPending && authorization == timerAuthorization();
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
        return parts.join(' ').remove("elements.").remove("overlay.");
    }
    // Answers the next read, which starts at the latest one second later.
    bool read(TransportResult result) {
        if (!elementPending)
            poll.advance(std::chrono::seconds(1));
        return elementOpen(false) && elementAnswer(std::move(result));
    }
    bool read(const QString &spec) { return read(elementsState(spec)); }
    bool first(const QString &spec) {
        signIn();
        return read(spec);
    }
    // Signed in with this state, and one token on its way.
    bool sent(const QString &spec = "none 7", const QString &token = QString(40, 'x')) {
        return first(spec) && send(token);
    }
    bool send(const QString &token = QString(40, 'x')) {
        const int before = elementPosts();
        model.enter();
        model.save(token);
        return elementOpen(true) && elementPosts() == before + 1;
    }
};

} // namespace subathon::desktop::test
