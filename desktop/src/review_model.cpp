// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/review_model.hpp"
#include "http_json.hpp"
#include "local_moment.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QTextBoundaryFinder>
#include <QUuid>

#include <algorithm>
#include <limits>

namespace subathon::desktop {
namespace {

// A canonical decimal string of an unsigned 64-bit number.
std::optional<quint64> number(const QJsonValue &value) {
    bool ok = false;
    const auto result = value.toString().toULongLong(&ok);
    return ok && QString::number(result) == value.toString() ? std::optional(result) : std::nullopt;
}

bool matches(const QString &text, const char *form) {
    return QRegularExpression(QRegularExpression::anchoredPattern(form)).match(text).hasMatch();
}

QVariant line(const QString &caption, const QString &word, const QString &text = {}) {
    return QVariantMap{{"caption", caption}, {"word", word}, {"text", text}};
}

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

// The lines of one contribution, or none if it is not as the contract says.
QVariantList linesOf(const QJsonObject &row, const QTimeZone &zone, bool &strange) {
    struct Kind {
        const char *word, *counted; // the latter is null if there is no count
    };
    static const QHash<QString, Kind> kinds{
        {"tip", {"review.tip", nullptr}},
        {"cheer", {"rules.cheer", "guided.bits"}},
        {"gift_bundle", {"rules.gift_bundle", "rules.gift_count"}},
        {"new_subscription", {"rules.new_subscription", nullptr}},
        {"reported_resub", {"rules.resub", nullptr}}};
    QStringList members{"contribution_id", "receipt_id",     "kind",         "amount",
                        "arrival_utc_ms",  "supporter_name", "needs_resume", "resume_unit"};
    const bool isTip = row["kind"].toString() == u"tip", automatic = row.contains("automatic");
    if (isTip)
        members << "tip";
    if (automatic)
        members << "automatic";
    const auto kind = kinds.value(row["kind"].toString());
    const auto name = row["supporter_name"], amount = row["amount"];
    const auto arrival = row["arrival_utc_ms"].toString();
    if (!http_json::hasExactMembers(row, members) || !kind.word || !number(row["contribution_id"]))
        return {};
    if (QString::number(arrival.toLongLong()) != arrival || !(name.isString() || name.isNull()))
        return {};
    if (kind.counted ? !number(amount) : !amount.isNull())
        return {};
    if (!isAttempt(row["needs_resume"], row["resume_unit"]) ||
        (automatic && !(row["automatic"].toBool() && row["needs_resume"].toBool())))
        return {};

    QVariantList lines;
    const auto tip = row["tip"].toObject();
    if (isTip) {
        static const char positive[] =
            "(?=[^eE]*[1-9])(?:0|[1-9][0-9]*)(?:\\.[0-9]+)?(?:[eE][+-]?[0-9]+)?";
        const auto money = tip["amount"].toString(), currency = tip["currency"].toString();
        if (!http_json::hasExactMembers(tip,
                                        {"amount", "currency", "settlement_reason", "reasons"}) ||
            money.size() > 512 || !matches(money, positive) || !matches(currency, "[A-Z]{3}"))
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
    if (isTip && !addReasons(tip, automatic, lines, strange))
        return {};
    if (!isTip && !automatic)
        lines << line({}, "review.unknown"); // The list does not say why Twitch support is held.
    if (row["needs_resume"].toBool())
        lines << line({}, automatic ? "review.credit_interrupted" : "review.interrupted");
    return lines;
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

// The generation goes first, since a port may answer while it cancels.
void ReviewModel::clear() {
    ++generation_;
    status_.clear();
    next_.clear();
    rows_.clear();
    units_.clear();
    asked_ = -1;
    if (!std::exchange(sent_, {}).isEmpty())
        transport_->cancelReview();
}

void ReviewModel::sessionChanged() {
    const bool connected = signedIn() && connection_->hasCapability("api.contribution-review.v1");
    const quint64 session = signedIn() ? login_->session() : 0;
    const bool renewed = std::exchange(session_, session) != session;
    if (std::exchange(connected_, connected) && connected && !renewed)
        return;
    // Without the server the page stays as long as the same session can come back.
    const bool offered =
        connected || (offered_ && signedIn() &&
                      QList{ConnectionState::Reconnecting, ConnectionState::Offline}.contains(
                          connection_->state()));
    if (!offered && !offered_)
        return;
    if (renewed || !offered)
        outcome_ = Outcome::None;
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
    clear();
    emit changed();
}

void ReviewModel::refresh() {
    if (!canRefresh())
        return;
    outcome_ = Outcome::None;
    request();
}

void ReviewModel::next() {
    if (!canNext())
        return;
    outcome_ = Outcome::None;
    request(next_);
}

// Without a list that was read since, it is not yet said that one was.
QString ReviewModel::noticeId() const {
    const bool listed = !rows_.isEmpty() || status_ == u"review.empty";
    return outcome_ == Outcome::None       ? QString()
           : outcome_ == Outcome::Released ? QStringLiteral("review.released")
           : listed                        ? QStringLiteral("review.resume_unsure")
                                           : QStringLiteral("twitch.link_unsure");
}

void ReviewModel::ask(int row) {
    if (!units_.contains(row))
        return;
    asked_ = row;
    emit questionChanged();
}

void ReviewModel::dismiss() {
    if (std::exchange(asked_, -1) != -1)
        emit questionChanged();
}

// Each press is a request of its own, which is never repeated.
void ReviewModel::confirm() {
    if (asked_ == -1)
        return;
    auto body = units_.value(asked_);
    body["operation_id"] = QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex());
    outcome_ = Outcome::None;
    send(body);
}

void ReviewModel::request(const QString &after) {
    send({{"after_receipt_id", after.isEmpty() ? QJsonValue() : QJsonValue(after)}});
}

// Sends a Resume or a read of the list. Until its answer the page shows nothing else.
void ReviewModel::send(const QJsonObject &body) {
    clear();
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    sent_ = body;
    status_ = "overlay.running";
    const QPointer self(this);
    const auto generation = generation_;
    emit changed();
    if (!self || generation != generation_)
        return;
    const auto post =
        body.contains("unit") ? &ReviewTransport::resumeReview : &ReviewTransport::readReview;
    (transport_->*post)(authorization, QJsonDocument(body).toJson(QJsonDocument::Compact),
                        [self, generation](TransportResult result) {
                            if (self && self->generation_ == generation && !self->sent_.isEmpty())
                                self->complete(result);
                        });
}

void ReviewModel::complete(const TransportResult &result) {
    auto sent = std::exchange(sent_, {});
    const bool resumed = sent.contains("unit");
    const auto after = sent.value("after_receipt_id").toString();
    if (session_ != login_->session()) // tells nothing about the present session
        return request(after);
    if (resumed)
        outcome_ = Outcome::Unsure;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply)
        return connection_->transportLost();
    returned_ = false;
    if (reply->status == 401 && login_->denied(session_))
        return;
    if (reply->status == 403) {
        outcome_ = Outcome::None;
        status_ = "elements.denied";
    } else if (resumed) {
        sent["status"] = "resumed";
        if (http_json::successObject(*reply, sent.keys()) == sent)
            outcome_ = Outcome::Released;
        returned_ = true; // the one read by itself
        return request();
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
    QMap<int, QJsonObject> units;
    for (const auto &item : items) {
        const auto row = item.toObject();
        const auto receipt = number(row["receipt_id"]).value_or(0);
        const auto lines = linesOf(row, zone_(), strange);
        if (receipt <= last || lines.isEmpty())
            return "review.unavailable";
        last = receipt;
        if (row.contains("automatic"))
            units[int(rows.size())] = {{"contribution_id", row["contribution_id"]},
                                       {"receipt_id", row["receipt_id"]},
                                       {"unit", row["resume_unit"]}};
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
    next_ = next.toString();
    return {};
}

} // namespace subathon::desktop
