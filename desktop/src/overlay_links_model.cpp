// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/overlay_links_model.hpp"
#include "overlay_links_json.hpp"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QUuid>

#include <limits>

namespace subathon::desktop {
using namespace std::chrono_literals;
using overlay_links::kNames;

void OverlayLinksModel::Link::wipe() {
    held.fill('\0');
    held.clear();
}

OverlayLinksModel::OverlayLinksModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {}

OverlayLinksModel::~OverlayLinksModel() {
    cancel();
    forget();
}

void OverlayLinksModel::setLanguageModel(LanguageModel &language) {
    disconnect(languageConnection_);
    auto refresh = [this, &language] {
        locale_ = language.formatLocale().value_or(QLocale(language.language()));
        emit changed();
    };
    languageConnection_ = connect(&language, &LanguageModel::displayChanged, this, refresh);
    refresh();
}

void OverlayLinksModel::bind(ConnectionModel &connection, LoginModel &login,
                             OverlayLinksTransport &transport) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    // Login also forwards every connection state change.
    connect(login_, &LoginModel::changed, this, &OverlayLinksModel::sessionChanged);
    sessionChanged();
}

void OverlayLinksModel::detach() {
    if (!login_)
        return;
    disconnect(login_, nullptr, this, nullptr);
    cancel();
    forget();
    login_ = nullptr;
    connection_ = nullptr;
    transport_ = nullptr;
    emit changed();
}

void OverlayLinksModel::cancel() {
    ++operation_;
    wake_.cancel();
    if (std::exchange(pending_, false))
        transport_->cancelOverlayLinks();
}

void OverlayLinksModel::forget() {
    for (auto &link : links_) {
        link.wipe();
        link = {};
    }
    states_.clear();
    status_.clear();
    offered_ = active_ = busy_ = false;
}

void OverlayLinksModel::sessionChanged() {
    const bool signedIn = login_->state() == LoginModel::State::SignedIn;
    if (signedIn && connection_->hasCapability("api.overlay-links.v1")) {
        if (active_)
            return;
        if (!std::exchange(offered_, true))
            status_ = "overlay.loading";
        active_ = true;
        next_ = now_();
        return update();
    }
    cancel();
    const auto state = connection_->state();
    if (offered_ && signedIn &&
        (state == ConnectionState::Reconnecting || state == ConnectionState::Offline)) {
        // The same session can come back. A new link does not outlast the connection, and a
        // command that was out stays an attempt that the next read judges.
        active_ = false;
        states_.clear();
        status_ = "overlay.unavailable";
        for (auto &link : links_) {
            if (!link.held.isEmpty())
                link.lost = link.heldRevision;
            link.wipe();
        }
    } else {
        forget();
    }
    emit changed();
}

// A valid read counts for 3,001 ms. While a command runs, the last state stays on the screen.
bool OverlayLinksModel::known() const { return !states_.isEmpty() && (busy_ || now_() < expires_); }

void OverlayLinksModel::update() {
    const auto now = now_();
    if (!states_.isEmpty() && !known()) {
        states_.clear();
        status_ = "overlay.unavailable";
    }
    const bool read = active_ && !pending_ && now >= next_;
    if (read) {
        cancel();
        next_ = now + 1s;
    }
    // The state must still expire while a read is out.
    std::optional<Time> due;
    if (active_ && !pending_ && !read)
        due = next_;
    if (!states_.isEmpty() && !busy_ && (!due || expires_ < *due))
        due = expires_;
    wake_.cancel();
    if (due) {
        wake_.singleShot(*due - now, [self = QPointer(this), operation = operation_] {
            if (self && self->operation_ == operation)
                self->update();
        });
    }
    if (read)
        request(OverlayLinkAction::Read, {});
    else
        emit changed();
}

void OverlayLinksModel::command(OverlayLinkAction action, const QString &overlay,
                                const QString &revision) {
    const auto index = kNames.indexOf(overlay);
    if (!ready() || index < 0)
        return;
    const auto &state = states_.at(index);
    if (QString::number(state.revision) != revision ||
        (action == OverlayLinkAction::Revoke && state.name != u"active"))
        return;
    cancel(); // The command overtakes a read that is out.
    auto &link = links_[index];
    link.lost.reset();
    link.message.clear();
    link.attempt = {action, state.revision};
    commanded_ = index;
    busy_ = true;
    const auto operation = QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex());
    request(action, QJsonDocument(QJsonObject{{"overlay", overlay},
                                              {"operation_id", operation},
                                              {"expected_revision", revision}})
                        .toJson(QJsonDocument::Compact));
}

void OverlayLinksModel::request(OverlayLinkAction action, const QByteArray &body) {
    pending_ = true;
    const auto operation = operation_;
    const QPointer self(this);
    emit changed();
    if (!self || operation != operation_)
        return;
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    transport_->requestOverlayLinks(action, authorization, body,
                                    [self, operation, action](TransportResult result) {
                                        auto *reply = std::get_if<HttpReply>(&result);
                                        if (self && self->operation_ == operation && self->pending_)
                                            self->complete(action, reply);
                                        // It can hold a link, also when it comes too late.
                                        if (reply)
                                            reply->body.fill('\0');
                                    });
}

void OverlayLinksModel::complete(OverlayLinkAction action, HttpReply *reply) {
    pending_ = false;
    if (!reply)
        return connection_->transportLost();
    if (reply->status == 401 && login_->denied(session_))
        return;
    const auto received = now_();
    if (action != OverlayLinkAction::Read)
        next_ = received; // Only a read tells what the state is now.
    else if (received >= next_)
        next_ = received + 1s;

    const bool denied = reply->status == 403;
    if (action != OverlayLinkAction::Read && (denied || settles(action, *reply)))
        links_[commanded_].attempt.reset();
    if (denied) {
        for (auto &link : links_)
            link.wipe();
        states_.clear();
        status_ = "overlay.denied";
    } else if (action == OverlayLinkAction::Read && reply->status != 401) {
        acceptRead(*reply); // a 401 is for an earlier session
    }
    update();
}

// Whether the answer proves what became of the command. If not, the next reads judge it.
bool OverlayLinksModel::settles(OverlayLinkAction action, HttpReply &reply) {
    auto &link = links_[commanded_];
    const auto &overlay = kNames.at(commanded_);
    const auto revision = link.attempt->second;
    if (reply.status == 400 || reply.status == 413 || reply.status == 409) {
        link.message = reply.status == 409 ? "overlay.elsewhere" : "overlay.failed";
        return true;
    }
    if (revision == std::numeric_limits<qint64>::max())
        return false; // No generation can follow.
    if (action == OverlayLinkAction::Revoke) {
        const auto ended = overlay_links::revoked(reply, overlay, revision);
        if (ended == true)
            link.wipe();
        return ended.has_value();
    }
    auto fresh = overlay_links::issuedLink(reply, overlay, revision);
    if (!fresh)
        return false;
    link.wipe();
    link.held = std::move(*fresh);
    link.heldRevision = revision + 1;
    return true;
}

void OverlayLinksModel::acceptRead(const HttpReply &reply) {
    states_ = overlay_links::states(reply);
    if (states_.isEmpty()) {
        status_ = reply.status == 503 ? "overlay.unavailable" : "overlay.protocol";
        return;
    }
    status_.clear();
    busy_ = false;
    expires_ = now_() + 3001ms;
    for (qsizetype i = 0; i < states_.size(); ++i) {
        auto &link = links_[i];
        if (link.held.isEmpty() ||
            (states_[i].name == u"active" && states_[i].revision == link.heldRevision))
            continue;
        link.wipe();
        // An attempt says more about the change, see messageOf.
        if (!link.attempt)
            link.message = "overlay.elsewhere";
    }
}

// Needs a known state. An attempt is judged by how far the generation has moved since.
QString OverlayLinksModel::messageOf(qsizetype index) const {
    const auto &link = links_[index];
    const auto &state = states_.at(index);
    const bool active = state.name == u"active";
    if (busy_ && index == commanded_)
        return "overlay.running";
    if (active && link.lost == state.revision)
        return "overlay.lost";
    if (!link.attempt)
        return link.message;
    const auto &[action, revision] = *link.attempt;
    const bool issued = action == OverlayLinkAction::Issue;
    if (state.revision == revision)
        return "overlay.unsure";
    if (state.revision - revision == 1 && active == issued)
        return issued ? "overlay.lost" : "";
    return "overlay.elsewhere";
}

bool OverlayLinksModel::ready() const { return active_ && !busy_ && known(); }

QString OverlayLinksModel::statusId() const {
    return !states_.isEmpty() && !known() ? QStringLiteral("overlay.unavailable") : status_;
}

QVariantList OverlayLinksModel::rows() const {
    QVariantList rows;
    for (qsizetype i = 0; offered_ && i < kNames.size(); ++i) {
        QString stateId, time, revision, message;
        QStringList actions;
        if (known()) {
            const auto &state = states_.at(i);
            stateId = "overlay." + state.name;
            revision = QString::number(state.revision);
            actions =
                state.name == u"active" ? QStringList{"replace", "revoke"} : QStringList{"make"};
            message = messageOf(i);
            const auto local = QDateTime::fromMSecsSinceEpoch(state.changedUtcMs.value_or(0));
            const auto year = local.date().year();
            if (state.changedUtcMs && local.isValid() && year >= 1 && year <= 9999)
                time = locale_.toString(local, QLocale::ShortFormat);
        }
        rows.append(QVariantMap{{"overlay", kNames.at(i)},
                                {"stateId", stateId},
                                {"changed", time},
                                {"revision", revision},
                                {"actions", actions},
                                {"messageId", message},
                                {"held", !links_[i].held.isEmpty()}});
    }
    return rows;
}

QString OverlayLinksModel::link(const QString &overlay) const {
    const auto index = kNames.indexOf(overlay);
    return index < 0 ? QString() : QString::fromUtf8(links_[index].held);
}

void OverlayLinksModel::closeLink(const QString &overlay) {
    const auto index = kNames.indexOf(overlay);
    if (index < 0 || links_[index].held.isEmpty())
        return;
    links_[index].wipe();
    emit changed();
}

} // namespace subathon::desktop
