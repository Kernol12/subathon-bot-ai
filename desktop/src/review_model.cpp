// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/review_model.hpp"
#include "http_json.hpp"
#include "local_moment.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QTextBoundaryFinder>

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
// that this program does not know.
bool addReasons(const QJsonObject &tip, QVariantList &lines, bool &strange) {
    static const QStringList known{"evidence_review_required",  "settlement_review_required",
                                   "settlement_record_only",    "missing_rate",
                                   "valuation_unresolved",      "paused",
                                   "repeated_payment_reference"};
    const auto settlement = tip["settlement_reason"].toString();
    if (settlement == u"refund_coverage_unverified")
        lines << line({}, "review.reported");
    else if (settlement == u"unclassified")
        lines << line("rules.payment_evidence", "provider.unknown");
    else
        return false;
    qsizetype last = -1;
    for (const auto &reason : tip["reasons"].toArray()) {
        const auto at = known.indexOf(reason.toString());
        if (!reason.isString() || (at >= 0 && at <= last))
            return false;
        strange |= at < 0;
        last = std::max(last, at);
        lines << line({}, "review." + reason.toString());
    }
    return !tip["reasons"].toArray().isEmpty();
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
    const bool isTip = row["kind"].toString() == u"tip";
    if (isTip)
        members << "tip";
    const auto kind = kinds.value(row["kind"].toString());
    const auto name = row["supporter_name"], amount = row["amount"];
    const auto arrival = row["arrival_utc_ms"].toString();
    if (!http_json::hasExactMembers(row, members) || !kind.word || !number(row["contribution_id"]))
        return {};
    if (QString::number(arrival.toLongLong()) != arrival || !(name.isString() || name.isNull()))
        return {};
    if (kind.counted ? !number(amount) : !amount.isNull())
        return {};
    if (!isAttempt(row["needs_resume"], row["resume_unit"]))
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
    if (!isTip)
        lines << line({}, "review.unknown"); // The list does not say why Twitch support is held.
    else if (!addReasons(tip, lines, strange))
        return {};
    if (row["needs_resume"].toBool())
        lines << line({}, "review.interrupted");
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
    if (std::exchange(pending_, false))
        transport_->cancelReview();
}

void ReviewModel::sessionChanged() {
    const bool connected = signedIn() && connection_->hasCapability("api.contribution-review.v1");
    if (std::exchange(connected_, connected) && connected)
        return;
    // Without the server the page stays as long as the same session can come back.
    const bool offered =
        connected || (offered_ && signedIn() &&
                      QList{ConnectionState::Reconnecting, ConnectionState::Offline}.contains(
                          connection_->state()));
    if (!offered && !offered_)
        return;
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
    clear();
    emit changed();
}

void ReviewModel::refresh() {
    if (canRefresh())
        request();
}

void ReviewModel::next() {
    if (canNext())
        request(next_);
}

void ReviewModel::request(QString after) {
    clear();
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    after_ = std::move(after);
    session_ = login_->session();
    pending_ = true;
    status_ = "overlay.running";
    const QPointer self(this);
    const auto generation = generation_;
    emit changed();
    if (!self || generation != generation_)
        return;
    const QJsonObject body{
        {"after_receipt_id", after_.isEmpty() ? QJsonValue() : QJsonValue(after_)}};
    transport_->readReview(authorization, QJsonDocument(body).toJson(QJsonDocument::Compact),
                           [self, generation](TransportResult result) {
                               if (self && self->generation_ == generation && self->pending_)
                                   self->complete(result);
                           });
}

void ReviewModel::complete(const TransportResult &result) {
    pending_ = false;
    if (session_ != login_->session()) // tells nothing about the present session
        return request(after_);
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply)
        return connection_->transportLost();
    returned_ = false;
    if (reply->status == 401 && login_->denied(session_))
        return;
    status_ = reply->status == 403 ? "elements.denied" : take(*reply);
    if (status_ == u"review.empty" && !after_.isEmpty())
        return request(); // The rest was decided meanwhile, but there can be older ones.
    emit changed();
}

// Shows the page of a reply. Otherwise says why not and shows nothing of it.
QString ReviewModel::take(const HttpReply &reply) {
    const auto page = http_json::successObject(reply, {"items", "next_after_receipt_id"});
    const auto items = page["items"].toArray();
    if (!page["items"].isArray() || items.size() > 16 || reply.body.size() > 65536)
        return "review.unavailable";
    auto last = number(after_).value_or(0);
    bool strange = false;
    QVariantList rows;
    for (const auto &item : items) {
        const auto row = item.toObject();
        const auto receipt = number(row["receipt_id"]).value_or(0);
        const auto lines = linesOf(row, zone_(), strange);
        if (receipt <= last || lines.isEmpty())
            return "review.unavailable";
        last = receipt;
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
    next_ = next.toString();
    return {};
}

} // namespace subathon::desktop
