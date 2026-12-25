// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/twitch_setup_model.hpp"
#include "http_json.hpp"
#include "twitch_setup_json.hpp"

#include <QPointer>

namespace subathon::desktop {
using namespace std::chrono_literals;

namespace {
// What an own entry that is done tells the owner. Only a failed store leaves open what is stored.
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
// The same for a start or a completion of the link. The card itself shows a success.
QStringList linkResultIds(const QString &refusal) {
    if (refusal.isEmpty())
        return {};
    if (refusal == u"store_failed")
        return {"twitch.link_store"};
    static const QHash<QString, QString> more{{"unknown_state", "twitch.attempt"},
                                              {"attempt_expired", "twitch.expired"},
                                              {"authorization_not_completed", "twitch.unfinished"},
                                              {"stale_application", "twitch.stale"},
                                              {"transport", "twitch.transport"},
                                              {"provider_unclassified", "twitch.provider"},
                                              {"client_mismatch", "twitch.provider"},
                                              {"scope_mismatch", "twitch.provider"},
                                              {"account_changed", "twitch.account"},
                                              {"bot_is_broadcaster", "twitch.bot"},
                                              {"callback_unconfigured", "twitch.callback_missing"},
                                              {"application_missing", "twitch.none"},
                                              {"credential_unreadable", "twitch.unreadable"}};
    QStringList ids{"twitch.link_refused"};
    if (more.contains(refusal))
        ids << more[refusal];
    return ids;
}
} // namespace

TwitchSetupModel::TwitchSetupModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {}

TwitchSetupModel::~TwitchSetupModel() {
    cancel();
    wipeAddress();
}

void TwitchSetupModel::bind(ConnectionModel &connection, LoginModel &login,
                            TwitchSetupTransport &transport, TwitchBrowser *browser) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    browser_ = browser;
    // Login also forwards every connection state change.
    connect(login_, &LoginModel::changed, this, &TwitchSetupModel::sessionChanged);
    connect(login_, &LoginModel::renewed, this, &TwitchSetupModel::renewed);
    sessionChanged();
}

void TwitchSetupModel::detach() {
    if (!login_)
        return;
    disconnect(login_, nullptr, this, nullptr);
    cancel();
    forget();
    login_ = nullptr;
    connection_ = nullptr;
    transport_ = nullptr;
    browser_ = nullptr;
    emit changed();
}

void TwitchSetupModel::cancel() {
    ++operation_;
    wake_.cancel();
    if (std::exchange(pending_, false))
        transport_->cancelTwitch();
}

void TwitchSetupModel::wipeAddress() {
    address_.fill(QChar::Null);
    address_.clear();
    browserFailed_ = false;
}

void TwitchSetupModel::dropFacts() {
    state_.reset();
    wipeAddress();
}

void TwitchSetupModel::forget() {
    offered_ = active_ = busy_ = false;
    dropFacts();
    form_.reset();
    confirm_ = Confirm::None;
    command_.reset();
    status_.clear();
    messages_.clear();
}

void TwitchSetupModel::sessionChanged() {
    const bool signedIn = login_->state() == LoginModel::State::SignedIn;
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
        dropFacts();
        close();
        status_ = "twitch.unavailable";
    } else {
        forget();
    }
    emit changed();
}

void TwitchSetupModel::update() {
    const auto now = now_();
    if (state_ && !known()) {
        dropFacts();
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
        request(TwitchRequest::Read, {});
    else
        emit changed();
}

void TwitchSetupModel::enter() {
    if (!ready() || form_)
        return;
    begin();
    emit changed();
}

void TwitchSetupModel::begin() {
    messages_.clear();
    confirmId_.clear();
    confirm_ = Confirm::None;
    open(login_->fresh() ? Editor::Application : Editor::Password);
}

// Closes the open editor. A question that is still to be opened stays wanted.
void TwitchSetupModel::close() {
    form_.reset();
    if (confirm_ != Confirm::Wanted)
        confirm_ = Confirm::None;
}

void TwitchSetupModel::open(Editor editor) {
    editor_ = editor;
    form_ = state_;
}

void TwitchSetupModel::paste() {
    if (!ready() || !linkable() || !attemptUsable())
        return;
    messages_.clear();
    open(Editor::Paste);
    emit changed();
}

void TwitchSetupModel::dismiss() {
    close();
    if (!running()) {
        confirm_ = Confirm::None;
        messages_.clear();
    }
    emit changed();
}

void TwitchSetupModel::confirm(QString password) {
    if (!confirming() || confirm_ == Confirm::Sent || !ready() || password.isEmpty()) {
        password.fill(QChar::Null);
        return;
    }
    confirm_ = Confirm::Sent;
    const QPointer self(this);
    const auto outcome = login_->renew(std::move(password));
    // The call runs the event loop. A question that has closed meanwhile has nothing to say.
    if (!self || confirm_ != Confirm::Sent)
        return;
    confirm_ = Confirm::None;
    confirmId_ = LoginModel::renewalId(outcome);
    emit changed();
}

// The password was accepted here or on another card, whose answer also closes this question. An
// attempt at the link belongs to the session before, so its address goes at once and the state is
// read again. A command that is out stays and is judged as always; the read after it comes then.
void TwitchSetupModel::renewed() {
    const bool passed = confirm_ == Confirm::Sent;
    confirm_ = passed ? Confirm::Passed : Confirm::None;
    if (passed)
        messages_.clear();
    if (confirming())
        form_.reset();
    if (pending_ && sending_) {
        if (state_)
            state_->addressed = false;
        return emit changed();
    }
    cancel();
    dropFacts();
    next_ = now_();
    update();
}

void TwitchSetupModel::save(QString id, QString secret) {
    const bool wanted = open() && ready();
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
    send(TwitchRequest::Application, std::move(body));
}

void TwitchSetupModel::start() {
    if (ready() && linkable())
        send(TwitchRequest::Start, twitch_setup::startCommand(state_->revision, false));
}

void TwitchSetupModel::replaceAccount() {
    if (ready() && asking())
        send(TwitchRequest::Start, twitch_setup::startCommand(state_->revision, true));
}

void TwitchSetupModel::finish(QString address) {
    const bool wanted = pasting() && ready();
    auto body = wanted ? twitch_setup::finishCommand(state_->revision, address) : QByteArray();
    address.fill(QChar::Null); // As in save().
    if (!wanted)
        return;
    if (body.isEmpty()) {
        messages_ = {"twitch.invalid_address"};
        emit changed();
        return;
    }
    send(TwitchRequest::Complete, std::move(body));
}

// Whether it opened stands on the card for as long as the address does.
void TwitchSetupModel::openAttempt() {
    if (!attemptUsable())
        return;
    browserFailed_ = !browser_ || !browser_->open(QUrl(address_));
    emit changed();
}

QString TwitchSetupModel::attemptAddress() const {
    return attemptUsable() ? QString(address_.constData(), address_.size()) : QString();
}

// Every editor is bound to the present revision here, see checkForm(). Takes the body and wipes it.
void TwitchSetupModel::send(TwitchRequest kind, QByteArray body) {
    cancel(); // The command overtakes a read that is out.
    command_ = Command{kind, state_->revision};
    form_.reset();
    wipeAddress(); // The command can use the attempt up.
    busy_ = true;
    messages_.clear();
    request(kind, body);
    body.fill('\0');
}

void TwitchSetupModel::request(TwitchRequest kind, const QByteArray &body) {
    pending_ = true;
    const bool command = sending_ = kind != TwitchRequest::Read;
    const auto operation = operation_;
    const QPointer self(this);
    emit changed();
    if (!self || operation != operation_)
        return;
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    transport_->requestTwitch(kind, authorization, body,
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
    if (reply->status == 401 && login_->denied(session_))
        return;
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
        ++command_->revision;
        command_->phase = Command::Phase::Accepted;
        return;
    }
    // Only the application needs a recent sign-in.
    const bool entry = command_->kind == TwitchRequest::Application;
    const QString refused = entry ? "elements.refused" : "twitch.link_refused";
    if (reply.status == 403) {
        messages_ = {refused};
        if (entry &&
            http_json::hasExactlyOne(reply, "x-subathon-reauthenticate", "1", Qt::CaseSensitive)) {
            login_->requirePassword();
            confirm_ = Confirm::Wanted;
        } else {
            dropFacts();
            status_ = "elements.denied";
        }
    } else if (reply.status == 409) {
        messages_ = {entry ? "twitch.conflict" : "twitch.link_conflict"};
    } else if (http_json::requestRefused(reply)) {
        messages_ = {refused};
    } else {
        return;
    }
    command_.reset();
}

void TwitchSetupModel::acceptRead(HttpReply &reply) {
    const bool failed = browserFailed_;
    dropFacts();
    state_ = twitch_setup::state(reply, address_);
    reply.body.fill('\0'); // It can hold the address of an attempt; no listener may meet it.
    browserFailed_ = failed && !address_.isEmpty();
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
    if (confirm_ == Confirm::Wanted && state_->enterable()) {
        confirm_ = Confirm::None;
        confirmId_.clear();
        open(Editor::Password);
    } else if (confirm_ == Confirm::Passed && ready()) {
        begin();
    }
}

// The console can change the application without a new revision, so every pinned part counts. Only
// the question for the password is not bound to a state, as long as that allows an entry or a
// command still runs in it.
void TwitchSetupModel::checkForm() {
    if (confirming() || confirm_ == Confirm::Passed) {
        if (!state_->enterable() && !state_->running)
            close();
        return;
    }
    if (!form_ ||
        (!state_->running && state_->revision == form_->revision &&
         state_->application == form_->application && state_->callback == form_->callback &&
         (!pasting() || state_->addressed) && (!asking() || state_->link == form_->link)))
        return;
    if (asking())
        return form_.reset(); // What it asked about has settled itself.
    // An own entry that was sent at the revision of the application form can be what moved it.
    // Every other form that closes here says so, beside what an unconfirmed command says for
    // itself.
    const bool own = open() && command_ && command_->kind == TwitchRequest::Application &&
                     command_->phase == Command::Phase::Unconfirmed &&
                     command_->revision == form_->revision && state_->revision != form_->revision;
    form_.reset();
    messages_ = own ? QStringList() : QStringList{"twitch.conflict"};
}

void TwitchSetupModel::checkCommand() {
    if (!command_ || command_->phase != Command::Phase::Accepted)
        return;
    const auto kind = command_->kind;
    if (state_->revision != command_->revision ||
        state_->command != (kind == TwitchRequest::Application ? u"application"
                            : kind == TwitchRequest::Start     ? u"start"
                                                               : u"complete")) {
        command_->phase = Command::Phase::Superseded;
    } else if (!state_->running) {
        messages_ = kind == TwitchRequest::Application ? resultIds(state_->refusal)
                                                       : linkResultIds(state_->refusal);
        checked_ = state_->revision;
        command_.reset();
        if (kind == TwitchRequest::Complete && state_->refusal == u"account_changed" && linkable())
            open(Editor::Question);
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
    const bool entry = command_ && command_->kind == TwitchRequest::Application;
    const QString moved = entry ? "twitch.open" : "twitch.link_open";
    if (command_ && command_->phase == Command::Phase::Unconfirmed)
        ids << (!known()                                 ? "elements.unread"
                : state_->revision != command_->revision ? moved
                : entry                                  ? "twitch.unsure"
                                                         : "twitch.link_unsure");
    else if (command_ && command_->phase == Command::Phase::Superseded && known())
        ids << moved;
    ids += messages_;
    ids.removeAll(stateId());
    ids.removeAll(attemptId());
    return ids;
}

bool TwitchSetupModel::replaces() const {
    return open() ? form_->application == u"ready" : known() && state_->application == u"ready";
}

QString TwitchSetupModel::attemptId() const {
    const auto attempt = callback().isEmpty() ? QString("none") : state_->attempt;
    return attempt == u"none"                            ? QString()
           : attempt == u"waiting" && !state_->addressed ? QStringLiteral("twitch.other")
                                                         : "twitch." + attempt;
}

} // namespace subathon::desktop
