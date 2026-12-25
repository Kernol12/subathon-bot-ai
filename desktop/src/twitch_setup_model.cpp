// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/twitch_setup_model.hpp"
#include "http_json.hpp"
#include "twitch_setup_json.hpp"

#include <QPointer>

namespace subathon::desktop {
using namespace std::chrono_literals;

namespace {
// What a command that is done tells the owner. Only a failed store leaves open what is stored.
QStringList resultIds(const QString &refusal) {
    if (refusal.isEmpty())
        return {"twitch.checked"};
    if (refusal == u"store_failed")
        return {"twitch.store"};
    QStringList ids{"elements.refused"};
    if (refusal == u"provider_unclassified" || refusal == u"client_mismatch")
        ids << "twitch.pair";
    else if (refusal == u"transport")
        ids << "twitch.transport";
    else if (refusal == u"denied")
        ids << "elements.denied";
    else if (refusal == u"credential_unreadable")
        ids << "twitch.unreadable";
    else if (refusal == u"callback_unconfigured")
        ids << "twitch.callback_missing";
    return ids;
}
} // namespace

TwitchSetupModel::TwitchSetupModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {}

TwitchSetupModel::~TwitchSetupModel() { cancel(); }

void TwitchSetupModel::bind(ConnectionModel &connection, LoginModel &login,
                            TwitchSetupTransport &transport, TwitchBrowser *) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    // Login also forwards every connection state change.
    connect(login_, &LoginModel::changed, this, &TwitchSetupModel::sessionChanged);
    sessionChanged();
}

void TwitchSetupModel::detach() {
    if (!login_)
        return;
    disconnect(login_, nullptr, this, nullptr);
    cancel();
    forget();
    signedIn_.reset();
    login_ = nullptr;
    connection_ = nullptr;
    transport_ = nullptr;
    emit changed();
}

void TwitchSetupModel::cancel() {
    ++operation_;
    wake_.cancel();
    if (std::exchange(pending_, false))
        transport_->cancelTwitch();
}

void TwitchSetupModel::forget() {
    offered_ = active_ = busy_ = false;
    state_.reset();
    form_.reset();
    command_.reset();
    status_.clear();
    messages_.clear();
}

void TwitchSetupModel::sessionChanged() {
    const bool signedIn = login_->state() == LoginModel::State::SignedIn;
    if (!signedIn)
        signedIn_.reset();
    else if (!signedIn_)
        signedIn_ = now_();
    if (signedIn && connection_->hasCapability("api.twitch-setup.v1")) {
        if (active_)
            return;
        offered_ = active_ = true;
        next_ = now_();
        return update();
    }
    cancel();
    const auto state = connection_->state();
    if (offered_ && signedIn &&
        (state == ConnectionState::Reconnecting || state == ConnectionState::Offline)) {
        // The same session can come back. A command that was out is judged by the next read.
        active_ = busy_ = false;
        state_.reset();
        form_.reset();
        status_ = "twitch.unavailable";
    } else {
        forget();
    }
    emit changed();
}

void TwitchSetupModel::update() {
    const auto now = now_();
    if (state_ && !known()) {
        state_.reset();
        status_ = "twitch.unavailable";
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
    if (state_ && !busy_ && (!due || expires_ < *due))
        due = expires_;
    wake_.cancel();
    if (due) {
        wake_.singleShot(*due - now, [self = QPointer(this), operation = operation_] {
            if (self && self->operation_ == operation)
                self->update();
        });
    }
    if (read)
        request({});
    else
        emit changed();
}

void TwitchSetupModel::enter() {
    if (!ready() || form_)
        return;
    messages_.clear();
    // The server wants a sign-in younger than five minutes. Later than four nobody starts typing.
    if (now_() - *signedIn_ < 4min) {
        form_ = state_;
        form_->link = {}; // The form does not depend on it.
    } else {
        messages_ = {"twitch.again"};
    }
    emit changed();
}

void TwitchSetupModel::dismiss() {
    form_.reset();
    if (!running())
        messages_.clear();
    emit changed();
}

void TwitchSetupModel::save(QString id, QString secret) {
    const bool wanted = form_ && ready();
    auto body = wanted ? twitch_setup::command(form_->revision, id, secret) : QByteArray();
    id.fill(QChar::Null); // At once: every signal and the request come after it.
    secret.fill(QChar::Null);
    if (!wanted)
        return;
    if (body.isEmpty()) {
        messages_ = {"twitch.invalid"};
        emit changed();
        return;
    }
    cancel(); // The command overtakes a read that is out.
    command_ = Command{form_->revision};
    form_.reset();
    busy_ = true;
    messages_.clear();
    request(body);
    body.fill('\0');
}

void TwitchSetupModel::request(const QByteArray &body) {
    pending_ = true;
    const bool command = !body.isEmpty();
    const auto operation = operation_;
    const QPointer self(this);
    emit changed();
    if (!self || operation != operation_)
        return;
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    transport_->requestTwitch(command ? TwitchRequest::Application : TwitchRequest::Read,
                              authorization, body,
                              [self, operation, command](TransportResult result) {
                                  auto *reply = std::get_if<HttpReply>(&result);
                                  if (self && self->operation_ == operation && self->pending_)
                                      self->complete(command, reply);
                                  if (reply) // Also one that nobody read.
                                      reply->body.fill('\0');
                              });
}

void TwitchSetupModel::complete(bool command, HttpReply *reply) {
    pending_ = false;
    if (!reply || reply->status == 0)
        return connection_->transportLost();
    if (reply->status == 401)
        return login_->invalidateSession();
    const auto received = now_();
    if (command) {
        next_ = received; // Only a read tells what the state is now.
        settle(*reply);
    } else {
        if (received >= next_)
            next_ = received + 1s;
        busy_ = false;
        acceptRead(*reply);
    }
    update();
}

// Takes what the answer proves about the command. If it proves nothing, the next reads judge it.
void TwitchSetupModel::settle(const HttpReply &reply) {
    if (http_json::nextRevision(reply, command_->revision)) {
        command_ = Command{command_->revision + 1, Command::Phase::Accepted};
        return;
    }
    if (reply.status == 403) {
        messages_ = {"elements.refused"};
        if (http_json::hasExactlyOne(reply, "x-subathon-reauthenticate", "1", Qt::CaseSensitive)) {
            messages_ << "twitch.again";
        } else {
            state_.reset();
            status_ = "elements.denied";
        }
    } else if (reply.status == 409) {
        messages_ = {"twitch.conflict"};
    } else if (http_json::requestRefused(reply)) {
        messages_ = {"elements.refused"};
    } else {
        return;
    }
    command_.reset();
}

void TwitchSetupModel::acceptRead(HttpReply &reply) {
    state_ = twitch_setup::state(reply);
    reply.body.fill('\0'); // It can hold the address of an attempt; no listener may meet it.
    if (!state_) {
        status_ = reply.status == 403   ? "elements.denied"
                  : reply.status == 503 ? "twitch.unavailable"
                                        : "twitch.protocol";
        return;
    }
    status_.clear();
    expires_ = now_() + 3001ms;
    checkForm();
    if (state_->revision != checked_)
        messages_.removeOne("twitch.checked");
    checkCommand();
}

// The console can change the application without a new revision, so every pinned part counts.
void TwitchSetupModel::checkForm() {
    if (!form_ ||
        (!state_->running && state_->revision == form_->revision &&
         state_->application == form_->application && state_->callback == form_->callback))
        return;
    // An own command that was sent at the form's revision can be what moved it.
    const bool own = command_ && command_->phase == Command::Phase::Unconfirmed &&
                     command_->revision == form_->revision && state_->revision != form_->revision;
    form_.reset();
    messages_ = own ? QStringList() : QStringList{"twitch.conflict"};
}

void TwitchSetupModel::checkCommand() {
    if (!command_ || command_->phase != Command::Phase::Accepted)
        return;
    if (state_->revision != command_->revision || state_->command != u"application") {
        command_->phase = Command::Phase::Superseded;
    } else if (!state_->running) {
        messages_ = resultIds(state_->refusal);
        checked_ = state_->revision;
        command_.reset();
    }
}

QString TwitchSetupModel::stateId() const {
    if (!known())
        return state_ ? QStringLiteral("twitch.unavailable") : status_;
    return state_->callback.isEmpty() ? QStringLiteral("twitch.callback_missing")
                                      : "twitch." + state_->application;
}

QString TwitchSetupModel::linkId() const {
    if (callback().isEmpty())
        return {};
    const auto &link = state_->link.state;
    return link == u"none"     ? QStringLiteral("twitch.unlinked")
           : link == u"linked" ? QStringLiteral("provider.linked")
                               : "twitch." + link;
}

QString TwitchSetupModel::reasonId() const {
    const auto reason = callback().isEmpty() ? QString() : state_->link.reason;
    return reason.isEmpty() ? reason : "twitch." + reason;
}

QStringList TwitchSetupModel::messageIds() const {
    if (busy_ && state_)
        return {"overlay.running"};
    QStringList ids;
    if (known() && state_->running)
        ids << "overlay.running";
    if (command_ && command_->phase == Command::Phase::Unconfirmed)
        ids << (!known()                                 ? "elements.unread"
                : state_->revision == command_->revision ? "twitch.unsure"
                                                         : "twitch.open");
    else if (command_ && command_->phase == Command::Phase::Superseded && known())
        ids << "twitch.open";
    ids += messages_;
    ids.removeAll(stateId());
    return ids;
}

bool TwitchSetupModel::replaces() const {
    return form_ ? form_->application == u"ready" : known() && state_->application == u"ready";
}

QString TwitchSetupModel::attemptId() const { return {}; }
bool TwitchSetupModel::attemptUsable() const { return false; }
bool TwitchSetupModel::browserFailed() const { return false; }
bool TwitchSetupModel::linkable() const { return false; }
bool TwitchSetupModel::pasting() const { return false; }
bool TwitchSetupModel::asking() const { return false; }
void TwitchSetupModel::start() {}
void TwitchSetupModel::paste() {}
void TwitchSetupModel::finish(QString) {}
void TwitchSetupModel::replaceAccount() {}
void TwitchSetupModel::openAttempt() {}
QString TwitchSetupModel::attemptAddress() const { return {}; }

} // namespace subathon::desktop
