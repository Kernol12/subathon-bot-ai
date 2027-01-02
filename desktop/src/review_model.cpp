// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/review_model.hpp"
#include "guided_setup_json.hpp"
#include "http_json.hpp"
#include "local_moment.hpp"
#include "milestone_progress_json.hpp"
#include "subathon/desktop/language_model.hpp"
#include "support_lines.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTextBoundaryFinder>
#include <QUuid>

#include <algorithm>
#include <limits>

namespace subathon::desktop {

// A canonical decimal string of an unsigned 64-bit number.
std::optional<quint64> number(const QJsonValue &value) {
    bool ok = false;
    const auto result = value.toString().toULongLong(&ok);
    return ok && QString::number(result) == value.toString() ? std::optional(result) : std::nullopt;
}

// A canonical decimal string of a signed 64-bit number.
std::optional<qint64> signedNumber(const QJsonValue &value) {
    const auto result = value.toString().toLongLong();
    return QString::number(result) == value.toString() ? std::optional(result) : std::nullopt;
}

bool matches(const QString &text, const char *form) {
    return QRegularExpression(QRegularExpression::anchoredPattern(form)).match(text).hasMatch();
}

bool isAmount(const QString &text) {
    return text.size() <= 512 &&
           matches(text, "(?=[^eE]*[1-9])(?:0|[1-9][0-9]*)(?:\\.[0-9]+)?(?:[eE][+-]?[0-9]+)?");
}

QVariant line(const QString &caption, const QString &word, const QString &text) {
    return QVariantMap{{"caption", caption}, {"word", word}, {"text", text}};
}

namespace {
// A name of a stranger as one harmless line, its start if it is long, or empty if nobody could
// see it. Controls and signs that turn the direction of the text are spaces.
QString plain(QString name) {
    static const QRegularExpression hidden("[\\x{0}-\\x{1F}\\x{7F}-\\x{9F}\\x{61C}\\x{200E}\\x{"
                                           "200F}\\x{2028}-\\x{202E}\\x{2066}-\\x{2069}]");
    name.replace(hidden, " ");
    if (std::ranges::all_of(
            name, [](QChar c) { return c.isSpace() || c.category() == QChar::Other_Format; }))
        return {};
    QTextBoundaryFinder clusters(QTextBoundaryFinder::Grapheme, name);
    qsizetype end = 0;
    for (int i = 0; i < 80 && end < name.size(); ++i) {
        const auto next = clusters.toNextBoundary();
        if (next > 256)
            break;
        end = next;
    }
    return end < name.size() ? name.first(end) + QChar(0x2026) : name;
}

// Whether the open attempt and its unit agree, from U1 to U4294967295.
bool isAttempt(const QJsonValue &open, const QJsonValue &unit) {
    if (!open.isBool())
        return false;
    if (!open.toBool())
        return unit.isNull();
    const auto ordinal = number(unit.toString().mid(1)).value_or(0);
    return unit.toString().startsWith('U') && ordinal >= 1 &&
           ordinal <= std::numeric_limits<quint32>::max();
}

// Appends what holds a tip. False if that is not as the contract says; `strange` tells of a reason
// that this program does not know. The tip of an automatic credit has none and is reported as paid.
bool addReasons(const QJsonObject &tip, bool automatic, QVariantList &lines, bool &strange) {
    static const QStringList known{"evidence_review_required",  "settlement_review_required",
                                   "settlement_record_only",    "missing_rate",
                                   "valuation_unresolved",      "paused",
                                   "repeated_payment_reference"};
    const auto settlement = tip["settlement_reason"].toString();
    if (settlement == u"refund_coverage_unverified")
        lines << line({}, "review.reported");
    else if (settlement == u"unclassified" && !automatic)
        lines << line("rules.payment_evidence", "provider.unknown");
    else
        return false;
    qsizetype last = -1;
    const auto reasons = tip["reasons"].toArray();
    for (const auto &reason : reasons) {
        const auto at = known.indexOf(reason.toString());
        if (!reason.isString() || (at >= 0 && at <= last))
            return false;
        strange |= at < 0;
        last = std::max(last, at);
        lines << line({}, "review." + reason.toString());
    }
    return tip["reasons"].isArray() && reasons.isEmpty() == automatic;
}
} // namespace

QVariantList linesOfSupport(const QJsonObject &row, const QTimeZone &zone) {
    struct Kind {
        const char *word, *counted; // the latter is null if there is no count
    };
    static const QHash<QString, Kind> kinds{
        {"tip", {"review.tip", nullptr}},
        {"cheer", {"rules.cheer", "guided.bits"}},
        {"gift_bundle", {"rules.gift_bundle", "rules.gift_count"}},
        {"new_subscription", {"rules.new_subscription", nullptr}},
        {"reported_resub", {"rules.resub", nullptr}}};
    const auto kind = kinds.value(row["kind"].toString());
    const auto name = row["supporter_name"], amount = row["amount"];
    const auto arrival = row["arrival_utc_ms"].toString();
    if (!kind.word || !number(row["contribution_id"]))
        return {};
    if (QString::number(arrival.toLongLong()) != arrival || !(name.isString() || name.isNull()))
        return {};
    if (kind.counted ? !number(amount) : !amount.isNull())
        return {};

    QVariantList lines;
    if (row["kind"].toString() == u"tip") {
        const auto money = row["tip"]["amount"].toString(),
                   currency = row["tip"]["currency"].toString();
        if (!isAmount(money) || !matches(currency, "[A-Z]{3}"))
            return {};
        lines << line({}, kind.word) << line("rules.tip_amount", {}, money + ' ' + currency);
    } else {
        lines << line("provider.twitch", kind.word)
              << (kind.counted ? line(kind.counted, {}, QLocale().toString(*number(amount)))
                               : line("rules.tip_amount", "provider.unknown"));
    }
    const auto shown = plain(name.toString());
    const auto moment = inWords(row["arrival_utc_ms"], zone, QLocale());
    lines << line("rules.name", shown.isEmpty() ? "provider.unknown" : "", shown)
          << (moment.isEmpty() ? line("rules.arrival_utc_ms_number", {}, arrival)
                               : line("rules.arrival_utc_ms", {}, moment));
    return lines;
}

namespace {
// The lines of one held contribution, or none if it is not as the contract says.
QVariantList linesOf(const QJsonObject &row, const QTimeZone &zone, bool &strange) {
    QStringList members{"contribution_id", "receipt_id",     "kind",         "amount",
                        "arrival_utc_ms",  "supporter_name", "needs_resume", "resume_unit"};
    const bool isTip = row["kind"].toString() == u"tip", automatic = row.contains("automatic");
    if (isTip)
        members << "tip";
    if (automatic)
        members << "automatic";
    const auto tip = row["tip"].toObject();
    auto lines = linesOfSupport(row, zone);
    if (lines.isEmpty() || !http_json::hasExactMembers(row, members) ||
        (isTip && !http_json::hasExactMembers(
                      tip, {"amount", "currency", "settlement_reason", "reasons"})) ||
        !isAttempt(row["needs_resume"], row["resume_unit"]) ||
        (automatic && !(row["automatic"].toBool() && row["needs_resume"].toBool())))
        return {};
    if (isTip && !addReasons(tip, automatic, lines, strange))
        return {};
    if (!isTip && !automatic)
        lines << line({}, "review.unknown"); // The list does not say why Twitch support is held.
    if (row["needs_resume"].toBool())
        lines << line({}, automatic ? "review.credit_interrupted" : "review.interrupted");
    return lines;
}

// A decision repeats the preview and has a reason too.
bool isPreview(const QJsonObject &request) {
    return request.contains("items") || (request.contains("intent") && !request.contains("reason"));
}
bool isReject(const QJsonObject &request) { return request["intent"] == "reject"; }

const QString kPaused = "review.count_paused", kReported = "review.count_reported";
// A rate for a tip without a value: the recorded one, or by hand in reporting units for one of the
// currency of the tip, or the reverse. At most one is chosen.
const QStringList kRates{"review.recorded", "review.direct", "review.inverse"};

// What the owner can allow for this contribution: that a tip of the pause counts, that a payment is
// taken as reported, and a rate.
QStringList choicesOf(const QJsonObject &tip) {
    const auto reasons = tip["reasons"].toArray();
    QStringList choices;
    if (reasons.contains("paused"))
        choices << kPaused;
    if (tip["settlement_reason"] == "refund_coverage_unverified" &&
        reasons.contains("settlement_review_required") &&
        !reasons.contains("settlement_record_only") &&
        !reasons.contains("evidence_review_required"))
        choices << kReported;
    if (reasons.contains("missing_rate") || reasons.contains("valuation_unresolved"))
        choices << kRates;
    return choices;
}

// A typed rate as the contract spells it, or empty if it is not a positive number of at most 256
// digits with this decimal sign. It is typed like the amount of a tip on the page Rules.
QString spelledRate(QString typed, const QString &sign) {
    static const QRegularExpression form(
        QRegularExpression::anchoredPattern("(0|[1-9][0-9]*)(?:([.,])([0-9]+))?")),
        positive("[1-9]");
    const auto parts = form.match(typed);
    const bool right = parts.hasMatch() && (!parts.hasCaptured(2) || parts.captured(2) == sign) &&
                       parts.capturedLength(1) + parts.capturedLength(3) <= 256 &&
                       typed.contains(positive);
    return right ? typed.replace(',', '.') : QString();
}

} // namespace

// The code of a failure, or none if it is not as the contract says.
QString failureOf(const HttpReply &reply) {
    const bool json =
        http_json::hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive);
    return json ? http_json::failureCode(reply).value_or(QString()) : QString();
}

QString newOperation() { return QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex()); }

namespace {
bool isReference(const QJsonValue &value) {
    return matches(value.toString(), "(?:[0-9a-f]{2}){1,256}");
}
} // namespace

// The four amounts of an estimate or of a credit, or none if one is not as the contract says.
QVariantList linesOfTotals(const QJsonObject &totals) {
    const auto added = signedNumber(totals["main_added_ms"]),
               repaid = signedNumber(totals["debt_repaid_ms"]),
               lost = signedNumber(totals["cap_loss_ms"]),
               score = signedNumber(totals["micro_points"]);
    if (!added || !repaid || !lost || !score)
        return {};
    const QLocale locale;
    return {line("guided.change", {}, guided::duration(*added, locale, true)),
            line("review.repaid", {}, guided::duration(*repaid, locale)),
            line("guided.limited", {}, guided::duration(*lost, locale)),
            line("guided.score", {},
                 (*score > 0 ? "+" : "") + milestone_json::signedPoints(*score, locale))};
}

namespace {
// What an acceptance would credit now, or none if that is not as the contract says. Of several the
// milestones stay in the order of the server.
QVariantList linesOfAward(const QJsonObject &award, bool several) {
    const auto totals = linesOfTotals(award);
    const auto crossings = award["crossings"].toArray();
    if (!http_json::hasExactMembers(award, {"main_added_ms", "debt_repaid_ms", "cap_loss_ms",
                                            "micro_points", "track_ref", "crossings"}) ||
        totals.isEmpty() || !isReference(award["track_ref"]) || !award["crossings"].isArray() ||
        crossings.size() > 64)
        return {};
    QList<qint64> targets;
    for (const auto &each : crossings) {
        const auto crossing = each.toObject();
        const auto target = signedNumber(crossing["target_micro_points"]);
        if (!http_json::hasExactMembers(crossing, {"milestone_ref", "target_micro_points"}) ||
            !target || !isReference(crossing["milestone_ref"]))
            return {};
        targets << *target;
    }
    if (!several)
        std::ranges::sort(targets);
    QStringList reached;
    for (const auto target : targets)
        reached << milestone_json::signedPoints(target, QLocale());
    auto lines = QVariantList{line({}, "review.estimate")} + totals;
    if (!reached.isEmpty())
        lines << line("review.crossings", {}, reached.join('\n'));
    return lines;
}
} // namespace

bool isFraction(const QJsonObject &fraction, int digits) {
    const auto valid = [&](const char *part) {
        const auto number = fraction[part].toString();
        return number.size() <= digits && matches(number, "[1-9][0-9]*");
    };
    return http_json::hasExactMembers(fraction, {"numerator", "denominator"}) &&
           valid("numerator") && valid("denominator");
}

// This fraction as a decimal number, by long division: the whole integer part, then six decimals,
// or below 1 six digits from the first one that is not zero. What follows is not rounded but
// marked.
QString decimalOf(const QJsonObject &fraction) {
    const auto numerator = fraction["numerator"].toString().toLatin1(),
               denominator = fraction["denominator"].toString().toLatin1();
    QByteArray rest; // below the denominator, without zeros in front
    const auto next = [&](char digit) {
        if (!rest.isEmpty() || digit != '0')
            rest += digit;
        char quotient = '0';
        for (; rest.size() > denominator.size() ||
               (rest.size() == denominator.size() && rest >= denominator);
             ++quotient) {
            int borrowed = 0;
            for (qsizetype at = rest.size() - 1, by = denominator.size() - 1; at >= 0; --at, --by) {
                const int left = rest.at(at) - (by >= 0 ? denominator.at(by) : '0') - borrowed;
                borrowed = left < 0 ? 1 : 0;
                rest[at] = char('0' + left + 10 * borrowed);
            }
            qsizetype zeros = 0;
            while (zeros < rest.size() && rest.at(zeros) == '0')
                ++zeros;
            rest.remove(0, zeros);
        }
        return quotient;
    };
    QString whole, decimals;
    for (const char digit : numerator)
        if (const char quotient = next(digit); quotient != '0' || !whole.isEmpty())
            whole += QLatin1Char(quotient);
    for (int figures = 0; figures < 6 && !rest.isEmpty();) {
        const char quotient = next('0');
        decimals += QLatin1Char(quotient);
        figures += !whole.isEmpty() || figures > 0 || quotient != '0' ? 1 : 0;
    }
    return (whole.isEmpty() ? QString("0") : whole) +
           (decimals.isEmpty() ? QString() : QLocale().decimalPoint() + decimals) +
           (rest.isEmpty() ? QString() : QString(QChar(0x2026)));
}

namespace {
// Where a recorded rate comes from, each source with its own day, or none if that is not as the
// contract says. A pin or a temporary rate has no provider and no day.
QVariantList linesOfSources(const QJsonArray &sources) {
    static const QHash<QByteArray, QString> providers{
        {"Frankfurter/ECB", "Frankfurter/ECB"},
        {"ExchangeRate-API", "ExchangeRate-API"},
        {"open_exchange_rates", "Open Exchange Rates"}};
    if (sources.size() > 18)
        return {};
    QVariantList lines;
    for (const auto &each : sources) {
        const auto source = each.toObject();
        const auto kind = source["kind"].toString(), day = source["day"].toString();
        const auto reference = source["provider_ref"];
        const auto date = QDate::fromString(day, u"yyyy-MM-dd");
        const bool dated = date.isValid() && matches(day, "[0-9]{4}-[0-9]{2}-[0-9]{2}");
        const bool fetched =
            kind == u"fetched" && isReference(reference) && (dated || source["day"].isNull());
        const bool own = (kind == u"pinned" || kind == u"temporary") && reference.isNull() &&
                         source["day"].isNull();
        if (!http_json::hasExactMembers(source, {"kind", "provider_ref", "day"}) ||
            !(fetched || own))
            return {};
        const auto name = providers.value(QByteArray::fromHex(reference.toString().toLatin1()));
        const QLocale locale;
        const auto shown = QString("%1%2 %3 %4")
                               .arg(QString::number(date.day()),
                                    QString(locale.language() == QLocale::German ? "." : ""),
                                    locale.monthName(date.month()), QString::number(date.year()));
        lines << (own ? line({}, "review." + kind)
                      : line("review.fetched", name.isEmpty() ? "provider.unknown" : "", name))
              << (dated ? line("review.rate_day", {}, shown)
                        : line("review.rate_day", "provider.unknown"));
    }
    return lines;
}

// Whether a preview asks for a rate, and with which member of its request or of the answer.
QString rateOf(const QJsonObject &asked) {
    for (const QString member : {"manual_rate", "manual_inverse_rate"})
        if (asked.contains(member))
            return member;
    return asked["settle"].toArray().contains("use_recorded_rate") ? QString("sources") : QString();
}

// The value of a tip in the `listed` currency at the rate that was asked for, or none if that is
// not as the contract says. The reverse rate is repeated, since the other lines do not show it. Of
// several both numbers are the exact fractions.
QVariantList linesOfConversion(const QJsonObject &conversion, const QJsonObject &asked,
                               const QString &listed, bool several) {
    const auto shown = [several](const QJsonObject &fraction) {
        return several ? fraction["numerator"].toString() + '/' + fraction["denominator"].toString()
                       : decimalOf(fraction);
    };
    const auto by = rateOf(asked), currency = conversion["currency"].toString();
    const auto rate = conversion["rate"].toObject(), value = conversion["value"].toObject();
    const bool recorded = by == u"sources";
    if (!http_json::hasExactMembers(conversion, {"currency", "rate", "value", by}) ||
        !matches(currency, "[A-Z]{3}") || currency == listed || !isFraction(rate, 2467) ||
        !isFraction(value, 2979) || (!recorded && conversion[by] != asked[by]))
        return {};
    const QString equation = "1 %1 = %2 %3";
    QVariantList lines;
    if (by == u"manual_inverse_rate")
        lines << line("review.entered", {},
                      equation.arg(currency,
                                   asked[by].toString().replace('.', QLocale().decimalPoint()),
                                   listed));
    lines << line("review.rate", {}, equation.arg(listed, shown(rate), currency))
          << line("review.converted", {}, shown(value) + ' ' + currency);
    const auto sources = linesOfSources(conversion["sources"].toArray());
    return recorded && sources.isEmpty() ? QVariantList{} : lines + sources;
}

// Below this heading why it cannot be decided, each reason once and in the order of the contract,
// or none if the blockers are not like that.
QVariantList linesOfBlockers(const QJsonValue &blockers, const QString &heading) {
    static const QStringList known{
        "evidence",  "valuation",        "settlement", "recovery",     "ordinary",
        "financial", "repeated_payment", "author_use", "author_grant", "authority_unavailable",
        "capacity",  "numeric",          "finished"};
    static const QHash<QString, QString> shared{
        {"recovery", "timer.reason.recovery_review"},
        {"repeated_payment", "review.repeated_payment_reference"},
        {"finished", "timer.command.finished"}};
    QVariantList lines{line({}, heading)};
    QJsonArray named;
    for (const auto &blocker : known) {
        if (blockers.toArray().contains(blocker)) {
            named << blocker;
            lines << line({}, shared.value(blocker, "review." + blocker));
        }
    }
    return !named.isEmpty() && blockers == QJsonValue(named) ? lines : QVariantList{};
}

// The heading of why this decision is not possible.
QString refusalOf(const QJsonObject &asked) {
    return isReject(asked) ? "review.reject_blocked" : "review.blocked";
}

// Why this decision is not possible, or none if that is not as the contract says. A finished timer
// alone never holds a Reject.
QVariantList linesOfRefusal(const QString &status, const QJsonValue &blockers,
                            const QJsonObject &asked) {
    if (status == u"held" || (status == u"finished" && !isReject(asked) &&
                              blockers.toArray().contains(QJsonValue("finished"))))
        return linesOfBlockers(blockers, refusalOf(asked));
    if (blockers.isNull() && status == u"needs_resume")
        return {line({}, "review.interrupted")};
    if (!blockers.isNull() || status != u"unsupported")
        return {};
    const QVariantList lines{line({}, "review.unsupported")};
    return isReject(asked) ? QVariantList{line({}, refusalOf(asked))} + lines : lines;
}

// What a Reject that is possible now loses: all that holds an acceptance, what it would credit, or
// that this is not known. None if that is not as the contract says; two of the reasons hold a
// Reject too.
QVariantList linesOfReject(const QJsonValue &blockers, const QJsonValue &award, bool several) {
    const auto named = blockers.toArray();
    const bool free = blockers == QJsonValue(QJsonArray());
    const auto reasons = free ? QVariantList{} : linesOfBlockers(blockers, "review.blocked");
    const auto figures = award.isNull() ? QVariantList{} : linesOfAward(award.toObject(), several);
    if (reasons.isEmpty() != free || figures.isEmpty() != award.isNull() ||
        named.contains(QJsonValue("financial")) || named.contains(QJsonValue("repeated_payment")))
        return {};
    return free && award.isNull() ? QVariantList{line("review.estimate", "provider.unknown")}
                                  : reasons + figures;
}

// What the answer to this preview says, or none if it is another one or not as the contract says.
// Only a ready one has a revision, which the decision repeats, and with a rate also a conversion.
QVariantList linesOfPreview(const HttpReply &reply, const QJsonObject &asked, const QString &listed,
                            bool several, bool &interrupted, QString &ready) {
    QStringList members{"contribution_id", "receipt_id", "intent",           "status",
                        "blockers",        "award",      "expected_revision"};
    auto body = http_json::successObject(reply, members);
    const bool rated = !rateOf(asked).isEmpty(), converted = rated && body.isEmpty();
    if (converted)
        body = http_json::successObject(reply, members << "conversion");
    for (const char *member : {"contribution_id", "receipt_id", "intent"})
        if (body[member] != asked[member] || reply.body.size() > 65536)
            return {};
    const auto status = body["status"].toString();
    const auto blockers = body["blockers"], award = body["award"],
               revision = body["expected_revision"];
    if (status == u"ready") {
        const bool rejects = isReject(asked);
        const auto lines = rejects ? linesOfReject(blockers, award, several)
                                   : linesOfAward(award.toObject(), several);
        const auto conversion =
            converted ? linesOfConversion(body["conversion"].toObject(), asked, listed, several)
                      : QVariantList{};
        if ((!rejects && blockers != QJsonValue(QJsonArray())) || lines.isEmpty() ||
            rated == conversion.isEmpty() || !matches(revision.toString(), "[0-9a-f]{64}"))
            return {};
        ready = revision.toString();
        return conversion + lines;
    }
    if (converted || !award.isNull() || !revision.isNull())
        return {};
    interrupted = status == u"needs_resume" && blockers.isNull();
    return linesOfRefusal(status, blockers, asked);
}

// What the answer to this decision says for certain: what was credited or that it was rejected, why
// neither was done, or that another decision or state came first. None if that remains unclear. If
// it was made, also what it credited, which is empty for a Reject.
QVariantList linesOfDecision(const HttpReply &reply, const QJsonObject &asked,
                             std::optional<QJsonObject> &made) {
    if (reply.status == 409)
        return failureOf(reply) == u"conflict"
                   ? QVariantList{line({}, isReject(asked) ? "review.reject_conflict"
                                                           : "review.conflict")}
                   : QVariantList{};
    QStringList same{"contribution_id", "receipt_id", "intent"};
    const auto refused = http_json::successObject(reply, same + QStringList{"status", "blockers"});
    const bool decided = refused.isEmpty();
    if (decided)
        same << "operation_id";
    const auto body =
        decided ? http_json::successObject(reply, same + QStringList{"status", "actual"}) : refused;
    for (const auto &member : same)
        if (body[member] != asked[member] || reply.body.size() > 65536)
            return {};
    if (!decided)
        return linesOfRefusal(body["status"].toString(), body["blockers"], asked);
    if (isReject(asked)) {
        if (body["status"] != "rejected" || !body["actual"].isNull())
            return {};
        made.emplace();
        return {line({}, "review.rejected")};
    }
    const auto actual = body["actual"].toObject();
    const auto totals = linesOfTotals(actual);
    if (body["status"] != "applied" || actual.size() != 4 || totals.isEmpty())
        return {};
    made = actual;
    return QVariantList{line({}, "review.accepted")} + totals;
}

// Whether the server refused the request itself, so that nothing was decided.
bool isRefused(const HttpReply &reply) {
    return http_json::requestRefused(reply) || (QList{405, 406, 415}.contains(reply.status) &&
                                                failureOf(reply) == u"invalid_primitive");
}
QString whyRefused(const HttpReply &reply) {
    return reply.status == 413 || reply.status == 431 ? "review.capacity" : "time.invalid";
}
} // namespace

void ReviewModel::bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    links_ = std::make_unique<QObject>();
    // Login forwards each connection change, including renegotiation.
    connect(login_, &LoginModel::changed, links_.get(), [this] { sessionChanged(); });
    sessionChanged();
}

void ReviewModel::detach() {
    links_.reset();
    login_ = nullptr;
    sessionChanged();
}

void ReviewModel::setLanguageModel(LanguageModel &language) { language_ = &language; }

// The generation goes first, since a port may answer while it cancels.
void ReviewModel::clear() {
    ++generation_;
    status_.clear();
    next_.clear();
    rows_.clear();
    units_.clear();
    ends_.clear();
    offers_.clear();
    asked_ = previewed_ = -1;
    many_ = false;
    drafts_.clear();
    withdraw();
    reason_.clear();
    if (!std::exchange(sent_, {}).isEmpty())
        transport_->cancelReview();
}

// What became of the last write, also the decision that is kept.
void ReviewModel::forget() {
    outcome_ = Outcome::None;
    kept_.clear();
    support_.clear();
    result_.clear();
    joint_ = false;
    dropReport();
}

void ReviewModel::dropReport() {
    steps_.clear();
    step_ = -1;
    running_ = false;
}

// Gives up the rest of a confirmation at once. Its decision that is on its way, also in a retry,
// stays unclear.
void ReviewModel::halt() {
    running_ = false;
    for (auto &step : steps_)
        step.request = {};
    if (!joint_ || !sent_.contains("reason"))
        return;
    ++generation_; // as in clear()
    sent_ = {};
    status_.clear();
    transport_->cancelReview();
}

void ReviewModel::sessionChanged() {
    const bool connected = signedIn() && connection_->hasCapability("api.contribution-review.v1");
    const quint64 session = signedIn() ? login_->session() : 0;
    const bool renewed = std::exchange(session_, session) != session;
    const bool stays = std::exchange(connected_, connected) && connected && !renewed;
    const bool several = severalOffered();
    if (stays) {
        const bool other = std::exchange(several_, several) != several;
        // A retry needs only the ordinary review, but no decision is out during a sign-out.
        if ((running_ && !several) || (joint_ && sent_.contains("reason") && signingOut())) {
            halt();
            emit changed();
        } else if (other && many_) {
            closePreview();
        } else if (other || joint_) { // A retry waits for the end of a sign-out.
            emit cardChanged();
        }
        return;
    }
    several_ = several;
    halt();
    // Without the server the page stays as long as the same session can come back.
    const bool offered =
        connected || (offered_ && signedIn() &&
                      QList{ConnectionState::Reconnecting, ConnectionState::Offline}.contains(
                          connection_->state()));
    if (!offered && !offered_)
        return;
    if (renewed || !offered)
        forget();
    else if (sent_.contains("unit"))
        outcome_ = Outcome::Unsure;
    returned_ &= !renewed;
    clear();
    const QPointer self(this);
    const auto generation = generation_;
    if (std::exchange(offered_, offered) != offered)
        emit offeredChanged(); // which can open the page
    if (!self || generation != generation_)
        return;
    if (open_ && connected_) {
        if (!std::exchange(returned_, true))
            return request();
        status_ = "review.unavailable"; // The read itself seems to end the connection.
    }
    emit changed();
}

void ReviewModel::enter() {
    returned_ = false;
    if (!std::exchange(open_, true) && connected_)
        request();
}

void ReviewModel::leave() {
    if (!std::exchange(open_, false))
        return;
    outcome_ = Outcome::None;
    result_.clear();
    dropReport();
    clear();
    emit changed();
}

void ReviewModel::refresh() {
    if (!canRefresh())
        return;
    outcome_ = Outcome::None;
    result_.clear();
    if (kept_.isEmpty())
        dropReport();
    request();
}

void ReviewModel::next() {
    if (!canNext() || !canRefresh())
        return;
    outcome_ = Outcome::None;
    result_.clear();
    if (kept_.isEmpty())
        dropReport();
    request(next_);
}

// Without a list that was read since, it is not yet said that one was.
QString ReviewModel::noticeId() const {
    const bool listed = !rows_.isEmpty() || status_ == u"review.empty";
    if (outcome_ == Outcome::None)
        return {};
    if (outcome_ == Outcome::Smaller)
        return "review.smaller";
    if (outcome_ == Outcome::Released)
        return ending_ ? "review.ended" : "review.released";
    return !listed ? "twitch.link_unsure" : ending_ ? "review.end_unsure" : "review.resume_unsure";
}

void ReviewModel::ask(int row) { askAbout(units_, row); }
void ReviewModel::askRelease(int row) { askAbout(ends_, row); }

void ReviewModel::askAbout(const QMap<int, QJsonObject> &attempts, int row) {
    if (!attempts.contains(row) || !kept_.isEmpty() || many_)
        return;
    endPreview();
    asked_ = row;
    emit cardChanged();
}

void ReviewModel::dismiss() {
    if (std::exchange(asked_, -1) != -1)
        emit cardChanged();
}

// Each press is a request of its own, which is never repeated.
void ReviewModel::confirm() {
    if (asked_ == -1 || !kept_.isEmpty())
        return;
    ending_ = ends_.contains(asked_);
    auto body = (ending_ ? ends_ : units_).value(asked_);
    body["operation_id"] = newOperation();
    outcome_ = Outcome::None;
    result_.clear();
    dropReport();
    send(body);
}

QVariantList ReviewModel::choices(int row) const {
    QVariantList choices;
    if (!drafts_.contains(row) || drafts_[row].rejects)
        return choices;
    const auto offer = offers_.value(row);
    for (const auto &word : offer.choices)
        choices << QVariantMap{{"word", word},
                               {"on", drafts_[row].chosen.contains(word)},
                               {"currency", offer.currency}};
    return choices;
}

// Forgets the open card or the selection, also a preview that is on its way.
void ReviewModel::endPreview() {
    previewed_ = -1;
    many_ = false;
    drafts_.clear();
    withdraw();
    reason_.clear();
    if (isPreview(sent_)) {
        ++generation_; // as in clear()
        sent_ = {};
        transport_->cancelReview();
    }
}

// One side of a card, without anything of the other one.
void ReviewModel::openCard(int row, bool rejecting) {
    endPreview();
    asked_ = -1;
    previewed_ = row;
    drafts_[row].rejects = rejecting;
    if (offers_[row].interrupted)
        detail_ = {line({}, "review.interrupted")};
}

void ReviewModel::openPreview(int row) {
    if (!offers_.contains(row) || many_)
        return;
    openCard(row, false);
    emit cardChanged();
}

// An attempt that is open is not asked about again until the list is read.
void ReviewModel::previewReject(int row) {
    if (!canRefresh() || !offers_.contains(row) || many_)
        return;
    openCard(row, true);
    if (offers_[row].interrupted)
        return emit cardChanged();
    send(requestOf(row));
}

void ReviewModel::closePreview() {
    if (previewed_ == -1 && !many_)
        return;
    endPreview();
    emit cardChanged();
}

// What was calculated without a change says nothing any more. The reason stays with the card, but
// those of a selection go too.
void ReviewModel::withdraw() {
    detail_.clear();
    ready_ = {};
    for (auto &reason : reasons_)
        reason.clear();
    for (auto &draft : drafts_) {
        draft.detail.clear();
        draft.ready = draft.award = {};
    }
}

// One rate replaces another, and what was typed belongs to its direction alone.
void ReviewModel::choose(const QString &word, int row) {
    if (!canChoose(row) || !offers_[row].choices.contains(word))
        return;
    auto &draft = drafts_[row];
    const bool on = !draft.chosen.removeOne(word);
    if (kRates.contains(word)) {
        draft.chosen.removeIf([](const QString &other) { return kRates.contains(other); });
        draft.rate.clear();
        draft.spelled.clear();
    }
    if (on)
        draft.chosen << word;
    withdraw();
    emit cardChanged();
}

bool ReviewModel::Draft::isManual() const {
    return chosen.contains(kRates[1]) || chosen.contains(kRates[2]);
}

void ReviewModel::setRate(const QString &rate, int row) {
    if (!canChoose(row) || !drafts_[row].isManual() || rate == drafts_[row].rate)
        return;
    drafts_[row].rate = rate;
    const auto locale = language_ ? QLocale(language_->language()) : QLocale();
    drafts_[row].spelled = spelledRate(rate, locale.decimalPoint());
    withdraw();
    emit cardChanged();
}

void ReviewModel::calculate() {
    if (!canCalculate())
        return;
    ready_ = {};
    send(requestOf(previewed_));
}

// The preview of this row as it is chosen. A Reject has no choices.
QJsonObject ReviewModel::requestOf(int row) const {
    const auto draft = drafts_[row];
    auto body = offers_[row].pair;
    body["intent"] = draft.rejects ? "reject" : "accept";
    QJsonArray settle;
    if (draft.chosen.contains(kPaused))
        settle << "paused";
    if (draft.chosen.contains(kReported))
        settle << "accept_labelled_completion";
    if (draft.chosen.contains(kRates[0]))
        settle << "use_recorded_rate";
    if (!settle.isEmpty())
        body["settle"] = settle;
    if (draft.isManual())
        body[draft.chosen.contains(kRates[1]) ? "manual_rate" : "manual_inverse_rate"] =
            draft.spelled;
    return body;
}

// In the present session, which is not being signed out.
bool ReviewModel::severalOffered() const {
    return connected_ && signedIn() && session_ == login_->session() &&
           connection_->hasCapability("api.contribution-review.v1") &&
           connection_->hasCapability("api.review-previews.v1") && !signingOut();
}

void ReviewModel::startMany() {
    if (!canMany() || !canRefresh() || !kept_.isEmpty())
        return;
    endPreview();
    asked_ = -1;
    many_ = true;
    emit cardChanged();
}

// At most five, each contribution once, and none with an open attempt.
bool ReviewModel::canPick(int row) const {
    if (!many_ || !canRefresh() || !offers_.contains(row) || offers_[row].interrupted)
        return false;
    const auto picked = drafts_.keys();
    return picked.contains(row) ||
           (picked.size() < 5 && std::ranges::none_of(picked, [&](int other) {
                return offers_[other].pair["contribution_id"] ==
                       offers_[row].pair["contribution_id"];
            }));
}

QVariantList ReviewModel::picks() const {
    QVariantList picks;
    for (int row = 0; many_ && row < rows_.size(); ++row) {
        const auto draft = drafts_.value(row);
        const QString side = draft.rejects ? "reject" : drafts_.contains(row) ? "accept" : "";
        picks << QVariantMap{{"open", canPick(row)},    {"side", side},
                             {"choices", choices(row)}, {"manual", draft.isManual()},
                             {"rate", draft.rate},      {"badRate", draft.isWrong()},
                             {"detail", draft.detail},  {"ready", !draft.ready.isEmpty()}};
    }
    return picks;
}

void ReviewModel::pick(int row, bool rejects) {
    if (!canPick(row) || (drafts_.contains(row) && drafts_[row].rejects == rejects))
        return;
    drafts_.remove(row);
    drafts_[row].rejects = rejects;
    withdraw();
    emit cardChanged();
}

// Also one whose attempt turned out to be open.
void ReviewModel::unpick(int row) {
    if (!many_ || !canRefresh() || !drafts_.remove(row))
        return;
    withdraw();
    emit cardChanged();
}

bool ReviewModel::canPreviewMany() const {
    return many_ && severalOffered() && !drafts_.isEmpty() &&
           std::ranges::all_of(drafts_.keys(), [this](int row) {
               return canPick(row) && drafts_[row].isComplete();
           });
}

// In the order of the list. Five with the longest rates stay far below the limit of a request.
void ReviewModel::previewMany() {
    if (!canPreviewMany())
        return;
    QJsonArray items;
    for (const int row : drafts_.keys())
        items << requestOf(row);
    outcome_ = Outcome::None;
    dropReport();
    withdraw();
    send({{"items", items}});
}

// What the answer to the preview of this row says, as linesOfPreview.
QVariantList ReviewModel::linesFor(int row, const HttpReply &reply, const QJsonObject &asked,
                                   QString &revision) {
    auto &offer = offers_[row];
    const auto lines =
        linesOfPreview(reply, asked, offer.currency, many_, offer.interrupted, revision);
    if (lines == QVariantList{line({}, "review.unsupported")} && offer.choices.contains(kPaused) &&
        !drafts_[row].chosen.contains(kPaused))
        return {line({}, "review.pause_first")}; // which the server does not say
    return lines;
}

// Shows the answers about all selected rows, each checked like one of its own, or none of them.
// Only then can the ready ones be confirmed.
void ReviewModel::takeMany(const HttpReply &reply, const QJsonArray &asked) {
    const auto items = http_json::successObject(reply, {"items"})["items"].toArray();
    const auto offers = offers_;
    const auto rows = drafts_.keys();
    bool whole = items.size() == rows.size() && reply.body.size() <= 65536;
    for (qsizetype at = 0; whole && at < rows.size(); ++at) {
        const auto answer = items[at].toObject();
        auto &draft = drafts_[rows[at]];
        QString revision;
        const auto request = asked[at].toObject();
        const auto lines = linesFor(rows[at], {200, reply.headers, QJsonDocument(answer).toJson()},
                                    request, revision);
        QStringList sources; // each only once
        for (const auto &source : answer["conversion"]["sources"].toArray())
            sources << QString::fromUtf8(QJsonDocument(source.toObject()).toJson());
        whole = !lines.isEmpty() && sources.removeDuplicates() == 0;
        draft.detail << line({}, revision.isEmpty() ? "review.skip" : "review.ready") << lines;
        if (revision.isEmpty())
            continue;
        draft.ready = request;
        draft.ready["expected_revision"] = revision;
        if (draft.rejects)
            draft.detail << line({}, "review.reject_warning");
        else
            draft.award = answer["award"].toObject();
    }
    if (whole) {
        detail_ = asksReason(false) ? QVariantList{line({}, "review.time_notice")} : QVariantList{};
        return;
    }
    withdraw();
    offers_ = offers;
    detail_ = {line({}, http_json::requestRefused(reply) ? whyRefused(reply)
                                                         : QString("review.no_preview"))};
}

// Whether one of this side is ready.
bool ReviewModel::asksReason(bool rejects) const {
    return many_ && std::ranges::any_of(drafts_, [rejects](const Draft &draft) {
               return draft.rejects == rejects && !draft.ready.isEmpty();
           });
}

QVariantList ReviewModel::reasons() const {
    QVariantList reasons;
    for (const bool rejects : {false, true})
        reasons << QVariantMap{
            {"asks", asksReason(rejects)},
            {"bad", !reasons_[rejects].isEmpty() && !isReason(reasons_[rejects])}};
    return reasons;
}

void ReviewModel::setReason(const QString &reason, bool rejects) {
    if (!canRefresh() || !asksReason(rejects) || reason == reasons_[rejects])
        return;
    reasons_[rejects] = reason;
    emit reasonChanged();
}

bool ReviewModel::canConfirmMany() const {
    const bool accepts = asksReason(false), rejects = asksReason(true);
    return (accepts || rejects) && canRefresh() && severalOffered() && kept_.isEmpty() &&
           (!accepts || isReason(reasons_[0])) && (!rejects || isReason(reasons_[1]));
}

// Takes over what is shown before anyone hears of it, so that a second press finds nothing.
void ReviewModel::confirmMany() {
    if (!canConfirmMany())
        return;
    dropReport();
    for (const int row : drafts_.keys()) {
        const auto &draft = drafts_[row];
        Step step{rows_[row].toList().first(4), draft.rejects, draft.ready, draft.award, {}};
        if (draft.ready.isEmpty())
            step.lines = draft.detail.sliced(1); // without the word that it is skipped
        else
            step.request["reason"] = reasons_[draft.rejects];
        steps_ << step;
    }
    outcome_ = Outcome::None;
    result_.clear();
    joint_ = running_ = true;
    sendNext();
}

// Sends the next ready decision, or none if there is no other or it may not be sent now.
bool ReviewModel::sendNext() {
    int next = step_ + 1;
    while (next < steps_.size() && steps_[next].request.isEmpty())
        ++next;
    if (next == steps_.size() || !open_ || !severalOffered())
        return false;
    step_ = next;
    support_ = steps_[next].support;
    auto body = std::exchange(steps_[next].request, {});
    body["operation_id"] = newOperation();
    send(body);
    return true;
}

// What is not answered waits for its answer or its turn, is unclear or was never sent.
QVariantList ReviewModel::report() const {
    QVariantList report;
    for (int at = 0; at < steps_.size(); ++at) {
        const auto &step = steps_[at];
        const QString word = at == step_ && sent_.contains("reason") ? "overlay.running"
                             : at == step_ && !kept_.isEmpty()       ? "twitch.link_unsure"
                             : running_                              ? "review.ready"
                                                                     : "review.unsent";
        const auto lines = step.lines.isEmpty() ? QVariantList{line({}, word)} : step.lines;
        report << QVariantMap{{"side", step.rejects ? "reject" : "accept"},
                              {"lines", step.support + lines}};
    }
    return report;
}

bool ReviewModel::previewAgain() const {
    return !running_ && kept_.isEmpty() &&
           std::ranges::any_of(steps_, [](const Step &step) { return step.lines.isEmpty(); });
}

// The rule of the server: 1 to 256 bytes, and nothing is changed.
bool ReviewModel::isReason(const QString &reason) {
    return !reason.isEmpty() && reason.isValidUtf16() && reason.toUtf8().size() <= 256;
}

void ReviewModel::setReason(const QString &reason) {
    if (!canReason() || reason == reason_)
        return;
    reason_ = reason;
    emit reasonChanged();
}

void ReviewModel::accept() {
    if (canAccept())
        decide();
}

void ReviewModel::reject() {
    if (canReject())
        decide();
}

void ReviewModel::decide() {
    auto body = ready_;
    body["reason"] = reason_;
    body["operation_id"] = newOperation();
    support_ = rows_[previewed_].toList().first(4); // its kind, amount, name and arrival
    outcome_ = Outcome::None;
    result_.clear();
    joint_ = false;
    dropReport();
    send(body);
}

void ReviewModel::retry() {
    if (canRetry())
        send(QJsonDocument::fromJson(kept_).object());
}

bool ReviewModel::keepsReject() const { return isReject(QJsonDocument::fromJson(kept_).object()); }

QVariantList ReviewModel::result() const {
    const auto *unsure = keepsReject() ? "review.reject_unsure" : "review.accept_unsure";
    if (!unconfirmed())
        return result_;
    return QVariantList{line({}, unsure)} +
           (step_ == -1 ? support_ : QVariantList{}); // or a report
}

void ReviewModel::request(const QString &after) {
    send({{"after_receipt_id", after.isEmpty() ? QJsonValue() : QJsonValue(after)}});
}

// Sends a decision, a Resume or a read of the list, until whose answer the page shows nothing else,
// or a preview, which leaves the list as it is. A report says itself what it waits for.
void ReviewModel::send(const QJsonObject &body) {
    const bool preview = isPreview(body), decision = body.contains("reason");
    const bool further = running_ && rows_.isEmpty(); // after the first, so the page stays
    if (!preview)
        clear();
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    sent_ = body;
    if (preview)
        detail_ = {line({}, "overlay.running")};
    else if (!decision || step_ == -1)
        status_ = "overlay.running";
    const QPointer self(this);
    const auto generation = ++generation_;
    preview || further ? emit cardChanged() : emit changed();
    if (!self || generation != generation_)
        return;
    const auto post = decision                 ? &ReviewTransport::decideReview
                      : body.contains("items") ? &ReviewTransport::previewSeveral
                      : preview                ? &ReviewTransport::previewReview
                      : body.contains("unit")  ? &ReviewTransport::resumeReview
                                               : &ReviewTransport::readReview;
    const auto bytes =
        decision && !kept_.isEmpty() ? kept_ : QJsonDocument(body).toJson(QJsonDocument::Compact);
    if (decision) { // from here on it may be credited or rejected
        kept_ = bytes;
        returned_ = false; // One that is lost is followed by a read.
    }
    (transport_->*post)(authorization, bytes, [self, generation](TransportResult result) {
        if (self && self->generation_ == generation && !self->sent_.isEmpty())
            self->complete(result);
    });
}

void ReviewModel::complete(const TransportResult &result) {
    auto sent = std::exchange(sent_, {});
    const bool resumed = sent.contains("unit");
    const auto after = sent.value("after_receipt_id").toString();
    if (session_ != login_->session()) { // tells nothing about the present session
        forget();
        return request(after);
    }
    if (resumed)
        outcome_ = Outcome::Unsure;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply)
        return connection_->transportLost();
    returned_ = false;
    if (reply->status == 401 && login_->denied(session_))
        return;
    if (reply->status == 403) {
        clear(); // the list that a preview left
        forget();
        status_ = "elements.denied";
    } else if (resumed) {
        sent["status"] = "resumed";
        if (http_json::successObject(*reply, sent.keys()) == sent)
            outcome_ = Outcome::Released;
        returned_ = true; // the one read by itself
        return request();
    } else if (sent.contains("reason")) {
        status_.clear();
        const bool refused = isRefused(*reply);
        std::optional<QJsonObject> made;
        auto lines =
            refused ? QVariantList{line({}, refusalOf(sent))} : linesOfDecision(*reply, sent, made);
        if (refused && joint_) // The first answer to a retried one was unclear and stays so.
            lines = running_ ? lines << line({}, whyRefused(*reply)) : QVariantList{};
        if (!lines.isEmpty())
            kept_.clear();
        (step_ == -1 ? result_ : steps_[step_].lines) = lines;
        // The time that fits under the cap can differ from the preview, but not these two.
        const auto expected = [&](const char *name) {
            return made->value(name) == steps_[step_].award.value(name);
        };
        if (running_ && made && expected("debt_repaid_ms") && expected("micro_points") &&
            sendNext())
            return;
        halt();
        if (!lines.isEmpty() && (!refused || joint_)) {
            returned_ = true; // as after a Resume
            return request();
        }
    } else if (many_) {
        if (reply->status == 503) {
            outcome_ = Outcome::Smaller;
            returned_ = true; // as after a Resume
            return request();
        }
        if (!severalOffered())
            return closePreview();
        takeMany(*reply, sent["items"].toArray());
        return emit cardChanged();
    } else if (isPreview(sent)) {
        QString revision;
        detail_ = linesFor(previewed_, *reply, sent, revision);
        if (!revision.isEmpty()) {
            ready_ = sent;
            ready_["expected_revision"] = revision;
        }
        if (detail_.isEmpty())
            detail_ = {line({}, "review.no_preview")};
        return emit cardChanged();
    } else {
        status_ = take(*reply, after);
    }
    if (status_ == u"review.empty" && !after.isEmpty())
        return request(); // The rest was decided meanwhile, but there can be older ones.
    emit changed();
}

// Shows the page of a reply. Otherwise says why not and shows nothing of it.
QString ReviewModel::take(const HttpReply &reply, const QString &after) {
    const auto page = http_json::successObject(reply, {"items", "next_after_receipt_id"});
    const auto items = page["items"].toArray();
    if (!page["items"].isArray() || items.size() > 16 || reply.body.size() > 65536)
        return "review.unavailable";
    auto last = number(after).value_or(0);
    bool strange = false;
    QVariantList rows;
    QMap<int, QJsonObject> units, ends;
    QMap<int, Offer> offers;
    for (const auto &item : items) {
        const auto row = item.toObject();
        const auto receipt = number(row["receipt_id"]).value_or(0);
        const auto lines = linesOf(row, zone_(), strange);
        if (receipt <= last || lines.isEmpty())
            return "review.unavailable";
        last = receipt;
        if (row["needs_resume"].toBool())
            (row.contains("automatic") ? units : ends)[int(rows.size())] = {
                {"contribution_id", row["contribution_id"]},
                {"receipt_id", row["receipt_id"]},
                {"unit", row["resume_unit"]}};
        else
            offers[int(rows.size())] = {
                {{"contribution_id", row["contribution_id"]}, {"receipt_id", row["receipt_id"]}},
                choicesOf(row["tip"].toObject()),
                row["tip"]["currency"].toString()};
        rows << QVariant(lines);
    }
    const auto next = page["next_after_receipt_id"];
    const bool more = !rows.isEmpty() && last < std::numeric_limits<quint64>::max() &&
                      next.toString() == QString::number(last);
    if (!more && !next.isNull())
        return "review.unavailable";
    if (strange || rows.isEmpty())
        return strange ? "review.unknown" : "review.empty";
    rows_ = rows;
    units_ = units;
    ends_ = ends;
    offers_ = offers;
    next_ = next.toString();
    return {};
}

} // namespace subathon::desktop
