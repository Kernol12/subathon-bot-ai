// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/review_model.hpp"

namespace subathon::desktop::test {

inline const QString kReview = QStringLiteral("api.contribution-review.v1");

// #416: a contribution of the list that arrived at 1000, as the server spells it: its IDs as "0 1",
// its amount as "250" or for a tip as "4.20 USD unclassified paused,missing_rate", its open unit.
inline QString held(const QString &ids, const QString &kind, const QString &amount,
                    const QString &name = "Ada", const QString &unit = {}) {
    const auto quoted = [](const QString &text) { return '"' + text + '"'; };
    const auto part = [&](int at) { return quoted(amount.section(' ', at, at)); };
    const QString tip =
        R"(,"tip":{"amount":%1,"currency":%2,"settlement_reason":%3,"reasons":[%4]})";
    const bool isTip = kind == u"tip", open = !unit.isEmpty();
    return QString(R"({"contribution_id":"%1","receipt_id":"%2","kind":"%3","amount":%4,)"
                   R"("arrival_utc_ms":"1000","supporter_name":"%5","needs_resume":%6,)"
                   R"("resume_unit":%7%8})")
        .arg(ids.section(' ', 0, 0), ids.section(' ', 1), kind,
             isTip ? QString("null") : quoted(amount), name, QString(open ? "true" : "false"),
             open ? quoted(unit) : QString("null"),
             isTip ? tip.arg(part(0), part(1), part(2), part(3).replace(",", R"(",")"))
                   : QString());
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

// Holds each read until the test answers it, and a cancelled one for a late answer.
struct ReviewPeer : ReviewTransport {
    QByteArrayList reviewReads; // the bodies
    bool reviewValid = true;    // every read came alone and from the session
    Completion reviewPending, reviewLate;

    void readReview(const QByteArray &authorization, const QByteArray &body,
                    Completion completion) override {
        reviewReads << QByteArray(body.constData(), body.size());
        reviewValid &= !reviewPending && authorization == timerAuthorization();
        reviewPending = std::move(completion);
    }
    void cancelReview() override { reviewLate = std::exchange(reviewPending, {}); }
    bool reviewAnswer(TransportResult result) {
        const auto pending = std::exchange(reviewPending, {});
        if (pending && reviewValid)
            pending(std::move(result));
        return pending && reviewValid;
    }
};

} // namespace subathon::desktop::test
