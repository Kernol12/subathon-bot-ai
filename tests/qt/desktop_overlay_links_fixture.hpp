// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/overlay_links_model.hpp"

namespace subathon::desktop::test {

// One overlay of a read. `spec` is "none", "active 4" or "revoked 5".
inline QJsonObject linkState(const QString &overlay, const QString &spec) {
    const bool none = spec == u"none";
    return {{"overlay", overlay},
            {"state", spec.section(' ', 0, 0)},
            {"generation", none ? "0" : spec.section(' ', 1)},
            {"changed_utc_ms", none ? QJsonValue() : QJsonValue("1000")}};
}
inline HttpReply linkStates(const QJsonArray &overlays) {
    return reply(200, QJsonDocument(QJsonObject{{"overlays", overlays}}).toJson());
}
inline HttpReply linkStates(const QString &timer, const QString &progress = "active 7") {
    return linkStates(QJsonArray{linkState("timer", timer), linkState("progress", progress)});
}

// Synthetic: one digit 64 times.
inline QString madeLink(const QString &overlay, char digit = '1') {
    return "https://timer.example/overlay/" + overlay + "#credential=ov1." +
           QString(64, QLatin1Char(digit));
}
inline QJsonObject issuedBody(const QString &overlay, const QString &generation, char digit = '1') {
    return {{"overlay", overlay}, {"generation", generation}, {"link", madeLink(overlay, digit)}};
}
inline QJsonObject revokedBody(const QString &generation, const QString &disposition = "revoked") {
    return {{"overlay", "timer"}, {"generation", generation}, {"disposition", disposition}};
}
inline HttpReply linkReplyOf(const QJsonObject &body) {
    return reply(200, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

// Holds each completion until the test answers it. Every name is its own (see the port).
struct OverlayPeer : OverlayLinksTransport {
    QList<std::pair<OverlayLinkAction, QByteArray>> linkCalls;
    Completion linkPending, linkLate;
    bool linkValid = true;
    QByteArray linkBearer = timerAuthorization();

    void requestOverlayLinks(OverlayLinkAction action, const QByteArray &authorization,
                             const QByteArray &body, Completion completion) override {
        linkValid &= !linkPending && authorization == linkBearer &&
                     body.isEmpty() == (action == OverlayLinkAction::Read);
        linkCalls.append({action, body});
        linkPending = std::move(completion);
    }
    void cancelOverlayLinks() override {
        if (linkPending)
            linkLate = std::exchange(linkPending, {});
    }

    bool linkOpen(OverlayLinkAction action) const {
        return linkValid && linkPending && linkCalls.last().first == action;
    }
    bool linkAnswer(TransportResult result) {
        if (!linkPending)
            return false;
        std::exchange(linkPending, {})(std::move(result));
        return true;
    }
    int linkPosts() const {
        return int(std::ranges::count_if(
            linkCalls, [](const auto &call) { return call.first != OverlayLinkAction::Read; }));
    }
};

struct OverlayRig : TimerRig, OverlayPeer {
    FakeClock poll;
    LanguageModel language{"en", std::nullopt};
    OverlayLinksModel model{poll, [this] { return poll.now(); }};

    explicit OverlayRig(const QString &capability = "api.overlay-links.v1")
        : TimerRig(negotiatedWith({"api.login.v1", capability})) {
        model.setLanguageModel(language);
        model.bind(connection, login, *this);
    }

    QVariantMap row(const QString &overlay = "timer") const {
        for (const auto &entry : model.rows())
            if (entry.toMap().value("overlay") == overlay)
                return entry.toMap();
        return {};
    }
    // One row in short: state, its buttons with "on", "off" or "wait", message, "link" when held.
    QString at(const QString &overlay = "timer") const {
        const auto fields = row(overlay);
        if (fields.isEmpty())
            return "absent";
        const auto actions = fields["actions"].toStringList();
        QStringList parts{fields["stateId"].toString()};
        if (!actions.isEmpty())
            parts << actions << (model.busy() ? "wait" : model.ready() ? "on" : "off");
        parts << fields["messageId"].toString() << (fields["held"].toBool() ? "link" : "");
        parts.removeAll("");
        return parts.join(' ').remove("overlay.");
    }

    QString both() const { return at() + ", " + at("progress"); }

    // Answers the next read, which starts at the latest one second later.
    bool read(TransportResult result) {
        if (!linkPending)
            poll.advance(std::chrono::seconds(1));
        return linkOpen(OverlayLinkAction::Read) && linkAnswer(std::move(result));
    }
    bool first(const QString &link) {
        signIn();
        return read(linkStates(link));
    }
    bool press(OverlayLinkAction action, const QString &overlay = "timer") {
        const auto revision = row(overlay)["revision"].toString();
        const auto before = linkPosts();
        if (action == OverlayLinkAction::Issue)
            model.issue(overlay, revision);
        else
            model.revoke(overlay, revision);
        return linkOpen(action) && linkPosts() == before + 1;
    }
    // Replaces the timer link: active 4 becomes active 5, and the new link is held.
    bool hold() {
        return first("active 4") && press(OverlayLinkAction::Issue) &&
               linkAnswer(linkReplyOf(issuedBody("timer", "5"))) && read(linkStates("active 5"));
    }
};

} // namespace subathon::desktop::test
