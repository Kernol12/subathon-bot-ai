// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/restore_model.hpp"
#include "guided_setup_json.hpp"
#include "http_json.hpp"
#include "local_moment.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>

namespace subathon::desktop {
namespace {

const QString kCapability = QStringLiteral("api.restore-review.v1");
const QString kDone = QStringLiteral("restore.done"), kChanged = QStringLiteral("restore.changed");

// Empty unless it is a canonical decimal string of a duration.
QString durationOf(const QJsonValue &value, const QLocale &locale) {
    bool ok = false;
    const auto ms = value.toString().toLongLong(&ok);
    const bool valid = ok && ms >= 0 && QString::number(ms) == value.toString();
    return valid ? guided::duration(ms, locale) : QString();
}

// The facts of a review as the page shows them. Empty if any of them is damaged or cannot be shown.
QVariantMap factsOf(const QJsonObject &review, const QTimeZone &zone, const QLocale &locale) {
    const auto restored = inWords(review["restored_utc_ms"], zone, locale);
    if (restored.isEmpty())
        return {};
    if (review["timer"].isNull())
        return {{"restored", restored}};
    const auto timer = review["timer"].toObject();
    const auto end = timer["hard_end_utc_ms"], reached = timer["hard_end_reached"];
    QVariantMap facts{{"restored", restored},
                      {"lifecycle", timer["lifecycle"].toString()},
                      {"phase", timer["phase"].toString()},
                      {"main", durationOf(timer["main_ms"], locale)},
                      {"grace", durationOf(timer["grace_ms"], locale)},
                      {"waiting", timer["awaiting_confirmation"].toBool()},
                      {"saved", inWords(timer["saved_utc_ms"], zone, locale)},
                      {"end", inWords(end, zone, locale)},
                      {"reached", reached.toBool()}};
    // The saved reasons have to be some of these in this order.
    QStringList reasons{"manual",          "schedule",
                        "stream_offline",  "designated_client_disconnected",
                        "recovery_review", "stream_status_unknown"};
    const auto saved = timer["pause_reasons"];
    reasons.removeIf([&](const QString &name) { return !saved.toArray().contains(name); });
    if (!http_json::hasExactMembers(
            timer, {"lifecycle", "phase", "main_ms", "grace_ms", "awaiting_confirmation",
                    "pause_reasons", "saved_utc_ms", "hard_end_utc_ms", "hard_end_reached"}) ||
        !QStringList{"active", "finished"}.contains(facts["lifecycle"]) ||
        !QStringList{"main", "grace"}.contains(facts["phase"]) || facts["main"] == "" ||
        facts["grace"] == "" || facts["saved"] == "" || !reached.isBool() ||
        !timer["awaiting_confirmation"].isBool() || saved != QJsonArray::fromStringList(reasons) ||
        (end.isNull() ? reached.toBool() : facts["end"] == ""))
        return {};
    reasons.replaceInStrings(QRegularExpression("^"), "timer.reason.");
    facts["reasons"] = reasons;
    return facts;
}

// Whether the server rejected the request itself.
bool isRefused(const HttpReply &reply) {
    return http_json::requestRefused(reply) ||
           (QList{405, 406, 415}.contains(reply.status) &&
            guided::failure(reply, reply.status, "invalid_primitive"));
}
} // namespace

void RestoreModel::bind(ConnectionModel &connection, LoginModel &login, RestoreTransport &port) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &port;
    links_ = std::make_unique<QObject>();
    // Login forwards each connection change, including renegotiation.
    connect(login_, &LoginModel::changed, links_.get(), [this] { sessionChanged(); });
    sessionChanged();
}

void RestoreModel::detach() {
    links_.reset();
    login_ = nullptr;
    sessionChanged();
}

void RestoreModel::setLanguageModel(LanguageModel &language) {
    disconnect(languageConnection_);
    const auto refresh = [this, &language] {
        format_ = language.formatLocale();
        if (source_)
            facts_ = factsOf(source_->review, source_->zone, format_.value_or(source_->usual));
        emit changed();
    };
    languageConnection_ = connect(&language, &LanguageModel::formatChanged, this, refresh);
    refresh();
}

// Not while the session is being ended, also when the signal about that has yet to come.
bool RestoreModel::live() const {
    return connected_ && connection_->hasCapability(kCapability) &&
           login_->state() == LoginModel::State::SignedIn && login_->session() == session_ &&
           login_->signOutId() != u"overlay.running";
}

// Without a clear end of the session the question stays closed too.
bool RestoreModel::canAsk() const {
    return !revision_.isEmpty() && !asking_ && live() && login_->signOutId().isEmpty();
}

// The generation goes first, since a port may answer while it cancels.
void RestoreModel::clear() {
    ++generation_;
    status_.clear();
    facts_.clear();
    source_.reset();
    revision_.clear();
    asking_ = false;
    if (std::exchange(sent_, Sent::None) != Sent::None)
        transport_->cancelRestore();
}

// After a loss the review is read again by itself, but only once in a row.
void RestoreModel::drop(bool wrote) {
    clear();
    if (wrote || notice_ == kChanged)
        notice_ = wrote ? "timer.command.unconfirmed" : "";
    due_ = !std::exchange(returned_, true);
    if (!due_)
        status_ = "restore.unreadable";
}

void RestoreModel::sessionChanged() {
    const bool signedIn = login_ && login_->state() == LoginModel::State::SignedIn;
    const quint64 session = signedIn ? login_->session() : 0;
    const bool renewed = std::exchange(session_, session) != session;
    const bool connected = signedIn && connection_->hasCapability(kCapability);
    // Without the server the review stays as long as the same session can come back.
    const bool offered = connected || (offered_ && signedIn && !renewed &&
                                       connection_->state() != ConnectionState::Connected &&
                                       connection_->state() != ConnectionState::Incompatible);
    const bool lost = std::exchange(connected_, connected) && !connected;
    if (!std::exchange(offered_, offered) && !offered)
        return;
    if (renewed || !offered) {
        clear();
        notice_.clear();
        open_ = due_ = returned_ = false;
    } else if (lost && (sent_ != Sent::None || !facts_.isEmpty())) {
        drop(sent_ == Sent::Continue);
    }
    if (offered && !login_->signOutId().isEmpty())
        asking_ = false;
    if (due_ && live())
        return send();
    emit changed();
}

void RestoreModel::enter() {
    if (open_ || !live())
        return;
    open_ = true;
    send();
}

void RestoreModel::ask() {
    if (!canAsk())
        return;
    asking_ = true;
    emit changed();
}

void RestoreModel::dismiss() {
    if (std::exchange(asking_, false))
        emit changed();
}

void RestoreModel::confirm() {
    if (!std::exchange(asking_, false) || !canAsk())
        return;
    notice_.clear();
    const QJsonObject body{{"expected_revision", revision_}};
    send(QJsonDocument(body).toJson(QJsonDocument::Compact));
}

void RestoreModel::check() {
    if (!canCheck())
        return;
    const bool done = status_ == kDone;
    returned_ = done; // After a Continue nothing is left to read.
    drop(false);
    if (done)
        status_ = kDone;
    connection_->transportLost();
}

// Sends a Continue, or a read if there is no body. Until its answer nothing else is shown.
void RestoreModel::send(const QByteArray &body) {
    clear();
    due_ = false;
    sent_ = body.isEmpty() ? Sent::Read : Sent::Continue;
    status_ = "overlay.running";
    const QPointer self(this);
    const auto generation = generation_;
    emit changed();
    if (!self || generation != generation_)
        return;
    if (!live()) { // The session is being ended since.
        drop(false);
        return emit changed();
    }
    const auto completion = [self, generation](const TransportResult &result) {
        if (self && self->generation_ == generation && self->sent_ != Sent::None)
            self->complete(result);
    };
    const auto authorization = login_->authorizationValue();
    body.isEmpty() ? transport_->readRestore(authorization, completion)
                   : transport_->continueRestore(authorization, body, completion);
}

void RestoreModel::complete(const TransportResult &result) {
    const bool wrote = std::exchange(sent_, Sent::None) == Sent::Continue;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (reply && reply->status == 401) {
        login_->denied(session_); // which ends the review too
        return;
    }
    if (!reply || !take(*reply, wrote)) {
        drop(wrote);
        return connection_->transportLost();
    }
    returned_ = false;
    if (due_)
        return sessionChanged(); // which reads
    const QPointer self(this);
    const auto generation = generation_;
    emit changed();
    if (self && generation == generation_ && status_ == kDone)
        connection_->transportLost(); // The server starts again.
}

// Takes over what the answer says, or returns false if it leaves open what became of the request.
bool RestoreModel::take(const HttpReply &reply, bool wrote) {
    status_.clear();
    if (reply.status == 403 || isRefused(reply)) {
        status_ = reply.status == 403 ? "elements.denied" : "time.invalid";
        return true;
    }
    if (wrote) {
        if (reply.status == 200 && reply.body.size() > 65536)
            return false;
        if (guided::failure(reply, 409, "conflict")) {
            notice_ = kChanged;
            due_ = true;
        } else if (http_json::successObject(reply, {"state"})["state"] == "continued") {
            status_ = kDone;
        }
        return due_ || status_ == kDone;
    }
    if (reply.status == 503)
        return false;
    const auto review =
        http_json::successObject(reply, {"state", "restored_utc_ms", "revision", "timer"});
    const auto state = review["state"].toString(), revision = review["revision"].toString();
    static const QRegularExpression hex(QRegularExpression::anchoredPattern("[0-9a-f]{64}"));
    const Source source{review, zone_(), QLocale()};
    const auto facts = factsOf(review, source.zone, format_.value_or(source.usual));
    if (reply.body.size() > 65536 || (state != u"waiting" && state != u"continued") ||
        !hex.match(revision).hasMatch() || facts.isEmpty()) {
        status_ = "restore.unreadable";
        return true;
    }
    // The conflict still has to be told beside what was read after it.
    if (notice_ != kChanged || state != u"waiting")
        notice_.clear();
    if (state != u"waiting") {
        status_ = kDone;
        return true;
    }
    facts_ = facts;
    source_ = source;
    revision_ = revision;
    return true;
}

} // namespace subathon::desktop
