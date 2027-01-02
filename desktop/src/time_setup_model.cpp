// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/time_setup_model.hpp"
#include "http_json.hpp"
#include "local_moment.hpp"

#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>
#include <limits>

namespace subathon::desktop {
using namespace std::chrono_literals;

namespace {
constexpr qint64 kDay = 86400000;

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

std::optional<LocalTime> localTime(qint64 utc, const QTimeZone &zone) {
    const auto at = zone.offsetData(QDateTime::fromMSecsSinceEpoch(utc, QTimeZone::UTC));
    if (!at.atUtc.isValid())
        return std::nullopt;
    // The offset goes to the time of day alone, since the whole count can be at its limit. Two days
    // keep that above zero, because before 1970 it is negative itself and so can the offset be.
    const qint64 ofDay = utc % kDay + at.offsetFromUtc * 1000LL + 2 * kDay;
    return LocalTime{QDate(1970, 1, 1).addDays(utc / kDay + ofDay / kDay - 2),
                     clockText(ofDay % kDay, 2), offsetText(at.offsetFromUtc)};
}

QString inWords(const QJsonValue &utc, const QTimeZone &zone, const QLocale &locale) {
    const auto ms = number(utc);
    const auto at = ms ? localTime(*ms, zone) : std::nullopt;
    if (!at)
        return {};
    return QString("%1%2 %3 %4, %5 (%6)")
        .arg(QString::number(at->date.day()), locale.language() == QLocale::German ? "." : "",
             locale.monthName(at->date.month()), QString::number(at->date.year()), at->clock,
             at->offset);
}

EndEntry endEntry(const QString &date, const QString &clock, const QTimeZone &zone) {
    if (date.isEmpty() && clock.isEmpty())
        return {QJsonValue()};
    const auto wrong = [](const char *field, const char *why) {
        return EndEntry{QJsonValue(QJsonValue::Undefined), field, why};
    };
    static const QRegularExpression form(
        QRegularExpression::anchoredPattern("([0-9]{4})-([0-9]{2})-([0-9]{2})"));
    const auto match = form.match(date);
    const QDate day(match.captured(1).toInt(), match.captured(2).toInt(),
                    match.captured(3).toInt());
    if (!day.isValid() || day.year() < 1970)
        return wrong("timeDate", "time.date");
    // A duration of less than a day with two digits for the hours.
    const auto ofDay = clock.indexOf(u':') == 2 ? duration(clock) : std::nullopt;
    if (!ofDay || *ofDay >= kDay)
        return wrong("timeClock", "time.date");
    // With the offset from before a clock change a time that comes twice is the first one, and one
    // that is skipped moves forward by the gap.
    const QDateTime at(day, QTime::fromMSecsSinceStartOfDay(int(*ofDay)), zone,
                       QDateTime::TransitionResolution::RelativeToBefore);
    if (!at.isValid() || !localTime(at.toMSecsSinceEpoch(), zone))
        return wrong("timeClock", "time.zone_error");
    if (at.toMSecsSinceEpoch() < 0)
        return wrong("timeClock", "time.date");
    return {QString::number(at.toMSecsSinceEpoch())};
}

TimeSetupModel::TimeSetupModel(Clock &wake, std::function<Time()> now,
                               std::function<QTimeZone()> zone)
    : wake_(wake), now_(std::move(now)), askZone_(std::move(zone)) {}

TimeSetupModel::~TimeSetupModel() { cancel(); }

void TimeSetupModel::setLanguageModel(LanguageModel &language) {
    const auto refresh = [this, &language] {
        const auto &format = language.formatLocale();
        locale_ = format.value_or(QLocale(language.language()));
        sign_ = format ? format->decimalPoint() : ".";
        emit changed();
    };
    connect(&language, &LanguageModel::displayChanged, this, refresh);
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
    draftZone_ = {};
    endEdited_ = graceApplies_ = shared_ = false;
    for (auto *text : {&initial_, &maximum_, &date_, &clock_, &period_, &moved_, &refusal_,
                       &errorField_, &errorId_, &saved_})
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
    const auto revision = number(base_.value("revision")).value_or(0);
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
    const auto zone = askZone_();
    if (end) {
        const auto at = localTime(*end, zone);
        if (!at)
            return "time.unavailable";
        facts["date"] = padded(at->date.year(), 4) + "-" + padded(at->date.month(), 2) + "-" +
                        padded(at->date.day(), 2);
        facts["time"] = at->clock;
    }
    facts_ = facts;
    zone_ = zone;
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

QString TimeSetupModel::statusId() const {
    return !facts_.isEmpty() && now_() >= expires_ ? QStringLiteral("time.unavailable") : status_;
}

QVariantMap TimeSetupModel::display() const {
    auto facts = now_() < expires_ ? facts_ : QVariantMap();
    if (facts.contains("date"))
        facts["moment"] = inWords(wire_["hard_end_utc_ms"], zone_, locale_);
    for (auto key : {"initial", "maximum", "grace"})
        if (facts.contains(key))
            facts[key] = facts[key].toString().replace('.', sign_);
    return facts;
}

QVariantMap TimeSetupModel::entries() const {
    if (!editing())
        return {};
    return {{"date", date_},
            {"time", clock_},
            {"moment", inWords(candidate().value("hard_end_utc_ms"), draftZone_, locale_)},
            {"graceApplies", graceApplies_},
            {"grace", period_},
            {"shared", shared_}};
}

// Whatever was not edited stays exactly as it was read.
QJsonObject TimeSetupModel::candidate() const {
    auto body = base_;
    body.insert("initial_main_ms", member(initial_, base_["initial_main_ms"]));
    body.insert("maximum_main_ms", maximumMember(maximum_, base_["maximum_main_ms"]));
    if (endEdited_)
        body.insert("hard_end_utc_ms", endEntry(date_, clock_, draftZone_).utc);
    body.insert("end_mode", graceApplies_ ? "grace" : "immediate");
    body.insert("grace_duration_ms", member(period_, base_["grace_duration_ms"]));
    body.insert("grace_reuse", shared_ ? "shared" : "fresh");
    return body;
}

bool TimeSetupModel::canEdit() const {
    return !editing() && present() && wire_["editable"].toBool();
}

bool TimeSetupModel::canSave() const { return matching() && candidate() != base_; }

// A lock is said in place of the settings' status, see display().
QStringList TimeSetupModel::messageIds() const {
    QStringList ids{unsure_.isEmpty() ? "" : "time.unsure", refusal_,
                    moved_ == u"time.changed" ? moved_ : "",
                    editing() && zone_ != draftZone_ ? "time.zone_changed" : "",
                    saved_.isEmpty() ? "" : "time.saved"};
    ids.removeAll("");
    return ids;
}

void TimeSetupModel::edit() {
    if (!canEdit())
        return;
    clearDraft();
    base_ = wire_;
    const auto facts = facts_; // constant, as in save()
    initial_ = facts["initial"].toString();
    maximum_ = facts["maximum"].toString();
    draftZone_ = zone_;
    date_ = facts["date"].toString();
    clock_ = facts["time"].toString();
    graceApplies_ = facts["graceApplies"].toBool();
    period_ = facts["grace"].toString();
    shared_ = facts["shared"].toBool();
    emit changed();
}

// Also taken while no settings are shown, so that nothing typed is lost before the inputs lock.
void TimeSetupModel::change(const QString &initial, const QString &maximum) {
    if (!changeable() || (initial == initial_ && maximum == maximum_))
        return;
    initial_ = initial;
    maximum_ = maximum;
    corrected();
}

// The same two texts typed anew are an entry too. They mean the first of two equal hours, whichever
// the server's value stands in.
void TimeSetupModel::changeEnd(const QString &date, const QString &clock) {
    if (!changeable() || (endEdited_ && date == date_ && clock == clock_))
        return;
    endEdited_ = true;
    date_ = date;
    clock_ = clock;
    corrected();
}

void TimeSetupModel::changeZero(bool graceApplies, const QString &period, bool shared) {
    if (!changeable() || (graceApplies == graceApplies_ && period == period_ && shared == shared_))
        return;
    graceApplies_ = graceApplies;
    period_ = period;
    shared_ = shared;
    corrected();
}

void TimeSetupModel::corrected() {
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
    // Constant, since reading a missing member of a changeable object adds it as null, and a null
    // maximum means that there is none.
    const auto entered = candidate();
    const auto least = number(entered["initial_main_ms"]),
               most = number(entered["maximum_main_ms"]);
    const auto refuse = [this](const char *field, const char *why) {
        errorField_ = field;
        errorId_ = why;
        emit changed();
    };
    if (!least || *least == 0)
        return refuse("timeInitial", "time.duration");
    if (!entered.contains("maximum_main_ms"))
        return refuse("timeMaximum", "time.duration");
    if (most && *most < *least)
        return refuse("timeMaximum", "time.minimum");
    if (!entered.contains("hard_end_utc_ms")) {
        const auto end = endEntry(date_, clock_, draftZone_);
        return refuse(end.field, end.why);
    }
    if (!entered.contains("grace_duration_ms"))
        return refuse("timePeriod", "time.grace_error");

    auto body = entered;
    body.remove("editable");
    body["expected_revision"] = body.take("revision");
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
