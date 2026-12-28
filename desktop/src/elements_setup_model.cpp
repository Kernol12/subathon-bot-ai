// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/elements_setup_model.hpp"
#include "elements_setup_json.hpp"
#include "http_json.hpp"

#include <QCryptographicHash>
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
    connect(login_, &LoginModel::renewed, this, &ElementsSetupModel::renewed);
    sessionChanged();
}

void ElementsSetupModel::detach() {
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

void ElementsSetupModel::cancel() {
    ++operation_;
    wake_.cancel();
    if (std::exchange(pending_, false))
        transport_->cancelElements();
}

void ElementsSetupModel::forget() {
    offered_ = active_ = busy_ = open_ = false;
    confirm_ = Confirm::None;
    end();
    state_.reset();
    unsure_.reset();
    status_.clear();
    messages_.clear();
}

void ElementsSetupModel::sessionChanged() {
    const bool signedIn = login_->state() == LoginModel::State::SignedIn;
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
        // The same session can come back. A save that was out is judged by the next read, and
        // before one nothing was stored.
        active_ = busy_ = open_ = false;
        if ((step_ == Step::Check && !stopped_) || first_)
            messages_ = {"elements.failed"};
        else if (step_ != Step::None && step_ != Step::Save)
            messages_ = {"elements.cancelled"};
        end();
        if (confirm_ != Confirm::Wanted)
            confirm_ = Confirm::None;
        state_.reset();
        status_ = "elements.unavailable";
    } else {
        forget();
    }
    emit changed();
}

// Begins the check of the token, or its save with the accepted channel. The server forgets a check
// after a minute.
void ElementsSetupModel::start(Step step) {
    cancel(); // The command overtakes a read that is out.
    step_ = step;
    handle_.clear();
    busy_ = true;
    messages_.clear();
    if (step == Step::Save)
        unsure_ = revision_;
    next_ = now_();
    deadline_ = next_ + 60s;
}

// The attempt goes no further. What is out still counts, since it can be the read that stores.
void ElementsSetupModel::stop() {
    token_.wipe();
    if (step_ == Step::Ask || !pending_)
        giveUp();
    else
        stopped_ = true;
}

// Ends an attempt that has stored nothing. The server is told only by the session that began it.
void ElementsSetupModel::giveUp() {
    if (step_ == Step::Cancel)
        return;
    const auto handle =
        step_ != Step::Ask && session_ == login_->session() ? handle_ : QByteArray();
    end();
    if (!handle.isEmpty())
        step_ = Step::Cancel;
    handle_ = handle;
    unsure_.reset();
    messages_ = {"elements.cancelled"};
    next_ = now_();
}

void ElementsSetupModel::end() {
    step_ = Step::None;
    stopped_ = first_ = false;
    token_.wipe();
    digest_.wipe();
    handle_.clear();
    channel_.clear();
    current_.clear();
}

// The next command of the attempt, which the caller wipes, or nothing for a read of the state.
QByteArray ElementsSetupModel::command() const {
    if (step_ == Step::Cancel)
        return elements_setup::follow("cancel", handle_);
    if (step_ != Step::Check && step_ != Step::Save)
        return {};
    return handle_.isEmpty() ? elements_setup::begin(token_.bytes, channel_, revision_)
                             : elements_setup::follow("check_id", handle_);
}

void ElementsSetupModel::update() {
    const auto now = now_();
    if (limited() && now >= deadline_)
        stop();
    if (state_ && !known()) {
        state_.reset();
        status_ = "elements.unavailable";
    }
    const bool send = active_ && !pending_ && now >= next_;
    if (send) {
        cancel();
        next_ = now + 1s;
    }
    // The state must still expire while a read is out, and so must the step.
    std::optional<Time> due;
    if (active_ && !pending_ && !send)
        due = next_;
    if (state_ && !busy_ && (!due || expires_ < *due))
        due = expires_;
    if (limited() && (!due || deadline_ < *due))
        due = deadline_;
    wake_.cancel();
    if (due) {
        wake_.singleShot(*due - now, [self = QPointer(this), operation = operation_] {
            if (self && self->operation_ == operation)
                self->update();
        });
    }
    if (!send) {
        emit changed();
        return;
    }
    auto body = command();
    request(body);
    body.fill('\0');
}

void ElementsSetupModel::enter() {
    if (!ready() || open_ || confirming() || asking())
        return;
    begin();
    emit changed();
}

void ElementsSetupModel::begin() {
    messages_.clear();
    channel_.clear();
    confirmId_.clear();
    open_ = login_->fresh();
    confirm_ = open_ ? Confirm::None : Confirm::Open;
    revision_ = state_->revision;
}

void ElementsSetupModel::dismiss() {
    if (step_ != Step::None) {
        stop();
        return update();
    }
    open_ = false;
    if (!busy_ || confirm_ != Confirm::Wanted)
        confirm_ = Confirm::None;
    if (!busy_) {
        messages_.clear();
        channel_.clear();
    }
    emit changed();
}

void ElementsSetupModel::confirm(QString password) {
    if (confirm_ != Confirm::Open || !ready() || password.isEmpty()) {
        password.fill(QChar::Null);
        return;
    }
    confirm_ = Confirm::Sent;
    const QPointer self(this);
    const auto outcome = login_->renew(std::move(password));
    // The call runs the event loop. A question that has closed meanwhile has nothing to say.
    if (!self || confirm_ != Confirm::Sent)
        return;
    confirm_ = Confirm::Open;
    confirmId_ = LoginModel::renewalId(outcome);
    emit changed();
}

// The password was accepted here or on another card, whose answer also closes this question. An
// attempt belongs to the session before it.
void ElementsSetupModel::renewed() {
    if (confirm_ == Confirm::Sent) {
        confirm_ = Confirm::Passed;
        messages_.clear();
        if (ready())
            begin();
    } else {
        confirm_ = Confirm::None;
        if (step_ != Step::None)
            stop();
        else
            channel_.clear();
        return update();
    }
    emit changed();
}

void ElementsSetupModel::save(QString token) {
    const bool wanted = open_ && ready();
    if (wanted)
        token_.bytes = elements_setup::token(token);
    token.fill(QChar::Null); // At once: every signal and the request come after it.
    if (!wanted)
        return;
    if (token_.bytes.isEmpty()) {
        messages_ = {"elements.invalid"};
        emit changed();
        return;
    }
    digest_.bytes = QCryptographicHash::hash(token_.bytes, QCryptographicHash::Sha256);
    open_ = false;
    unsure_.reset();
    start(Step::Check);
    update();
}

void ElementsSetupModel::useChannel() {
    if (!asking() || !ready() || now_() >= deadline_)
        return;
    start(Step::Save);
    update();
}

void ElementsSetupModel::request(const QByteArray &body) {
    const bool command = !body.isEmpty();
    const auto operation = operation_;
    const QPointer self(this);
    emit changed(); // A listener can end the attempt before the request leaves.
    if (!self || operation != operation_)
        return;
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    pending_ = true;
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
    if (reply->status == 401 && login_->denied(session_))
        return;
    const auto received = now_();
    if (command) {
        next_ = received; // Only a read tells what the state is now, or the check's own.
        settle(*reply);
    } else {
        if (received >= next_)
            next_ = received + 1s;
        if (reply->status == 401) // for an earlier session: it tells nothing about the state
            return update();
        if (step_ == Step::Ask && busy_) {
            if (received >= deadline_)
                stop();
            else
                deadline_ = received + 120s; // The question is shown from now on.
        }
        busy_ = false;
        acceptRead(*reply);
    }
    update();
}

// Takes what the answer proves about the attempt, and its next step. If it proves nothing about a
// save, the next reads judge it.
void ElementsSetupModel::settle(const HttpReply &reply) {
    auto result = elements_setup::result(reply, token_.bytes);
    const bool follows = !handle_.isEmpty(); // Only then can the check have a result to go on with.
    const bool stopped = stopped_ || now_() >= deadline_;
    if (step_ == Step::Cancel) {
        // The check can have ended before it. No other answer matters any more.
        end();
        if (!result.endId.isEmpty())
            messages_ = {result.endId};
        return;
    }
    // A handle that is the token itself would be kept and sent again. It proves nothing.
    if (!follows &&
        QCryptographicHash::hash(result.handle, QCryptographicHash::Sha256) == digest_.bytes) {
        result.handle.fill('\0');
        result = {};
    }
    if (result.state == u"pending" && (!follows || result.handle == handle_)) {
        handle_ = result.handle;
        next_ += 1s;
        if (stopped)
            giveUp();
        return;
    }
    if (result.state == u"accepted" && follows && !stopped) {
        unsure_.reset();
        revision_ = result.revision;
        channel_ = result.channel;
        current_ = result.current;
        // Without a channel in force there is nothing to replace. But the server can have one that
        // it cannot name, also since the last read, and that is replaced only after a yes.
        first_ = step_ == Step::Check && current_.isEmpty() && state_ && !state_->configured;
        if (step_ == Step::Check && current_ == channel_)
            start(Step::Save);
        else
            step_ = Step::Ask;
        return;
    }
    const bool saving = step_ == Step::Save;
    const auto channel = channel_;
    end();
    if (reply.status == 403) {
        messages_ = {"elements.refused"};
        if (http_json::hasExactlyOne(reply, "x-subathon-reauthenticate", "1", Qt::CaseSensitive)) {
            login_->requirePassword();
            confirm_ = Confirm::Wanted;
        } else {
            state_.reset();
            status_ = "elements.denied";
        }
    } else if (reply.status == 409) {
        messages_ = {"elements.elsewhere"};
    } else if (http_json::requestRefused(reply)) {
        messages_ = {"elements.refused"};
    } else if (result.state == u"stored" && saving && follows && result.revision - 1 == revision_) {
        messages_ = {"elements.saved"};
        revision_ = result.revision;
        channel_ = channel;
    } else if (!result.endId.isEmpty()) {
        messages_ = {result.endId};
    } else if (!saving || (result.state == u"accepted" && follows)) {
        messages_ = {stopped ? "elements.cancelled" : "elements.failed"};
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
        if (first_) {
            end();
            messages_ = {"elements.failed"};
        }
        return;
    }
    status_.clear();
    expires_ = now_() + 3001ms;
    // The accepted revision fits a saved channel. Without one there is none to compare, and that
    // fits an answer that named no current channel.
    const bool moved = step_ == Step::Ask && !state_->configured ? !current_.isEmpty()
                                                                 : state_->revision != revision_;
    if (std::exchange(first_, false) && !state_->configured)
        return start(Step::Save);
    if ((open_ || step_ == Step::Ask) && (moved || !state_->enterable())) {
        open_ = false;
        end();
        messages_ = {"elements.elsewhere"};
        // The own command can be what moved it, so nobody else is blamed.
        if (unsure_)
            messages_.clear();
    }
    if (moved)
        messages_.removeOne("elements.saved");
    if (step_ == Step::None && (moved || state_->token != u"stored"))
        channel_.clear();
    if (state_->token == u"unreadable") // A 409 can also mean this, and the state says it.
        messages_.removeOne("elements.elsewhere");
    // The question is not bound to a revision, since the form takes the present one.
    if (!state_->enterable()) {
        if (confirm_ != Confirm::Wanted)
            confirm_ = Confirm::None;
    } else if (confirm_ == Confirm::Wanted) {
        confirm_ = Confirm::Open;
        confirmId_.clear();
    } else if (confirm_ == Confirm::Passed) {
        begin();
    }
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
        ids << (!known()                                            ? "elements.unread"
                : !state_->revision || state_->revision == *unsure_ ? "elements.unsure"
                                                                    : "elements.open");
    return ids + messages_;
}

} // namespace subathon::desktop
