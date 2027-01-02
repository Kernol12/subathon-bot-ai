// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rates_model.hpp"
#include "guided_setup_json.hpp"
#include "http_json.hpp"
#include "support_lines.hpp"

#include <QJsonArray>

namespace subathon::desktop {
namespace {
const QString kUnavailable = "time.unavailable", kUnknown = "provider.unknown";

QString dayOf(const QDate &day, const QLocale &locale) {
    return QString("%1%2 %3 %4")
        .arg(QString::number(day.day()), locale.language() == QLocale::German ? "." : "",
             locale.monthName(day.month()), QString::number(day.year()));
}

// A moment on the calendar of the owner. inWords takes none before 1970.
QString momentOf(qint64 utc, const QTimeZone &zone, const QLocale &locale) {
    const auto at = utc < 0 ? localTime(utc, zone) : std::nullopt;
    const auto words =
        at ? QString("%1, %2 (%3)").arg(dayOf(at->date, locale), at->clock, at->offset)
           : inWords(QString::number(utc), zone, locale);
    return words.isEmpty() ? QString::number(utc) + " ms" : words;
}

// The catalog ID of a warning, a wait or a reason.
QString wordFor(const QString &id) {
    static const QHash<QString, QString> words{{"unknown", kUnknown},
                                               {"clear", "rates.clear"},
                                               {"due", "rates.old"},
                                               {"no_fetch", "rates.never"},
                                               {"busy", "rates.busy"},
                                               {"clock_unknown", "rates.clock"},
                                               {"denied", "rates.denied"},
                                               {"retry", "rates.retry"},
                                               {"provider_wait", "rates.delay"},
                                               {"unreadable_wait", "rates.unreadable"},
                                               {"endless_wait", "rates.endless"},
                                               {"unresolved_date", "rates.unresolved"},
                                               {"transient", "rates.temporary"},
                                               {"invalid_reply", "rates.invalid"},
                                               {"stale_binding", "rates.changed"}};
    return words.value(id);
}

// The lines of a chosen source, or none if that is not as the contract says.
QVariantList linesOf(const QJsonObject &state, const QTimeZone &zone, const QLocale &locale) {
    static const QStringList order{"retry", "provider_wait", "unreadable_wait", "endless_wait",
                                   "unresolved_date"};
    bool right =
        http_json::hasExactMembers(
            state, {"source", "interval_ms", "fetch_threshold_ms", "publication_threshold_ms",
                    "newest", "press", "next_slot_utc_ms", "permitted_utc_ms", "history",
                    "success_utc_ms", "fetch_age_ms", "fetch_warning", "result", "last_failure",
                    "basis", "requests", "uncertain", "waits"}) &&
        state["source"] == "frankfurter_ecb" && state["waits"].isArray();
    // Each of these reads one value, and a wrong one makes the whole state wrong.
    const auto check = [&right](const auto &value, bool fits = true) {
        right = right && value && fits;
        return value.value_or(0);
    };
    const auto wordOf = [&right](const QJsonValue &value, const char *allowed) {
        right = right && matches(value.toString(), allowed);
        return wordFor(value.toString());
    };
    const auto moment = [&](const QString &caption, const QJsonValue &utc) {
        return utc.isNull() ? line(caption, kUnknown)
                            : line(caption, {}, momentOf(check(signedNumber(utc)), zone, locale));
    };
    const auto duration = [&](const QJsonValue &value, qint64 least = 0) {
        const auto ms = signedNumber(value);
        return guided::duration(check(ms, ms >= least), locale);
    };
    const auto checkAttempt = [&](const QJsonValue &value) {
        check(number(value), value.toString() != u"0");
    };

    const bool never = state["history"] == "never_succeeded";
    wordOf(state["history"], "unknown|never_succeeded|succeeded");
    const auto last = moment("rates.last", state["success_utc_ms"]);
    const auto warning = wordOf(state["fetch_warning"], "unknown|no_fetch|clear|due");
    const auto age = state["fetch_age_ms"];
    QVariantList lines{line("review.fetched", "rates.ecb"), never ? line({}, "rates.never") : last,
                       line("rates.age", never && warning == u"rates.never" ? kUnknown : warning,
                            age.isNull() ? QString() : duration(age))};
    if (!state["newest"].isNull()) {
        checkAttempt(state["newest"]);
        lines << line({}, "rates.fetching");
    }
    if (const auto press = state["press"]; !press.isNull())
        lines << line("rates.queued",
                      wordOf(press, "busy|retry|provider_wait|clock_unknown|denied"));
    qsizetype before = -1;
    for (const auto &wait : state["waits"].toArray()) {
        const auto at = order.indexOf(wait.toString());
        right = right && at > before; // each once and in order
        before = at;
        lines << line({}, wordFor(wait.toString()));
    }
    if (const auto failure = state["last_failure"]; !failure.isNull()) {
        right = right && http_json::hasExactMembers(failure.toObject(), {"attempt", "utc_ms"});
        checkAttempt(failure["attempt"]);
        lines << moment("rates.failed", failure["utc_ms"]);
    }
    if (const auto result = state["result"]; !result.isNull())
        lines << line({}, wordOf(result, "provider_wait|transient|invalid_reply|stale_binding"));
    lines << moment("rates.slot", state["next_slot_utc_ms"])
          << moment("rates.earliest", state["permitted_utc_ms"]);

    const auto basis = state["basis"].toArray();
    right = right && state["basis"].isArray() && basis.size() <= 16;
    for (const auto &each : basis) {
        const auto rate = each.toObject();
        const auto text = rate["rate_date"].toString();
        const auto date = QDate::fromString(text, Qt::ISODate);
        right = right &&
                http_json::hasExactMembers(rate, {"rate_date", "date_warning", "fetched_utc_ms"}) &&
                (rate["rate_date"].isNull() ||
                 (matches(text, "[0-9]{4}-[0-9]{2}-[0-9]{2}") && date.isValid()));
        lines << line("review.rate_day", wordOf(rate["date_warning"], "unknown|clear|due"),
                      date.isValid() ? dayOf(date, locale) : QString())
              << moment("rates.fetched", rate["fetched_utc_ms"]);
    }

    const auto requests = number(state["requests"]), uncertain = number(state["uncertain"]);
    lines << line("rates.interval", {}, duration(state["interval_ms"], 1))
          << line("rates.fetch_limit", {}, duration(state["fetch_threshold_ms"]))
          << line("rates.date_limit", {}, duration(state["publication_threshold_ms"]))
          << line("rates.usage", {}, locale.toString(check(requests)))
          << line("rates.uncertain", {}, locale.toString(check(uncertain, uncertain <= requests)))
          << line({}, "rates.about");
    return right ? lines : QVariantList();
}

// What the server says it did with the command of this ID, or nothing if that is not about it or
// not as the contract says. The moment from which it may fetch is the line after these.
struct Receipt {
    QVariantList lines;
    std::optional<qint64> eligible;
};
Receipt receiptOf(const HttpReply &reply, const QString &id) {
    const auto receipt = http_json::successObject(
        reply, {"operation_id", "outcome", "cause", "attempt", "eligible_utc_ms", "replayed"});
    const auto outcome = receipt["outcome"].toString(), cause = receipt["cause"].toString();
    const auto attempt = receipt["attempt"], eligible = receipt["eligible_utc_ms"];
    const auto utc = signedNumber(eligible);
    const bool waits = outcome == u"held" || outcome == u"pending";
    if (reply.body.size() > 65536 || receipt["operation_id"] != id ||
        !receipt["replayed"].isBool() ||
        !matches(outcome, "accepted|unchanged|joined|held|pending") ||
        (waits ? !matches(cause, "busy|retry|provider_wait|clock_unknown|denied")
               : !receipt["cause"].isNull() || !eligible.isNull()) ||
        !(eligible.isNull() || utc) ||
        (attempt.isNull() ? outcome == u"joined" : number(attempt).value_or(0) == 0))
        return {};
    QVariantList lines{line({}, "rates." + outcome)};
    if (waits)
        lines << line({}, wordFor(cause));
    return {lines, utc};
}

// Why the server refused the request itself, or nothing if it did not.
QString refusalOf(const HttpReply &reply) {
    const bool unserved = QList{404, 405, 406, 415}.contains(reply.status) &&
                          guided::failure(reply, reply.status, "invalid_primitive");
    if (!unserved && !http_json::requestRefused(reply))
        return {};
    return failureOf(reply) == u"resource_limit" ? "review.capacity" : "time.invalid";
}
} // namespace

void RatesModel::bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    links_ = std::make_unique<QObject>();
    // Login forwards each connection change, including renegotiation.
    connect(login_, &LoginModel::changed, links_.get(), [this] { sessionChanged(); });
    sessionChanged();
}

void RatesModel::detach() {
    links_.reset();
    login_ = nullptr;
    sessionChanged();
}

void RatesModel::setLanguageModel(LanguageModel &language) {
    disconnect(languageConnection_);
    const auto refresh = [this, &language] {
        format_ = language.formatLocale();
        if (source_)
            rows_ = linesOf(source_->state, source_->zone, format_.value_or(source_->usual));
        emit linesChanged();
    };
    languageConnection_ = connect(&language, &LanguageModel::formatChanged, this, refresh);
    refresh();
}

QVariantList RatesModel::report() const {
    auto lines = report_;
    if (eligible_)
        lines << line(
            "rates.earliest", {},
            momentOf(eligible_->utc, eligible_->zone, format_.value_or(eligible_->usual)));
    return lines;
}

// Replaces the whole report, also its moment.
void RatesModel::tell(const QVariantList &report) {
    report_ = report;
    eligible_.reset();
}

// Ends a request too. The generation goes first, since a port may answer while it cancels.
void RatesModel::clear() {
    ++generation_;
    status_.clear();
    revision_.clear();
    rows_.clear();
    source_.reset();
    if (std::exchange(sending_, {}) && kept_)
        tell({line({}, "rates.lost")});
    if (std::exchange(waiting_, false))
        transport_->cancelRates();
}

void RatesModel::sessionChanged() {
    const bool signedIn = login_ && login_->state() == LoginModel::State::SignedIn;
    const bool connected = signedIn && connection_->hasCapability("api.rates.v1");
    const quint64 session = signedIn ? login_->session() : 0;
    const bool renewed = std::exchange(session_, session) != session;
    // Without the server the page stays as long as the same session can come back.
    const bool offered =
        connected || (offered_ && signedIn &&
                      QList{ConnectionState::Reconnecting, ConnectionState::Offline}.contains(
                          connection_->state()));
    const bool back = connected && !connected_ && !renewed;
    if (std::exchange(connected_, connected) == connected && offered == offered_ && !renewed)
        return;
    clear();
    if (renewed) {
        kept_.reset();
        tell();
    }
    if (open_ && offered)
        status_ = kUnavailable;
    const QPointer self(this);
    const auto generation = generation_;
    if (std::exchange(offered_, offered) != offered)
        emit offeredChanged(); // which can open or leave the page
    if (!self || generation != generation_)
        return;
    // Only once, because the read itself can be what ends the connection.
    if (open_ && back && !std::exchange(returned_, true))
        return request();
    emit changed();
}

void RatesModel::enter() {
    if (std::exchange(open_, true))
        return;
    returned_ = false;
    if (connected_)
        return request();
    status_ = kUnavailable;
    emit changed();
}

void RatesModel::leave() {
    if (!std::exchange(open_, false))
        return;
    clear();
    if (!kept_)
        tell();
    emit changed();
}

void RatesModel::check() {
    if (!canCheck())
        return;
    returned_ = false;
    if (!kept_ && !revision_.isEmpty()) // The outcome was already shown beside a good read.
        tell();
    request();
}

void RatesModel::choose() { send(true); }

void RatesModel::refresh() {
    if (revision_ != u"0")
        send(false);
}

void RatesModel::send(bool choice) {
    if (!canChoose())
        return;
    const auto id = newOperation();
    QJsonObject body{{"operation_id", id}, {"expected_revision", revision_}};
    if (choice)
        body["source"] = "frankfurter_ecb";
    sending_ = {choice, id, QJsonDocument(body).toJson(QJsonDocument::Compact)};
    tell();
    request();
}

// Only a good read after the loss allows it, whatever that says.
QString RatesModel::retryId() const {
    return !kept_ || !canCheck() || revision_.isEmpty() ? ""
           : kept_->choice                              ? "rates.choose"
                                                        : "rates.refresh";
}

void RatesModel::retry() {
    if (retryId().isEmpty())
        return;
    sending_ = kept_;
    sending_->repeated = true;
    request();
}

// Sends the command, or else reads.
void RatesModel::request() {
    ++generation_;
    rows_.clear();
    source_.reset();
    status_ = "overlay.running";
    waiting_ = true;
    const QPointer self(this);
    const auto generation = generation_, session = session_;
    emit changed();
    if (!self || generation != generation_)
        return;
    if (sending_)
        kept_ = sending_;
    const auto port = !sending_          ? &ReviewTransport::readRates
                      : sending_->choice ? &ReviewTransport::chooseRates
                                         : &ReviewTransport::refreshRates;
    const auto bytes = sending_ ? sending_->bytes : QByteArray("{}");
    (transport_->*port)(
        login_->authorizationValue(), bytes, [self, generation, session](TransportResult result) {
            if (self && self->generation_ == generation && self->login_->session() == session)
                self->complete(result);
        });
}

void RatesModel::complete(const TransportResult &result) {
    waiting_ = false;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply)
        return connection_->transportLost(); // sessionChanged() follows
    returned_ = false;
    if (reply->status == 401 && login_->denied(session_))
        return;
    const auto sent = std::exchange(sending_, {});
    if (sent && reply->status != 403)
        return completeCommand(*reply);
    revision_.clear();
    if (reply->status == 403) {
        status_ = "elements.denied";
        tell();
        if (sent && !sent->repeated)
            kept_.reset(); // A first denial ends it.
    } else {
        status_ = refusalOf(*reply);
        if (status_.isEmpty())
            status_ = take(*reply);
    }
    emit changed();
}

// Only a clear answer ends a command, and after an earlier attempt a refusal is none.
void RatesModel::completeCommand(const HttpReply &reply) {
    const bool conflict = guided::failure(reply, 409, "conflict");
    const auto refusal = conflict ? QString("twitch.link_conflict") : refusalOf(reply);
    const auto receipt = receiptOf(reply, kept_->id);
    tell(receipt.lines);
    if (receipt.eligible)
        eligible_ = Moment{*receipt.eligible, zone_(), QLocale()};
    const bool settled = conflict || !report_.isEmpty();
    if (!refusal.isEmpty())
        tell({line({}, refusal)});
    else if (guided::failure(reply, 503, "outcome_unknown"))
        tell({line({}, "rates.unknown")});
    if (conflict)
        revision_.clear();
    if (settled || (!refusal.isEmpty() && !kept_->repeated))
        kept_.reset();
    else
        report_ << line({}, "rates.lost");
    request();
}

// Shows the state of a reply. Otherwise says why not and shows nothing of it.
QString RatesModel::take(const HttpReply &reply) {
    const auto body = http_json::successObject(reply, {"available", "revision", "state"});
    const auto revision = number(body["revision"]);
    const auto state = body["state"];
    if (reply.body.size() > 65536 || !revision || (revision == 0u) != state.isNull() ||
        body["available"] != QJsonArray{"frankfurter_ecb"})
        return kUnavailable;
    const Source source{state.toObject(), zone_(), QLocale()};
    rows_ = state.isNull() ? QVariantList{line({}, "rates.empty"), line({}, "rates.about")}
                           : linesOf(source.state, source.zone, format_.value_or(source.usual));
    if (rows_.isEmpty())
        return kUnavailable;
    if (!state.isNull())
        source_ = source;
    revision_ = body["revision"].toString();
    if (kept_ && report_.isEmpty()) // after a denial
        tell({line({}, "rates.lost")});
    return {};
}

} // namespace subathon::desktop
