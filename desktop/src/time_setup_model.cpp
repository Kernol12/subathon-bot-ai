// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/time_setup_model.hpp"
#include "http_json.hpp"

#include <QPointer>

#include <algorithm>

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

void TimeSetupModel::cancel() {
    ++generation_;
    wake_.cancel();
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
    offered_ = connected_ = false;
    forget({});
    emit changed();
}

void TimeSetupModel::sessionChanged() {
    const bool signedIn = login_->state() == LoginModel::State::SignedIn;
    if (signedIn && connection_->hasCapability("api.setup-time.v1")) {
        if (connected_)
            return;
        offered_ = connected_ = true;
        return enter();
    }
    if (!offered_)
        return;
    // Without the server no setting is known any more, not even a young one.
    cancel();
    connected_ = false;
    const auto state = connection_->state();
    offered_ =
        signedIn && (state == ConnectionState::Reconnecting || state == ConnectionState::Offline);
    forget(offered_ ? "time.unavailable" : "");
    emit changed();
}

void TimeSetupModel::enter() {
    if (!connected_)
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
    if (!dispatch || !self || generation != generation_)
        return;
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    transport_->readTime(authorization, [self, generation](TransportResult result) {
        if (self && self->generation_ == generation && self->pending_)
            self->complete(result);
    });
}

void TimeSetupModel::complete(const TransportResult &result) {
    pending_ = false;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply || reply->status == 0)
        return connection_->transportLost();
    if (reply->status == 401 && login_->denied(session_))
        return;
    const auto received = now_();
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

// Takes the settings of a reply over as a whole, or says why there are none.
QString TimeSetupModel::decode(const HttpReply &reply) {
    if (reply.status == 403)
        return "time.denied";
    if (reply.status == 503 &&
        http_json::hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive) &&
        http_json::failureCode(reply) == u"unavailable")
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

} // namespace subathon::desktop
