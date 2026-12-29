// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/review_model.hpp"
#include "guided_setup_json.hpp"
#include "http_json.hpp"
#include "local_moment.hpp"
#include "milestone_progress_json.hpp"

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

// An Accept repeats the preview and has a reason too.
bool isPreview(const QJsonObject &request) {
    return request.contains("intent") && !request.contains("reason");
}

const QString kPaused = "review.count_paused", kReported = "review.count_reported";

// What the owner can allow for this contribution: that a tip of the pause counts, and that a
// payment is taken as reported.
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
    return choices;
}

// A canonical decimal string of a signed 64-bit number.
std::optional<qint64> signedNumber(const QJsonValue &value) {
    const auto result = value.toString().toLongLong();
    return QString::number(result) == value.toString() ? std::optional(result) : std::nullopt;
}

// The code of a failure, or none if it is not as the contract says.
QString failureOf(const HttpReply &reply) {
    const bool json =
        http_json::hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive);
    return json ? http_json::failureCode(reply).value_or(QString()) : QString();
}

QString newOperation() { return QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex()); }

bool isReference(const QJsonValue &value) {
    return matches(value.toString(), "(?:[0-9a-f]{2}){1,256}");
}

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

// What an acceptance would credit now, or none if that is not as the contract says.
QVariantList linesOfAward(const QJsonObject &award) {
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
    std::ranges::sort(targets);
    QStringList reached;
    for (const auto target : targets)
        reached << milestone_json::signedPoints(target, QLocale());
    auto lines = QVariantList{line({}, "review.estimate")} + totals;
    if (!reached.isEmpty())
        lines << line("review.crossings", {}, reached.join('\n'));
    return lines;
}

// Why it cannot be accepted, each reason once and in the order of the contract, or none if the
// blockers are not like that.
QVariantList linesOfBlockers(const QJsonValue &blockers) {
    static const QStringList known{
        "evidence",  "valuation",        "settlement", "recovery",     "ordinary",
        "financial", "repeated_payment", "author_use", "author_grant", "authority_unavailable",
        "capacity",  "numeric",          "finished"};
    static const QHash<QString, QString> shared{
        {"recovery", "timer.reason.recovery_review"},
        {"repeated_payment", "review.repeated_payment_reference"},
        {"finished", "timer.command.finished"}};
    QVariantList lines{line({}, "review.blocked")};
    QJsonArray named;
    for (const auto &blocker : known) {
        if (blockers.toArray().contains(blocker)) {
            named << blocker;
            lines << line({}, shared.value(blocker, "review." + blocker));
        }
    }
    return !named.isEmpty() && blockers == QJsonValue(named) ? lines : QVariantList{};
}

// Why an acceptance is not possible, or none if that is not as the contract says.
QVariantList linesOfRefusal(const QString &status, const QJsonValue &blockers) {
    if (status == u"held" ||
        (status == u"finished" && blockers.toArray().contains(QJsonValue("finished"))))
        return linesOfBlockers(blockers);
    const bool interrupted = status == u"needs_resume";
    return blockers.isNull() && (interrupted || status == u"unsupported")
               ? QVariantList{line({}, interrupted ? "review.interrupted" : "review.unsupported")}
               : QVariantList{};
}

// What the answer to this preview says, or none if it is another one or not as the contract says.
// Only a ready one has a revision, which an Accept repeats.
QVariantList linesOfPreview(const HttpReply &reply, const QJsonObject &asked, bool &interrupted,
                            QString &ready) {
    const auto body =
        http_json::successObject(reply, {"contribution_id", "receipt_id", "intent", "status",
                                         "blockers", "award", "expected_revision"});
    for (const char *member : {"contribution_id", "receipt_id", "intent"})
        if (body[member] != asked[member] || reply.body.size() > 65536)
            return {};
    const auto status = body["status"].toString();
    const auto blockers = body["blockers"], award = body["award"],
               revision = body["expected_revision"];
    if (status == u"ready") {
        const auto lines = linesOfAward(award.toObject());
        if (blockers != QJsonValue(QJsonArray()) || lines.isEmpty() ||
            !matches(revision.toString(), "[0-9a-f]{64}"))
            return {};
        ready = revision.toString();
        return lines;
    }
    if (!award.isNull() || !revision.isNull())
        return {};
    interrupted = status == u"needs_resume" && blockers.isNull();
    return linesOfRefusal(status, blockers);
}

// What the answer to this Accept says for certain: what was credited, why nothing was, or that
// another decision or state came first. None if that remains unclear.
QVariantList linesOfDecision(const HttpReply &reply, const QJsonObject &asked) {
    if (reply.status == 409)
        return failureOf(reply) == u"conflict" ? QVariantList{line({}, "review.conflict")}
                                               : QVariantList{};
    QStringList same{"contribution_id", "receipt_id", "intent"};
    const auto refused = http_json::successObject(reply, same + QStringList{"status", "blockers"});
    const bool credited = refused.isEmpty();
    if (credited)
        same << "operation_id";
    const auto body = credited
                          ? http_json::successObject(reply, same + QStringList{"status", "actual"})
                          : refused;
    for (const auto &member : same)
        if (body[member] != asked[member] || reply.body.size() > 65536)
            return {};
    if (!credited)
        return linesOfRefusal(body["status"].toString(), body["blockers"]);
    const auto actual = body["actual"].toObject();
    const auto totals = linesOfTotals(actual);
    if (body["status"] != "applied" || actual.size() != 4 || totals.isEmpty())
        return {};
    return QVariantList{line({}, "review.accepted")} + totals;
}

// Whether the server refused the request itself, so that nothing was decided.
bool isRefused(const HttpReply &reply) {
    return http_json::requestRefused(reply) || (QList{405, 406, 415}.contains(reply.status) &&
                                                failureOf(reply) == u"invalid_primitive");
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
    ends_.clear();
    offers_.clear();
    asked_ = previewed_ = -1;
    chosen_.clear();
    detail_.clear();
    ready_ = {};
    reason_.clear();
    if (!std::exchange(sent_, {}).isEmpty())
        transport_->cancelReview();
}

// What became of the last write, also the Accept that is kept.
void ReviewModel::forget() {
    outcome_ = Outcome::None;
    kept_.clear();
    support_.clear();
    result_.clear();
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
    clear();
    emit changed();
}

void ReviewModel::refresh() {
    if (!canRefresh())
        return;
    outcome_ = Outcome::None;
    result_.clear();
    request();
}

void ReviewModel::next() {
    if (!canNext() || !canRefresh())
        return;
    outcome_ = Outcome::None;
    result_.clear();
    request(next_);
}

// Without a list that was read since, it is not yet said that one was.
QString ReviewModel::noticeId() const {
    const bool listed = !rows_.isEmpty() || status_ == u"review.empty";
    if (outcome_ == Outcome::None)
        return {};
    if (outcome_ == Outcome::Released)
        return ending_ ? "review.ended" : "review.released";
    return !listed ? "twitch.link_unsure" : ending_ ? "review.end_unsure" : "review.resume_unsure";
}

void ReviewModel::ask(int row) { askAbout(units_, row); }
void ReviewModel::askRelease(int row) { askAbout(ends_, row); }

void ReviewModel::askAbout(const QMap<int, QJsonObject> &attempts, int row) {
    if (!attempts.contains(row) || !kept_.isEmpty())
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
    send(body);
}

QVariantList ReviewModel::choices() const {
    QVariantList choices;
    for (const auto &word : offers_.value(previewed_).choices)
        choices << QVariantMap{{"word", word}, {"on", chosen_.contains(word)}};
    return choices;
}

// Forgets the open card, also a preview that is on its way.
void ReviewModel::endPreview() {
    previewed_ = -1;
    chosen_.clear();
    detail_.clear();
    ready_ = {};
    reason_.clear();
    if (isPreview(sent_)) {
        ++generation_; // as in clear()
        sent_ = {};
        transport_->cancelReview();
    }
}

void ReviewModel::openPreview(int row) {
    if (!offers_.contains(row))
        return;
    endPreview();
    asked_ = -1;
    previewed_ = row;
    if (offers_[row].interrupted)
        detail_ = {line({}, "review.interrupted")};
    emit cardChanged();
}

void ReviewModel::closePreview() {
    if (previewed_ == -1)
        return;
    endPreview();
    emit cardChanged();
}

// What was calculated without this change says nothing any more. The reason stays with the card.
void ReviewModel::choose(const QString &word) {
    if (!canCalculate() || !offers_[previewed_].choices.contains(word))
        return;
    if (!chosen_.removeOne(word))
        chosen_ << word;
    detail_.clear();
    ready_ = {};
    emit cardChanged();
}

void ReviewModel::calculate() {
    if (!canCalculate())
        return;
    auto body = offers_[previewed_].pair;
    body["intent"] = "accept";
    QJsonArray settle;
    if (chosen_.contains(kPaused))
        settle << "paused";
    if (chosen_.contains(kReported))
        settle << "accept_labelled_completion";
    if (!settle.isEmpty())
        body["settle"] = settle;
    ready_ = {};
    send(body);
}

// The rule of the server: 1 to 256 bytes, and nothing is changed.
bool ReviewModel::isReason() const {
    return !reason_.isEmpty() && reason_.isValidUtf16() && reason_.toUtf8().size() <= 256;
}

void ReviewModel::setReason(const QString &reason) {
    if (!canReason() || reason == reason_)
        return;
    reason_ = reason;
    emit reasonChanged();
}

void ReviewModel::accept() {
    if (!canAccept())
        return;
    auto body = ready_;
    body["reason"] = reason_;
    body["operation_id"] = newOperation();
    support_ = rows_[previewed_].toList().first(4); // its kind, amount, name and arrival
    outcome_ = Outcome::None;
    result_.clear();
    send(body);
}

void ReviewModel::retry() {
    if (canRetry())
        send(QJsonDocument::fromJson(kept_).object());
}

QVariantList ReviewModel::result() const {
    return unconfirmed() ? QVariantList{line({}, "review.accept_unsure")} + support_ : result_;
}

void ReviewModel::request(const QString &after) {
    send({{"after_receipt_id", after.isEmpty() ? QJsonValue() : QJsonValue(after)}});
}

// Sends an Accept, a Resume or a read of the list, until whose answer the page shows nothing else,
// or a preview, which leaves the list as it is.
void ReviewModel::send(const QJsonObject &body) {
    const bool preview = isPreview(body), decision = body.contains("reason");
    if (!preview)
        clear();
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    sent_ = body;
    if (preview)
        detail_ = {line({}, "overlay.running")};
    else
        status_ = "overlay.running";
    const QPointer self(this);
    const auto generation = ++generation_;
    preview ? emit cardChanged() : emit changed();
    if (!self || generation != generation_)
        return;
    const auto post = decision                ? &ReviewTransport::decideReview
                      : preview               ? &ReviewTransport::previewReview
                      : body.contains("unit") ? &ReviewTransport::resumeReview
                                              : &ReviewTransport::readReview;
    const auto bytes =
        decision && !kept_.isEmpty() ? kept_ : QJsonDocument(body).toJson(QJsonDocument::Compact);
    if (decision) { // from here on it may be credited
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
        result_ =
            refused ? QVariantList{line({}, "review.blocked")} : linesOfDecision(*reply, sent);
        if (!result_.isEmpty())
            kept_.clear();
        if (!result_.isEmpty() && !refused) {
            returned_ = true; // as after a Resume
            return request();
        }
    } else if (isPreview(sent)) {
        auto &offer = offers_[previewed_];
        QString revision;
        detail_ = linesOfPreview(*reply, sent, offer.interrupted, revision);
        if (!revision.isEmpty()) {
            ready_ = sent;
            ready_["expected_revision"] = revision;
        }
        if (detail_.isEmpty())
            detail_ = {line({}, "review.no_preview")};
        else if (detail_ == QVariantList{line({}, "review.unsupported")} &&
                 offer.choices.contains(kPaused) && !chosen_.contains(kPaused))
            detail_ = {line({}, "review.pause_first")}; // which the server does not say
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
                choicesOf(row["tip"].toObject())};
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
