// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/time_setup_model.hpp"
#include "http_json.hpp"

#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>
#include <limits>

namespace subathon::desktop {
using namespace std::chrono_literals;

namespace {
// A canonical decimal string from 0 to the largest signed 64-bit number.
std::optional<qint64> number(const QJsonValue &value) {
    const auto text = value.toString();
    bool ok = false;
    const auto result = text.toLongLong(&ok);
    if (!ok || result < 0 || QString::number(result) != text)
        return std::nullopt;
    return result;
}

QString padded(qint64 value, int digits) {
    return QString::number(value).rightJustified(digits, u'0');
}

// Hours and minutes, and the seconds and milliseconds only where there are some.
QString clockText(qint64 ms, int hourDigits = 1) {
    auto text = padded(ms / 3600000, hourDigits) + ":" + padded(ms / 60000 % 60, 2);
    if (ms % 60000)
        text += ":" + padded(ms / 1000 % 60, 2);
    if (ms % 1000)
        text += "." + padded(ms % 1000, 3);
    return text;
}

// What clockText writes, and a comma for its point. Nothing that is too large.
std::optional<qint64> duration(const QString &text) {
    static const QRegularExpression form(QRegularExpression::anchoredPattern(
        "([0-9]{1,13}):([0-5][0-9])(?::([0-5][0-9])(?:[.,]([0-9]{3}))?)?"));
    const auto match = form.match(text);
    if (!match.hasMatch())
        return std::nullopt;
    const auto part = [&match](int index) { return match.captured(index).toLongLong(); };
    const auto rest = part(2) * 60000 + part(3) * 1000 + part(4);
    if (part(1) > (std::numeric_limits<qint64>::max() - rest) / 3600000)
        return std::nullopt;
    return part(1) * 3600000 + rest;
}

// The member that an input stands for. As long as it holds what was shown for `read`, that is
// `read` itself. Undefined if it is no duration.
QJsonValue member(const QString &text, const QJsonValue &read) {
    if (text == (read.isNull() ? QString() : clockText(*number(read))))
        return read;
    const auto ms = duration(text);
    return ms ? QJsonValue(QString::number(*ms)) : QJsonValue(QJsonValue::Undefined);
}
QJsonValue maximumMember(const QString &text, const QJsonValue &read) {
    return text.isEmpty() ? QJsonValue() : member(text, read);
}

// The server says itself that it is unavailable.
bool isUnavailable(const HttpReply &reply) {
    return reply.status == 503 &&
           http_json::hasExactlyOne(reply, "content-type", "application/json",
                                    Qt::CaseInsensitive) &&
           http_json::failureCode(reply) == u"unavailable";
}

// What a refusal of a save says, or empty if the answer leaves open what became of it. The real
// port passes a 403 on without its body.
QString refusalOf(const HttpReply &reply) {
    if (reply.status == 403)
        return "time.forbidden";
    const auto code =
        http_json::hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive)
            ? http_json::failureCode(reply).value_or(QString())
            : QString();
    switch (reply.status) {
    case 400:
        if (code == u"invalid_encoding" || code == u"invalid_json")
            return "time.encoding";
        return code == u"invalid_primitive" ? "time.invalid" : "";
    case 404:
    case 405:
    case 406:
    case 415:
        return code == u"invalid_primitive" ? "time.unsupported" : "";
    case 409:
        return code == u"conflict" ? "time.conflict" : "";
    case 413:
    case 431:
        return code == u"resource_limit" ? "time.large" : "";
    }
    return {};
}

// "UTC+1", "UTC-3:30", "UTC+0:53:28".
QString offsetText(int seconds) {
    auto text = clockText(std::abs(seconds) * 1000LL);
    if (text.endsWith(":00")) // whole hours
        text.chop(3);
    return (seconds < 0 ? "UTC-" : "UTC+") + text;
}
} // namespace

TimeSetupModel::TimeSetupModel(Clock &wake, std::function<Time()> now,
                               std::function<QTimeZone()> zone)
    : wake_(wake), now_(std::move(now)), zone_(std::move(zone)) {}

TimeSetupModel::~TimeSetupModel() { cancel(); }

void TimeSetupModel::setLanguageModel(LanguageModel &language) {
    const auto refresh = [this, &language] {
        locale_ = QLocale(language.language());
        emit changed();
    };
    connect(&language, &LanguageModel::languageChanged, this, refresh);
    refresh();
}

void TimeSetupModel::bind(ConnectionModel &connection, LoginModel &login,
                          TimeSetupTransport &transport) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    // Login forwards each connection change, including renegotiation.
    connect(login_, &LoginModel::changed, this, &TimeSetupModel::sessionChanged);
    sessionChanged();
}

void TimeSetupModel::forget(const QString &status) {
    facts_.clear();
    status_ = status;
}

void TimeSetupModel::clearDraft() {
    base_ = {};
    unsure_.clear();
    for (auto *text : {&initial_, &maximum_, &moved_, &refusal_, &errorField_, &errorId_, &saved_})
        text->clear();
}

void TimeSetupModel::cancel() {
    ++generation_;
    wake_.cancel();
    if (saving()) // nobody waits for its answer any more
        unsure_ = std::exchange(sent_, {});
    if (std::exchange(pending_, false))
        transport_->cancelTime();
}

void TimeSetupModel::detach() {
    if (!login_)
        return;
    disconnect(login_, nullptr, this, nullptr);
    cancel();
    login_ = nullptr;
    connection_ = nullptr;
    transport_ = nullptr;
    connected_ = false;
    const bool offered = std::exchange(offered_, false);
    forget({});
    clearDraft();
    const QPointer self(this);
    if (offered)
        emit offeredChanged();
    if (self)
        emit changed();
}

bool TimeSetupModel::available() const {
    return login_ && login_->state() == LoginModel::State::SignedIn &&
           connection_->hasCapability("api.setup-time.v1");
}

bool TimeSetupModel::present() const {
    return !facts_.isEmpty() && now_() < expires_ && available();
}

void TimeSetupModel::sessionChanged() {
    const QPointer self(this);
    if (available()) {
        if (std::exchange(connected_, true))
            return;
        if (!std::exchange(offered_, true))
            emit offeredChanged();
        if (self)
            enter();
        return;
    }
    if (!offered_)
        return;
    // Without the server no setting is known any more, not even a young one. The draft stays as
    // long as the same session can come back.
    cancel();
    connected_ = false;
    const auto state = connection_->state();
    offered_ = login_->state() == LoginModel::State::SignedIn &&
               (state == ConnectionState::Reconnecting || state == ConnectionState::Offline);
    forget(offered_ ? "time.unavailable" : "");
    if (!offered_) {
        clearDraft();
        emit offeredChanged();
    }
    if (self)
        emit changed();
}

void TimeSetupModel::enter() {
    if (!connected_ || saving()) // the read after a save comes by itself
        return;
    cancel();
    forget("time.loading");
    nextPoll_ = now_();
    update();
}

void TimeSetupModel::update() {
    const auto now = now_();
    if (!facts_.isEmpty() && now >= expires_)
        forget("time.unavailable");
    const bool dispatch = !pending_ && now >= nextPoll_;
    if (dispatch) {
        ++generation_;
        pending_ = true;
        nextPoll_ = now + 1s;
    }

    // While a request is out only the end of the facts still needs a wake.
    std::optional<Time> due;
    if (!pending_)
        due = nextPoll_;
    if (!facts_.isEmpty())
        due = std::min(due.value_or(expires_), expires_);
    wake_.cancel();
    const auto generation = generation_;
    QPointer self(this);
    if (due)
        wake_.singleShot(*due - now, [self, generation] {
            if (self && self->generation_ == generation)
                self->update();
        });
    emit changed();
    if (dispatch && self && generation == generation_)
        request();
}

// Sends the save that is due, otherwise a read.
void TimeSetupModel::request() {
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    auto completion = [self = QPointer(this), generation = generation_](TransportResult result) {
        if (self && self->generation_ == generation && self->pending_)
            self->complete(result);
    };
    if (saving())
        transport_->saveTime(authorization, sent_, std::move(completion));
    else
        transport_->readTime(authorization, std::move(completion));
}

void TimeSetupModel::complete(const TransportResult &result) {
    pending_ = false;
    const auto sent = std::exchange(sent_, {});
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply || reply->status == 0) {
        if (!sent.isEmpty())
            unsure_ = sent;
        return connection_->transportLost();
    }
    if (reply->status == 401 && login_->denied(session_))
        return;
    const auto received = now_();
    if (!sent.isEmpty()) {
        settle(sent, *reply);
        // Only a read tells what the settings are now. Until then an answer to the present session
        // can say that the server is unavailable.
        forget(session_ == login_->session() && isUnavailable(*reply) ? "time.unavailable"
                                                                      : "time.loading");
        nextPoll_ = received;
        return update();
    }
    if (session_ != login_->session()) { // tells nothing about the present session
        nextPoll_ = received;
        return update();
    }
    if (received >= nextPoll_)
        nextPoll_ = received + 1s;
    facts_.clear();
    status_ = decode(*reply);
    expires_ = received + 3001ms;
    update();
}

// Takes what the answer proves about the save. After a renewal it proves nothing: it is about the
// earlier session.
void TimeSetupModel::settle(const QByteArray &sent, const HttpReply &reply) {
    const auto revision = number(base_["revision"]).value_or(0);
    const bool present = session_ == login_->session();
    if (present && http_json::nextRevision(reply, revision)) {
        clearDraft();
        saved_ = QString::number(revision + 1);
        return;
    }
    if (present)
        refusal_ = refusalOf(reply);
    if (refusal_.isEmpty())
        unsure_ = sent;
}

// Takes the settings of a reply over as a whole, or says why there are none.
QString TimeSetupModel::decode(const HttpReply &reply) {
    if (reply.status == 403)
        return "time.denied";
    if (isUnavailable(reply))
        return "time.unavailable";

    const auto body = http_json::successObject(
        reply, {"initial_main_ms", "maximum_main_ms", "hard_end_utc_ms", "end_mode",
                "grace_duration_ms", "grace_reuse", "revision", "editable"});
    const auto initial = number(body["initial_main_ms"]), maximum = number(body["maximum_main_ms"]),
               end = number(body["hard_end_utc_ms"]), grace = number(body["grace_duration_ms"]);
    const auto mode = body["end_mode"].toString(), reuse = body["grace_reuse"].toString();
    if (!initial || *initial == 0 || !grace || !number(body["revision"]) ||
        (maximum ? *maximum < *initial : !body["maximum_main_ms"].isNull()) ||
        (!end && !body["hard_end_utc_ms"].isNull()) || !body["editable"].isBool() ||
        (mode != u"immediate" && mode != u"grace") || (reuse != u"fresh" && reuse != u"shared"))
        return "time.protocol";

    QVariantMap facts{
        {"initial", clockText(*initial)},   {"maximum", maximum ? clockText(*maximum) : QString()},
        {"graceApplies", mode == u"grace"}, {"grace", clockText(*grace)},
        {"shared", reuse == u"shared"},     {"editable", body["editable"].toBool()}};
    if (end && !addEnd(facts, *end))
        return "time.unavailable";
    facts_ = facts;
    wire_ = body;
    if (saved_ != body["revision"].toString())
        saved_.clear();
    if (editing() && body != base_) {
        moved_ = body["editable"].toBool() ? "time.changed" : "time.locked";
        // The read says more than the conflict did, and nothing can be corrected any more.
        if (refusal_ == u"time.conflict")
            refusal_.clear();
        errorField_.clear();
        errorId_.clear();
    }
    return {};
}

// The hard end on the calendar of the zone, or false if that is not known.
bool TimeSetupModel::addEnd(QVariantMap &facts, qint64 utc) {
    const auto at = zone_().offsetData(QDateTime::fromMSecsSinceEpoch(utc, QTimeZone::UTC));
    if (!at.atUtc.isValid())
        return false;
    // The offset goes to the time of day alone, since the whole count can be at its limit.
    constexpr qint64 day = 86400000;
    const qint64 ofDay = utc % day + at.offsetFromUtc * 1000LL + day;
    end_ = QDate(1970, 1, 1).addDays(utc / day + ofDay / day - 1);
    facts["date"] =
        padded(end_.year(), 4) + "-" + padded(end_.month(), 2) + "-" + padded(end_.day(), 2);
    facts["time"] = clockText(ofDay % day, 2);
    facts["offset"] = offsetText(at.offsetFromUtc);
    return true;
}

QString TimeSetupModel::statusId() const {
    return !facts_.isEmpty() && now_() >= expires_ ? QStringLiteral("time.unavailable") : status_;
}

QVariantMap TimeSetupModel::display() const {
    auto facts = now_() < expires_ ? facts_ : QVariantMap();
    // "15 March 2027, 20:00 (UTC+1)", in German with a point after the day.
    if (facts.contains("date"))
        facts["moment"] =
            QString("%1%2 %3 %4, %5 (%6)")
                .arg(QString::number(end_.day()), locale_.language() == QLocale::German ? "." : "",
                     locale_.monthName(end_.month()), QString::number(end_.year()),
                     facts["time"].toString(), facts["offset"].toString());
    return facts;
}

bool TimeSetupModel::canEdit() const {
    return !editing() && present() && wire_["editable"].toBool();
}

bool TimeSetupModel::canSave() const {
    return matching() &&
           (member(initial_, base_["initial_main_ms"]) != base_["initial_main_ms"] ||
            maximumMember(maximum_, base_["maximum_main_ms"]) != base_["maximum_main_ms"]);
}

// A lock is said in place of the settings' status, see display().
QStringList TimeSetupModel::messageIds() const {
    QStringList ids{unsure_.isEmpty() ? "" : "time.unsure", refusal_,
                    moved_ == u"time.changed" ? moved_ : "", saved_.isEmpty() ? "" : "time.saved"};
    ids.removeAll("");
    return ids;
}

void TimeSetupModel::edit() {
    if (!canEdit())
        return;
    clearDraft();
    base_ = wire_;
    initial_ = facts_["initial"].toString();
    maximum_ = facts_["maximum"].toString();
    emit changed();
}

// Also taken while no settings are shown, so that nothing typed is lost before the inputs lock.
void TimeSetupModel::change(const QString &initial, const QString &maximum) {
    if (!editing() || saving() || compared() || (initial == initial_ && maximum == maximum_))
        return;
    initial_ = initial;
    maximum_ = maximum;
    for (auto *text : {&refusal_, &errorField_, &errorId_})
        text->clear();
    emit changed();
}

void TimeSetupModel::discard() {
    if (!editing() || saving())
        return;
    clearDraft();
    emit changed();
}

void TimeSetupModel::save() {
    if (!canSave())
        return;
    const auto initial = member(initial_, base_["initial_main_ms"]);
    const auto maximum = maximumMember(maximum_, base_["maximum_main_ms"]);
    const auto least = number(initial), most = number(maximum);
    const auto refuse = [this](const char *field, const char *why) {
        errorField_ = field;
        errorId_ = why;
        emit changed();
    };
    if (!least || *least == 0)
        return refuse("timeInitial", "time.duration");
    if (!most && !maximum.isNull())
        return refuse("timeMaximum", "time.duration");
    if (most && *most < *least)
        return refuse("timeMaximum", "time.minimum");

    // All that was not edited goes back exactly as it was read.
    auto body = base_;
    body.remove("editable");
    body["expected_revision"] = body.take("revision");
    body["initial_main_ms"] = initial;
    body["maximum_main_ms"] = maximum;
    // The same save after an unconfirmed one is sent as it was, with its ID.
    auto last = QJsonDocument::fromJson(unsure_).object();
    last.remove("operation_id");
    const bool again = last == body;
    if (!again)
        body["operation_id"] = QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex());
    cancel(); // It overtakes a read that is out.
    sent_ = again ? unsure_ : QJsonDocument(body).toJson(QJsonDocument::Compact);
    pending_ = true;
    for (auto *text : {&refusal_, &errorField_, &errorId_})
        text->clear();
    forget("time.saving");
    const auto generation = generation_;
    const QPointer self(this);
    emit changed();
    if (self && generation == generation_)
        request();
}

} // namespace subathon::desktop
