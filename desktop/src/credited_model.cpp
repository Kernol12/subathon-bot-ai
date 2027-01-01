// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/credited_model.hpp"
#include "http_json.hpp"
#include "support_lines.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <limits>

namespace subathon::desktop {
namespace {
const QString kUnavailable = "credit.unavailable";

// A balance as a decimal number with its currency, or empty if it is not as the contract says.
QString balanceOf(const QJsonValue &balance, const QString &currency) {
    const auto money = balance.toObject();
    const bool right = money == QJsonObject{{"numerator", "0"}, {"denominator", "1"}} ||
                       (isFraction(money, 1023) && money["denominator"].toString().size() <= 512);
    return right ? decimalOf(money) + ' ' + currency : QString();
}

// What is left of a tip after its refunds or why that is not known, or none if that is not as the
// contract says. What is not shown here is not checked.
QVariantList linesOfRefunds(const QJsonObject &tip) {
    const auto history = tip["history"].toString(), currency = tip["currency"].toString();
    if (history == u"reversed")
        return {line({}, "credit.reversed")};
    if (history == u"unavailable")
        return {line("provider.history", "provider.unknown")};
    const auto refunds = tip["refunds"].toObject();
    const auto position = number(refunds["position"]);
    const auto paid = balanceOf(refunds["accepted_money"], currency),
               left = balanceOf(refunds["remaining_money"], currency);
    if (!position || *position > std::numeric_limits<qint64>::max() || paid.isEmpty() ||
        left.isEmpty() ||
        !http_json::hasExactMembers(refunds, {"position", "accepted_money", "remaining_money",
                                              "time", "units", "timer", "timer_open", "refusal",
                                              "status", "outcome", "stop", "carry", "offer"}))
        return {};
    auto text = line({}, "credit.balance").toMap();
    text["values"] =
        QVariantMap{{"number", QLocale().toString(*position)}, {"paid", paid}, {"left", left}};
    return {text};
}

// What only a tip has, around the lines of what was credited, or none as above.
QVariantList linesOfTip(const QJsonObject &tip, const QVariantList &effects) {
    // At most 256 digits and an exponent within 256. The shared lines check the rest.
    static const char shortForm[] =
        "(?:[0-9]\\.?){1,256}(?:[eE][+-]?0*(?:25[0-6]|2[0-4][0-9]|1?[0-9]{1,2}))?";
    QStringList members{"amount",           "currency", "settlement_reason", "comparison_currency",
                        "comparison_money", "history"};
    if (tip["history"] == "shown")
        members << "refunds";
    const auto paid = tip["settlement_reason"].toString(),
               currency = tip["comparison_currency"].toString();
    const auto value = tip["comparison_money"].toObject();
    const bool reported = paid == u"refund_coverage_unverified";
    const auto last = linesOfRefunds(tip);
    if (last.isEmpty() || !http_json::hasExactMembers(tip, members) ||
        !matches(tip["amount"].toString(), shortForm) || !matches(currency, "[A-Z]{3}") ||
        !isFraction(value, 2979) || (!reported && paid != u"unclassified"))
        return {};
    return QVariantList{reported ? line({}, "review.reported")
                                 : line("rules.payment_evidence", "provider.unknown"),
                        line("rules.comparison", {}, decimalOf(value) + ' ' + currency)} +
           effects + last;
}

// The time and the points that were credited, or none as above. Only the time that the cap took can
// be beyond 64 bits and is then a plain number.
QVariantList linesOfEffects(QJsonObject actual, bool timed) {
    for (const char *time : {"main_added_ms", "debt_repaid_ms", "cap_loss_ms"})
        if (timed ? actual[time].toString().startsWith('-') : actual[time] != "0")
            return {};
    const auto lost = actual["cap_loss_ms"].toString();
    bool fits = false;
    lost.toLongLong(&fits);
    const bool beyond = !fits && matches(lost, "[1-9][0-9]*");
    if (beyond)
        actual["cap_loss_ms"] = "0";
    auto lines = linesOfTotals(actual);
    if (lines.isEmpty() || actual.size() != 4)
        return {};
    if (beyond)
        lines[2] = line("guided.limited", {}, lost + " ms");
    return timed ? lines : QVariantList{line({}, "credit.untimed"), lines[3]};
}

// The lines of one credit, or none as above.
QVariantList linesOf(const QJsonObject &row, const QTimeZone &zone) {
    const auto amount = row["amount"];
    const bool isTip = row["kind"] == "tip";
    QStringList members{"contribution_id", "receipt_id",     "kind",  "amount",
                        "arrival_utc_ms",  "supporter_name", "timed", "actual"};
    if (isTip)
        members << "tip";
    auto lines = linesOfSupport(row, zone);
    auto effects = linesOfEffects(row["actual"].toObject(), row["timed"].toBool());
    if (isTip && !effects.isEmpty())
        effects = linesOfTip(row["tip"].toObject(), effects);
    if (lines.isEmpty() || effects.isEmpty() || !http_json::hasExactMembers(row, members) ||
        !row["timed"].isBool() || amount == "0")
        return {};
    if (amount.isString()) // a count, beside which the shared lines do not name the money
        lines.insert(2, line("rules.tip_amount", "provider.unknown"));
    return lines + effects;
}
} // namespace

void CreditedModel::bind(ConnectionModel &connection, LoginModel &login,
                         ReviewTransport &transport) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    links_ = std::make_unique<QObject>();
    // Login forwards each connection change, including renegotiation.
    connect(login_, &LoginModel::changed, links_.get(), [this] { sessionChanged(); });
    sessionChanged();
}

void CreditedModel::detach() {
    links_.reset();
    login_ = nullptr;
    sessionChanged();
}

// The generation goes first, since a port may answer while it cancels.
void CreditedModel::clear() {
    ++generation_;
    status_.clear();
    next_.clear();
    rows_.clear();
    if (std::exchange(waiting_, false))
        transport_->cancelCredited();
}

void CreditedModel::sessionChanged() {
    const bool signedIn = login_ && login_->state() == LoginModel::State::SignedIn;
    const bool connected = signedIn && connection_->hasCapability("api.credited-support.v1");
    const quint64 session = signedIn ? login_->session() : 0;
    const bool renewed = std::exchange(session_, session) != session;
    // Without the server the page stays as long as the same session can come back.
    const bool offered =
        connected || (offered_ && signedIn &&
                      QList{ConnectionState::Reconnecting, ConnectionState::Offline}.contains(
                          connection_->state()));
    if (std::exchange(connected_, connected) == connected && offered == offered_ && !renewed)
        return;
    // A refusal stays one. Of a page that is lost only its mark is kept.
    const bool refused = status_ == u"elements.denied" || status_ == u"time.invalid";
    const auto status = refused && !renewed ? status_ : kUnavailable;
    clear();
    if (renewed)
        mark_.clear();
    if (open_ && offered)
        status_ = status;
    const QPointer self(this);
    const auto generation = generation_;
    if (std::exchange(offered_, offered) != offered)
        emit offeredChanged(); // which can open or leave the page
    if (self && generation == generation_)
        emit changed();
}

void CreditedModel::enter() {
    if (std::exchange(open_, true))
        return;
    if (connected_)
        return request();
    mark_.clear();
    status_ = kUnavailable;
    emit changed();
}

void CreditedModel::leave() {
    if (!std::exchange(open_, false))
        return;
    clear();
    emit changed();
}

void CreditedModel::refresh() {
    if (canRefresh())
        request();
}

void CreditedModel::next() {
    if (canNext())
        request(next_);
}

void CreditedModel::retry() {
    if (canRetry())
        request(mark_);
}

void CreditedModel::request(QString after) { // a copy, because clear() forgets next_
    clear();
    mark_ = after;
    waiting_ = true;
    status_ = "overlay.running";
    const QPointer self(this);
    const auto generation = generation_, session = session_;
    emit changed();
    if (!self || generation != generation_)
        return;
    const QJsonObject body{
        {"after_receipt_id", after.isEmpty() ? QJsonValue() : QJsonValue(after)}};
    transport_->readCredited(
        login_->authorizationValue(), QJsonDocument(body).toJson(QJsonDocument::Compact),
        [self, generation, session](TransportResult result) {
            if (self && self->generation_ == generation && self->login_->session() == session)
                self->complete(result);
        });
}

void CreditedModel::complete(const TransportResult &result) {
    waiting_ = false;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply)
        return connection_->transportLost(); // sessionChanged() follows
    if (reply->status == 401 && login_->denied(session_))
        return;
    status_ = reply->status == 403                ? QString("elements.denied")
              : http_json::requestRefused(*reply) ? QString("time.invalid")
                                                  : take(*reply);
    emit changed();
}

// Shows the page of a reply. Otherwise says why not and shows nothing of it.
QString CreditedModel::take(const HttpReply &reply) {
    const auto page = http_json::successObject(reply, {"items", "next_after_receipt_id"});
    const auto items = page["items"].toArray();
    if (!page["items"].isArray() || items.size() > 16 || reply.body.size() > 65536)
        return kUnavailable;
    auto last = number(mark_).value_or(0);
    QVariantList rows;
    for (const auto &item : items) {
        const auto row = item.toObject();
        const auto receipt = number(row["receipt_id"]).value_or(0);
        const auto lines = linesOf(row, zone_());
        if (receipt <= last || lines.isEmpty())
            return kUnavailable;
        last = receipt;
        rows << QVariant(lines);
    }
    const auto next = page["next_after_receipt_id"];
    const bool more = !rows.isEmpty() && last < std::numeric_limits<quint64>::max() &&
                      next.toString() == QString::number(last);
    if (!more && !next.isNull())
        return kUnavailable;
    if (rows.isEmpty()) // A mark says that there is more.
        return mark_.isEmpty() ? QString("credit.empty") : kUnavailable;
    rows_ = rows;
    next_ = next.toString();
    return {};
}

} // namespace subathon::desktop
