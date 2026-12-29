// SPDX-License-Identifier: GPL-3.0-or-later
#include "desktop_review_fixture.hpp"
#include "subathon/desktop/contribution_command_preview_model.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include <initializer_list>
#include <type_traits>

namespace {

using namespace subathon::desktop;
using namespace Qt::StringLiterals;

QJsonObject loadFixture(const char *fileName) {
    QFile file(QStringLiteral(SUBATHON_DESKTOP_CONTRIBUTION_FIXTURES "/") +
               QString::fromLatin1(fileName));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Cannot read contribution fixture %s", fileName);
    const auto document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        qFatal("Invalid contribution fixture %s", fileName);
    return document.object();
}

QString text(const QJsonValue &value) {
    if (!value.isString())
        qFatal("Expected a string in the contribution fixture");
    return value.toString();
}

bool absent(const QJsonValue &value) { return value.isUndefined() || value.isNull(); }

template <typename Decode>
auto optional(const QJsonValue &value, Decode decode)
    -> std::optional<std::invoke_result_t<Decode, QJsonValue>> {
    if (absent(value))
        return std::nullopt;
    return decode(value);
}

std::optional<QString> optionalText(const QJsonValue &value) { return optional(value, text); }

template <typename Decode>
auto entries(const QJsonValue &value, Decode decode)
    -> QList<std::invoke_result_t<Decode, QJsonValue>> {
    QList<std::invoke_result_t<Decode, QJsonValue>> result;
    for (const auto entry : value.toArray())
        result.append(decode(entry));
    return result;
}

QStringList strings(const QJsonValue &value) { return QStringList(entries(value, text)); }

QJsonValue record(const QJsonValue &catalog, const QJsonValue &key) {
    const auto value = catalog.toObject().value(text(key));
    if (value.isUndefined())
        qFatal("Missing contribution fixture record %s", qPrintable(text(key)));
    return value;
}

// Fixture tags use declaration order, as in the timer and milestone fake.
template <typename Enum>
Enum named(const QJsonValue &value, std::initializer_list<const char *> names) {
    int index = 0;
    for (const char *name : names) {
        if (text(value) == QLatin1StringView(name))
            return static_cast<Enum>(index);
        ++index;
    }
    qFatal("Unknown contribution fixture tag %s", qPrintable(text(value)));
}

ContributionSourceField sourceField(const QJsonValue &value) {
    const auto a = value.toArray();
    return {named<SourceVisibility>(a.at(0), {"Present", "Unknown", "Hidden"}),
            optionalText(a.at(1))};
}

ContributionEvent event(const QJsonValue &value) {
    const auto a = value.toArray();
    return {text(a.at(0)),         text(a.at(1)),         text(a.at(2)),          text(a.at(3)),
            text(a.at(4)),         strings(a.at(5)),      optionalText(a.at(6)),  text(a.at(7)),
            optionalText(a.at(8)), optionalText(a.at(9)), optionalText(a.at(10)), strings(a.at(11)),
            text(a.at(12))};
}

ContributionStates states(const QJsonValue &value) {
    const auto a = value.toArray();
    return {
        named<ContributionPayment>(a.at(0),
                                   {"Confirmed", "Unconfirmed", "Unknown", "NotApplicable"}),
        named<ContributionValuation>(a.at(1), {"Ready", "MissingRate"}),
        named<ContributionReviewState>(a.at(2), {"NotRequired", "Pending", "Accepted", "Rejected"}),
        named<ContributionApplication>(a.at(3), {"NotApplied", "Applied"}),
        named<ContributionReversal>(a.at(4), {"None", "Partial", "Full"}),
    };
}

ContributionMoney money(const QJsonValue &value) {
    const auto a = value.toArray();
    return {text(a.at(0)), text(a.at(1))};
}

MilestoneRelease release(const QJsonValue &value) {
    return named<MilestoneRelease>(value, {"Run", "Defer", "Skip"});
}

MilestoneGroupState groupState(const QJsonValue &value) {
    return named<MilestoneGroupState>(
        value, {"Queued", "Deferred", "Skipped", "Performed", "Held", "Interrupted"});
}

TimerRefundChoice overflow(const QJsonValue &value) {
    return named<TimerRefundChoice>(value, {"StopAtZero", "CarryDebt", "RequireReview"});
}

struct CommandExample {
    ContributionCommandRequest request;
    ContributionPreview preview;
    ContributionPreview current;
};

class Fixtures {
  public:
    const QJsonObject snapshots = loadFixture("snapshots.json");
    const QJsonObject commands = loadFixture("commands.json");

    QList<ContributionDetail> sample() const {
        return entries(snapshots.value("sample"),
                       [this](const QJsonValue &value) { return detail(value.toObject()); });
    }

    ContributionDetail taggedDetail(const QString &tag) const {
        for (const auto value : snapshots.value("sample").toArray()) {
            const auto item = value.toObject();
            if (item.value("tag") == tag)
                return detail(item);
        }
        qFatal("Missing contribution snapshot %s", qPrintable(tag));
    }

    QStringList commandTags() const {
        return commands.value("review").toObject().keys() +
               commands.value("reversal").toObject().keys();
    }

    CommandExample command(const QString &tag) const {
        const auto review = commands.value("review");
        if (review.toObject().contains(tag))
            return reviewExample(record(review, tag).toObject());
        return reversalExample(record(commands.value("reversal"), tag).toObject());
    }

    ContributionCommandResult result(const QString &tag, const ContributionPreview &current) const {
        const auto a = record(commands.value("results"), tag).toArray();
        const auto outcome =
            named<ContributionCommandOutcome>(a.at(0), {"Current", "Rejected", "Stale"});
        const auto conflict = optional(a.at(3), [&](const QJsonValue &revision) {
            return ContributionConflict{static_cast<quint64>(revision.toInteger()), current};
        });
        return {outcome, optional(a.at(1), [](const QJsonValue &v) { return v.toInt(); }),
                text(a.at(2)), conflict};
    }

  private:
    ContributionRate rate(const QJsonValue &key) const {
        const auto a = record(snapshots.value("rates"), key).toArray();
        return {text(a.at(0)), text(a.at(1)), text(a.at(2)), text(a.at(3)),
                text(a.at(4)), text(a.at(5)), text(a.at(6)), optionalText(a.at(7))};
    }

    std::optional<ContributionRate> optionalRate(const QJsonValue &key) const {
        return optional(key, [this](const QJsonValue &id) { return rate(id); });
    }

    std::optional<ContributionOverride> calculationOverride(const QJsonValue &key) const {
        return optional(key, [this](const QJsonValue &id) {
            const auto a = record(snapshots.value("overrides"), id).toArray();
            return ContributionOverride{text(a.at(0)), text(a.at(1)), text(a.at(2)),
                                        optionalRate(a.at(3))};
        });
    }

    ContributionEffect effect(const QJsonValue &key) const {
        const auto a = record(snapshots.value("effects"), key).toArray();
        return {text(a.at(0)),         text(a.at(1)),          text(a.at(2)),
                text(a.at(3)),         text(a.at(4)),          text(a.at(5)),
                text(a.at(6)),         text(a.at(7)),          optionalText(a.at(8)),
                optionalText(a.at(9)), optionalText(a.at(10)), optionalText(a.at(11))};
    }

    QList<ContributionEffect> effects(const QJsonValue &keys) const {
        return entries(keys, [this](const QJsonValue &key) { return effect(key); });
    }

    ContributionDetail detail(const QJsonObject &o) const {
        const auto source = o.value("source").toArray();
        const auto calc = o.value("calculation").toObject();
        return {{text(o.value("id")), event(o.value("event")), sourceField(source.at(0)),
                 sourceField(source.at(1)), sourceField(source.at(2)), states(o.value("states"))},
                {strings(calc.value("matched")), strings(calc.value("excluded")),
                 strings(calc.value("modifiers")), optionalRate(calc.value("rate")),
                 calculationOverride(calc.value("override")), effects(calc.value("intended"))},
                effects(o.value("applied"))};
    }

    ContributionReviewPreview reviewPreview(const QJsonValue &items, const QJsonValue &actor,
                                            const QJsonValue &revision) const {
        const auto projections = entries(items, [this](const QJsonValue &key) {
            const auto a = record(commands.value("reviewItems"), key).toArray();
            const auto milestones = entries(a.at(3), [](const QJsonValue &v) {
                const auto group = v.toArray();
                return MilestoneGroupDisposition{text(group.at(0)), groupState(group.at(1))};
            });
            return ContributionReviewItem{text(a.at(0)), states(a.at(1)), effects(a.at(2)),
                                          milestones, strings(a.at(4))};
        });
        return {text(actor), entries(commands.value("releaseOptions"), release), projections,
                calculationOverride(revision)};
    }

    CommandExample reviewExample(const QJsonObject &o) const {
        const auto releases = entries(o.value("releases"), [](const QJsonValue &v) {
            const auto a = v.toArray();
            return ContributionMilestoneChoice{text(a.at(0)), release(a.at(1))};
        });
        const auto mode = optional(o.value("mode"), [](const QJsonValue &v) {
            return named<ContributionAcceptanceMode>(v, {"Normal", "Silent"});
        });
        const ReviewContributions decision{
            strings(o.value("ids")),
            named<ContributionReviewDecision>(o.value("decision"), {"Accept", "Reject"}), mode,
            releases, calculationOverride(o.value("override"))};
        return {
            {text(o.value("op")), static_cast<quint64>(o.value("revision").toInteger()), decision},
            reviewPreview(o.value("items"), commands.value("reviewActor"),
                          o.value("previewOverride")),
            reviewPreview(o.value("current"), commands.value("currentActor"), {})};
    }

    ContributionReversalPreview reversalPreview(const QJsonObject &terms, const QJsonObject &o,
                                                const ReverseContribution &decision,
                                                const QJsonObject &groups) const {
        auto projections = entries(terms.value("scoreAndCount"), [this](const QJsonValue &v) {
            const auto a = v.toArray();
            return ContributionReversalEffect{effect(a.at(0)), text(a.at(1)), text(a.at(2)),
                                              text(a.at(3))};
        });
        const auto time = terms.value("timeAmounts").toArray();
        projections.prepend(
            {effect(o.value("time")), text(time.at(0)), text(time.at(1)), text(time.at(2))});
        const auto debt = o.value("debt").toArray();
        const auto completed = entries(groups.value("completed"), [](const QJsonValue &v) {
            const auto a = v.toArray();
            return ContributionRetainedMilestone{text(a.at(0)),
                                                 {text(a.at(1)), groupState(a.at(2))},
                                                 text(a.at(3)),
                                                 strings(a.at(4)),
                                                 strings(a.at(5))};
        });
        const auto holds = entries(groups.value("holds"), [](const QJsonValue &v) {
            const auto a = v.toArray();
            return MilestoneReviewHold{text(a.at(0)), text(a.at(1))};
        });
        return {text(terms.value("credit")),
                text(terms.value("event")),
                money(terms.value("originalMoney")),
                optionalRate(terms.value("rate")),
                decision,
                projections,
                {text(debt.at(0)), text(debt.at(1))},
                completed,
                holds,
                strings(groups.value("waiting"))};
    }

    CommandExample reversalExample(const QJsonObject &o) const {
        const auto terms = record(commands.value("terms"), o.value("terms")).toObject();
        const auto groups = record(commands.value("achievements"), o.value("groups")).toObject();
        const ReverseContribution decision{
            text(terms.value("contribution")),
            named<ContributionRefundExtent>(terms.value("extent"), {"Partial", "Full"}),
            money(terms.value("refund")), overflow(o.value("overflow")),
            named<MilestoneRefund>(o.value("policy"), {"Continue", "Review", "Skip"})};
        const auto current = terms.value("current").toObject();
        auto currentDecision = decision;
        currentDecision.overflow = overflow(current.value("overflow"));
        return {
            {text(o.value("op")), static_cast<quint64>(o.value("revision").toInteger()), decision},
            reversalPreview(terms, o, decision, groups),
            reversalPreview(terms, current, currentDecision, groups)};
    }
};

QList<ContributionSummary> summaries(const QList<ContributionDetail> &sample) {
    QList<ContributionSummary> result;
    for (const auto &detail : sample)
        result.append(detail.summary);
    return result;
}

class ScriptedSource final : public ContributionCommandSource {
  public:
    ScriptedSource(ContributionPreview shown, ContributionCommandResult reply)
        : shown_(std::move(shown)), reply_(std::move(reply)) {}

    ScriptedSource(QList<ContributionPreview> previews, ContributionCommandResult reply)
        : reply_(std::move(reply)), previews_(std::move(previews)) {}

    ContributionPreview preview(const ContributionCommandRequest &request) override {
        previewRequests.append(request);
        if (!previews_.isEmpty())
            return previews_.takeFirst();
        return shown_;
    }

    ContributionCommandResult result(const ContributionCommandRequest &request) override {
        resultRequests.append(request);
        return reply_;
    }

    QList<ContributionCommandRequest> previewRequests;
    QList<ContributionCommandRequest> resultRequests;

  private:
    ContributionPreview shown_;
    ContributionCommandResult reply_;
    QList<ContributionPreview> previews_;
};

// #416: what the page G shows, a line for each contribution.
const QString kArrival = " / rules.arrival_utc_ms 1 January 1970, 00:00:01 (UTC+0) / ";
const QString kCheer =
    "provider.twitch rules.cheer / guided.bits 250 / rules.name Ada" + kArrival + "review.unknown";
const QString kShownG = kCheer + "\nreview.tip / rules.tip_amount 4.20 USD / rules.name Viewer" +
                        kArrival +
                        "rules.payment_evidence provider.unknown / review.evidence_review_required"
                        " / review.settlement_review_required / review.settlement_record_only"
                        " / review.missing_rate / review.paused";

struct ReviewRig : test::TimerRig, test::ReviewPeer {
    ReviewModel model{[] { return QTimeZone(QTimeZone::UTC); }};

    explicit ReviewRig(const QString &capability = test::kReview)
        : TimerRig(test::negotiatedWith({"api.login.v1", capability})) {
        QLocale::setDefault(QLocale::English);
        model.bind(connection, login, *this);
    }
    // Opens the page after the sign-in, or also shows G and refreshes. Then what is shown, or what
    // is missing.
    QString begin(bool refreshes = false) {
        signIn();
        if (login.state() != LoginModel::State::SignedIn || !reviewReads.isEmpty())
            return "no sign-in, or a read before the page";
        if (!model.offered())
            return "the list is not offered";
        model.enter();
        if (refreshes && page(test::kHeldG) == kShownG)
            model.refresh();
        return reads() == QString(refreshes ? "null null" : "null") ? shown() : "wrong reads";
    }
    QString page(const QString &body) { return answer(test::reply(200, body.toUtf8())); }
    QString answer(TransportResult result) {
        return reviewAnswer(std::move(result)) ? shown() : "no valid read";
    }
    // After which receipt each read asked, as sent.
    QString reads() const {
        return QString(reviewReads.join(' ')).remove(R"({"after_receipt_id":)").remove('}');
    }
    // The state or each contribution with its lines.
    QString shown() const {
        QStringList rows{model.statusId()};
        for (const auto &row : model.rows()) {
            QStringList lines;
            for (const auto &line : row.toList()) {
                const auto at = [map = line.toMap()](const char *key) {
                    return map[key].toString();
                };
                lines << (at("caption") + ' ' + at("word") + at("text")).trimmed();
            }
            rows << lines.join(" / ");
        }
        return rows.join('\n').trimmed();
    }
};

class DesktopContributionTests : public QObject {
    Q_OBJECT

  private slots:
    // #416: rows A1-A8 are the table of the brief.
    void ReviewA1_open() {
        ReviewRig other("api.contribution-review.v10");
        QCOMPARE(other.begin(), "the list is not offered");
        other.model.enter();
        QCOMPARE(other.reads(), "");
        ReviewRig r;
        QCOMPARE(r.begin(), "overlay.running");
        QCOMPARE(r.page(test::kHeldG), kShownG);
    }

    void ReviewA2_pages() {
        const QString paused = "5.04 USD refund_coverage_unverified paused";
        const auto tip = "review.tip / rules.tip_amount 5.04 USD / rules.name %1" + kArrival +
                         "review.reported / review.paused";
        QStringList rows;
        for (int id = 0; id < 16; ++id)
            rows << test::held(QString("%1 %2").arg(id).arg(id + 1), "tip", paused);
        ReviewRig r;
        QCOMPARE(r.begin(), "overlay.running");
        QCOMPARE(r.page(test::heldPage(rows, R"("16")")),
                 QStringList(16, tip.arg("Ada")).join('\n'));
        r.model.next();
        r.model.next();
        QCOMPARE(r.reads(), R"(null "16")");
        QCOMPARE(r.page(test::heldPage({test::held("16 17", "tip", paused, "Bea")})),
                 tip.arg("Bea"));
        QVERIFY(!r.model.canNext());
        r.model.next();
        r.model.refresh();
        QCOMPARE(r.reads(), R"(null "16" null)");
        QCOMPARE(r.page(test::heldPage({})), "review.empty");
    }

    void ReviewA3_shortPage() {
        ReviewRig r;
        QCOMPARE(r.begin(), "overlay.running");
        QCOMPARE(r.page(test::heldPage({test::held("0 9007199254740993", "cheer", "250")},
                                       R"("9007199254740993")")),
                 kCheer);
        r.model.next();
        QCOMPARE(r.page(test::heldPage({})), "overlay.running");
        QCOMPARE(r.reads(), R"(null "9007199254740993" null)");
        QCOMPARE(r.page(test::heldPage({test::held("4 5", "gift_bundle", "3")})),
                 "provider.twitch rules.gift_bundle / rules.gift_count 3 / rules.name Ada" +
                     kArrival + "review.unknown");
    }

    // A4 is G with one piece replaced, A5 a refusal.
    void ReviewA4A5_refused_data() {
        QTest::addColumn<HttpReply>("answer");
        QTest::addColumn<QString>("expected");
        const auto damaged = [](const char *tag, const QString &piece, const QString &damage) {
            if (test::kHeldG.count(piece) != 1)
                qFatal("G does not hold one %s", qPrintable(piece));
            const auto body = QString(test::kHeldG).replace(piece, damage).toUtf8();
            QTest::newRow(tag) << test::reply(200, body) << "review.unavailable";
        };
        const QString one = R"("evidence_review_required")",
                      two = R"("settlement_review_required")";
        const auto all = one + ',' + two + R"(,"settlement_record_only","missing_rate","paused")";
        damaged("A4 receipt 01", R"("receipt_id":"2")", R"("receipt_id":"01")");
        damaged("A4 next 1", R"(_receipt_id":null)", R"(_receipt_id":"1")");
        damaged("A4 U1 beside false", R"(null,"tip")", R"("U1","tip")");
        damaged("A4 0e9", "4.20", "0e9");
        damaged("A4 2, 1", all, two + ',' + one);
        damaged("A4 1, 1", all, one + ',' + one);
        QTest::newRow("A5 401") << test::reply(401, {}, {}) << "";
        QTest::newRow("A5 403") << test::reply(403, {}, {}) << "elements.denied";
        QTest::newRow("A5 503") << test::unavailable() << "review.unavailable";
    }
    void ReviewA4A5_refused() {
        QFETCH(HttpReply, answer);
        QFETCH(QString, expected);
        ReviewRig r;
        QCOMPARE(r.begin(true), "overlay.running");
        QCOMPARE(r.answer(answer), expected);
        const bool stays = answer.status != 401;
        QCOMPARE(r.login.state() == LoginModel::State::SignedIn, stays);
        QVERIFY(r.model.offered() == stays && r.model.canRefresh() == stays);
        r.model.next();
        QVERIFY(!r.model.canNext() && r.reads() == "null null");
    }

    void ReviewA6_loss_data() {
        QTest::addColumn<bool>("again");
        QTest::newRow("offered again") << true;
        QTest::newRow("withdrawn") << false;
    }
    void ReviewA6_loss() {
        QFETCH(bool, again);
        ReviewRig r;
        QCOMPARE(r.begin(true), "overlay.running");
        r.server.replies.clear();
        QCOMPARE(r.answer(TransportFailure{}), "");
        r.model.refresh();
        QVERIFY(r.model.offered() && !r.model.canRefresh() && r.reads() == "null null");
        r.server.replies = {
            test::negotiatedWith({"api.login.v1", again ? test::kReview : QString("x")})};
        r.reconnect.advance(std::chrono::milliseconds(2000));
        QCOMPARE(r.connection.state(), ConnectionState::Connected);
        QCOMPARE(r.model.offered(), again);
        QCOMPARE(r.reads(), again ? "null null null" : "null null");
        QCOMPARE(r.page(test::kHeldG), again ? kShownG : QString("no valid read"));
        if (!again)
            return;
        // The next loss is followed by one read. If that is lost too, only the owner reads again.
        r.model.refresh();
        QCOMPARE(r.answer(TransportFailure{}), "overlay.running");
        QCOMPARE(r.reads(), "null null null null null");
        QCOMPARE(r.answer(TransportFailure{}), "review.unavailable");
        QCOMPARE(r.reads(), "null null null null null");
        r.model.refresh();
        QCOMPARE(r.reads(), "null null null null null null");
    }

    void ReviewA7_late_data() {
        QTest::addColumn<HttpReply>("late");
        QTest::newRow("401") << test::reply(401, {}, {});
        QTest::newRow("G") << test::reply(200, test::kHeldG.toUtf8());
    }
    void ReviewA7_late() {
        QFETCH(HttpReply, late);
        ReviewRig r;
        QCOMPARE(r.begin(true), "overlay.running");
        r.model.leave();
        const auto cancelled = r.reviewLate;
        QVERIFY(cancelled && r.shown().isEmpty());
        r.model.enter();
        QCOMPARE(r.reads(), "null null null");
        cancelled(late);
        QCOMPARE(r.login.state(), LoginModel::State::SignedIn);
        QCOMPARE(r.shown(), "overlay.running");
        QCOMPARE(r.page(test::kHeldG), kShownG);
        r.login.invalidateSession();
        QVERIFY(!r.model.offered() && r.shown().isEmpty());
    }

    // The open attempt beside this reason only checks the decoder; no server has such a history.
    void ReviewA8_unfamiliar() {
        const QChar e(0xE9), more(0x2026);
        const auto page = [&](const QString &reason) {
            return test::heldPage(
                {test::held("0 1", "tip", "1.20e+2 EUR refund_coverage_unverified " + reason,
                            QString(81, e), "U4294967295")});
        };
        ReviewRig r;
        QCOMPARE(r.begin(), "overlay.running");
        QCOMPARE(r.page(page("valuation_unresolved")),
                 "review.tip / rules.tip_amount 1.20e+2 EUR / rules.name " + QString(80, e) + more +
                     kArrival +
                     "review.reported / review.valuation_unresolved / review.interrupted");
        r.model.refresh();
        QCOMPARE(r.page(page("new_reason")), "review.unknown");
    }

    void listProjection() {
        const auto sample = fixtures_.sample();
        ContributionListModel model;
        model.acceptSnapshot(sample);
        QCOMPARE(model.rows(), summaries(sample));
        QCOMPARE(model.detail(u"contrib-missing"_s), std::nullopt);
    }

    void detailProjection_data() {
        QTest::addColumn<QString>("tag");
        for (const auto *tag :
             {"applied", "pending", "accepted-held", "rejected", "partial", "full"})
            QTest::newRow(tag) << QString::fromLatin1(tag);
        QTest::newRow("pending-planned") << u"pending-planned"_s;
    }

    void detailProjection() {
        QFETCH(QString, tag);
        const auto expected = fixtures_.taggedDetail(tag);
        ContributionListModel model;
        model.acceptSnapshot(fixtures_.sample());
        QCOMPARE(model.detail(expected.summary.id), std::optional(expected));
    }

    void commandProjection_data() {
        QTest::addColumn<QString>("commandTag");
        for (const auto &tag : fixtures_.commandTags())
            QTest::newRow(qPrintable(tag)) << tag;
    }

    void commandProjection() {
        QFETCH(QString, commandTag);
        submit(commandTag, u"current"_s);
    }

    void previewReplacement_data() {
        QTest::addColumn<bool>("submitBeforeReplacement");
        QTest::newRow("latest-preview") << false;
        QTest::newRow("preview-clears-result") << true;
    }

    void previewReplacement() {
        QFETCH(bool, submitBeforeReplacement);
        const auto first = fixtures_.command(u"batch-normal"_s);
        const auto second = fixtures_.command(u"single-reject"_s);
        const auto reply = submitBeforeReplacement ? fixtures_.result(u"stale"_s, first.current)
                                                   : fixtures_.result(u"current"_s, second.current);
        ScriptedSource source(QList{first.preview, second.preview}, reply);
        ContributionCommandPreviewModel model(source);

        model.showPreview(first.request);
        if (submitBeforeReplacement) {
            model.requestResult();
            QCOMPARE(model.result(), std::optional(reply));
        }
        model.showPreview(second.request);
        if (!submitBeforeReplacement)
            model.requestResult();

        const QList previewRequests{first.request, second.request};
        const QList resultRequests{submitBeforeReplacement ? first.request : second.request};
        QCOMPARE(source.previewRequests, previewRequests);
        QCOMPARE(source.resultRequests, resultRequests);
        QCOMPARE(model.preview(), std::optional(second.preview));
        if (submitBeforeReplacement)
            QCOMPARE(model.result(), std::nullopt);
    }

    void scriptedFailure_data() {
        QTest::addColumn<QString>("commandTag");
        QTest::addColumn<QString>("resultTag");
        for (const auto &command : fixtures_.commandTags()) {
            for (const auto &result : {u"rejected"_s, u"forbidden"_s, u"stale"_s})
                QTest::newRow(qPrintable(command + u'-' + result)) << command << result;
        }
    }

    void scriptedFailure() {
        QFETCH(QString, commandTag);
        QFETCH(QString, resultTag);
        submit(commandTag, resultTag);
    }

  private:
    void submit(const QString &commandTag, const QString &resultTag) {
        const auto sample = fixtures_.sample();
        ContributionListModel list;
        list.acceptSnapshot(sample);
        const auto example = fixtures_.command(commandTag);
        const auto reply = fixtures_.result(resultTag, example.current);
        ScriptedSource source(example.preview, reply);
        ContributionCommandPreviewModel model(source);

        model.showPreview(example.request);
        const auto before = model.preview();
        QCOMPARE(before, std::optional(example.preview));
        QCOMPARE(source.previewRequests, QList{example.request});
        QVERIFY(source.resultRequests.isEmpty());
        QVERIFY(!model.result().has_value());

        model.requestResult();
        QCOMPARE(source.resultRequests, QList{example.request});
        QCOMPARE(model.result(), std::optional(reply));
        QCOMPARE(model.preview(), before);
        QCOMPARE(source.previewRequests, QList{example.request});
        QCOMPARE(list.rows(), summaries(sample));
        for (const auto &detail : sample)
            QCOMPARE(list.detail(detail.summary.id), std::optional(detail));
    }

    const Fixtures fixtures_;
};

} // namespace

QTEST_GUILESS_MAIN(DesktopContributionTests)
#include "desktop_contribution_tests.moc"
