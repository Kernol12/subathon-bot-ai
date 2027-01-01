// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/credited_model.hpp"
#include "guided_setup_json.hpp"
#include "http_json.hpp"
#include "milestone_progress_json.hpp"
#include "subathon/desktop/language_model.hpp"
#include "support_lines.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <limits>

namespace subathon::desktop {
namespace {
const QString kUnavailable = "credit.unavailable";
// At most 256 digits and an exponent within 256. The shared lines check the rest.
const char kShortForm[] =
    "(?:[0-9]\\.?){1,256}(?:[eE][+-]?0*(?:25[0-6]|2[0-4][0-9]|1?[0-9]{1,2}))?";

bool isShort(const QString &amount) { return isAmount(amount) && matches(amount, kShortForm); }

// A typed amount as the contract spells it, or empty if it is not a positive number with this
// decimal sign.
QString spelledAmount(QString typed, const QString &sign) {
    const bool foreign = typed.contains(sign == u"," ? '.' : ',');
    typed.replace(sign, ".");
    return !foreign && isShort(typed) ? typed : QString();
}

// A line whose word names these values.
QVariant filled(const QString &word, const QVariantMap &values) {
    auto text = line({}, word).toMap();
    text["values"] = values;
    return text;
}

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
    return {filled("credit.balance",
                   {{"number", QLocale().toString(*position)}, {"paid", paid}, {"left", left}})};
}

// What only a tip has, around the lines of what was credited, or none as above.
QVariantList linesOfTip(const QJsonObject &tip, const QVariantList &effects) {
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
        !matches(tip["amount"].toString(), kShortForm) || !matches(currency, "[A-Z]{3}") ||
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

std::optional<qint64> magnitude(const QJsonValue &value) {
    const auto result = signedNumber(value);
    return result && *result >= 0 ? result : std::nullopt;
}

// The amount of a refund for a person: 378e-2 is 3.78. Without an exponent it stays as it came.
QString amountOf(const QString &amount) {
    const auto exponent = amount.indexOf('e', 0, Qt::CaseInsensitive);
    if (exponent < 0)
        return amount;
    const auto parts = amount.first(exponent).split('.');
    const auto shift = amount.sliced(exponent + 1).toInt() - parts.value(1).size();
    const auto zeros = [](qsizetype count) { return QString(std::max<qsizetype>(count, 0), '0'); };
    return decimalOf(
        {{"numerator", parts.join("") + zeros(shift)}, {"denominator", '1' + zeros(-shift)}});
}

// What a refund did to the timer or would do, and the time debt after it, or none as above.
QVariantList linesOfTimer(const QString &caption, const QJsonObject &result,
                          const QString &applied = "rules.applied") {
    const QHash<QString, QString> words{
        {"applied", applied}, {"held", "refund.held"}, {"finished", "timer.command.finished"}};
    static const std::pair<const char *, const char *> legs[]{{"main_removed_ms", "removed"},
                                                              {"restored_ms", "restored"},
                                                              {"deficit_debt_ms", "added"},
                                                              {"unapplied_main_ms", "left"},
                                                              {"unapplied_restoration_ms", "kept"}};
    const auto word = words.value(result["disposition"].toString());
    const auto debt = magnitude(result["time_debt_ms"]);
    const auto timer = result["timer"].toObject();
    QVariantMap parts;
    for (const auto &[member, name] : legs)
        if (const auto ms = magnitude(timer[member]))
            parts[name] = guided::duration(*ms, QLocale());
    if (word.isEmpty() || !debt || parts.size() != 5 || timer.size() != 5)
        return {};
    return {line(caption, word), filled("refund.effects", parts),
            filled("timer.debt.amount", {{"duration", guided::duration(*debt, QLocale())}})};
}

// Who recorded a refund, why and with which choice, or none as above.
QVariantList linesOfOrigin(const QJsonObject &entry) {
    const auto actor = entry["actor"], reason = entry["reason"], policy = entry["policy"];
    if (entry["source"] == "unknown" && actor.isNull() && reason.isNull() && policy.isNull())
        return {line({}, "refund.unknown")};
    const bool you = actor == "you", stop = policy == "stop_at_zero";
    const auto bytes = reason.toString().toUtf8().size();
    if (entry["source"] != "owner_report" || !(you || actor == "another_owner") || bytes < 1 ||
        bytes > 256 || !(stop || policy == "carry_time_debt"))
        return {};
    return {line(you ? "refund.you" : "refund.other", {}, reason.toString()),
            line("refund.policy", stop ? "timer.correction.stop" : "timer.correction.carry")};
}

// What a refund was to take, which for the units is what it took, or what a preview is to take, or
// none as above.
QVariantList linesOfAsked(const QJsonObject &asked, bool timed, bool previewed = false) {
    const QLocale locale;
    const auto time = asked["time"].toObject();
    const auto main = magnitude(time["main_ms"]), restore = magnitude(time["restoration_ms"]);
    const auto units = asked["units"].toArray();
    if (!http_json::hasExactMembers(asked, {"time", "units"}) || !asked["units"].isArray() ||
        units.size() > 1024 ||
        (timed ? !main || !restore || time.size() != 2 : !asked["time"].isNull()))
        return {};
    const QString points = previewed ? "refund.preview_points" : "refund.points",
                  count = previewed ? "refund.preview_count" : "refund.count";
    QVariantList lines{
        timed ? filled("refund.asked", {{"main", guided::duration(*main, locale)},
                                        {"restore", guided::duration(*restore, locale)}})
              : line({}, "credit.untimed")};
    qint64 last = 0;
    for (const auto &each : units) {
        const auto unit = each.toObject();
        const auto ordinal = magnitude(unit["request_ordinal"]).value_or(0);
        const auto taken = magnitude(unit["units"]);
        const bool score = unit["kind"] == "score";
        if (!http_json::hasExactMembers(unit, {"request_ordinal", "kind", "units"}) || !taken ||
            ordinal <= last || !(score || unit["kind"] == "whole_count"))
            return {};
        last = ordinal;
        lines << filled(score ? points : count,
                        {{"units", score ? milestone_json::signedPoints(*taken, locale)
                                         : locale.toString(*taken)}});
    }
    return lines;
}

// The lines of one refund of the tip in this row, or none as above. Its receipt is only checked.
QVariantList linesOfRefund(const QJsonObject &entry, const QJsonValue &resolution,
                           const QJsonObject &row, const QTimeZone &zone) {
    const auto amount = entry["amount"].toString(), currency = entry["currency"].toString(),
               recorded = entry["recorded_utc_ms"].toString();
    const auto position = magnitude(entry["position"]);
    const bool timed = row["timed"].toBool(), held = entry["disposition"] == "held";
    auto origin = linesOfOrigin(entry);
    const auto asked = linesOfAsked(entry["asked"].toObject(), timed);
    const auto later = resolution.toObject();
    auto effects = linesOfTimer({}, entry);
    if (!http_json::hasExactMembers(entry, {"contribution_id", "receipt_id", "amount", "currency",
                                            "position", "refund_receipt_id", "recorded_utc_ms",
                                            "source", "actor", "reason", "policy", "asked",
                                            "disposition", "timer", "time_debt_ms"}) ||
        entry["contribution_id"] != row["contribution_id"] ||
        entry["receipt_id"] != row["receipt_id"] || currency != row["tip"]["currency"].toString() ||
        !isShort(amount) || position.value_or(0) < 1 ||
        number(entry["refund_receipt_id"]).value_or(0) == 0 ||
        !signedNumber(entry["recorded_utc_ms"]) || !magnitude(entry["time_debt_ms"]) ||
        origin.isEmpty() || asked.isEmpty() || effects.isEmpty() == timed ||
        (!timed && !(entry["disposition"].isNull() && entry["timer"].isNull())))
        return {};
    if (!resolution.isNull()) {
        const auto resolved = linesOfTimer("refund.resolved", later);
        if (!held || later["disposition"] == "held" || resolved.isEmpty() || later.size() != 3)
            return {};
        effects += resolved;
    }
    if (!timed && origin.size() == 2)
        origin.removeLast(); // the choice, which has no effect then
    const auto moment = inWords(entry["recorded_utc_ms"], zone, QLocale());
    return QVariantList{
               filled("refund.entry", {{"number", QLocale().toString(*position)},
                                       {"amount", amountOf(amount) + ' ' + currency},
                                       {"when", moment.isEmpty() ? recorded + " ms" : moment}})} +
           origin + asked + effects;
}

// Whether these parts are all of what a refund was to take, without a sum that could overflow.
bool addUp(const QJsonObject &entry, const char *asked, const QStringList &parts) {
    auto rest = magnitude(entry["asked"]["time"][asked]).value_or(0);
    for (const auto &part : parts)
        rest = rest < 0 ? rest : rest - magnitude(entry["timer"][part]).value_or(0);
    return rest == 0;
}

// What one outcome of a preview would do, or none as above.
QVariantList linesOfOutcome(const QString &caption, const QJsonValue &outcome) {
    const auto result = outcome.toObject();
    return result.size() == 3 ? linesOfTimer(caption, result, "refund.would_apply")
                              : QVariantList{};
}

// The lines of a preview of this amount for the tip in this row, or none as above, and the whole
// preview if that can be recorded.
QVariantList linesOfPreview(const HttpReply &reply, const QJsonObject &row, const QString &amount,
                            QJsonObject &quote) {
    static const QHash<QString, QString> refusals{
        {"exhausted", "refund.exhausted"},         {"wrong_currency", "refund.currency"},
        {"exceeds_remaining", "refund.excess"},    {"original_time_overflow", "review.numeric"},
        {"target_out_of_range", "review.numeric"}, {"score_overflow", "review.numeric"},
        {"resource_limit", "review.capacity"}};
    const auto body = http_json::successObject(
        reply, {"contribution_id", "receipt_id", "amount", "currency", "position", "accepted_money",
                "remaining_money", "asked", "refusal", "status", "outcome", "stop", "carry",
                "expected_revision"});
    const auto currency = row["tip"]["currency"].toString(), status = body["status"].toString();
    const auto position = magnitude(body["position"]);
    const auto paid = balanceOf(body["accepted_money"].toObject(), currency),
               left = balanceOf(body["remaining_money"].toObject(), currency);
    const auto outcome = body["outcome"], stop = body["stop"], carry = body["carry"];
    const bool timed = row["timed"].toBool(), single = stop.isNull() && carry.isNull(),
               none = single && outcome.isNull();
    const bool usable = body["refusal"].isNull() &&
                        (status == u"determined" || (status == u"choice_required" && !single));
    const auto revision = body["expected_revision"];
    if (reply.body.size() > 65536 || body["contribution_id"] != row["contribution_id"] ||
        body["receipt_id"] != row["receipt_id"] || body["amount"] != amount ||
        body["currency"] != currency || !position || paid.isEmpty() || left.isEmpty() ||
        (body["remaining_money"]["numerator"] == "0") != (body["refusal"] == "exhausted") ||
        !(usable ? matches(revision.toString(), "[0-9a-f]{64}") : revision.isNull()))
        return {};
    quote = usable ? body : QJsonObject();
    const QVariantList lines{
        filled("credit.balance",
               {{"number", QLocale().toString(*position)}, {"paid", paid}, {"left", left}}),
        filled("refund.quote", {{"amount", amountOf(amount) + ' ' + currency}})};
    if (!body["refusal"].isNull()) {
        const auto word = refusals.value(body["refusal"].toString());
        const bool refused = status == u"unavailable" && none && body["asked"].isNull();
        return refused && !word.isEmpty() ? lines + QVariantList{line({}, word)} : QVariantList{};
    }
    const auto asked = linesOfAsked(body["asked"].toObject(), timed, true);
    QVariantList effects;
    if (none && status == u"unavailable")
        effects = {line({}, "review.no_preview")};
    else if (none && timed && status == u"debt_overflow")
        effects = {line({}, "review.numeric")};
    else if (none && !timed && status == u"determined")
        return asked.isEmpty() ? asked : lines + asked;
    else if (single && timed && status == u"determined")
        effects = linesOfOutcome({}, outcome);
    else if (outcome.isNull() && timed && status == u"choice_required") {
        for (const auto &[caption, choice] : {std::pair("timer.correction.stop", stop),
                                              std::pair("timer.correction.carry", carry)}) {
            const auto one = choice.isNull() ? QVariantList{line(caption, "review.numeric")}
                             : choice["disposition"] == "applied" ? linesOfOutcome(caption, choice)
                                                                  : QVariantList{};
            if (one.isEmpty())
                return {};
            effects += one;
        }
    }
    return asked.isEmpty() || effects.isEmpty() ? QVariantList{} : lines + asked + effects;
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

void CreditedModel::setLanguageModel(LanguageModel &language) {
    language_ = &language;
    connect(&language, &LanguageModel::languageChanged, this, [this] {
        if (!previewing_)
            return;
        ++generation_; // first, as in endHistory()
        endPreview();
        previewing_ = true;
        if (std::exchange(waiting_, false))
            transport_->cancelCredited();
        emit previewChanged();
    });
}

void CreditedModel::detach() {
    links_.reset();
    login_ = nullptr;
    sessionChanged();
}

void CreditedModel::clear() {
    status_.clear();
    next_.clear();
    rows_.clear();
    tips_.clear();
    endHistory();
}

// Ends every read too. The generation goes first, since a port may answer while it cancels.
void CreditedModel::endHistory() {
    ++generation_;
    chosen_ = -1;
    asked_ = position_ = 0;
    outdated_ = false;
    recording_.reset();
    historyStatus_.clear();
    report_.clear();
    endPreview();
    latest_.reset();
    if (std::exchange(waiting_, false))
        transport_->cancelCredited();
}

void CreditedModel::endPreview() {
    previewing_ = touched_ = explained_ = false;
    amount_.clear();
    spelled_.clear();
    sent_.clear();
    reason_.clear();
    withdraw();
}

void CreditedModel::withdraw() {
    preview_.clear();
    quote_ = {};
    policy_.clear();
}

void CreditedModel::sessionChanged() {
    const bool signedIn = login_ && login_->state() == LoginModel::State::SignedIn;
    const bool connected = signedIn && connection_->hasCapability("api.credited-support.v1");
    const bool refunds = connected && connection_->hasCapability("api.support-refund.v1");
    const quint64 session = signedIn ? login_->session() : 0;
    const bool renewed = std::exchange(session_, session) != session,
               reoffered = std::exchange(refunds_, refunds) != refunds;
    // Without the server the page stays as long as the same session can come back.
    const bool offered =
        connected || (offered_ && signedIn &&
                      QList{ConnectionState::Reconnecting, ConnectionState::Offline}.contains(
                          connection_->state()));
    if (std::exchange(connected_, connected) == connected && offered == offered_ && !renewed &&
        !reoffered)
        return;
    // A refusal stays one. Of a page that is lost only its mark is kept.
    const bool refused = status_ == u"elements.denied" || status_ == u"time.invalid";
    const auto status = refused && !renewed ? status_ : kUnavailable;
    clear();
    if (renewed) {
        mark_.clear();
        kept_.reset();
    }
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
        chosen_ == -1 || (outdated_ && !latest_) ? request() : readRefund(0);
}

void CreditedModel::next() {
    if (canNext())
        request(next_);
}

void CreditedModel::retry() {
    if (canRetry())
        request(mark_);
}

void CreditedModel::history(int row) {
    if (!tips().contains(row))
        return;
    chosen_ = row;
    readRefund(0);
}

void CreditedModel::earlier() {
    if (canEarlier())
        readRefund(position_ - 1);
}

void CreditedModel::close() {
    if (chosen_ == -1)
        return;
    if (outdated_)
        return request();
    endHistory();
    emit changed();
}

// Only the server decides what can be refunded. This hides what cannot be from what was read.
bool CreditedModel::canPreview() const {
    const auto tip = openTip();
    return canRefresh() && latest_ && !kept_ && !previewing_ && tip["history"] != "reversed" &&
           tip["refunds"]["remaining_money"]["numerator"] != "0";
}

// The amount that the list offers for all that is left, or empty if it has none or is older than
// the latest refund.
QString CreditedModel::offer() const {
    const auto refunds = openTip()["refunds"];
    const auto amount = refunds["offer"].toString();
    const bool fresh = latest_ && refunds["position"] == QString::number(*latest_);
    return previewing_ && fresh && isShort(amount) ? amount : QString();
}

void CreditedModel::beginPreview() {
    if (!canPreview())
        return;
    previewing_ = true;
    emit previewChanged();
}

void CreditedModel::setRefundAmount(const QString &amount) {
    if (!previewing_ || waiting_ || amount == amount_)
        return;
    const auto locale = language_ ? QLocale(language_->language()) : QLocale();
    touched_ = true;
    amount_ = amount;
    spelled_ = spelledAmount(amount, locale.decimalPoint());
    withdraw();
    emit previewChanged();
}

// The rule of the server, and not only spaces. Nothing is changed.
bool CreditedModel::hasReason() const {
    return !reason_.trimmed().isEmpty() && reason_.isValidUtf16() && reason_.toUtf8().size() <= 256;
}

void CreditedModel::setRefundReason(const QString &reason) {
    if (!previewing_ || waiting_ || reason == reason_)
        return;
    explained_ = true;
    reason_ = reason;
    emit previewChanged();
}

// None for a tip without time. Otherwise one is to be chosen even if no time is missing now.
QStringList CreditedModel::policies() const {
    QStringList ways;
    if (recordable() && tips_[chosen_]["timed"].toBool())
        for (const auto &[way, name] :
             {std::pair("stop_at_zero", "stop"), std::pair("carry_time_debt", "carry")})
            if (quote_["status"] == "determined" || !quote_[name].isNull())
                ways << way;
    return ways;
}

void CreditedModel::setPolicy(const QString &policy) {
    if (!policies().contains(policy))
        return;
    policy_ = policy;
    emit previewChanged();
}

void CreditedModel::calculateRefund() {
    if (canCalculate())
        ask(spelled_);
}

void CreditedModel::previewFull() {
    const auto amount = offer();
    if (!canRefresh() || amount.isEmpty())
        return;
    touched_ = false; // The reason stays.
    amount_.clear();
    spelled_.clear();
    ask(amount);
}

void CreditedModel::ask(const QString &amount) {
    sent_ = amount;
    withdraw();
    preview_ = {line({}, "overlay.running")};
    const auto tip = tips_[chosen_];
    send(&ReviewTransport::previewRefund, {{"contribution_id", tip["contribution_id"]},
                                           {"receipt_id", tip["receipt_id"]},
                                           {"amount", amount},
                                           {"currency", refundCurrency()}});
}

void CreditedModel::confirmRefund() {
    if (!recordable() || policies().isEmpty() != policy_.isEmpty())
        return;
    Command command{{{"operation_id", newOperation()},
                     {"reason", reason_},
                     {"policy", policy_.isEmpty() ? "stop_at_zero" : policy_}},
                    quote_["asked"],
                    {}};
    for (const char *name :
         {"contribution_id", "receipt_id", "amount", "currency", "position", "expected_revision"})
        command.sent[name] = quote_[name];
    command.bytes = QJsonDocument(command.sent).toJson(QJsonDocument::Compact);
    record(command);
}

void CreditedModel::repeatRefund() {
    if (!repeatLines().isEmpty())
        record({kept_->sent, kept_->asked, kept_->bytes, true});
}

void CreditedModel::record(const Command &command) {
    awaitRefund();
    recording_ = command;
    send(&ReviewTransport::recordRefund, {});
}

int CreditedModel::pendingRow() const {
    if (kept_ && refunds_ && !recording_)
        for (const int row : tips_.keys())
            if (tips_[row]["contribution_id"] == kept_->sent["contribution_id"] &&
                tips_[row]["receipt_id"] == kept_->sent["receipt_id"])
                return row;
    return -1;
}

QVariantList CreditedModel::repeatLines() const {
    if (!canRefresh() || !latest_ || pendingRow() != chosen_ ||
        magnitude(kept_->sent["position"]) != latest_)
        return {};
    const auto &sent = kept_->sent;
    const auto money = amountOf(sent["amount"].toString()) + ' ' + sent["currency"].toString();
    QVariantList lines{line("rules.tip_amount", {}, money),
                       line("refund.reason", {}, sent["reason"].toString())};
    if (tips_[chosen_]["timed"].toBool())
        lines << line("refund.policy", sent["policy"] == "stop_at_zero" ? "timer.correction.stop"
                                                                        : "timer.correction.carry");
    return lines;
}

void CreditedModel::request(QString after) { // a copy, because clear() forgets next_
    clear();
    mark_ = after;
    status_ = "overlay.running";
    send(&ReviewTransport::readCredited,
         {{"after_receipt_id", after.isEmpty() ? QJsonValue() : QJsonValue(after)}});
}

// Until the next answer nothing that was read of a refund counts.
void CreditedModel::awaitRefund() {
    endPreview();
    latest_.reset();
    report_.clear();
    position_ = 0;
    historyStatus_ = "overlay.running";
}

void CreditedModel::readRefund(qint64 position) {
    awaitRefund();
    asked_ = position;
    const auto tip = tips_[chosen_];
    send(&ReviewTransport::readHistory, {{"contribution_id", tip["contribution_id"]},
                                         {"receipt_id", tip["receipt_id"]},
                                         {"position", QString::number(position)}});
}

void CreditedModel::send(decltype(&ReviewTransport::readCredited) read, const QJsonObject &body) {
    waiting_ = true;
    const QPointer self(this);
    const auto generation = ++generation_, session = session_;
    sent_.isEmpty() ? emit changed() : emit previewChanged();
    if (!self || generation != generation_)
        return;
    if (recording_)
        kept_ = recording_;
    (transport_->*read)(
        login_->authorizationValue(),
        recording_ ? recording_->bytes : QJsonDocument(body).toJson(QJsonDocument::Compact),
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
    const auto recorded = std::exchange(recording_, {});
    if (reply->status == 401 && login_->denied(session_))
        return;
    if (reply->status == 403) { // which takes the open tip and the whole page away
        if (recorded && !recorded->repeated)
            kept_.reset(); // It was refused before anything was recorded.
        clear();
        mark_.clear();
        status_ = "elements.denied";
    } else if (recorded) {
        completeRecord(*reply);
    } else if (const auto amount = std::exchange(sent_, {}); !amount.isEmpty()) {
        preview_ = http_json::requestRefused(*reply)
                       ? QVariantList{line({}, "time.invalid")}
                       : linesOfPreview(*reply, tips_[chosen_], amount, quote_);
        if (preview_.isEmpty()) {
            preview_ = {line({}, "review.no_preview")};
            quote_ = {};
        }
        if (quote_.isEmpty() || magnitude(quote_["position"]) == latest_)
            return emit previewChanged();
        awaitRefund(); // as after a conflict
        historyStatus_ = "refund.conflict";
        forgetBalance();
    } else {
        const bool refused = http_json::requestRefused(*reply), listed = chosen_ == -1;
        (listed ? status_ : historyStatus_) = refused  ? QString("time.invalid")
                                              : listed ? take(*reply)
                                                       : takeRefund(*reply);
    }
    emit changed();
}

// Only a clear answer ends a command, and after an earlier attempt a refusal is none.
void CreditedModel::completeRecord(const HttpReply &reply) {
    const auto code = failureOf(reply);
    const bool conflict = reply.status == 409 && code == u"conflict",
               unsupported = reply.status == 422 && code == u"unsupported_capability",
               unserved =
                   QList{404, 405, 406, 415}.contains(reply.status) && code == u"invalid_primitive";
    report_ = takeRecord(reply);
    historyStatus_ = conflict                            ? "refund.conflict"
                     : unsupported                       ? "review.no_preview"
                     : unserved                          ? "time.invalid"
                     : !http_json::requestRefused(reply) ? ""
                     : code == u"resource_limit"         ? "review.capacity"
                                                         : "time.invalid";
    const bool settled = conflict || !report_.isEmpty();
    if (settled || (!kept_->repeated && !historyStatus_.isEmpty()))
        kept_.reset();
    if (settled)
        forgetBalance();
}

// The refund that was recorded, or none if the answer is not exactly about the kept command.
QVariantList CreditedModel::takeRecord(const HttpReply &reply) {
    const auto body = http_json::successObject(reply, {"operation_id", "entry"});
    const auto entry = body["entry"].toObject(), &sent = kept_->sent;
    const auto position = magnitude(entry["position"]).value_or(0);
    for (const char *name :
         {"contribution_id", "receipt_id", "amount", "currency", "reason", "policy"})
        if (entry[name] != sent[name])
            return {};
    if (reply.body.size() > 65536 || body["operation_id"] != sent["operation_id"] ||
        entry["source"] != "owner_report" || entry["actor"] != "you" ||
        !addUp(entry, "main_ms", {"main_removed_ms", "deficit_debt_ms", "unapplied_main_ms"}) ||
        !addUp(entry, "restoration_ms", {"restored_ms", "unapplied_restoration_ms"}) ||
        entry["asked"] != kept_->asked || position - 1 != magnitude(sent["position"]))
        return {};
    const auto lines = linesOfRefund(entry, QJsonValue(), tips_[chosen_], zone_());
    position_ = lines.isEmpty() ? 0 : position;
    return lines;
}

// After a later refund only a new page tells what is left of the open tip.
void CreditedModel::forgetBalance() {
    outdated_ = true;
    auto lines = rows_[chosen_].toList();
    lines.removeIf([](const QVariant &each) { return each.toMap()["word"] == "credit.balance"; });
    rows_[chosen_] = lines;
}

// The same for one refund of the open tip.
QString CreditedModel::takeRefund(const HttpReply &reply) {
    const auto body = http_json::successObject(reply, {"entry", "resolution"});
    const auto entry = body["entry"].toObject();
    if (reply.body.size() > 65536)
        return kUnavailable;
    if (asked_ == 0 && body["entry"].isNull() && body["resolution"].isNull()) {
        latest_ = 0;
        return "refund.none";
    }
    const auto lines = linesOfRefund(entry, body["resolution"], tips_[chosen_], zone_());
    const auto position = magnitude(entry["position"]).value_or(0);
    if (lines.isEmpty() || (asked_ != 0 && position != asked_))
        return kUnavailable;
    report_ = lines;
    position_ = position;
    if (asked_ == 0)
        latest_ = position;
    if (!latest_ || pendingRow() != chosen_ || latest_ <= magnitude(kept_->sent["position"]))
        return {};
    kept_.reset(); // Its place is taken. So it was recorded or never will be.
    if (openTip()["refunds"]["position"] != QString::number(position))
        forgetBalance();
    return "refund.advanced";
}

// Shows the page of a reply. Otherwise says why not and shows nothing of it.
QString CreditedModel::take(const HttpReply &reply) {
    const auto page = http_json::successObject(reply, {"items", "next_after_receipt_id"});
    const auto items = page["items"].toArray();
    if (!page["items"].isArray() || items.size() > 16 || reply.body.size() > 65536)
        return kUnavailable;
    auto last = number(mark_).value_or(0);
    QVariantList rows;
    QMap<int, QJsonObject> tips;
    for (const auto &item : items) {
        const auto row = item.toObject();
        const auto receipt = number(row["receipt_id"]).value_or(0);
        const auto lines = linesOf(row, zone_());
        if (receipt <= last || lines.isEmpty())
            return kUnavailable;
        last = receipt;
        if (row["kind"] == "tip")
            tips[int(rows.size())] = row;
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
    tips_ = tips;
    next_ = next.toString();
    return {};
}

} // namespace subathon::desktop
