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

// What P shows, and what can be pressed on it.
const QString kTip = "review.tip / rules.tip_amount 5.04 USD / rules.name Ada" + kArrival;
const QString kAutoCheer = "provider.twitch rules.cheer / guided.bits 250 / rules.name Ada" +
                           kArrival + "review.credit_interrupted";
const QString kAutoTip = kTip + "review.reported / review.credit_interrupted";
const QString kShownP = "provider.twitch rules.gift_bundle / rules.gift_count 3 / rules.name Ada" +
                        kArrival + "review.unknown / review.interrupted\n" + kAutoCheer + "\n" +
                        kAutoTip + " | ";
const QString kPressP = "refresh, next, resume 1, resume 2", kWaiting = "overlay.running | ";
const QString kUnsure = "review.empty | review.resume_unsure, refresh";

// The tip whose Accept was cut off, once that attempt has ended, and what follows on both lists.
const QString kHeldTip = "review.tip / rules.tip_amount 4.20 EUR / rules.name Ada" + kArrival +
                         "review.reported / review.settlement_review_required / review.paused",
              kOpenTip = kHeldTip + " / review.interrupted | ";
using Tally = QList<qsizetype>;

// What a card says while its preview is on its way, if that is no use, and for the example.
const QString kAsking = " | overlay.running", kUseless = ", calculate | review.no_preview",
              kReady = "review.estimate / guided.change +0:00:02 / review.repaid 0:00:00"
                       " / guided.limited 0:00:03 / guided.score +2.5 / review.crossings 1\n2",
              kPaused = "review.count_paused", kReported = "review.count_reported";

// Each read of the list as it is sent: from the start, and after a receipt.
const QByteArray kN = R"({"after_receipt_id":null})";
QByteArray after(const QByteArray &receipt) { return "{\"after_receipt_id\":\"" + receipt + "\"}"; }

// The text with its only `piece` replaced.
QString with(QString text, const QString &piece, const QString &other) {
    if (text.count(piece) != 1)
        qFatal("not exactly one %s", qPrintable(piece));
    return text.replace(piece, other);
}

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
        return reviewReads == QByteArrayList(refreshes ? 2 : 1, kN) ? shown() : "wrong reads";
    }
    QString page(const QString &body) { return answer(test::reply(200, body.toUtf8())); }
    QString answer(TransportResult result) {
        return reviewAnswer(std::move(result)) ? shown() : "no valid read";
    }
    // Opens the page with P. Then everything on it.
    QString openP() {
        if (const auto opened = begin(); opened != u"overlay.running")
            return opened;
        page(test::kHeldP);
        return all();
    }
    // Asks for this row and confirms twice, which sends exactly this attempt once, with a new ID.
    bool resume(int row, const QString &attempt, bool acceptance = false) {
        const auto before = reviewWrites.size();
        acceptance ? model.askRelease(row) : model.ask(row);
        model.confirm();
        model.confirm();
        if (reviewWrites.size() != before + 1 || !reviewWriting || !reviewValid)
            return false;
        ids << test::resumeId(reviewWrites.last(), attempt);
        return !ids.last().isEmpty() && ids.count(ids.last()) == 1;
    }
    // Resumes the tip of P. Nothing is sent before its confirmation, and nothing else after it.
    QString resumeTip() {
        const auto opened = openP();
        if (opened != kShownP + kPressP) // or with a question
            return "not the page P: " + opened;
        model.confirm();
        for (const int row : {0, 2}) { // the first is not automatic
            model.ask(row);
            if (row == 2)
                model.dismiss();
            model.confirm();
        }
        if (!reviewWrites.isEmpty() || !resume(2, "2 3 U1"))
            return opened;
        model.refresh();
        model.next();
        return !resume(2, "2 3 U1") && reviewWrites.size() == 1 ? all() : "more than one Resume";
    }
    // Opens the page with the tip and ends its attempt. Then everything on it.
    QString endTip() {
        if (const auto opened = begin(); opened != u"overlay.running")
            return opened;
        page(test::heldTip("U1"));
        if (const auto listed = whole(); listed != kOpenTip + "refresh, end 0")
            return listed;
        return resume(0, "0 1 U1", true) ? whole() : "not one Resume";
    }
    QString answerResume(TransportResult result) {
        return reviewAnswer(std::move(result), true) ? all() : "no valid Resume";
    }
    // Opens the page with this body, then this card. Then what the card says, or what is wrong.
    QString openCard(const QString &body, int row) {
        if (const auto opened = begin(); opened != u"overlay.running")
            return opened;
        page(body);
        if (!model.previewable().contains(row))
            return QString("no preview is offered on %1").arg(row);
        model.openPreview(row);
        return reviewReads == QByteArrayList{kN} && previews.isEmpty() ? card() : "a request";
    }
    // Presses these choices, as "SP", and calculates the open card. That sends exactly `asked`,
    // once, and until its answer nothing else. Then what the card says.
    QString calculate(const QString &presses, const QString &asked, int writes = 0) {
        const auto list = shown();
        const auto sent = previews.size(), reads = reviewReads.size();
        for (const QChar press : presses) {
            model.choose(press == u'P' ? kPaused : kReported);
            if (previews.size() != sent || reviewReads.size() != reads ||
                reviewWrites.size() != writes)
                return "a choice sent something";
        }
        model.calculate();
        const auto waiting = card();
        model.calculate();
        model.refresh();
        model.next();
        model.choose(kPaused);
        model.choose(kReported);
        const bool once = previews.size() == sent + 1 && previewPending && reviewValid &&
                          test::previewAsked(previews.last()) == asked;
        const bool alone = reviewReads.size() == reads && reviewWrites.size() == writes &&
                           shown() == list && card() == waiting && !model.canRefresh();
        return once && alone ? waiting : "not this preview alone";
    }
    QString answerCard(TransportResult result) {
        return previewAnswer(std::move(result)) ? card() : "no valid preview";
    }
    QString answerCard(const QString &body) { return answerCard(test::reply(200, body.toUtf8())); }
    // The open card: its choices, as "P+" if it is on, whether it can be calculated, and what it
    // says of its preview.
    QString card() const {
        if (model.previewed() == -1)
            return {};
        QString text = QString("card %1").arg(model.previewed());
        for (const auto &choice : model.choices()) {
            const auto word = choice.toMap()["word"].toString();
            text += word == kPaused ? " P" : word == kReported ? " S" : " ?";
            text += choice.toMap()["on"].toBool() ? '+' : '-';
        }
        return text + (model.canCalculate() ? ", calculate | " : " | ") +
               linesOf({}, {QVariant(model.detail())});
    }
    // What is shown, then the notice and what can be pressed.
    QString all() const {
        QStringList rest{model.noticeId(), model.canRefresh() ? "refresh" : "",
                         model.canNext() ? "next" : ""};
        for (const int row : model.resumable())
            rest << QString("resume %1").arg(row);
        if (model.asked() != -1)
            rest << QString("asked %1").arg(model.asked());
        rest.removeAll(QString());
        return shown() + " | " + rest.join(", ");
    }
    // The same with the rows whose attempt can be ended and those that can be previewed.
    QString whole() const {
        auto text = all();
        for (const int row : model.releasable())
            text += QString(", end %1").arg(row);
        for (const int row : model.previewable())
            text += QString(", preview %1").arg(row);
        return text;
    }
    // How many reads from the start, Resumes and previews were sent, or nothing if one is wrong.
    Tally tally() const {
        const bool valid = reviewValid && reviewReads.count(kN) == reviewReads.size();
        return valid ? Tally{reviewReads.size(), reviewWrites.size(), previews.size()} : Tally{};
    }
    QStringList ids; // of every Resume
    // The state or each contribution with its lines.
    QString shown() const { return linesOf(model.statusId(), model.rows()); }
    static QString linesOf(const QString &status, const QVariantList &list) {
        QStringList rows{status};
        for (const auto &row : list) {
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
using Way = std::function<void(ReviewRig &)>;

class DesktopContributionTests : public QObject {
    Q_OBJECT

  private slots:
    // #416: rows A1-A8 are the table of the brief.
    void ReviewA1_open() {
        ReviewRig other("api.contribution-review.v10");
        QCOMPARE(other.begin(), "the list is not offered");
        other.model.enter();
        QCOMPARE(other.reviewReads, QByteArrayList{});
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
        QCOMPARE(r.reviewReads, (QByteArrayList{kN, after("16")}));
        QCOMPARE(r.page(test::heldPage({test::held("16 17", "tip", paused, "Bea")})),
                 tip.arg("Bea"));
        QVERIFY(!r.model.canNext());
        r.model.next();
        r.model.refresh();
        QCOMPARE(r.reviewReads, (QByteArrayList{kN, after("16"), kN}));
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
        QCOMPARE(r.reviewReads, (QByteArrayList{kN, after("9007199254740993"), kN}));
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
        QVERIFY(!r.model.canNext() && r.reviewReads == QByteArrayList(2, kN));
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
        QVERIFY(r.model.offered() && !r.model.canRefresh());
        QCOMPARE(r.reviewReads, QByteArrayList(2, kN));
        r.server.replies = {
            test::negotiatedWith({"api.login.v1", again ? test::kReview : QString("x")})};
        r.reconnect.advance(std::chrono::milliseconds(2000));
        QCOMPARE(r.connection.state(), ConnectionState::Connected);
        QCOMPARE(r.model.offered(), again);
        QCOMPARE(r.reviewReads, QByteArrayList(again ? 3 : 2, kN));
        QCOMPARE(r.page(test::kHeldG), again ? kShownG : QString("no valid read"));
        if (!again)
            return;
        // The next loss is followed by one read. If that is lost too, only the owner reads again.
        r.model.refresh();
        QCOMPARE(r.answer(TransportFailure{}), "overlay.running");
        QCOMPARE(r.reviewReads, QByteArrayList(5, kN));
        QCOMPARE(r.answer(TransportFailure{}), "review.unavailable");
        QCOMPARE(r.reviewReads, QByteArrayList(5, kN));
        r.model.refresh();
        QCOMPARE(r.reviewReads, QByteArrayList(6, kN));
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
        QCOMPARE(r.reviewReads, QByteArrayList(3, kN));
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
        QCOMPARE(r.reviewReads, QByteArrayList(2, kN));
        QCOMPARE(r.page(page("new_reason")), "review.unknown");
    }

    // The next part of #416: rows M1-M5 are the table of its brief. M1 is a row with each kind of
    // interruption after an ordinary Cheer, M2 one change of its automatic tip.
    void ReviewM1M2_automatic_data() {
        QTest::addColumn<QString>("row");
        QTest::addColumn<QString>("lines"); // or empty: the page is refused
        const QString reported = "5.04 USD refund_coverage_unverified",
                      late = " / review.interrupted",
                      unclear = kTip + "rules.payment_evidence provider.unknown / review.paused",
                      paused = kTip + "review.reported / review.paused";
        const QHash<QString, QString> possible{
            {"250, false null", kCheer},
            {"250, true U1", kCheer + late},
            {"250, true U1 true", kAutoCheer},
            {reported + ", true U1 true", kAutoTip},
            {reported + " paused, false null", paused},
            {reported + " paused, true U1", paused + late},
            {"5.04 USD unclassified paused, false null", unclear},
            {"5.04 USD unclassified paused, true U1", unclear + late}};
        for (const QString &amount :
             {QString("250"), reported, reported + " paused", QString("5.04 USD unclassified"),
              QString("5.04 USD unclassified paused")})
            for (const QString pair : {"false null", "false U1", "true null", "true U1"})
                for (const QString automatic : {"", "true", "false"}) {
                    const auto tag = (amount + ", " + pair + ' ' + automatic).trimmed();
                    const QString unit = pair.endsWith("U1") ? "U1" : "";
                    auto row =
                        test::held("1 2", amount == u"250" ? "cheer" : "tip", amount, "Ada", unit);
                    row = with(row, unit.isEmpty() ? "false" : "true", pair.section(' ', 0, 0));
                    if (!automatic.isEmpty())
                        row = row.chopped(1) + ",\"automatic\":" + automatic + '}';
                    QTest::newRow(qPrintable("M1 " + tag)) << row << possible.value(tag);
                }
        const auto tip = test::held("1 2", "tip", reported, "Ada", "U1", true);
        const auto changed = [&](const char *tag, const QString &piece, const QString &other,
                                 const QString &lines = {}) {
            QTest::newRow(tag) << with(tip, piece, other) << lines;
        };
        const QString automatic = R"("automatic":true)", reasons = R"("reasons":[])";
        changed("M2 automatic null", automatic, R"("automatic":null)");
        changed("M2 automatic text", automatic, R"("automatic":"true")");
        changed("M2 needs_resume 1", R"("needs_resume":true)", R"("needs_resume":1)");
        changed("M2 U0", "U1", "U0");
        changed("M2 U01", "U1", "U01");
        changed("M2 U4294967296", "U1", "U4294967296");
        changed("M2 U4294967295", "U1", "U4294967295", kAutoTip); // the decoder only, see #1992
        changed("M2 no reasons", ',' + reasons, "");
        changed("M2 reasons null", reasons, R"("reasons":null)");
        changed("M2 reasons {}", reasons, R"("reasons":{})");
        changed("M2 a new reason", reasons, R"("reasons":["new_reason"])");
        changed("M2 another key", automatic, automatic + R"(,"note":null)");
        changed("M2 another settlement", "refund_coverage_unverified", "settled");
    }
    void ReviewM1M2_automatic() {
        QFETCH(QString, row);
        QFETCH(QString, lines);
        const auto body = test::heldPage({test::held("0 1", "cheer", "250"), row}, R"("2")");
        QVERIFY(QJsonDocument::fromJson(body.toUtf8()).isObject());
        const bool refused = lines.isEmpty(), automatic = lines.endsWith("credit_interrupted");
        const auto expected =
            refused ? QString("review.unavailable | refresh")
                    : kCheer + "\n" + lines + " | refresh, next" + (automatic ? ", resume 1" : "");
        ReviewRig r;
        QCOMPARE(r.begin(), "overlay.running");
        r.page(body);
        QCOMPARE(r.all(), expected);
        r.model.ask(automatic ? 0 : 1);
        r.model.confirm();
        if (refused)
            r.model.next();
        QCOMPARE(r.all(), expected);
        QVERIFY(r.reviewWrites.isEmpty() && r.reviewReads == QByteArrayList{kN});
    }

    // M3: what each answer to the Resume of the tip leads to. "ID" stands for the ID that was sent.
    void ReviewM3_answer_data() {
        QTest::addColumn<HttpReply>("answer");
        QTest::addColumn<QString>("atOnce");
        QTest::addColumn<QString>("list"); // for the read that follows, or empty: there is none
        QTest::addColumn<QString>("last");
        const QString unclear = kWaiting + "twitch.link_unsure", none = test::heldPage({});
        const auto echo = test::released("2 3 U1", "ID");
        const auto unusable = [&](const char *tag, const HttpReply &answer) {
            QTest::newRow(tag) << answer << unclear << none << kUnsure;
        };
        const auto changed = [&](const char *tag, const char *piece, const char *other) {
            unusable(tag, test::reply(200, with(echo, piece, other).toUtf8()));
        };
        QTest::newRow("released") << test::reply(200, echo) << kWaiting + "review.released" << none
                                  << "review.empty | review.released, refresh";
        changed("contribution", R"("2")", R"("1")");
        changed("receipt", R"("3")", R"("2")");
        changed("unit", "U1", "U2");
        changed("operation", "ID", "00ID");
        changed("applied", "resumed", "applied");
        changed("another key", "}", R"(,"actual":null})");
        changed("cut off", "}", "");
        unusable("text/plain", test::reply(200, echo, "text/plain"));
        unusable("status 0", {});
        QTest::newRow("401") << test::reply(401, {}, {}) << " | " << "" << "";
        QTest::newRow("403") << test::reply(403, {}, {}) << "elements.denied | refresh" << "" << "";
        const auto closed = test::reply(409, test::example("failure-conflict.json"));
        const QString tip = "5.04 USD refund_coverage_unverified";
        QTest::newRow("409") << closed << unclear
                             << test::heldPage({test::held("2 3", "tip", tip, "Ada", "U2", true)})
                             << kAutoTip + " | review.resume_unsure, refresh, resume 0";
        QTest::newRow("unavailable") << test::unavailable() << unclear << test::kHeldP
                                     << kShownP + "review.resume_unsure, " + kPressP;
        QTest::newRow("outcome_unknown") << test::unknownOutcome() << unclear << "503"
                                         << "review.unavailable | twitch.link_unsure, refresh";
    }
    void ReviewM3_answer() {
        QFETCH(HttpReply, answer);
        QFETCH(QString, atOnce);
        QFETCH(QString, list);
        QFETCH(QString, last);
        ReviewRig r;
        QCOMPARE(r.resumeTip(), kWaiting);
        answer.body.replace("ID", r.ids.last().toLatin1());
        QCOMPARE(r.answerResume(answer), atOnce);
        QCOMPARE(r.login.state() == LoginModel::State::SignedIn, answer.status != 401);
        QCOMPARE(r.model.offered(), answer.status != 401);
        QCOMPARE(r.reviewReads, QByteArrayList(list.isEmpty() ? 1 : 2, kN));
        if (list.isEmpty())
            return;
        r.answer(list == u"503" ? test::unavailable() : test::reply(200, list.toUtf8()));
        QCOMPARE(r.all(), last);
        r.model.confirm();
        QCOMPARE(r.reviewWrites.size(), 1);
        // Only a new confirmation of what is listed sends another Resume.
        const bool later = last.endsWith("resume 0");
        if (!later && !last.endsWith("resume 2"))
            return;
        QVERIFY(r.resume(later ? 0 : 2, later ? "2 3 U2" : "2 3 U1"));
        r.answerResume(later ? test::reply(200, test::released("2 3 U2", r.ids.last()))
                             : test::reply(409, test::example("failure-conflict.json")));
        QCOMPARE(r.reviewReads, QByteArrayList(3, kN));
        r.page(test::heldPage({}));
        QCOMPARE(r.all(), later ? QString("review.empty | review.released, refresh") : kUnsure);
    }

    void ReviewM3_loss_data() { ReviewA6_loss_data(); }
    void ReviewM3_loss() {
        QFETCH(bool, again);
        ReviewRig r;
        QCOMPARE(r.resumeTip(), kWaiting);
        r.server.replies.clear();
        QCOMPARE(r.answerResume(TransportFailure{}), " | twitch.link_unsure");
        QVERIFY(!r.resume(2, "2 3 U1"));
        r.model.refresh();
        QCOMPARE(r.reviewReads, QByteArrayList{kN});
        r.server.replies = {
            test::negotiatedWith({"api.login.v1", again ? test::kReview : QString("x")})};
        r.reconnect.advance(std::chrono::milliseconds(2000));
        QCOMPARE(r.connection.state(), ConnectionState::Connected);
        QCOMPARE(r.model.offered(), again);
        QCOMPARE(r.all(), again ? kWaiting + "twitch.link_unsure" : QString(" | "));
        QCOMPARE(r.reviewReads, QByteArrayList(again ? 2 : 1, kN));
        QCOMPARE(r.reviewWrites.size(), 1);
        if (!again)
            return;
        r.page(test::kHeldP);
        QCOMPARE(r.all(), kShownP + "review.resume_unsure, " + kPressP);
        QVERIFY(r.resume(2, "2 3 U1"));
    }

    // M4: a question ends with its page.
    void ReviewM4_ended_data() {
        QTest::addColumn<Way>("way");
        QTest::addColumn<QByteArrayList>("reads");
        const auto renew = [](ReviewRig &r) {
            r.server.loginReplies = {test::loginAgain()};
            r.reviewBearer = test::bearerAgain();
            r.login.renew(QString(8, 'p'));
        };
        QTest::newRow("refresh") << Way([](ReviewRig &r) { r.model.refresh(); })
                                 << QByteArrayList{kN, kN};
        QTest::newRow("next") << Way([](ReviewRig &r) { r.model.next(); })
                              << QByteArrayList{kN, after("3"), kN};
        QTest::newRow("renewed") << Way(renew) << QByteArrayList{kN, kN};
        QTest::newRow("signed out")
            << Way([](ReviewRig &r) { r.login.invalidateSession(); }) << QByteArrayList{kN};
        QTest::newRow("detached") << Way([](ReviewRig &r) { r.model.detach(); })
                                  << QByteArrayList{kN};
    }
    void ReviewM4_ended() {
        QFETCH(Way, way);
        QFETCH(QByteArrayList, reads);
        ReviewRig r;
        QCOMPARE(r.openP(), kShownP + kPressP);
        r.model.ask(2);
        QCOMPARE(r.all(), kShownP + kPressP + ", asked 2");
        way(r);
        // Next is followed by the first page.
        for (qsizetype sent = 2; sent <= reads.size(); ++sent) {
            r.model.confirm();
            QCOMPARE(r.all(), kWaiting);
            QCOMPARE(r.reviewReads, reads.first(sent));
            r.page(test::heldPage({}));
        }
        r.model.confirm();
        QCOMPARE(r.all(), reads.size() > 1 ? "review.empty | refresh" : " | ");
        QCOMPARE(r.reviewReads, reads);
        QVERIFY(r.reviewWrites.isEmpty() && r.reviewValid);
    }

    // And an answer to a Resume that was left is not heard.
    void ReviewM4_late_data() {
        QTest::addColumn<int>("status");
        for (const int status : {401, 200})
            QTest::addRow("%d", status) << status;
    }
    void ReviewM4_late() {
        QFETCH(int, status);
        ReviewRig r;
        QCOMPARE(r.resumeTip(), kWaiting);
        r.model.leave();
        const auto cancelled = r.reviewLate;
        QVERIFY(cancelled && r.all() == " | ");
        r.model.enter();
        cancelled(test::reply(status, test::released("2 3 U1", r.ids.last())));
        QCOMPARE(r.login.state(), LoginModel::State::SignedIn);
        QCOMPARE(r.all(), kWaiting);
        r.page(test::kHeldP);
        QCOMPARE(r.all(), kShownP + kPressP);
        QVERIFY(r.reviewReads == QByteArrayList(2, kN) && r.reviewWrites.size() == 1);
    }

    // M5: the read after a Resume that was lost or answered is lost too. Then only the owner reads.
    void ReviewM5_twice() {
        ReviewRig r;
        QCOMPARE(r.openP(), kShownP + kPressP);
        int reads = 1;
        for (const TransportResult &answer :
             {TransportResult(TransportFailure{}), TransportResult(test::unavailable())}) {
            QVERIFY(r.resume(1, "1 2 U1"));
            QCOMPARE(r.answerResume(answer), kWaiting + "twitch.link_unsure");
            QCOMPARE(r.reviewReads, QByteArrayList(++reads, kN));
            r.answer(TransportFailure{});
            QCOMPARE(r.all(), "review.unavailable | twitch.link_unsure, refresh");
            QCOMPARE(r.reviewReads, QByteArrayList(reads, kN));
            r.model.refresh();
            QCOMPARE(r.all(), kWaiting);
            QCOMPARE(r.reviewReads, QByteArrayList(++reads, kN));
            r.page(test::kHeldP);
            QCOMPARE(r.all(), kShownP + kPressP);
        }
        QCOMPARE(r.reviewWrites.size(), 2);
    }

    // The end of a cut-off Accept: rows L0-L5 are the table of its brief. L0: other rows have none.
    void ReviewL0_others() {
        ReviewRig r;
        QCOMPARE(r.begin(), "overlay.running");
        r.page(test::heldPage({test::held("0 1", "cheer", "250"),
                               test::held("1 2", "cheer", "250", "Ada", "U1", true)}));
        const auto listed = kCheer + "\n" + kAutoCheer + " | refresh, resume 1, preview 0";
        QCOMPARE(r.whole(), listed);
        for (const int row : {-1, 0, 1, 2}) {
            r.model.askRelease(row);
            r.model.confirm();
        }
        QCOMPARE(r.whole(), listed);
        QCOMPARE(r.tally(), (Tally{1, 0, 0}));
    }

    // L1: the bundle of P and the tip. Afterwards each is held as before and can be previewed.
    void ReviewL1_ended_data() {
        QTest::addColumn<bool>("tip");
        QTest::newRow("bundle") << false;
        QTest::newRow("tip") << true;
    }
    void ReviewL1_ended() {
        QFETCH(bool, tip);
        const auto listed = tip ? kOpenTip + "refresh" : kShownP + kPressP;
        const auto held = tip ? kHeldTip : kShownP.section(" / review.interrupted", 0, 0);
        ReviewRig r;
        QCOMPARE(r.begin(), "overlay.running");
        r.page(tip ? test::heldTip("U1") : test::kHeldP);
        QCOMPARE(r.whole(), listed + ", end 0");
        r.model.ask(0); // It is not automatic.
        r.model.askRelease(0);
        QCOMPARE(r.whole(), listed + ", asked 0, end 0");
        r.model.dismiss();
        r.model.confirm();
        QCOMPARE(r.whole(), listed + ", end 0");
        QVERIFY(r.resume(0, "0 1 U1", true));
        QCOMPARE(r.whole(), kWaiting);
        const auto echo = test::released("0 1 U1", r.ids.last());
        QCOMPARE(r.answerResume(test::reply(200, echo)), kWaiting + "review.ended");
        r.page(tip ? test::heldTip() : test::heldPage({test::held("0 1", "gift_bundle", "3")}));
        QCOMPARE(r.whole(), held + " | review.ended, refresh, preview 0");
        if (tip) {
            r.model.openPreview(0);
            QCOMPARE(r.card(), "card 0 P- S-, calculate | ");
            QCOMPARE(r.calculate("SP", "0 1 accept paused,accept_labelled_completion", 1),
                     "card 0 P+ S+" + kAsking);
            QCOMPARE(r.answerCard(test::previewReady()), "card 0 P+ S+, calculate | " + kReady);
        }
        QCOMPARE(r.tally(), (Tally{2, 1, tip ? 1 : 0}));
    }

    // L2: what the other answers lead to, with the read that follows as in M3 if there is one.
    void ReviewL2_answer_data() {
        QTest::addColumn<HttpReply>("answer");
        QTest::addColumn<QString>("list");
        QTest::addColumn<QString>("last");
        QTest::newRow("401") << test::reply(401, {}, {}) << "" << " | ";
        QTest::newRow("403") << test::reply(403, {}, {}) << "" << "elements.denied | refresh";
        QTest::newRow("409") << test::reply(409, test::example("failure-conflict.json"))
                             << test::heldTip()
                             << kHeldTip + " | review.end_unsure, refresh, preview 0";
        QTest::newRow("unavailable") << test::unavailable() << test::heldTip("U1")
                                     << kOpenTip + "review.end_unsure, refresh, end 0";
        QTest::newRow("outcome_unknown") << test::unknownOutcome() << "503"
                                         << "review.unavailable | twitch.link_unsure, refresh";
        QTest::newRow("operation")
            << test::reply(200, test::released("0 1 U1", "00ID")) << test::heldPage({})
            << "review.empty | review.end_unsure, refresh";
    }
    void ReviewL2_answer() {
        QFETCH(HttpReply, answer);
        QFETCH(QString, list);
        QFETCH(QString, last);
        ReviewRig r;
        QCOMPARE(r.endTip(), kWaiting);
        answer.body.replace("ID", r.ids.last().toLatin1());
        r.answerResume(answer);
        QCOMPARE(r.whole(), list.isEmpty() ? last : kWaiting + "twitch.link_unsure");
        QCOMPARE(r.login.state() == LoginModel::State::SignedIn, answer.status != 401);
        QCOMPARE(r.model.offered(), answer.status != 401);
        if (!list.isEmpty())
            r.answer(list == u"503" ? test::unavailable() : test::reply(200, list.toUtf8()));
        QCOMPARE(r.whole(), last);
        // Only a new confirmation of an attempt that is listed sends another Resume.
        r.model.confirm();
        const bool open = last.endsWith("end 0");
        QCOMPARE(r.resume(0, "0 1 U1", true), open);
        if (open) {
            r.answerResume(test::reply(200, test::released("0 1 U1", r.ids.last())));
            r.page(test::heldTip());
            QCOMPARE(r.whole(), kHeldTip + " | review.ended, refresh, preview 0");
        }
        QCOMPARE(r.tally(), open ? (Tally{3, 2, 0}) : (Tally{list.isEmpty() ? 1 : 2, 1, 0}));
    }

    void ReviewL3_loss_data() { ReviewA6_loss_data(); }
    void ReviewL3_loss() {
        QFETCH(bool, again);
        ReviewRig r;
        QCOMPARE(r.endTip(), kWaiting);
        r.server.replies.clear();
        QCOMPARE(r.answerResume(TransportFailure{}), " | twitch.link_unsure");
        QVERIFY(!r.resume(0, "0 1 U1", true));
        r.model.refresh();
        r.server.replies = {
            test::negotiatedWith({"api.login.v1", again ? test::kReview : QString("x")})};
        r.reconnect.advance(std::chrono::milliseconds(2000));
        QCOMPARE(r.connection.state(), ConnectionState::Connected);
        QCOMPARE(r.model.offered(), again);
        QCOMPARE(r.whole(), again ? kWaiting + "twitch.link_unsure" : QString(" | "));
        r.page(test::heldTip("U1"));
        QCOMPARE(r.whole(),
                 again ? kOpenTip + "review.end_unsure, refresh, end 0" : QString(" | "));
        QCOMPARE(r.tally(), (Tally{again ? 2 : 1, 1, 0}));
    }

    // L4: this question ends with its page too.
    void ReviewL4_dropped_data() {
        QTest::addColumn<bool>("renews");
        QTest::newRow("refresh") << false;
        QTest::newRow("renewed") << true;
    }
    void ReviewL4_dropped() {
        QFETCH(bool, renews);
        ReviewRig r;
        QCOMPARE(r.openP(), kShownP + kPressP);
        r.model.askRelease(0);
        QCOMPARE(r.whole(), kShownP + kPressP + ", asked 0, end 0");
        if (renews) {
            r.server.loginReplies = {test::loginAgain()};
            r.reviewBearer = test::bearerAgain();
            r.login.renew(QString(8, 'p'));
        } else {
            r.model.refresh();
        }
        r.model.confirm();
        QCOMPARE(r.whole(), kWaiting);
        r.page(test::heldPage({}));
        QCOMPARE(r.whole(), "review.empty | refresh");
        QCOMPARE(r.tally(), (Tally{2, 0, 0}));
    }

    // L5: the answer to a Resume that was left is not heard.
    void ReviewL5_late() {
        ReviewRig r;
        QCOMPARE(r.endTip(), kWaiting);
        r.model.leave();
        const auto cancelled = r.reviewLate;
        QVERIFY(cancelled && r.whole() == " | ");
        r.model.enter();
        cancelled(test::reply(200, test::released("0 1 U1", r.ids.last())));
        QVERIFY(r.login.state() == LoginModel::State::SignedIn && r.whole() == kWaiting);
        r.page(test::kHeldP);
        QCOMPARE(r.whole(), kShownP + kPressP + ", end 0");
        QCOMPARE(r.tally(), (Tally{2, 1, 0}));
    }

    // #2004: the fixture takes only the three arrays, not a text that looks the same once joined.
    void ReviewPreviewAsked() {
        const auto asked = [](const QString &rest) {
            const QString pair = R"({"contribution_id":"0","receipt_id":"1","intent":"accept",)";
            return test::previewAsked((pair + rest + '}').toUtf8());
        };
        const QString both = R"("settle":["paused","accept_labelled_completion"])";
        QCOMPARE(asked(both), "0 1 accept paused,accept_labelled_completion");
        for (const auto &other :
             {with(both, R"(",")", ","), both + ',' + both, QString(R"("settle":[])")})
            QCOMPARE(asked(other), "not a preview");
    }

    // The preview: rows P0-P5 are the table of its brief. P0: an open attempt has none.
    void ReviewP0_interrupted() {
        ReviewRig r;
        QCOMPARE(r.openP(), kShownP + kPressP);
        for (const int row : {-1, 0, 1, 2, 3}) {
            r.model.openPreview(row);
            r.model.calculate();
        }
        QCOMPARE(r.all(), kShownP + kPressP);
        QVERIFY(r.model.previewable().isEmpty() && r.card().isEmpty() && r.previews.isEmpty());
        QVERIFY(r.reviewWrites.isEmpty() && r.reviewReads == QByteArrayList{kN});
    }

    // P1: what an acceptance would add, P2: why there is none. Each is a page with this tip or only
    // the Cheer, the choices that are offered and pressed, the answer, and what the card then says.
    // No server gives the last answer of either; they only check the decoder.
    void ReviewP1P2_answer_data() {
        QTest::addColumn<QString>("tip");
        QTest::addColumn<QString>("offered");
        QTest::addColumn<QString>("presses");
        QTest::addColumn<QString>("answer");
        QTest::addColumn<QString>("last");
        const QString paused = "4.20 EUR refund_coverage_unverified paused",
                      review = "4.20 EUR refund_coverage_unverified settlement_review_required",
                      settlement = "review.blocked / review.settlement";
        const QString ready = "review.estimate / guided.change %1 / review.repaid 0:00:00"
                              " / guided.limited %2 / guided.score %3",
                      crossings = " / review.crossings ";
        const auto row = [](const char *tag, const QString &tip, const QString &offered,
                            const QString &presses, const QString &answer, const QString &last) {
            QTest::newRow(tag) << tip << offered << presses << answer << last;
        };
        const auto counts = test::previewReady("1 2");
        row("P1 Cheer", "", "", "", test::example("review-preview.json"), kReady);
        row("P1 B01", paused, " P-", "P", counts, kReady);
        row("P1 B02", review, " S-", "S", counts, kReady);
        row("P1 B03", test::kBoth, " P- S-", "SP", counts, kReady);
        row("P1 B30", "", "", "", test::previewReady("0 1", "0 0 0 0", {}),
            ready.arg("0:00:00", "0:00:00", "0"));
        QStringList crossed, targets;
        for (int points = 1; points <= 64; ++points) {
            crossed << QString("%1 %2").arg(points, 2, 16, QChar('0')).arg(points * 1000000);
            targets << QString::number(points);
        }
        row("P1 B32", QString(test::kBoth).replace("4.20 EUR", "5.04 USD"), " P- S-", "SP",
            test::previewReady("1 2", "31 0 0 64000000", crossed),
            ready.arg("+0:00:00.031", "0:00:00", "+64") + crossings + targets.join('\n'));
        row("P1 both ends", "", "", "",
            test::previewReady("0 1", "-9223372036854775808 0 3000 9223372036854775807"),
            ready.arg("-2562047788015:12:55.808", "0:00:03", "+9223372036854.775807") + crossings +
                "1\n2");

        const auto held = [](const QString &blockers) {
            return test::previewRefused("1 2", "held", blockers);
        };
        const auto unsupported = test::previewRefused("1 2", "unsupported");
        row("P2 B03 P", test::kBoth, " P- S-", "P", held("settlement"), settlement);
        row("P2 B03 S", test::kBoth, " P- S-", "S", unsupported, "review.pause_first");
        row("P2 B01 none", paused, " P-", "", unsupported, "review.pause_first");
        row("P2 Cheer", "", "", "", test::previewRefused("0 1", "unsupported"),
            "review.unsupported");
        row("P2 B02 none", review, " S-", "", held("settlement"), settlement);
        row("P2 G", "G", " P-", "P", held("evidence,valuation,settlement"),
            "review.blocked / review.evidence / review.valuation / review.settlement");
        const QString other = "5.04 USD refund_coverage_unverified ";
        row("P2 valuation", other + "valuation_unresolved", "", "", held("valuation"),
            "review.blocked / review.valuation");
        row("P2 repeated", other + "repeated_payment_reference", "", "", held("repeated_payment"),
            "review.blocked / review.repeated_payment_reference");
        row("P2 needs_resume", "", "", "", test::previewRefused("0 1", "needs_resume"),
            "review.interrupted");
        row("P2 all", "", "", "",
            test::previewRefused("0 1", "finished",
                                 "evidence,valuation,settlement,recovery,ordinary,financial,"
                                 "repeated_payment,author_use,author_grant,authority_unavailable,"
                                 "capacity,numeric,finished"),
            "review.blocked / review.evidence / review.valuation / review.settlement"
            " / timer.reason.recovery_review / review.ordinary / review.financial"
            " / review.repeated_payment_reference / review.author_use / review.author_grant"
            " / review.authority_unavailable / review.capacity / review.numeric"
            " / timer.command.finished");
    }
    void ReviewP1P2_answer() {
        QFETCH(QString, tip);
        QFETCH(QString, offered);
        QFETCH(QString, presses);
        QFETCH(QString, answer);
        QFETCH(QString, last);
        const int row = tip.isEmpty() ? 0 : 1;
        const auto card = "card " + QString::number(row) + offered;
        auto pressed = card;
        for (const QChar choice : presses)
            pressed.replace(QString(choice) + "-", QString(choice) + "+");
        const QHash<QString, QString> settle{{"P", " paused"},
                                             {"S", " accept_labelled_completion"},
                                             {"SP", " paused,accept_labelled_completion"}};
        const auto asked = QString(row ? "1 2 accept" : "0 1 accept") + settle.value(presses);
        ReviewRig r;
        QCOMPARE(r.openCard(tip == u"G" ? test::kHeldG : test::previewPage(tip), row),
                 card + ", calculate | ");
        const auto list = r.shown();
        QVERIFY(list.startsWith(kCheer));
        QCOMPARE(r.calculate(presses, asked), pressed + kAsking);
        const bool stuck = last == u"review.interrupted";
        QCOMPARE(r.answerCard(answer), pressed + (stuck ? " | " : ", calculate | ") + last);
        if (stuck) { // until the list is read again
            r.model.closePreview();
            QCOMPARE(r.card(), "");
            r.model.openPreview(row);
            r.model.calculate();
        }
        QCOMPARE(r.shown(), list);
        QVERIFY(r.reviewReads == QByteArrayList{kN} && r.previews.size() == 1);
        QVERIFY(r.reviewWrites.isEmpty() && r.model.canRefresh());
    }

    void ReviewP3_failed_data() {
        QTest::addColumn<QString>("failure");
        for (const char *failure : {"401", "403", "503", "offered again", "withdrawn"})
            QTest::newRow(failure) << QString(failure);
    }
    void ReviewP3_failed() {
        QFETCH(QString, failure);
        const int status = failure.toInt();
        ReviewRig r;
        QCOMPARE(r.openCard(test::previewPage(), 0), "card 0, calculate | ");
        QCOMPARE(r.calculate("", "0 1 accept"), "card 0" + kAsking);
        TransportResult result = TransportFailure{};
        if (status == 0)
            r.server.replies.clear();
        else
            result = status == 503 ? test::unavailable() : test::reply(status, {}, {});
        QCOMPARE(r.answerCard(result), status == 503 ? "card 0" + kUseless : QString());
        QCOMPARE(r.login.state() == LoginModel::State::SignedIn, status != 401);
        QCOMPARE(r.reviewReads, QByteArrayList{kN});
        if (status == 503) {
            QCOMPARE(r.shown(), kCheer);
            QCOMPARE(r.calculate("", "0 1 accept"), "card 0" + kAsking);
            QCOMPARE(r.answerCard(test::previewReady()), "card 0, calculate | " + kReady);
            QCOMPARE(r.tally(), (Tally{1, 0, 2}));
            return;
        }
        QCOMPARE(r.all(), status == 403 ? "elements.denied | refresh" : " | ");
        QCOMPARE(r.tally(), (Tally{1, 0, 1}));
        if (status != 0)
            return;
        const bool again = failure == u"offered again";
        r.server.replies = {
            test::negotiatedWith({"api.login.v1", again ? test::kReview : QString("x")})};
        r.reconnect.advance(std::chrono::milliseconds(2000));
        QCOMPARE(r.connection.state(), ConnectionState::Connected);
        QCOMPARE(r.model.offered(), again);
        QCOMPARE(r.reviewReads, QByteArrayList(again ? 2 : 1, kN));
        if (again) {
            r.page(test::heldPage({test::held("0 1", "cheer", "250"),
                                   test::held("1 2", "cheer", "250", "Ada", "U1", true)}));
            QCOMPARE(r.shown(), kCheer + "\n" + kAutoCheer);
            QCOMPARE(r.card(), "");
            // A preview and the question of a Resume end each other.
            r.model.openPreview(0);
            r.model.ask(1);
            QVERIFY(r.card().isEmpty() && r.model.asked() == 1);
            r.model.openPreview(0);
            QVERIFY(r.card() == u"card 0, calculate | " && r.model.asked() == -1);
        }
        QVERIFY(r.previews.size() == 1 && r.reviewWrites.isEmpty());
    }

    // P4: one change of the ready answer, after a good one on the same card.
    void ReviewP4_unreadable_data() {
        QTest::addColumn<HttpReply>("answer");
        const auto good = test::previewReady();
        const auto changed = [&](const char *tag, const QString &piece, const QString &other) {
            QTest::newRow(tag) << test::reply(200, with(good, piece, other).toUtf8());
        };
        const QString revision = "\"expected_revision\":\""; // moc cannot read it raw
        changed("contribution", R"("contribution_id":"0")", R"("contribution_id":"1")");
        changed("receipt", R"("receipt_id":"1")", R"("receipt_id":"2")");
        changed("intent", "accept", "reject");
        changed("another key", R"("award":)", R"("actual":null,"award":)");
        QTest::newRow("cut off") << test::reply(200, good.toUtf8().chopped(1));
        QTest::newRow("text/plain") << test::reply(200, good.toUtf8(), "text/plain");
        QTest::newRow("status 0") << HttpReply{};
        changed("revision of 63", revision + "0", revision);
        changed("revision with A", revision + "0", revision + "A");
        changed("a blocker", R"("blockers":[])", R"("blockers":["evidence"])");
        const auto from = good.indexOf(R"({"main_added_ms")"), to = good.indexOf(",\"expected_");
        changed("no award", good.sliced(from, to - from), "null");
        changed("time as a number", R"("2000")", "2000");
        changed("debt above 64 bits", R"("0","cap_)", R"("9223372036854775808","cap_)");
        changed("loss 01", R"("3000")", R"("01")");
        changed("no points", R"("micro_points":"2500000",)", "");
        changed("odd track", "676f616c73", "676f616c7");
        changed("no target", R"(,"target_micro_points":"2000000")", "");
        QStringList many;
        for (int points = 1; points <= 65; ++points)
            many << QString("%1 %2").arg(points, 2, 16, QChar('0')).arg(points * 1000000);
        QTest::newRow("65 crossings")
            << test::reply(200, test::previewReady("0 1", "2000 0 3000 2500000", many).toUtf8());
    }
    void ReviewP4_unreadable() {
        QFETCH(HttpReply, answer);
        ReviewRig r;
        QCOMPARE(r.openCard(test::previewPage(), 0), "card 0, calculate | ");
        QCOMPARE(r.calculate("", "0 1 accept"), "card 0" + kAsking);
        QCOMPARE(r.answerCard(test::previewReady()), "card 0, calculate | " + kReady);
        QCOMPARE(r.calculate("", "0 1 accept"), "card 0" + kAsking);
        QCOMPARE(r.answerCard(answer), "card 0" + kUseless);
        QCOMPARE(r.shown(), kCheer);
        QCOMPARE(r.login.state(), LoginModel::State::SignedIn);
        QVERIFY(r.reviewReads == QByteArrayList{kN} && r.previews.size() == 2);
        QVERIFY(r.reviewWrites.isEmpty());
    }

    // P5: what ends a preview, a ready one or one that waits. The answer to that one comes late.
    void ReviewP5_ended_data() {
        QTest::addColumn<Way>("way");
        QTest::addColumn<int>("late"); // the status of that answer, or 0: the preview was ready
        QTest::addColumn<QByteArray>("read"); // that follows, or empty
        const auto row = [](const char *tag, int late, const QByteArray &read, const Way &way) {
            QTest::newRow(tag) << way << late << read;
        };
        const auto leave = [](ReviewRig &r) {
            r.model.leave();
            r.model.enter();
        };
        const auto renew = [](ReviewRig &r) {
            r.server.loginReplies = {test::loginAgain()};
            r.reviewBearer = test::bearerAgain();
            r.login.renew(QString(8, 'p'));
        };
        row("unchecked", 0, {}, [](ReviewRig &r) { r.model.choose(kPaused); });
        row("refresh", 0, kN, [](ReviewRig &r) { r.model.refresh(); });
        row("next", 0, after("2"), [](ReviewRig &r) { r.model.next(); });
        row("left", 200, kN, leave);
        row("renewed", 401, kN, renew);
        row("signed out", 401, {}, [](ReviewRig &r) { r.login.invalidateSession(); });
        row("detached", 401, {}, [](ReviewRig &r) { r.model.detach(); });
    }
    void ReviewP5_ended() {
        QFETCH(Way, way);
        QFETCH(int, late);
        QFETCH(QByteArray, read);
        const QString tag = QTest::currentDataTag();
        const auto reads = read.isEmpty() ? QByteArrayList{kN} : QByteArrayList{kN, read};
        const auto counts = test::reply(200, test::previewReady("1 2").toUtf8());
        ReviewRig r;
        QCOMPARE(r.openCard(test::previewPage(test::kBoth), 1), "card 1 P- S-, calculate | ");
        QCOMPARE(r.calculate("SP", "1 2 accept paused,accept_labelled_completion"),
                 "card 1 P+ S+" + kAsking);
        if (late == 0)
            QCOMPARE(r.answerCard(counts), "card 1 P+ S+, calculate | " + kReady);
        way(r);
        QCOMPARE(r.reviewReads, reads);
        QCOMPARE(r.card(), tag == u"unchecked" ? "card 1 P- S+, calculate | " : "");
        if (late != 0) {
            const auto cancelled = r.previewLate;
            QVERIFY(cancelled && !r.previewPending);
            cancelled(late == 200 ? counts : test::reply(late, {}, {}));
            QCOMPARE(r.login.state() == LoginModel::State::SignedIn, tag != u"signed out");
            QCOMPARE(r.all(), read.isEmpty() ? QString(" | ") : kWaiting);
        }
        if (!read.isEmpty()) {
            r.page(test::heldPage(late ? QStringList{}
                                       : QStringList{test::held("2 3", "cheer", "250")}));
            QCOMPARE(r.all(), (late ? QString("review.empty") : kCheer) + " | refresh");
            QCOMPARE(r.card(), "");
        }
        QVERIFY(r.reviewReads == reads && r.reviewWrites.isEmpty());
        QVERIFY(r.previews.size() == 1 && r.reviewValid);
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
