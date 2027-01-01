// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rates_model.hpp"
#include "guided_setup_json.hpp"
#include "http_json.hpp"
#include "support_lines.hpp"

#include <QJsonArray>

namespace subathon::desktop {
namespace {
const QString kUnavailable = "time.unavailable", kUnknown = "provider.unknown";

QString dayOf(const QDate &day) {
    const QLocale locale;
    return QString("%1%2 %3 %4")
        .arg(QString::number(day.day()), locale.language() == QLocale::German ? "." : "",
             locale.monthName(day.month()), QString::number(day.year()));
}

// A moment on the calendar of the owner. inWords takes none before 1970.
QString momentOf(qint64 utc, const QTimeZone &zone) {
    const auto at = utc < 0 ? localTime(utc, zone) : std::nullopt;
    const auto words = at ? QString("%1, %2 (%3)").arg(dayOf(at->date), at->clock, at->offset)
                          : inWords(QString::number(utc), zone, QLocale());
    return words.isEmpty() ? QString::number(utc) + " ms" : words;
}

// The lines of a chosen source, or none if that is not as the contract says.
QVariantList linesOf(const QJsonObject &state, const QTimeZone &zone) {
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
        return words.value(value.toString());
    };
    const auto moment = [&](const QString &caption, const QJsonValue &utc) {
        return utc.isNull() ? line(caption, kUnknown)
                            : line(caption, {}, momentOf(check(signedNumber(utc)), zone));
    };
    const QLocale locale;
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
        lines << line({}, words.value(wait.toString()));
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
                      date.isValid() ? dayOf(date) : QString())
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

// Ends a read too. The generation goes first, since a port may answer while it cancels.
void RatesModel::clear() {
    ++generation_;
    status_.clear();
    rows_.clear();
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
    emit changed();
}

void RatesModel::check() {
    if (!canCheck())
        return;
    returned_ = false;
    request();
}

void RatesModel::request() {
    clear();
    status_ = "overlay.running";
    waiting_ = true;
    const QPointer self(this);
    const auto generation = generation_, session = session_;
    emit changed();
    if (!self || generation != generation_)
        return;
    transport_->readRates(
        login_->authorizationValue(), "{}", [self, generation, session](TransportResult result) {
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
    const bool unserved = QList{404, 405, 406, 415}.contains(reply->status) &&
                          guided::failure(*reply, reply->status, "invalid_primitive");
    if (reply->status == 403)
        status_ = "elements.denied";
    else if (unserved || http_json::requestRefused(*reply))
        status_ = failureOf(*reply) == u"resource_limit" ? "review.capacity" : "time.invalid";
    else
        status_ = take(*reply);
    emit changed();
}

// Shows the state of a reply. Otherwise says why not and shows nothing of it.
QString RatesModel::take(const HttpReply &reply) {
    const auto body = http_json::successObject(reply, {"available", "revision", "state"});
    const auto revision = number(body["revision"]);
    const auto state = body["state"];
    if (reply.body.size() > 65536 || !revision || (revision == 0u) != state.isNull() ||
        body["available"] != QJsonArray{"frankfurter_ecb"})
        return kUnavailable;
    rows_ = state.isNull() ? QVariantList{line({}, "rates.empty"), line({}, "rates.about")}
                           : linesOf(state.toObject(), zone_());
    return rows_.isEmpty() ? kUnavailable : QString();
}

} // namespace subathon::desktop
