// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/elements_setup_model.hpp"
#include "elements_setup_json.hpp"
#include "http_json.hpp"

#include <QPointer>

namespace subathon::desktop {
using namespace std::chrono_literals;

ElementsSetupModel::ElementsSetupModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {}

ElementsSetupModel::~ElementsSetupModel() { cancel(); }

void ElementsSetupModel::bind(ConnectionModel &connection, LoginModel &login,
                              ElementsSetupTransport &transport) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    // Login also forwards every connection state change.
    connect(login_, &LoginModel::changed, this, &ElementsSetupModel::sessionChanged);
    sessionChanged();
}

void ElementsSetupModel::detach() {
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

void ElementsSetupModel::cancel() {
    ++operation_;
    wake_.cancel();
    if (std::exchange(pending_, false))
        transport_->cancelElements();
}

void ElementsSetupModel::forget() {
    offered_ = active_ = busy_ = open_ = false;
    state_.reset();
    unsure_.reset();
    status_.clear();
    messages_.clear();
}

void ElementsSetupModel::sessionChanged() {
    const bool signedIn = login_->state() == LoginModel::State::SignedIn;
    if (!signedIn)
        signedIn_.reset();
    else if (!signedIn_)
        signedIn_ = now_();
    if (signedIn && connection_->hasCapability("api.streamelements-setup.v1")) {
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
        active_ = busy_ = open_ = false;
        state_.reset();
        status_ = "elements.unavailable";
    } else {
        forget();
    }
    emit changed();
}

void ElementsSetupModel::update() {
    const auto now = now_();
    if (state_ && !known()) {
        state_.reset();
        status_ = "elements.unavailable";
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

void ElementsSetupModel::enter() {
    if (!ready() || open_)
        return;
    messages_.clear();
    // The server wants a sign-in younger than five minutes. Later than four nobody starts typing.
    open_ = now_() - *signedIn_ < 4min;
    revision_ = state_->revision;
    if (!open_)
        messages_ = {"elements.again"};
    emit changed();
}

void ElementsSetupModel::dismiss() {
    open_ = false;
    if (!busy_)
        messages_.clear();
    emit changed();
}

void ElementsSetupModel::confirm(QString) {}

void ElementsSetupModel::save(QString token) {
    const bool wanted = open_ && ready();
    auto body = wanted ? elements_setup::command(revision_, token) : QByteArray();
    token.fill(QChar::Null); // At once: every signal and the request come after it.
    if (!wanted)
        return;
    if (body.isEmpty()) {
        messages_ = {"elements.invalid"};
        emit changed();
        return;
    }
    cancel(); // The command overtakes a read that is out.
    open_ = false;
    busy_ = true;
    messages_.clear();
    unsure_ = revision_;
    request(body);
    body.fill('\0');
}

void ElementsSetupModel::request(const QByteArray &body) {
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
    transport_->requestElements(authorization, body,
                                [self, operation, command](const TransportResult &result) {
                                    if (self && self->operation_ == operation && self->pending_)
                                        self->complete(command, std::get_if<HttpReply>(&result));
                                });
}

void ElementsSetupModel::complete(bool command, const HttpReply *reply) {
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
void ElementsSetupModel::settle(const HttpReply &reply) {
    const auto sent = *unsure_;
    if (reply.status == 403) {
        messages_ = {"elements.refused"};
        if (http_json::hasExactlyOne(reply, "x-subathon-reauthenticate", "1", Qt::CaseSensitive)) {
            messages_ << "elements.again";
        } else {
            state_.reset();
            status_ = "elements.denied";
        }
    } else if (reply.status == 409) {
        messages_ = {"elements.elsewhere"};
    } else if (http_json::requestRefused(reply)) {
        messages_ = {"elements.refused"};
    } else if (http_json::nextRevision(reply, sent)) {
        messages_ = {"elements.saved"};
        revision_ = sent + 1;
    } else {
        return;
    }
    unsure_.reset();
}

void ElementsSetupModel::acceptRead(const HttpReply &reply) {
    state_ = elements_setup::state(reply);
    if (!state_) {
        status_ = reply.status == 403   ? "elements.denied"
                  : reply.status == 503 ? "elements.unavailable"
                                        : "elements.protocol";
        return;
    }
    status_.clear();
    expires_ = now_() + 3001ms;
    const bool moved = state_->revision != revision_;
    if (open_ && (moved || !state_->enterable())) {
        open_ = false;
        messages_ = {"elements.elsewhere"};
        // The own command can be what moved it, so nobody else is blamed.
        if (unsure_)
            messages_.clear();
    }
    if (moved)
        messages_.removeOne("elements.saved");
    if (state_->token == u"unreadable") // A 409 can also mean this, and the state says it.
        messages_.removeOne("elements.elsewhere");
}

QString ElementsSetupModel::stateId() const {
    if (!known())
        return state_ ? QStringLiteral("elements.unavailable") : status_;
    return state_->configured ? "elements." + state_->token : QStringLiteral("elements.channel");
}

QStringList ElementsSetupModel::messageIds() const {
    if (busy_ && state_)
        return {"overlay.running"};
    QStringList ids;
    if (unsure_)
        ids << (!known()                       ? "elements.unread"
                : state_->revision == *unsure_ ? "elements.unsure"
                                               : "elements.open");
    return ids + messages_;
}

} // namespace subathon::desktop
