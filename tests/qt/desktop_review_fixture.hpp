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

// The members of a Resume of this attempt, as "2 3 U1".
inline QJsonObject resumeOf(const QString &attempt, const QString &id) {
    const auto parts = attempt.split(' ');
    return {{"contribution_id", parts.value(0)},
            {"receipt_id", parts.value(1)},
            {"unit", parts.value(2)},
            {"operation_id", id}};
}
// The ID in a request that is exactly that, or nothing. No value holds a colon, so that a repeated
// member is counted.
inline QString resumeId(const QByteArray &body, const QString &attempt) {
    static const QRegularExpression hex(
        QRegularExpression::anchoredPattern("([0-9a-f]{2}){1,113}"));
    const auto object = QJsonDocument::fromJson(body).object();
    const auto id = object["operation_id"].toString();
    const bool exact = body.count(':') == 4 && object == resumeOf(attempt, id);
    return exact && hex.match(id).hasMatch() ? id : QString();
}
// The 200 that releases it.
inline QByteArray released(const QString &attempt, const QString &id) {
    auto echo = resumeOf(attempt, id);
    echo["status"] = "resumed";
    return QJsonDocument(echo).toJson(QJsonDocument::Compact);
}

// Holds each request until the test answers it, and a cancelled one for a late answer.
struct ReviewPeer : ReviewTransport {
    QByteArrayList reviewReads, reviewWrites, previews; // the bodies
    QByteArray reviewBearer = timerAuthorization();
    bool reviewValid = true;    // every request came alone and from the session
    bool reviewWriting = false; // the last one was a Resume
    Completion reviewPending, reviewLate, previewPending, previewLate;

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
        reviewValid &= !reviewPending && !previewPending && authorization == reviewBearer;
        previewPending = std::move(completion);
    }
    void holdReview(bool write, const QByteArray &authorization, const QByteArray &body,
                    Completion completion) {
        (write ? reviewWrites : reviewReads) << QByteArray(body.constData(), body.size());
        reviewValid &= !reviewPending && !previewPending && authorization == reviewBearer;
        reviewWriting = write;
        reviewPending = std::move(completion);
    }
    void cancelReview() override {
        reviewLate = std::exchange(reviewPending, {});
        previewLate = std::exchange(previewPending, {});
    }
    bool previewAnswer(TransportResult result) {
        const auto pending = std::exchange(previewPending, {});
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
