// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/review_model.hpp"

namespace subathon::desktop::test {

inline const QString kReview = QStringLiteral("api.contribution-review.v1");

// #416: a contribution of the list that arrived at 1000, as the server spells it: its IDs as "0 1",
// its amount as "250" or for a tip as "4.20 USD unclassified paused,missing_rate", where the
// reasons can be left out, its open unit, and whether that is one of an automatic credit.
inline QString held(const QString &ids, const QString &kind, const QString &amount,
                    const QString &name = "Ada", const QString &unit = {}, bool automatic = false) {
    const auto quoted = [](const QString &text) { return '"' + text + '"'; };
    const auto part = [&](int at) { return quoted(amount.section(' ', at, at)); };
    const QString tip =
        R"(,"tip":{"amount":%1,"currency":%2,"settlement_reason":%3,"reasons":[%4]})";
    const bool isTip = kind == u"tip", open = !unit.isEmpty();
    return QString(R"({"contribution_id":"%1","receipt_id":"%2","kind":"%3","amount":%4,)"
                   R"("arrival_utc_ms":"1000","supporter_name":"%5","needs_resume":%6,)"
                   R"("resume_unit":%7%8%9})")
        .arg(ids.section(' ', 0, 0), ids.section(' ', 1), kind,
             isTip ? QString("null") : quoted(amount), name, QString(open ? "true" : "false"),
             open ? quoted(unit) : QString("null"),
             isTip ? tip.arg(part(0), part(1), part(2),
                             amount.count(' ') < 3 ? QString() : part(3).replace(",", R"(",")"))
                   : QString(),
             QString(automatic ? R"(,"automatic":true)" : ""));
}
inline QString heldPage(const QStringList &rows, const QString &next = "null") {
    return QString(R"({"items":[%1],"next_after_receipt_id":%2})").arg(rows.join(','), next);
}
// The page G: a Cheer and a tip.
inline const QString kHeldG =
    heldPage({held("0 1", "cheer", "250"),
              held("1 2", "tip",
                   "4.20 USD unclassified evidence_review_required,settlement_review_required,"
                   "settlement_record_only,missing_rate,paused",
                   "Viewer")});
// The page P: a gift bundle whose Accept was cut off, a Cheer and a tip whose automatic credit was.
inline const QString kHeldP = heldPage(
    {held("0 1", "gift_bundle", "3", "Ada", "U1"), held("1 2", "cheer", "250", "Ada", "U1", true),
     held("2 3", "tip", "5.04 USD refund_coverage_unverified", "Ada", "U1", true)},
    R"("3")");

// The page for a preview: a Cheer, and after it the tip of this amount if there is one.
inline QString previewPage(const QString &tip = {}) {
    const auto cheer = held("0 1", "cheer", "250");
    return tip.isEmpty() ? heldPage({cheer}, R"("1")")
                         : heldPage({cheer, held("1 2", "tip", tip)}, R"("2")");
}
// The tip that waits for both choices.
inline const QString kBoth =
    "4.20 EUR refund_coverage_unverified settlement_review_required,paused";
// The page with that tip alone, and after an Accept that was cut off with its open unit.
inline QString heldTip(const QString &unit = {}) {
    return heldPage({held("0 1", "tip", kBoth, "Ada", unit)});
}

// What a preview asks, as "1 2 accept paused,accept_labelled_completion", if the request is exactly
// that, with one of the three possible arrays. As in resumeId, a repeated member is counted.
inline QString previewAsked(const QByteArray &body) {
    auto rest = QJsonDocument::fromJson(body).object();
    const bool once = body.count(':') == rest.size();
    QStringList asked;
    for (const char *name : {"contribution_id", "receipt_id", "intent"})
        asked << rest.take(name).toString();
    const QStringList both{"paused", "accept_labelled_completion"};
    for (const auto &choices : {both.first(1), both.last(1), both}) {
        if (rest.value("settle") == QJsonValue(QJsonArray::fromStringList(choices))) {
            rest.remove("settle");
            asked << choices.join(',');
        }
    }
    return once && rest.isEmpty() ? asked.join(' ') : QString("not a preview");
}
// The answer that this pair, "0 1", can be accepted: the time added, repaid and lost and the
// points, and each milestone as "6d31 1000000". Without other values it is the example.
inline QString previewReady(const QString &pair = "0 1",
                            const QString &totals = "2000 0 3000 2500000",
                            const QStringList &crossed = {"6d31 1000000", "6d32 2000000"}) {
    const auto total = [&totals](int at) { return totals.section(' ', at, at); };
    QStringList crossings;
    for (const auto &each : crossed)
        crossings << QString(R"({"milestone_ref":"%1","target_micro_points":"%2"})")
                         .arg(each.section(' ', 0, 0), each.section(' ', 1));
    return QString(
               R"({"contribution_id":"%1","receipt_id":"%2","intent":"accept","status":"ready",)"
               R"("blockers":[],"award":{"main_added_ms":"%3","debt_repaid_ms":"%4",)"
               R"("cap_loss_ms":"%5","micro_points":"%6","track_ref":"676f616c73",)"
               R"("crossings":[%7]},"expected_revision":"%8"})")
        .arg(pair.section(' ', 0, 0), pair.section(' ', 1), total(0), total(1), total(2), total(3),
             crossings.join(','), QString(64, '0'));
}
// The answer that it cannot, with its blockers as "evidence,valuation" or none for null.
inline QString previewRefused(const QString &pair, const QString &status,
                              const QString &blockers = {}) {
    return QString(R"({"contribution_id":"%1","receipt_id":"%2","intent":"accept","status":"%3",)"
                   R"("blockers":%4,"award":null,"expected_revision":null})")
        .arg(pair.section(' ', 0, 0), pair.section(' ', 1), status,
             blockers.isEmpty() ? QString("null")
                                : "[\"" + QString(blockers).replace(",", R"(",")") + "\"]");
}

// The same answer to a Reject, whether to its preview or to the decision.
inline QString toReject(QString answer) { return answer.replace("\"accept\"", "\"reject\""); }
// The answer that this pair can be rejected: what holds an Accept, as "evidence,valuation" or
// nothing, and what is not credited, as in the example if it is known.
inline QString rejectReady(const QString &blockers, bool known = false,
                           const QString &pair = "0 1") {
    auto answer = toReject(previewReady(pair));
    if (!blockers.isEmpty())
        answer.replace("[]", "[\"" + QString(blockers).replace(",", R"(",")") + "\"]");
    const auto from = answer.indexOf(R"({"main_added_ms")"), to = answer.indexOf(",\"expected_");
    return known ? answer : answer.replace(from, to - from, "null");
}
// The pair, as "0 1", whose rejection this asks for, if the request is exactly that and says it
// once. No ID holds a colon.
inline QString rejectAsked(const QByteArray &body) {
    const auto object = QJsonDocument::fromJson(body).object();
    const auto id = object["contribution_id"].toString(), receipt = object["receipt_id"].toString();
    const QJsonObject request{
        {"contribution_id", id}, {"receipt_id", receipt}, {"intent", "reject"}};
    const bool exact = body.count(':') == 3 && object == request;
    return exact ? id + ' ' + receipt : QString("not a rejection");
}

// The members of a Resume of this attempt, as "2 3 U1".
inline QJsonObject resumeOf(const QString &attempt, const QString &id) {
    const auto parts = attempt.split(' ');
    return {{"contribution_id", parts.value(0)},
            {"receipt_id", parts.value(1)},
            {"unit", parts.value(2)},
            {"operation_id", id}};
}
// 1 to 113 bytes.
inline bool isOperation(const QString &id) {
    static const QRegularExpression hex(
        QRegularExpression::anchoredPattern("([0-9a-f]{2}){1,113}"));
    return hex.match(id).hasMatch();
}
// The ID in a request that is exactly that, or nothing. No value holds a colon, so that a repeated
// member is counted.
inline QString resumeId(const QByteArray &body, const QString &attempt) {
    const auto object = QJsonDocument::fromJson(body).object();
    const auto id = object["operation_id"].toString();
    const bool exact = body.count(':') == 4 && object == resumeOf(attempt, id);
    return exact && isOperation(id) ? id : QString();
}
// The 200 that releases it.
inline QByteArray released(const QString &attempt, const QString &id) {
    auto echo = resumeOf(attempt, id);
    echo["status"] = "resumed";
    return QJsonDocument(echo).toJson(QJsonDocument::Compact);
}

// The members of the Accept of this pair, as "0 1", but its ID. The choices are "paused" or empty.
inline QJsonObject decisionOf(const QString &pair, const QString &settle, const QString &reason,
                              const QString &revision = QString(64, '0')) {
    QJsonObject body{{"contribution_id", pair.section(' ', 0, 0)},
                     {"receipt_id", pair.section(' ', 1)},
                     {"intent", "accept"},
                     {"expected_revision", revision},
                     {"reason", reason}};
    if (!settle.isEmpty())
        body["settle"] = QJsonArray::fromStringList(settle.split(','));
    return body;
}
// The same of its Reject, which has no choices.
inline QJsonObject rejectOf(const QString &pair = "0 1", const QString &reason = "checked",
                            const QString &revision = QString(64, '0')) {
    auto body = decisionOf(pair, {}, reason, revision);
    body["intent"] = "reject";
    return body;
}
// The ID in a request that is exactly that, or nothing. A reason can hold a colon, so each name is
// counted with its quotes, which no text holds without a backslash.
inline QString decisionId(const QByteArray &body, QJsonObject decision) {
    const auto object = QJsonDocument::fromJson(body).object();
    const auto names = object.keys();
    const auto id = object["operation_id"].toString();
    decision["operation_id"] = id;
    const bool once = std::ranges::all_of(names, [&body](const QString &name) {
        return body.count('"' + name.toUtf8() + "\":") == 1;
    });
    return once && object == decision && isOperation(id) ? id : QString();
}
// The answer that this request was credited: the time added, repaid and lost and the points.
inline QString credited(const QByteArray &request, const QString &totals = "2000 0 3000 2500000") {
    auto echo = QJsonDocument::fromJson(request).object();
    for (const char *name :
         {"expected_revision", "reason", "settle", "manual_rate", "manual_inverse_rate"})
        echo.remove(name);
    echo["status"] = "applied";
    QJsonObject actual;
    for (const char *name : {"main_added_ms", "debt_repaid_ms", "cap_loss_ms", "micro_points"})
        actual[name] = totals.section(' ', actual.size(), actual.size());
    echo["actual"] = actual;
    return QString::fromUtf8(QJsonDocument(echo).toJson(QJsonDocument::Compact));
}
// The answer that this request was rejected.
inline QString rejected(const QByteArray &request) {
    auto echo = QJsonDocument::fromJson(request).object();
    echo.remove("expected_revision");
    echo.remove("reason");
    echo["status"] = "rejected";
    echo["actual"] = QJsonValue();
    return QString::fromUtf8(QJsonDocument(echo).toJson(QJsonDocument::Compact));
}
// The answer that the pair "0 1" was not, with its blockers as in previewRefused.
inline QString undecided(const QString &status, const QString &blockers = {}) {
    return previewRefused("0 1", status, blockers)
        .remove(R"(,"award":null,"expected_revision":null)");
}

// The same request with a rate by hand, as "manual_rate 0.75", or with none.
inline QJsonObject withRate(QJsonObject request, const QString &rate) {
    if (!rate.isEmpty())
        request[rate.section(' ', 0, 0)] = rate.section(' ', 1);
    return request;
}
// What a preview of the pair "0 1" with a rate asks, as "0 1 accept paused,use_recorded_rate" or by
// hand "0 1 accept paused manual_rate 0.75", if the request is exactly that and says it once.
inline QString rateAsked(const QByteArray &body) {
    const auto object = QJsonDocument::fromJson(body).object();
    const auto settle = object["settle"].toVariant().toStringList().join(',');
    QString rate;
    for (const QString way : {"manual_rate", "manual_inverse_rate"})
        if (object.contains(way))
            rate = way + ' ' + object[way].toString();
    auto request = withRate(decisionOf("0 1", settle, {}), rate);
    request.remove("expected_revision");
    request.remove("reason");
    const bool once = body.count(':') == object.size();
    const bool chosen = !rate.isEmpty() || settle.endsWith("use_recorded_rate");
    QStringList asked{"0 1 accept", settle, rate};
    asked.removeAll(QString());
    return once && chosen && object == request ? asked.join(' ') : QString("not with a rate");
}
// What a recorded rate is from: a provider and its day, or "pinned" or "temporary".
inline QString rateSource(const QString &from, const QString &day = {}) {
    const bool own = from == u"pinned" || from == u"temporary";
    const auto quoted = [](const QString &text) { return '"' + text + '"'; };
    return QString(R"({"kind":%1,"provider_ref":%2,"day":%3})")
        .arg(quoted(own ? from : QString("fetched")),
             own ? QString("null") : quoted(QString::fromLatin1(from.toUtf8().toHex())),
             day.isEmpty() ? QString("null") : quoted(day));
}
// This answer with a value in EUR: the rate and the value, as "5/6 21/5", and its sources or the
// rate by hand.
inline QString rated(const QString &answer, const QString &numbers, const QString &from) {
    const auto fraction = [&numbers](int at) {
        const auto number = numbers.section(' ', at, at);
        return QString(R"({"numerator":"%1","denominator":"%2"})")
            .arg(number.section('/', 0, 0), number.section('/', 1));
    };
    const auto rest =
        from.startsWith('{')
            ? QString(R"("sources":[%1])").arg(from)
            : QString(R"("%1":"%2")").arg(from.section(' ', 0, 0), from.section(' ', 1));
    return answer.chopped(1) +
           QString(R"(,"conversion":{"currency":"EUR","rate":%1,"value":%2,%3}})")
               .arg(fraction(0), fraction(1), rest);
}

// Holds each request until the test answers it, and a cancelled one for a late answer.
struct ReviewPeer : ReviewTransport {
    QByteArrayList reviewReads, reviewWrites, previews; // the bodies
    QByteArrayList decisions;                           // each is one of the writes too
    QByteArray reviewBearer = timerAuthorization();
    bool reviewValid = true;    // every request came alone and from the session
    bool reviewWriting = false; // the last one was a Resume
    Completion reviewPending, reviewLate, previewPending, previewLate;
    Completion decisionPending, decisionLate;
    // #2114: the same for the credited support, which has a request of its own.
    QByteArrayList creditReads;
    Completion creditPending, creditLate;

    void readCredited(const QByteArray &authorization, const QByteArray &body,
                      Completion completion) override {
        creditReads << QByteArray(body.constData(), body.size());
        reviewValid &= !creditPending && authorization == reviewBearer;
        creditPending = std::move(completion);
    }
    // #1599: the refunds of a tip, whose request takes the place of that one.
    QStringList refundReads;
    void readHistory(const QByteArray &authorization, const QByteArray &body,
                     Completion completion) override {
        refundReads << QString::fromUtf8(body);
        reviewValid &= !creditPending && authorization == reviewBearer;
        creditPending = std::move(completion);
    }
    // Part 3A: and a preview of one.
    QStringList refundPreviews;
    void previewRefund(const QByteArray &authorization, const QByteArray &body,
                       Completion completion) override {
        refundPreviews << QString::fromUtf8(body);
        reviewValid &= !creditPending && authorization == reviewBearer;
        creditPending = std::move(completion);
    }
    // Part 3B: and its recording.
    QStringList refundRecords;
    void recordRefund(const QByteArray &authorization, const QByteArray &body,
                      Completion completion) override {
        refundRecords << QString::fromUtf8(body);
        reviewValid &= !creditPending && authorization == reviewBearer;
        creditPending = std::move(completion);
    }
    void cancelCredited() override { creditLate = std::exchange(creditPending, {}); }
    // #2108: and the exchange rates, with a request of their own beside it.
    QStringList rateReads;
    Completion ratePending, rateLate;
    void readRates(const QByteArray &authorization, const QByteArray &body,
                   Completion completion) override {
        rateReads << QString::fromUtf8(body);
        reviewValid &= !ratePending && authorization == reviewBearer;
        ratePending = std::move(completion);
    }
    // Part B: and its two commands, which take the place of a read.
    QByteArrayList rateCommands; // each as its route and its body
    void chooseRates(const QByteArray &authorization, const QByteArray &body,
                     Completion completion) override {
        holdRates("choose ", authorization, body, std::move(completion));
    }
    void refreshRates(const QByteArray &authorization, const QByteArray &body,
                      Completion completion) override {
        holdRates("refresh ", authorization, body, std::move(completion));
    }
    void holdRates(const QByteArray &route, const QByteArray &authorization, const QByteArray &body,
                   Completion completion) {
        rateCommands << route + body;
        reviewValid &= !ratePending && authorization == reviewBearer;
        ratePending = std::move(completion);
    }
    void cancelRates() override { rateLate = std::exchange(ratePending, {}); }
    static QJsonObject rateBody(const QByteArray &command) {
        return QJsonDocument::fromJson(command.mid(command.indexOf(' '))).object();
    }
    // Each command as "choose 0" with its revision, or "again" if it is the one before it byte for
    // byte. Otherwise it has a new ID and exactly its members, or it is "invalid".
    QStringList ratesAsked() const {
        QStringList asked, ids;
        QByteArray last;
        for (const auto &command : rateCommands) {
            const auto route = command.left(command.indexOf(' '));
            const auto body = rateBody(command);
            const auto id = body["operation_id"].toString(),
                       revision = body["expected_revision"].toString();
            QJsonObject wanted{{"operation_id", id}, {"expected_revision", revision}};
            if (route == "choose")
                wanted["source"] = "frankfurter_ecb";
            const bool right = body == wanted && command.count(':') == wanted.size() &&
                               id.size() == 32 && isOperation(id) && !ids.contains(id);
            asked << (command == last ? QString("again")
                      : right         ? QString::fromLatin1(route) + ' ' + revision
                                      : QString("invalid"));
            ids << id;
            last = command;
        }
        return asked;
    }
    // Answers the last command, or the cancelled one, with its ID and these other members.
    bool rateReceipt(const QString &others, bool late) {
        const auto id = rateBody(rateCommands.value(rateCommands.size() - 1)).value("operation_id");
        const auto body = R"({"operation_id":")" + id.toString() + R"(",)" + others.mid(1);
        return rateAnswer(reply(200, body.toUtf8()), late);
    }
    void readReview(const QByteArray &authorization, const QByteArray &body,
                    Completion completion) override {
        holdReview(false, authorization, body, std::move(completion));
    }
    void resumeReview(const QByteArray &authorization, const QByteArray &body,
                      Completion completion) override {
        holdReview(true, authorization, body, std::move(completion));
    }
    void previewReview(const QByteArray &authorization, const QByteArray &body,
                       Completion completion) override {
        previews << QByteArray(body.constData(), body.size());
        reviewValid &= alone(authorization);
        previewPending = std::move(completion);
    }
    // #1677: and of several at once.
    QStringList manyPreviews;
    void previewSeveral(const QByteArray &authorization, const QByteArray &body,
                        Completion completion) override {
        manyPreviews << QString::fromUtf8(body);
        reviewValid &= alone(authorization);
        previewPending = std::move(completion);
    }
    void decideReview(const QByteArray &authorization, const QByteArray &body,
                      Completion completion) override {
        decisions << QByteArray(body.constData(), body.size());
        reviewWrites << decisions.last();
        reviewValid &= alone(authorization);
        decisionPending = std::move(completion);
    }
    bool alone(const QByteArray &authorization) const {
        return !reviewPending && !previewPending && !decisionPending &&
               authorization == reviewBearer;
    }
    void holdReview(bool write, const QByteArray &authorization, const QByteArray &body,
                    Completion completion) {
        (write ? reviewWrites : reviewReads) << QByteArray(body.constData(), body.size());
        reviewValid &= alone(authorization);
        reviewWriting = write;
        reviewPending = std::move(completion);
    }
    void cancelReview() override {
        reviewLate = std::exchange(reviewPending, {});
        previewLate = std::exchange(previewPending, {});
        decisionLate = std::exchange(decisionPending, {});
    }
    bool previewAnswer(TransportResult result) { return deliverReview(previewPending, result); }
    bool decisionAnswer(TransportResult result) { return deliverReview(decisionPending, result); }
    bool creditAnswer(TransportResult result, bool late) {
        return deliverReview(late ? creditLate : creditPending, result);
    }
    bool rateAnswer(TransportResult result, bool late) {
        return deliverReview(late ? rateLate : ratePending, result);
    }
    bool deliverReview(Completion &to, TransportResult &result) {
        const auto pending = std::exchange(to, {});
        if (pending && reviewValid)
            pending(std::move(result));
        return pending && reviewValid;
    }
    bool reviewAnswer(TransportResult result, bool write = false) {
        if (reviewWriting != write)
            return false;
        const auto pending = std::exchange(reviewPending, {});
        if (pending && reviewValid)
            pending(std::move(result));
        return pending && reviewValid;
    }
};

} // namespace subathon::desktop::test
