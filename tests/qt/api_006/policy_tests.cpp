// SPDX-License-Identifier: GPL-3.0-or-later
#include "../support/fresh_head_fixture.hpp"
#include "boundary_fixture.hpp"

#include <QCryptographicHash>
#include <subathon/server/rule_intake_handover.hpp>

using namespace api_006_fixture;

namespace {
using S = intake::IntakeStatus;
using M = intake::CatchUpMode;

void expect(const intake::IntakeResult &result, S expected, const char *message) {
    require(result.status == expected, message);
}

intake::Selection live_source(Fixture &f, const intake::Scope &scope = source.scope) {
    const auto rows = f.store.db.rows(
        "SELECT epoch,revision,policy_revision,generation FROM main.subathon_intake_sources "
        "WHERE installation=? AND provider=? AND account=? AND stream=?",
        {scope.installation, scope.provider, scope.account, scope.stream});
    require(rows.size() == 1 && rows.front().size() == 4, "Read exact committed source selection");
    const auto &row = rows.front();
    return {scope,
            {row[0].toLongLong(), row[1].toLongLong(), row[2].toLongLong(), row[3].toByteArray()},
            source.profile};
}

void configure(Fixture &f, M mode = M::review) {
    expect(f.activate(baseline(mode)), S::committed, // C-4 (288.6)
           "Qualified first-connect cut commits on a fresh installed store");
    require(f.history.cuts == 1 &&
                f.store.db.rows("SELECT baseline_state FROM main.subathon_intake_sources") ==
                    SqlRows{{1}},
            "Adapter-supplied baseline has one committed qualified source");
}

[[maybe_unused]] intake::Page gap(Fixture &f, M mode, bool with_prior_award = false) {
    f.history.upper = with_prior_award ? "10" : "11";
    configure(f, mode);
    if (with_prior_award) {
        f.requested_ms = 5000;
        auto already_applied = item("11", "11");
        already_applied.activity->identity.opaque_id = "already-applied";
        f.arm_award(already_applied, 5000); // F6: the original service applies item 11
        expect(f.submit(already_applied, live_source(f)), S::applied,
               "Old authoritative scope has a committed award before the gap");
        f.store.head(85000, 0, 90);
        f.checkpoint({already_applied}); // F5: #811 closes (10,11], which holds item 11
    } else {
        f.checkpoint(); // F5: #811 closes the empty (11,11]
    }
    f.history.upper = "14";
    f.gap_observed = 7000;
    expect(f.submit(intake::OpenGap{"G", 7000}, live_source(f)), S::committed,
           "Gap commits at last contiguous live point");
    expect(f.submit(
               intake::BeginHistory{
                   "O", intake::HistoryPurpose::catch_up, QByteArray("G"), {}, {}, {}},
               live_source(f)),
           S::committed, "Separately qualified history can recover an open replay gap");
    return f.catch_up_page(); // F2: rebound from the authorized O and source
}

[[maybe_unused]] auto disclosed(Fixture &f) {
    return f.store.db.rows(
        "SELECT original_receipt_id,payment_evidence,review,missing_rate,"
        "evidence_policy FROM main.subathon_contributions ORDER BY contribution_id");
}

[[maybe_unused]] void assert_time_award(Fixture &f) {
    require(f.store.db.rows("SELECT requested_units,maximum_main_ms "
                            "FROM main.subathon_app_effects WHERE unit=0") ==
                    SqlRows{{120000, 100000}} &&
                f.store.db.rows("SELECT component_kind,units FROM main.subathon_app_components "
                                "WHERE component_kind IN(0,5) ORDER BY component_kind") ==
                    SqlRows{{0, 20000}, {5, 100000}},
            "Arrival requests 120s, actual Main credit is 20s and cap reduction is 100s");
}
} // namespace

// 288.26 single-field mutation tables. Each row changes exactly one field of an admitted
// command or Item and resubmits it under the same key; no row may return exact_replay.
// Expected results are quoted from frozen r3 (fix2/contract.md) or 175 A at each slot.
namespace mutation {
const QList<const char *> item_fields{"role",
                                      "identifier_namespace",
                                      "identifier",
                                      "facts.event_type",
                                      "facts.schema",
                                      "facts.source_time",
                                      "facts.actor_id",
                                      "facts.actor_name",
                                      "facts.money",
                                      "facts.payment_ref",
                                      "facts.activity_ref",
                                      "position",
                                      "membership",
                                      "disjointness",
                                      "activity.id",
                                      "activity.removed",
                                      "source_time",
                                      "evidence",
                                      "kind",
                                      "award_class",
                                      "aggregate_metric",
                                      "normalized"};

void rows() {
    QTest::addColumn<QByteArray>("field");
    for (const auto *field : item_fields)
        QTest::newRow(field) << QByteArray(field);
}

// Exactly one Item field differs from `base`.
intake::Item changed(intake::Item base, const QByteArray &field) {
    auto &facts = base.facts;
    if (field == "role")
        base.role = "event";
    else if (field == "identifier_namespace")
        base.identifier_namespace = "N2";
    else if (field == "identifier")
        base.identifier = QByteArray("other-identifier");
    else if (field == "facts.event_type")
        facts.event_type = "support-2";
    else if (field == "facts.schema")
        facts.schema_version = 2;
    else if (field == "facts.source_time")
        facts.source_timestamp_utc_ms = 1001;
    else if (field == "facts.actor_id")
        facts.actor_id = "actor";
    else if (field == "facts.actor_name")
        facts.actor_display_name = "Name";
    else if (field == "facts.money")
        facts.money = core::ReceiptMoney{"12.35", "CHF"};
    else if (field == "facts.payment_ref")
        facts.payment_reference = core::ReceiptLinkReference{"payments", "p"};
    else if (field == "facts.activity_ref")
        facts.activity_reference = core::ReceiptLinkReference{"activities", "a"};
    else if (field == "position")
        base.position = base.position + "5";
    else if (field == "membership")
        base.membership_proof = "other-membership";
    else if (field == "disjointness")
        base.disjointness_proof = "proved-partition";
    else if (field == "activity.id")
        base.activity->identity.opaque_id = "other-activity";
    else if (field == "activity.removed")
        base.activity.reset();
    else if (field == "source_time")
        base.source_time = intake::SourceTimeQuality::unreliable;
    else if (field == "evidence")
        base.evidence = core::PaymentEvidence::unconfirmed;
    else if (field == "kind")
        base.kind = ContributionObservationKind::confirmation;
    else if (field == "award_class")
        base.award_class = "aggregate";
    else if (field == "aggregate_metric")
        base.aggregate_metric = "qualified-cumulative-support";
    else if (field == "normalized")
        base.normalized = storage::normalized_item(19);
    return base;
}

// Exactly one page-request field differs.
void change_request(intake::HistoryRequest &request, const QByteArray &field) {
    if (field == "request.continuation")
        request.continuation = QByteArray("T-other");
    else if (field == "request.frontier")
        request.frontier = QByteArray("12");
    else if (field == "request.interval.start")
        request.interval.start = intake::Endpoint::inclusive;
    else if (field == "request.interval.end")
        request.interval.end = intake::Endpoint::exclusive;
    else if (field == "request.interval.membership_basis")
        request.interval.membership_basis = "other-membership";
    else if (field == "request.interval.order_basis")
        request.interval.order_basis = "other-order";
    else if (field == "request.upper.format")
        request.upper.format = "key-v2";
    else if (field == "request.upper.namespace")
        request.upper.position_namespace = "S/other";
    else if (field == "request.upper.position")
        request.upper.position = QByteArray("15");
    else if (field == "request.upper.qualified_generation")
        request.upper.qualified_generation = "g9";
    else if (field == "request.upper.proof")
        request.upper.proof = "other-proof";
    else if (field == "request.resolved_start_ms")
        request.resolved_start_ms = 1795219200000LL;
    else if (field == "request.source.profile")
        request.source.profile = "history-v2";
}

std::string named(const char *message, const QByteArray &field) {
    return std::string(message) + ": " + field.toStdString();
}
} // namespace mutation

// #1162 (decision 1162.3): the intake keeps an exact valuation in full. Every expected byte is
// written from literal fields in the layouts of AIC1 and exact-valuation-storage-v1 §5.
namespace exact {
using P = intake::Phase;
using storage::be32;
using storage::be64;
using storage::frame_fields;

QByteArray hex(const char *digits) { return QByteArray::fromHex(digits); }

// Snapshot S: one observation o of `quotes` from `base`, all selected in order. CHF to USD is n/d.
struct Table {
    QByteArray base;
    QList<QByteArray> quotes;
    QByteArray decimal, n, d;
    QList<QList<QByteArray>> members;
};
Table small(QByteArray decimal = "1.20", QByteArray n = "5", QByteArray d = "6") {
    return {"USD", {"CHF"}, decimal, n, d, {{"CHF", "1", "1"}, {"USD", n, d}}};
}
Table large() { // the 29 EUR pairs of server/src/frankfurter_ecb.hpp, each at a long 1
    Table t{"EUR", {}, "1e+" + QByteArray(509, '0'), "1", "1", {}};
    t.quotes = QByteArray("AUD BRL CAD CHF CNY CZK DKK GBP HKD HUF IDR ILS INR ISK JPY KRW MXN MYR "
                          "NOK NZD PHP PLN RON SEK SGD THB TRY USD ZAR")
                   .split(' ');
    for (const auto &code : t.quotes + QList<QByteArray>{"EUR"})
        t.members.append({code, "1", "1"});
    std::ranges::sort(t.members);
    return t;
}
core::PlanValuation valuation(const Table &t) {
    const auto s = [](const QByteArray &bytes) { return bytes.toStdString(); };
    core::EffectiveRateSnapshotInput snapshot{
        "S", {}, {}, {{{"o", "p", "c", "q", "e", {}, {}, {}, {}}, {}}}, {}, {}, {}};
    for (const auto &quote : t.quotes) {
        auto &quotes = snapshot.sources[0].quotes;
        quotes.push_back({s(t.base), s(quote), s(t.decimal)});
        snapshot.constraints.push_back(core::FetchedRateConstraint{"o", quotes.size()});
    }
    snapshot.components.emplace_back();
    for (const auto &m : t.members)
        snapshot.components[0].members.push_back({s(m[0]), s(m[1]), s(m[2])});
    return {core::PlanValuationState::resolved,
            {},
            core::make_exact_retained_valuation({"VL",
                                                 {"12.34", "CHF"},
                                                 "USD",
                                                 s(t.n),
                                                 s(t.d),
                                                 core::SnapshotValuationInput{snapshot}})};
}
QByteArray erv1(const Table &t) {
    const auto count = be32(quint32(t.quotes.size()));
    auto b = "RSV1" + frame("S") + hex("000000000001") + frame_fields({"o", "p", "c", "q", "e"}) +
             hex("000000000000") + count;
    for (const auto &quote : t.quotes)
        b += frame_fields({t.base, quote, t.decimal});
    b += hex("00000000") + count;
    for (qint64 ordinal = 1; ordinal <= t.quotes.size(); ++ordinal)
        b += hex("00") + frame("o") + be64(ordinal);
    b += hex("00000001") + be32(quint32(t.members.size()));
    for (const auto &member : t.members)
        b += frame_fields(member);
    return "ERV1" + frame_fields({"VL", "12.34", "CHF", "USD", t.n, t.d}) + hex("01") + frame(b);
}

const QByteArray policy_ref = "server-file/1/" + QByteArray(64, '0') + "/file";

// The AIC1 document of item("L", "12") in version 2, 3 (open settlement, accepted) or 4.
QByteArray document(int version, int n, const QByteArray &rate = {}) {
    auto b = "AIC1" + QByteArray(1, char(version)) + hex("000200") + frame("individual") +
             hex("00") + frame_fields({"12", "ordered-membership", ""}) + be64(8000) +
             frame_fields({"connection", "cfg", "arrival-L"}) + hex("0101") +
             frame_fields({"12.34", "CHF"}) + hex("01") + frame("VL") + hex("000101") +
             frame("arrival-evidence-policy") + hex(version == 3 ? "00000000" : "00000001");
    if (version == 3)
        b += hex("01") + frame(policy_ref) + hex("0100");
    if (version == 4)
        b += hex("0002") + frame(rate);
    else
        b += hex("0201") + frame("VL") + hex("01") + frame_fields({"12.34", "CHF", "CHF", "1.00"}) +
             hex("00") + frame("snapshot") + hex("01") + frame("fixture-feed") + hex("01") +
             be64(40) + hex("01") + be64(41) + hex("00");
    return b + be64(1) + frame_fields({"arrival-rule", "rule-L"}) + hex("01") +
           frame(QByteArray(n, 'x')) + be64(0) + be64(0);
}

struct Case {
    Fixture f{fresh_head_fixture::production()};
    intake::Item input{item("L", "12")};
    core::PlanValuation legacy{
        core::PlanValuationState::resolved,
        core::HistoricalValuation{
            "VL", {"12.34", "CHF"}, "CHF", "1.00", {}, "snapshot", "fixture-feed", 40, 41, {}},
        {}};
    core::PlanValuation live{legacy};
    int samples{};

    explicit Case(int n = 0) {
        configure(f, M::automatic);
        f.inputs.capture = [this, original = f.inputs.capture, n](const intake::Item &received) {
            ++samples;
            auto support = original(received);
            support.valuation = live;
            support.rules = {{"arrival-rule", "rule-L", true, std::string(size_t(n), 'x')}};
            support.modifiers.clear();
            support.requests.clear();
            return support;
        };
    }
    intake::IntakeResult step(P phase, const std::function<bool()> &before_commit = {}) {
        const auto received = phase == P::receipt ? std::optional{input} : std::nullopt;
        return f.phase("L", phase, received, {}, before_commit, live_source(f))
            .result.value_or(intake::IntakeResult{});
    }
    void received() {
        const auto result = step(P::receipt);
        require(result.status == S::committed && result.attempt == intake::AttemptLocator{{1}, 1},
                "The receipt commits as attempt (1,1)");
    }
    SqlRows counts() {
        SqlRows all;
        for (const auto *table : {"receipt_attempts", "intake_entries", "intake_basis",
                                  "retained_contexts", "rule_intake", "contributions"})
            all += f.store.db.rows(QString("SELECT count(*) FROM main.subathon_") + table);
        return all;
    }
    // Both columns hold `expected` inline, or its 37-byte key beside the whole document.
    void kept(const QByteArray &expected) {
        auto stored = expected;
        if (expected[4] == 4) {
            stored =
                expected.first(5) + QCryptographicHash::hash(expected, QCryptographicHash::Sha256);
            require(f.store.db.rows("SELECT document,configuration_ref FROM "
                                    "main.subathon_retained_contexts WHERE reference=?",
                                    {stored}) == SqlRows{{expected, QByteArray("cfg")}},
                    "The whole literal document is an arrival context of its configuration");
        }
        require(f.store.db.rows("SELECT e.provenance,b.capture FROM main.subathon_intake_entries e "
                                "JOIN main.subathon_intake_basis b "
                                "USING(installation,provider,account,stream,intake_ref) "
                                "WHERE e.intake_ref=X'4c'") == SqlRows{{stored, stored}},
                "Entry and basis hold the same literal capture");
    }
    // One attempt and one sample with the original arrival, and the whole valuation in the plan.
    void planned(const core::PlanValuation &expected) {
        require(samples == 1 &&
                    f.attempts() == SqlRows{{be64(1), 1, 8000, QByteArray("arrival-L")}},
                "One attempt with the original arrival and no further sample");
        const auto refs = f.store.db.rows(
            "SELECT h.plan_ref FROM main.subathon_plan_headers h "
            "JOIN main.subathon_intake_entries e USING(receipt_id) WHERE e.intake_ref=X'4c'");
        require(refs.size() == 1, "The original owns one plan");
        f.store.db.write([&](const auto &session) {
            const auto plan = SqliteApplicationPlanStore(session).find_revision(
                refs[0][0].toByteArray().toStdString(), 1);
            require(plan && plan->revision.captured.valuation == expected,
                    "Plan revision 1 holds the complete original valuation");
        });
        f.no_award();
    }
};

// R2-R4 and, with a repeated receipt, D2-D4.
void restart(int version, bool repeat) {
    Case c;
    if (version == 3) {
        c.f.settlement = core::SettlementGate::unresolved;
        c.f.settlement_admission = {core::SettlementPolicy::accept_provider_settlement,
                                    policy_ref.toStdString(),
                                    core::UnresolvedSettlementReason::refund_coverage_unverified,
                                    {}};
    } else if (version == 4) {
        c.live = valuation(small());
    }
    const auto original = c.live;
    const auto expected = document(version, 0, erv1(small()));
    require(version != 4 || expected.size() == 401, "The calculated exact document has 401 bytes");
    c.received();
    c.f.store.db.reopen(work_profile);
    c.f.arrival = 99000;
    c.live = valuation(small("1.25", "4", "5"));
    if (repeat) {
        expect(c.step(P::receipt), S::exact_replay, "The same receipt replays");
        c.kept(expected);
    }
    expect(c.step(P::evidence), S::committed, "The retained capture commits its evidence");
    expect(c.step(P::capture), S::committed, "The retained capture commits its plan");
    c.kept(expected);
    c.planned(original);
    if (repeat) {
        c.input.facts.money->original_decimal = "12.35";
        expect(c.step(P::receipt), S::conflict, "Changed delivered facts conflict");
    }
}

// B0 and B2: `size` is the calculated document. Its rest without B(ERV1) may have 16,384 bytes.
void custody(const Table &table, int n, qsizetype size, bool fits) {
    Case c(n);
    const auto original = c.live = valuation(table);
    const auto rate = erv1(table), expected = document(4, n, rate);
    require(expected.size() == size && size - 4 - rate.size() == 213 + n &&
                (213 + n <= 16384) == fits,
            "The calculated sizes follow from the literal fields");
    const auto before = c.counts();
    const auto own = [&](auto start) {
        return c.f.complete(api_031_fixture::session_lookup, start);
    };
    const auto received = own([&](auto &owner, auto done) {
        const auto cut = [](const auto &) { return rule_intake::Cut{false, "author"}; };
        return rule_intake::receive(owner, live_source(c.f), c.input, cut, std::move(done));
    });
    if (!fits) {
        expect(received, S::limit_exceeded, "The rest above its limit is refused");
        require(c.counts() == before, "The refusal writes nothing");
        return;
    }
    require(received.status == S::committed && received.custody, "Receipt and custody commit");
    c.f.store.db.reopen(work_profile);
    for (int phase = 0; phase < 3; ++phase) {
        if (phase)
            expect(own([](auto &owner, auto done) {
                       return rule_intake::advance(owner, std::move(done));
                   }),
                   S::committed, phase == 1 ? "Evidence commits" : "The plan commits");
        require(c.f.store.db.rows("SELECT phase FROM main.subathon_rule_intake") ==
                    SqlRows{{phase}},
                "Custody advances by one phase");
    }
    c.kept(expected);
    c.planned(original);
    require(c.f.store.db.rows("SELECT c.review FROM main.subathon_contributions c "
                              "JOIN main.subathon_intake_entries e USING(contribution_id)") ==
                SqlRows{{int(core::ContributionReview::not_required)}},
            "The size adds no review");
}

void refused_or_vetoed(bool both) {
    Case c;
    c.live.exact = valuation(small()).exact;
    if (!both)
        c.live.historical.reset();
    const auto before = c.counts();
    bool staged = false;
    expect(c.step(P::receipt, [&] { return !(staged = true); }),
           both ? S::invalid_input : S::unavailable,
           "Two valuation bodies are refused, and a veto rolls the staged receipt back");
    require(staged != both && c.counts() == before, "Nothing of the receipt stays");
    if (both)
        return;
    c.received();
    c.kept(document(4, 0, erv1(small())));
    require(c.samples == 2, "The retry of a rolled back receipt samples again");
}

void missing_context() {
    Case c;
    c.live = valuation(small());
    c.received();
    storage::mutate(c.f.store.db, "DELETE FROM main.subathon_retained_contexts WHERE reference IN "
                                  "(SELECT provenance FROM main.subathon_intake_entries)");
    const auto before = c.counts();
    expect(c.step(P::receipt), S::conflict, "A receipt without its retained capture conflicts");
    require(c.counts() == before && c.samples == 1, "The conflict writes and samples nothing");
    c.f.no_award();
}

// The first receipt's key names the intact document of the second. Both have no activity key and
// the same money, so only the arrival and the rate tell them apart.
void foreign_context() {
    Case c;
    c.input.activity.reset();
    c.input.disjointness_proof = "proved-partition";
    c.live = valuation(small());
    c.received();
    auto second = c.input;
    second.key = "M";
    second.identifier = "M";
    const auto foreign = c.live = valuation(small("1.25", "4", "5"));
    c.f.arrival = 9000;
    c.f.result(c.f.phase("M", P::receipt, second, {}, {}, live_source(c.f)), S::committed,
               "The second receipt commits");
    const auto keys = [&] {
        return c.f.store.db.rows(
            "SELECT count(DISTINCT provenance) FROM main.subathon_intake_entries");
    };
    require(keys() == SqlRows{{2}}, "Each arrival has its own document");
    storage::mutate(c.f.store.db,
                    "UPDATE main.subathon_intake_entries SET provenance=(SELECT provenance FROM "
                    "main.subathon_intake_entries WHERE intake_ref=X'4d') WHERE intake_ref=X'4c'");
    require(keys() == SqlRows{{1}}, "The first key names the second document");
    const auto before = c.counts();
    const auto evidence = c.step(P::evidence);
    c.step(P::capture);
    const auto refs = c.f.store.db.rows("SELECT plan_ref FROM main.subathon_plan_headers");
    c.f.store.db.write([&](const auto &session) {
        for (const auto &row : refs) {
            const auto plan = SqliteApplicationPlanStore(session).find_revision(
                row[0].toByteArray().toStdString(), 1);
            require(plan.has_value(), "A stored plan is readable");
            require(plan->revision.captured.valuation != foreign,
                    "The first receipt never takes over the second valuation");
        }
    });
    require(refs.isEmpty(), "No plan is stored");
    expect(evidence, S::conflict, "Another arrival's document conflicts like a missing one");
    expect(c.step(P::receipt), S::conflict, "The repeated receipt conflicts too");
    require(c.counts() == before && c.samples == 2, "The conflicts write and sample nothing");
    c.f.no_award();
}

// #1162 part 3 (decision 1162.6): the contribution review carries the exact valuation. The head is
// plan revision 1 with small() and one request; 12.34 CHF at 5/6 are 617/60 ms.
core::RequestedEffect quoted(int numerator, int denominator, int units) {
    auto request = storage::finance::request(core::RequestedUnit::milliseconds, units, "main");
    request.requires_historical_valuation = true;
    request.exact_requested_units = storage::finance::fraction(numerator, denominator);
    return request;
}

auto parts(const ReviewOutcomeFacts &facts) {
    const auto bundle = facts.bundle.value_or(ApplicationOperationKey{});
    const auto timer = facts.timer.value_or(ReviewTimerSelector{});
    return std::tuple{facts.verified,       facts.blockers,         bundle.operation_scope,
                      bundle.operation_ref, timer.locator.hold_ref, timer.locator.version_ref,
                      timer.ordinal,        timer.signed_request};
}

struct Reviewed : Case {
    ReviewEntryIntent intent;
    std::string plan;
    core::CapturedPlanRevision first;

    // Without a request the head keeps its historical valuation.
    explicit Reviewed(const std::optional<core::RequestedEffect> &request) {
        f.ordinary_review = true;
        if (request) {
            live = valuation(small());
            f.inputs.capture = [capture = f.inputs.capture, request](const intake::Item &item) {
                auto support = capture(item);
                support.requests = {*request};
                return support;
            };
        }
        const auto captured = live;
        received();
        expect(step(P::evidence), S::pending_review, "The evidence waits for the review");
        expect(step(P::capture), S::pending_review, "The plan waits for the review");
        f.store.db.reopen(review_profile);
        planned(captured);
        live = valuation(small("1.25", "4", "5"));
        f.arrival = 99000;
        plan = f.store.db.rows("SELECT plan_ref FROM main.subathon_plan_headers")[0][0]
                   .toByteArray()
                   .toStdString();
        first = revision(1).value();
        intent.selector = {{0}, {1}};
        intent.milestones = std::vector<MilestoneAcceptanceChoice>{};
    }
    std::optional<core::CapturedPlanRevision> revision(std::uint64_t number) {
        std::optional<core::CapturedPlanRevision> found;
        f.store.db.write([&](const auto &session) {
            if (auto stored = SqliteApplicationPlanStore(session).find_revision(plan, number))
                found = std::move(stored->revision);
        });
        return found;
    }
    void restart() {
        f.store.db.reopen(review_profile);
        require(samples == 1 &&
                    f.attempts() == SqlRows{{be64(1), 1, 8000, QByteArray("arrival-L")}} &&
                    revision(1) == first,
                "The restart keeps the one sample, its arrival and the whole first revision");
    }
    ContributionReview::PreviewResult try_preview() {
        auto review = f.store.service();
        return storage::await<ContributionReview::PreviewResult>([&](auto done) {
            review.preview({storage::principal, {intent}}, "synthetic", std::move(done));
        });
    }
    std::vector<ReviewPreviewRow> preview() {
        auto result = try_preview();
        const auto *refusal = std::get_if<ReviewRefusal>(&result);
        require(!refusal, "The preview refuses: " + std::to_string(refusal ? int(*refusal) : -1));
        auto rows = std::get<std::vector<ReviewPreviewRow>>(std::move(result));
        require(rows.size() == 1 && rows[0].facts, "The preview shows its row");
        return rows;
    }
    ReviewCommand bind(const char *key) { return f.store.bind(key, {intent}, preview()); }
    ContributionReview::Result execute(const ReviewCommand &command) {
        auto review = f.store.service();
        return f.store.execute(review, command);
    }
    ContributionReview::Result lookup(const ReviewCommand &command) {
        auto review = f.store.service();
        return storage::await<ContributionReview::Result>([&](auto done) {
            review.lookup(command.key, command.principal, "synthetic", std::move(done));
        });
    }
    ReviewOutcomeFacts row(const ContributionReview::Result &result, ReviewDisposition disposition,
                           ReviewStatus status) {
        const auto &reply = f.store.reply(result);
        require(!reply.stop && reply.rows.size() == 1 && reply.rows[0].disposition == disposition &&
                    reply.rows[0].outcome && reply.rows[0].outcome->facts,
                "The review settles its one row");
        require(reply.rows[0].outcome->status == status,
                "The row has status " + std::to_string(int(reply.rows[0].outcome->status)));
        return *reply.rows[0].outcome->facts;
    }
    // Commits the command. After a restart the lookup and the same command return the same row.
    ReviewOutcomeFacts settled(const ReviewCommand &command, ReviewStatus status,
                               const std::function<void()> &state) {
        const auto facts = row(execute(command), ReviewDisposition::committed, status);
        state();
        restart();
        require(parts(row(lookup(command), ReviewDisposition::existing, status)) == parts(facts) &&
                    parts(row(execute(command), ReviewDisposition::existing, status)) ==
                        parts(facts),
                "Lookup and repeat return the stored row");
        state();
        return facts;
    }
    void state(int main, int claims, int entries, core::ContributionReview review) {
        f.store.head(main, 0, 90);
        for (const auto &[table, count] : {std::pair{"app_claims", claims},
                                           {"app_effects", claims},
                                           {"review_entries", entries}})
            require(f.store.db.rows(QString("SELECT count(*) FROM main.subathon_") + table) ==
                        SqlRows{{count}},
                    std::string("The exact number of rows in ") + table);
        require(f.store.db.rows("SELECT review FROM main.subathon_contributions") ==
                    SqlRows{{int(review)}},
                "The contribution has its review state");
    }
    // The one effect: revision, exact request n/d, rounded units and residual rest/d.
    void effect(std::uint64_t number, const char *n, const char *d, int units, const char *rest) {
        require(f.store.db.rows("SELECT plan_revision,exact_numerator,exact_denominator,"
                                "requested_units,residual_numerator,residual_denominator "
                                "FROM main.subathon_app_effects") ==
                    SqlRows{{be64(number), QByteArray(n), QByteArray(d), units, QByteArray(rest),
                             QByteArray(d)}},
                "The effect keeps the exact request and its residual");
    }
    // A rejected contribution refuses a fresh Accept under another key.
    void refused_later(int entries) {
        intent = {intent.selector};
        intent.milestones = std::vector<MilestoneAcceptanceChoice>{};
        row(execute(bind("later")), ReviewDisposition::committed, ReviewStatus::ineligible);
        state(80000, 0, entries, core::ContributionReview::rejected);
    }
};

// An authorized replacement of the historical head: revision 2 with `n` bytes of explanation.
struct Child : Reviewed {
    core::CapturedPlanRevision next;
    Child(int n, const core::RequestedEffect &request, const Table &table) : Reviewed({}) {
        f.store.db.write([](const auto &session) {
            require(SqliteRetainedContextStore(session).retain(
                        {{RetainedKind::arrival_context, "independent-quote"},
                         "synthetic authorized quote resolution",
                         ConfigurationReference{"cfg"}}) == RetainDisposition::inserted,
                    "The synthetic grant for the replacement is retained");
        });
        next = first;
        next.revision = 2;
        next.parent_revision = 1;
        next.captured.valuation = valuation(table);
        next.captured.requested_effects = {request};
        next.rules.front().explanation = std::string(size_t(n), 'x');
        next.override_decision = {core::OverrideAuthority::authorized, "operator",
                                  "synthetic reason 1", "decision-1"};
        intent.revision = next;
    }
};

using R = core::ContributionReview;

void head_accepted() {
    Reviewed c(quoted(617, 60, 10));
    c.settled(c.bind("accept"), ReviewStatus::applied, [&] {
        c.state(80010, 1, 1, R::accepted);
        c.effect(1, "617", "60", 10, "17");
    });
}

void head_rejected() {
    Reviewed c(quoted(617, 60, 10));
    c.intent.verb = ReviewVerb::reject;
    c.settled(c.bind("reject"), ReviewStatus::rejected, [&] { c.state(80000, 0, 1, R::rejected); });
    c.refused_later(2);
}

// 66 header bytes, then the entry of 1101 + n bytes with the valuation at offset 653.
void child_at_limit() {
    Child c(60339, quoted(617, 60, 10), small());
    const auto command = c.bind("review-1");
    const auto body = hex("0202") + frame(erv1(small()));
    require(body.size() == 190, "The calculated valuation has 190 bytes");
    const auto state = [&] {
        c.state(80010, 1, 1, R::accepted);
        c.effect(2, "617", "60", 10, "17");
        const auto manifest =
            c.f.store.db.rows("SELECT manifest FROM main.subathon_review_work")[0][0].toByteArray();
        require(manifest.size() == 66 + 61440 && manifest.mid(66 + 653, 190) == body,
                "The stored proposal fills its entry and holds the whole literal valuation");
        require(c.revision(2) == c.next, "The appended revision is the whole proposal");
    };
    c.settled(command, ReviewStatus::applied, state);
    auto changed = command;
    changed.entries[0].intent.revision->captured.valuation = valuation(small("1.2"));
    const auto refused = c.execute(changed);
    require(std::holds_alternative<ReviewRefusal>(refused) &&
                std::get<ReviewRefusal>(refused) == ReviewRefusal::identity_conflict,
            "Another source spelling of the same rate is another command");
    state();
}

void child_above_limit() {
    Child c(60340, quoted(617, 60, 10), small());
    const auto refused = c.execute(c.bind("review-1"));
    require(std::holds_alternative<ReviewRefusal>(refused) &&
                std::get<ReviewRefusal>(refused) == ReviewRefusal::batch_too_large,
            "An entry of 61,441 bytes is too large");
    c.state(80000, 0, 0, R::pending);
    require(!c.revision(2), "The refusal appends no revision");
}

void child_of_other_arrival() {
    Child c(0, quoted(617, 60, 10), small());
    c.intent.revision->captured.event.arrival.server_timestamp_utc_ms = 9000;
    const auto shown = c.preview();
    require(shown[0].facts->may_decide && !shown[0].facts->may_apply,
            "The replacement of another arrival can be decided but not applied");
    c.settled(c.bind("review-1"), ReviewStatus::ineligible, [&] {
        c.state(80000, 0, 1, R::pending);
        require(!c.revision(2), "The head stays revision 1");
    });
}

// The selected revision has 803 + 16,216 + 45,000 = 62,019 bytes, more than one entry.
void large_head() {
    Child c(45000, quoted(617, 50, 12), large());
    require(erv1(large()).size() == 16400, "The calculated ERV1 has 16,400 bytes");
    c.f.store.db.write([&](const auto &session) {
        require(SqliteApplicationPlanStore(session).append(c.plan, 1, c.next) ==
                    SqlitePlanAppendDisposition::appended,
                "The plan store commits the large revision before the review");
    });
    c.intent.revision.reset();
    const auto shown = c.preview();
    require(shown[0].facts->may_apply && shown[0].facts->blockers.empty(),
            "The size blocks nothing");
    c.settled(c.bind("accept"), ReviewStatus::applied, [&] {
        c.state(80012, 1, 1, R::accepted);
        c.effect(2, "617", "50", 12, "17");
        require(c.revision(2) == c.next, "The large revision is unchanged");
    });
}

void damaged_head(const QString &sql, const QList<QVariant> &bindings = {}) {
    Reviewed c(quoted(617, 60, 10));
    storage::mutate(c.f.store.db, sql, bindings);
    const auto before = c.counts();
    const auto result = c.try_preview();
    require(std::holds_alternative<ReviewRefusal>(result) &&
                std::get<ReviewRefusal>(result) == ReviewRefusal::unavailable,
            "A damaged exact valuation is unavailable");
    require(c.counts() == before && c.samples == 1, "Nothing is written or sampled again");
    c.state(80000, 0, 0, R::pending);
}

// -80001 = -80000 - 0 - 1: the whole input waits in a timer hold, then the owner decides.
void timer_hold(bool reject) {
    Reviewed c(storage::finance::request(core::RequestedUnit::milliseconds, -80001, "main"));
    c.f.store.facts.current->signed_original = {{1, core::RefundDeficitPolicy::RequireReview}};
    const auto held = c.settled(c.bind("accept"), ReviewStatus::accepted_pending,
                                [&] { c.state(80000, 0, 1, R::accepted); });
    require(held.timer && held.timer->ordinal == 1 && held.timer->signed_request == -80001,
            "The hold keeps the whole signed request at its ordinal");
    c.intent.timer = held.timer;
    c.intent.verb = reject ? ReviewVerb::reject_held : ReviewVerb::continue_timer;
    if (reject) {
        c.intent.milestones.reset();
    } else {
        c.intent.pending_decision_ref = "decision-1";
        const auto reached = c.preview()[0].facts->reached_deficit;
        require(reached && reached->ordinal == 1 && reached->signed_request == -80001 &&
                    reached->locator.version_ref == held.timer->locator.version_ref,
                "The continuation shows the exact deficit");
        c.intent.deficits = {{1, -80001, core::RefundDeficitPolicy::StopAtZero}};
    }
    auto next = c.bind("next");
    next.entries[0].decision_ref = "continuation-decision";
    c.settled(next, reject ? ReviewStatus::rejected : ReviewStatus::timer_resolved, [&] {
        c.state(reject ? 80000 : 0, reject ? 0 : 1, 2, reject ? R::rejected : R::accepted);
        require(c.f.store.db.rows("SELECT component_kind,units FROM main.subathon_app_components "
                                  "WHERE units<>0 ORDER BY component_kind") ==
                    (reject ? SqlRows{} : SqlRows{{0, -80000}, {4, -1}}),
                "Main pays 80,000 and one unit stays unapplied, or nothing moves");
        c.f.store.db.write([&](const auto &session) {
            const auto hold =
                SqliteApplicationHoldStore(session).find(held.timer->locator.hold_ref);
            require(hold && hold->current_version.state == ApplicationHoldState::resolved &&
                        hold->current_version.parent_version_ref == held.timer->locator.version_ref,
                    "The decision closes the exact hold version");
        });
    });
    if (reject)
        c.refused_later(3);
}

// The hold of H, then a continuation with another calculation: +10 ms and no deficit to decide. A
// continuation settles the held request, so both an exact and a historical replacement are invalid.
void timer_replaced() {
    Reviewed c(storage::finance::request(core::RequestedUnit::milliseconds, -80001, "main"));
    c.f.store.facts.current->signed_original = {{1, core::RefundDeficitPolicy::RequireReview}};
    c.f.store.db.write([](const auto &session) {
        require(SqliteRetainedContextStore(session).retain(
                    {{RetainedKind::arrival_context, "independent-quote"},
                     "synthetic authorized quote resolution",
                     ConfigurationReference{"cfg"}}) == RetainDisposition::inserted,
                "The synthetic grant for the replacement is retained");
    });
    const auto held = c.row(c.execute(c.bind("accept")), ReviewDisposition::committed,
                            ReviewStatus::accepted_pending);
    c.intent.timer = held.timer;
    c.intent.verb = ReviewVerb::continue_timer;
    c.intent.pending_decision_ref = "decision-1";
    auto command = c.bind("next");
    command.entries[0].decision_ref = "continuation-decision";
    c.intent.deficits.emplace();
    auto next = c.first;
    next.revision = 2;
    next.parent_revision = 1;
    next.captured.requested_effects = {quoted(617, 60, 10)};
    next.override_decision = {core::OverrideAuthority::authorized, "operator", "synthetic reason 1",
                              "continuation-decision"};
    for (const auto &value : {c.first.captured.valuation, c.legacy}) {
        next.captured.valuation = value;
        c.intent.revision = next;
        const auto shown = c.try_preview();
        const auto *rows = std::get_if<std::vector<ReviewPreviewRow>>(&shown);
        require(!rows,
                "The preview accepts the replacement, may apply: " +
                    std::to_string(rows && rows->at(0).facts && rows->at(0).facts->may_apply));
        require(std::get<ReviewRefusal>(shown) == ReviewRefusal::invalid_selection,
                "The preview calls the replacement invalid");
        command.entries[0].intent = c.intent;
        const auto result = c.execute(command);
        require(std::holds_alternative<ReviewRefusal>(result) &&
                    std::get<ReviewRefusal>(result) == ReviewRefusal::invalid_selection,
                "The execution calls the replacement invalid");
    }
    c.state(80000, 0, 1, R::accepted);
    require(!c.revision(2) &&
                c.f.store.db.rows("SELECT count(*) FROM main.subathon_review_work") == SqlRows{{1}},
            "The refusals append no revision and no work");
    c.f.store.db.write([&](const auto &session) {
        const auto hold = SqliteApplicationHoldStore(session).find(held.timer->locator.hold_ref);
        require(hold && hold->current_version.state == ApplicationHoldState::active &&
                    hold->current_version.locator.version_ref == held.timer->locator.version_ref,
                "The same hold version stays active");
    });
}
} // namespace exact

class Api006PolicyTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
#ifdef SUBATHON_OLD_STORE_CASES // Each row is in one of the two programs.

    void firstConnectAndExplicitImport() {
        check([] {
            Fixture f;
            f.history.available = false;
            expect(
                f.activate(baseline()), S::unproved, // C-4 (288.6)
                "Unknown capability leaves default baseline pending, even with current authority");
            require(f.history.cuts == 1 && f.attempts().isEmpty(),
                    "An unproved cut cannot fabricate an anchor");
            f.history.available = true;
            expect(f.activate(baseline(M::automatic)), S::committed, // C-4 (288.6)
                   "Qualified baseline commits through position 10 inclusive");
            f.store.db.reopen(work_profile);
            auto old = item("past", "9");
            old.facts.source_timestamp_utc_ms = 1795219200000LL;
            old.activity->identity.opaque_id = "past-activity";
            expect(f.submit(old, live_source(f)), S::baseline_only,
                   "Past observation stays baseline-only on the default route");
            require(f.attempts().isEmpty() && disclosed(f).isEmpty(),
                    "Baseline-only audit anchors no receipt or contribution");
            f.no_award();

            auto earliest = item("new", "11");
            earliest.facts.source_timestamp_utc_ms = 1795219200100LL;
            earliest.activity->identity.opaque_id = "new-activity";
            expect(f.submit(earliest, live_source(f)), S::committed,
                   "Earliest proved new item uses ordinary live intake after reopen");
            const auto entry = history_import({2026, 11, 21});
            f.history.upper = "11";
            constexpr qint64 start = 1795219200000LL;
            const auto opened = f.submit(entry, live_source(f));
            require(opened.status == S::committed && opened.resolved_utc_start == start,
                    "Import retains the chosen date's exact bound");
            auto untimed = item("untimed", "10");
            untimed.activity.reset();
            untimed.facts.source_timestamp_utc_ms.reset();
            untimed.source_time = intake::SourceTimeQuality::absent;
            untimed.membership_proof.clear();
            auto request = page({old, untimed});
            request.request.source = live_source(f);
            request.request.operation = entry.key;
            request.request.continuation.reset();
            request.request.resolved_start_ms = start;
            request.request.interval = {intake::Endpoint::inclusive, intake::Endpoint::exclusive,
                                        "date-membership", "position-order"};
            f.rebind_import(request.request); // F1
            request.request.upper.position = "11";
            expect(f.submit(request, live_source(f)), S::committed,
                   "Explicit import admits qualified history and holds unknown membership");
            require(disclosed(f).size() == 2 && disclosed(f).last()[2].toInt() == 0,
                    "History enters ordinary pending Review despite automatic catch-up setting");
            const auto before = storage::protected_data(f.store.db);
            expect(f.submit(request, live_source(f)), S::exact_replay,
                   "Exact import page retry closes its existing disposition");
            require(storage::protected_data(f.store.db) == before,
                    "Import replay adds no new durable support or Review inputs");
        });
    }

    void coverageAndLossStayIndependentOfResubscription() {
        check([] {
            Fixture f;
            auto first = gap(f, M::review);
            auto a = item("12", "12");
            auto b = item("13", "13");
            a.activity->identity.opaque_id = "activity-12";
            b.activity->identity.opaque_id = "activity-13";
            first.items = {a, b};
            first.coverage = intake::RangeProof{
                intake::Coverage::contiguous, "11", "13", "qualified-contiguous-12-13", {}};
            expect(f.submit(first, live_source(f)), S::committed,
                   "Durable covered page advances contiguous frontier only through 13");
            require(f.cursors().front().mid(0, 3) ==
                        SqlRow{2, QByteArray("token-opaque"), QByteArray("13")},
                    "Opaque continuation and coverage frontier stay distinct");
            auto second = first;
            second.items.clear();
            second.request.source = live_source(f);
            second.request.ordinal = 2;
            second.request.continuation = first.next;
            second.request.frontier = "13";
            second.next.reset();
            second.coverage =
                intake::RangeProof{intake::Coverage::lost, "13", "14", "qualified-no-retention",
                                   "source retention expired"};
            expect(f.submit(second, live_source(f)), S::committed,
                   "Qualified loss settles only the proved remaining range");
            auto new_segment = item("15", "15");
            new_segment.activity->identity.opaque_id = "activity-15";
            expect(f.submit(new_segment, live_source(f)), S::committed,
                   "A proved new live segment can coexist with prior gap loss");
            require(f.store.db.rows("SELECT coverage FROM main.subathon_intake_segments "
                                    "ORDER BY revision,ordinal") == SqlRows{{0}, {1}} &&
                        f.store.db.rows("SELECT status FROM main.subathon_intake_gaps") ==
                            SqlRows{{1}},
                    "A newer live item cannot cover the unavailable old position");
        });
        check([] {
            Fixture f;
            auto exhausted = gap(f, M::review);
            exhausted.next.reset();
            expect(f.submit(exhausted, live_source(f)), S::committed,
                   "An exhausted empty page can record pagination without a coverage assertion");
            require(f.store.db.rows("SELECT status FROM main.subathon_intake_gaps") == SqlRows{{0}},
                    "Empty exhaustion without a range proof leaves the gap open");
        });
    }

    void recoveryModes_data() {
        QTest::addColumn<int>("mode");
        QTest::addColumn<bool>("missingRate");
        QTest::newRow("review") << int(M::review) << false;
        QTest::newRow("automatic") << int(M::automatic) << false;
        QTest::newRow("automatic-independent-rate-hold") << int(M::automatic) << true;
        QTest::newRow("record-without-credit") << int(M::record_without_credit) << false;
    }

    void recoveryModes() {
        QFETCH(int, mode);
        QFETCH(bool, missingRate);
        check([&] {
            Fixture f;
            auto first = gap(f, static_cast<M>(mode));
            f.missing_rate = missingRate;
            f.requested_ms = 120000; // 60s rule ×2 at arrival. Source-time modifier is ×1.
            auto input = item("H");
            input.evidence = mode == int(M::record_without_credit)
                                 ? core::PaymentEvidence::unconfirmed
                                 : core::PaymentEvidence::confirmed;
            first.items = {input};
            if (mode == int(M::automatic) && !missingRate)
                f.arm_award(input, 120000); // F6: the original service applies item H
            expect(f.submit(first, live_source(f)), S::committed,
                   "Recovered support uses retained policy basis and original capture");
            const auto saved = disclosed(f);
            require(!saved.isEmpty() && saved.last()[3].toBool() == missingRate,
                    "Independent missing-rate fact is preserved");
            const auto reported = f.submit(intake::Inspect{QByteArray("H")}, live_source(f));
            require(reported.projection && reported.projection->source_utc_ms == 1000 &&
                        reported.projection->source_time == intake::SourceTimeQuality::reliable &&
                        reported.projection->arrival_utc_ms == 8000,
                    "Reporting retains reliable source time alongside captured arrival");
            if (mode == int(M::automatic) && !missingRate) {
                assert_time_award(f);
                require(reported.projection->credited_time_ms == 20000,
                        "Projection exposes actual credited time");
                return;
            }
            f.no_award();
            require(reported.projection->credited_time_ms == 0 &&
                        reported.projection->credited_score == 0 &&
                        reported.projection->credited_progression == 0,
                    "No award publishes known zero credited amounts");
            if (mode == int(M::review)) {
                require(saved.last()[2].toInt() == 0, "Review sets only ordinary pending state");
                const auto selected = *reported.projection;
                f.store.db.reopen(review_profile); // C-3
                auto service = f.store.service();
                ReviewEntryIntent intent;
                intent.selector = {selected.contribution, selected.original};
                intent.milestones = std::vector<MilestoneAcceptanceChoice>{};
                const std::vector entries{intent};
                const auto request =
                    f.store.bind("review-gap", entries, f.store.preview(service, entries));
                const auto reply = f.store.execute(service, request);
                const auto &rows = f.store.reply(reply).rows;
                require(rows.size() == 1 && rows.front().outcome &&
                            rows.front().outcome->status == ReviewStatus::applied,
                        "Authorized ordinary Review applies the retained request");
                assert_time_award(f);
            }
            if (mode == int(M::record_without_credit)) {
                require(saved.last()[4].toInt() == 2 &&
                            reported.projection->evidence == core::PaymentEvidence::unconfirmed &&
                            !reported.projection->authoritative_verified_record_only,
                        "Unconfirmed record-only has zero credit and retains its evidence label");
                auto confirmed = input;
                confirmed.key = "confirm-H";
                confirmed.role = "confirmation";
                confirmed.identifier = confirmed.key;
                confirmed.kind = ContributionObservationKind::confirmation;
                confirmed.evidence = core::PaymentEvidence::confirmed;
                expect(f.submit(confirmed, live_source(f)), S::linked,
                       "Exact verified confirmation uses owning evidence path");
                expect(f.submit(first, live_source(f)), S::exact_replay,
                       "Original page retry preserves record-only state");
                const auto after = f.submit(intake::Inspect{QByteArray("H")}, live_source(f));
                require(after.projection && after.projection->authoritative_verified_record_only &&
                            after.projection->arrival_utc_ms == 8000 &&
                            after.projection->source_utc_ms == 1000 &&
                            after.projection->credited_time_ms == 0 && disclosed(f).last()[4] == 2,
                        "Confirmation changes evidence and verified classification only");
                f.no_award();
            }
        });
    }

#else
    void exactReceiptIdentityAndUnprovedOverlap() {
        check([] {
            Fixture f(fresh_head_fixture::production());
            auto policy = baseline();
            auto mirror = source.scope;
            mirror.account = "B";
            policy.members.append({mirror, "individual", "main", "overlap", false, "mirror"});
            expect(f.activate(policy), S::committed, // C-4 (288.6)
                   "One exact primary and one configured mirror share an overlap set");
            auto primary = item("primary", "11");
            primary.identifier = QByteArray::fromHex("410062");
            primary.activity.reset();
            primary.disjointness_proof = "proved-partition";
            primary.facts.actor_display_name = "Same name";
            primary.facts.payment_reference = core::ReceiptLinkReference{"payments", "p"};
            expect(f.submit(primary, live_source(f)), S::committed,
                   "Proved disjoint receipt identity alone permits primary intake");
            auto same = primary;
            same.key = "repeat";
            f.arrival = 9000;
            expect(f.submit(same, live_source(f)), S::exact_replay,
                   "Distinct attempt preserves the immutable original arrival");
            same.key = "conflict";
            same.facts.money = core::ReceiptMoney{"12.35", "CHF"};
            expect(f.submit(same, live_source(f)), S::conflict,
                   "Conflict records audit and cannot replace original facts");
            auto other = primary;
            other.key = "mirror";
            expect(f.submit(other, live_source(f, mirror)), S::held,
                   "Equal name, amount and payment reference cannot promote a mirror");
            require(
                f.store.db.rows("SELECT count(*) FROM main.subathon_receipts") == SqlRows{{2}} &&
                    disclosed(f).size() == 1 &&
                    f.store.db.rows("SELECT min(server_timestamp_utc_ms),count(*) "
                                    "FROM main.subathon_receipt_attempts") == SqlRows{{8000, 4}},
                "Exact source identities remain distinct with original arrival retained");
            require(
                f.store.db.rows("SELECT identifier_namespace,opaque_id "
                                "FROM main.subathon_receipts WHERE source_account=X'41'") ==
                    SqlRows{{QByteArray::fromHex("00000001530000000864656c6976657279000000014e"),
                             QByteArray::fromHex("410062")}},
                "Binary identity uses independent scope/role/namespace length prefix bytes");
        });
    }
#endif
#ifdef SUBATHON_OLD_STORE_CASES
    void unprovedOverlapBothOrders() {
        for (auto history_first : {false, true}) {
            check([=] {
                Fixture f;
                auto request = gap(f, M::review);
                auto live = item("L");
                auto history = item("H");
                live.activity.reset();
                history.activity.reset();
                request.items = {history};
                request.coverage = intake::RangeProof{
                    intake::Coverage::contiguous, "11", "14", "qualified-retrieval", {}};
                const auto before = disclosed(f);
                const auto live_path = [&] {
                    expect(f.submit(live, live_source(f)), S::held,
                           "Potential overlap is held on the first unproved live observation");
                };
                const auto history_path = [&] {
                    expect(f.submit(request, live_source(f)), S::committed,
                           "Durable history hold satisfies retrieval without admitting support");
                };
                if (history_first) {
                    history_path();
                    live_path();
                } else {
                    live_path();
                    history_path();
                }
                require(disclosed(f) == before,
                        "Neither unproved peer produces evidence or claims");
                f.no_award();
            });
        }
    }

    void aggregateLaneCannotCreateIndividualSupport() {
        check([] {
            Fixture f;
            auto policy = baseline();
            auto aggregate = source.scope; // C-5 (288.7): the aggregate lane has its own scope
            aggregate.account = "B";
            policy.members.append({aggregate, "aggregate", "progression", "aggregate-disjoint",
                                   true, "aggregate-only"});
            expect(f.activate(policy), S::committed, // C-4 (288.6)
                   "Explicitly disjoint aggregate lane owns its own progression path");
            auto total = item("total-100", "11");
            total.activity.reset();
            total.facts.money = core::ReceiptMoney{"100.00", "CHF"};
            total.award_class = "aggregate";
            total.aggregate_metric = "qualified-cumulative-support";
            const auto start = f.submit(total, live_source(f, aggregate));
            require(start.status == S::baseline_only && !start.aggregate_delta,
                    "First qualified comparable total establishes an aggregate baseline");
            total.key = "total-112";
            total.identifier = total.key;
            total.position = "12";
            total.facts.money = core::ReceiptMoney{"112.34", "CHF"};
            const auto advanced = f.submit(total, live_source(f, aggregate));
            require(advanced.status == S::committed &&
                        advanced.aggregate_delta == core::ReceiptMoney{"12.34", "CHF"} &&
                        !advanced.contribution && disclosed(f).isEmpty(),
                    "Exact same-lane delta is CHF 12.34 with zero individual contributions");
            require(f.store.db.rows("SELECT count(*) FROM main.subathon_app_operations "
                                    "WHERE subject_kind=0") == SqlRows{{0}} &&
                        f.store.db.rows("SELECT count(*) FROM main.subathon_app_claims "
                                        "WHERE subject_kind=0") == SqlRows{{0}},
                    "A separately authorized aggregate delta writes no individual operation "
                    "or claim");
            const auto before = storage::protected_data(f.store.db);
            expect(f.submit(total, live_source(f, aggregate)), S::exact_replay,
                   "Stable aggregate observation identity deduplicates the delta");
            require(storage::protected_data(f.store.db) == before,
                    "Exact aggregate replay creates no second accounting operation");
        });
    }

    void missingAggregateGrantCannotApplyDelta() {
        check([] {
            Fixture f;
            configure(f);
            auto total = item("ungranted-total-100", "11");
            total.activity.reset();
            total.facts.money = core::ReceiptMoney{"100.00", "CHF"};
            total.award_class = "aggregate";
            total.aggregate_metric = "qualified-cumulative-support";
            const auto first = f.submit(total, live_source(f));
            require(first.status == S::held && !first.aggregate_delta && !first.contribution &&
                        !first.projection && disclosed(f).isEmpty(),
                    "The individual lane's grant does not authorize an aggregate baseline");
            total.key = "ungranted-total-112";
            total.identifier = total.key;
            total.position = "12";
            total.facts.money = core::ReceiptMoney{"112.34", "CHF"};
            const auto second = f.submit(total, live_source(f));
            require(second.status == S::held && !second.aggregate_delta && !second.contribution &&
                        !second.projection && disclosed(f).isEmpty() &&
                        f.store.db.rows("SELECT count(*) FROM main.subathon_app_operations") ==
                            SqlRows{{0}},
                    "An ungranted exact increase produces no aggregate or individual operation");
            f.no_award();
        });
    }

    void authorityConflictsAndLimits() {
        check([] {
            Fixture f(true);
            auto request = page();
            const auto before = f.cursors();
            f.authority = intake::Authorization::denied;
            expect(f.submit(request), S::denied, "Current refusal precedes protected page lookup");
            f.authority = intake::Authorization::unavailable;
            expect(f.submit(request), S::unavailable,
                   "Unknown authority does not grant disclosure");
            f.authority = intake::Authorization::allowed;
            auto stale = source;
            stale.fence.generation = "old-generation";
            request.request.source = stale;
            expect(f.submit(request, stale), S::stale,
                   "Old-generation page cannot advance new source");
            request.request.source = source;
            for (int n = 0; n != 17; ++n)
                request.items.append(item("distinct-" + QByteArray::number(n)));
            expect(f.submit(request), S::limit_exceeded, "Seventeen items exceed the page count");
            require(f.cursors() == before && f.attempts().isEmpty(),
                    "Refused commands keep exact cursor/gap and stage no receipt");
        });
    }

    void revokedExecutionLeavesGapAndDoesNotAuthorizeReview() {
        check([] {
            Fixture f(true, false);
            f.seed_catch_up(); // C-6 (288.8)
            const auto pending = f.store.seed(
                "manual-review", {storage::finance::request(core::RequestedUnit::milliseconds,
                                                            30000, "main")});
            const std::vector entries{pending};
            auto review = f.store.service();
            const auto command = f.store.bind("manual-review", entries,
                                              f.store.preview(review, entries));
            const auto cursors = f.cursors();
            require(cursors == SqlRows{{1, QByteArray("T"), QByteArray("11"), 0}} &&
                        f.store.db.rows("SELECT outcome FROM main.subathon_intake_operations "
                                        "WHERE operation_ref=X'4f'") == SqlRows{{0}},
                    "Authorized operator has an open gap and active catch-up before revocation");
            const auto history = storage::fenced_history(f.store.db);
            const auto attempts = f.attempts();
            const auto before = storage::protected_data(f.store.db);
            const auto initial_authority = f.inputs.current_authority;
            require(initial_authority(intake::Action::page, source.scope) ==
                        intake::Authorization::allowed,
                    "Exact current scope originally has history execution authority");
            f.inputs.current_authority = [initial_authority](auto action, const auto &scope) {
                if (scope == source.scope &&
                    (action == intake::Action::page || action == intake::Action::resume ||
                     action == intake::Action::catch_up))
                    return intake::Authorization::denied;
                return initial_authority(action, scope);
            };
            auto request = page({item("revoked-recovered")},
                                intake::RangeProof{intake::Coverage::contiguous, "11", "14",
                                                   "qualified-retrieval", {}});
            const auto refusal = f.submit(request);
            expect(refusal, S::denied, "Revoked owner authority denies outstanding history work");
            require(!refusal.attempt && !refusal.contribution && !refusal.projection &&
                        f.inputs.current_authority(intake::Action::inspect, source.scope) ==
                            intake::Authorization::allowed &&
                        f.cursors() == cursors && storage::fenced_history(f.store.db) == history &&
                        f.attempts() == attempts,
                    "Revocation preserves the open gap and exact retained work for later recovery");

            f.store.facts.batch_allowed = false;
            // C-3: the reopen retires `review`, so execution uses a service on the new writer.
            f.store.db.reopen(review_profile);
            auto execution = f.store.service();
            const auto denied = f.store.execute(execution, command);
            require(std::get_if<ReviewRefusal>(&denied) &&
                        std::get<ReviewRefusal>(denied) == ReviewRefusal::denied &&
                        storage::protected_data(f.store.db) == before &&
                        storage::fenced_history(f.store.db) == history,
                    "Manual Review still needs its own authority and writes no award");
            f.no_award();
        });
    }

    void receiptIdentityRoleStreamOriginMatrix() {
        check([] {
            Fixture f(true, false);
            seed_mirror_policy(f);
            auto stream = source;
            stream.scope.stream = "other";
            auto account = source;
            account.scope.account = "B";
            auto provider = source;
            provider.scope.provider = "Q";
            for (const auto &selected : {stream, account, provider})
                seed_additional_mirror(f, selected.scope);
            f.inputs.current_authority = [&](intake::Action, const intake::Scope &candidate) {
                return candidate == source.scope || candidate == stream.scope ||
                               candidate == account.scope || candidate == provider.scope
                           ? intake::Authorization::allowed
                           : intake::Authorization::denied;
            };

            auto delivery = item("delivery", "15");
            delivery.identifier = QByteArray::fromHex("410062");
            delivery.activity.reset();
            auto event = delivery;
            event.key = "event";
            event.role = "event";

            f.arrival = 2000;
            expect(f.submit(delivery), S::held, "Identified delivery mirror commits audit only");
            expect(f.submit(event), S::held, "The same opaque bytes have a distinct event role");
            expect(f.submit(delivery, stream), S::held,
                   "A different stream keeps a distinct receipt");
            expect(f.submit(delivery, account), S::held,
                   "A different account keeps a distinct receipt");
            expect(f.submit(delivery, provider), S::held,
                   "A different provider keeps a distinct receipt");

            const auto delivery_ns =
                QByteArray::fromHex("00000001530000000864656c6976657279000000014e");
            const auto event_ns = QByteArray::fromHex("0000000153000000056576656e74000000014e");
            const auto stream_ns =
                QByteArray::fromHex("000000056f746865720000000864656c6976657279000000014e");
            const auto raw = QByteArray::fromHex("410062");
            const SqlRows originals{{blob8(1), QByteArray("P"), QByteArray("A"), delivery_ns, raw,
                                     2000, QByteArray("12.34")},
                                    {blob8(2), QByteArray("P"), QByteArray("A"), event_ns, raw,
                                     2000, QByteArray("12.34")},
                                    {blob8(3), QByteArray("P"), QByteArray("A"), stream_ns, raw,
                                     2000, QByteArray("12.34")},
                                    {blob8(4), QByteArray("P"), QByteArray("B"), delivery_ns, raw,
                                     2000, QByteArray("12.34")},
                                    {blob8(5), QByteArray("Q"), QByteArray("A"), delivery_ns, raw,
                                     2000, QByteArray("12.34")}};
            const auto selected = [&] {
                return f.store.db.rows(
                    "SELECT receipt_id,provider,source_account,identifier_namespace,"
                    "opaque_id,server_timestamp_utc_ms,money_original_decimal "
                    "FROM main.subathon_receipts ORDER BY receipt_id");
            };
            require(selected() == originals,
                    "Exact binary role, stream and origin are independent identity dimensions");

            f.arrival = 3000;
            auto capture = f.inputs.capture;
            f.inputs.capture = [capture](const auto &input) {
                auto captured = capture(input);
                captured.arrival.connection_ref = "second-connection";
                return captured;
            };
            auto retry = delivery;
            retry.key = "retry";
            expect(f.submit(retry), S::exact_replay,
                   "New delivery appends a retry under the same receipt");
            retry.key = "conflict";
            retry.facts.money = core::ReceiptMoney{"12.35", "CHF"};
            expect(f.submit(retry), S::conflict, "One immutable fact change audits as a conflict");
            require(
                selected() == originals &&
                    f.store.db.rows("SELECT ordinal,disposition,server_timestamp_utc_ms,"
                                    "connection_ref,money_original_decimal "
                                    "FROM main.subathon_receipt_attempts WHERE receipt_id=? "
                                    "ORDER BY ordinal",
                                    {blob8(1)}) ==
                        SqlRows{
                            {1, 0, 2000, QByteArray("connection"), QByteArray("12.34")},
                            {2, 1, 3000, QByteArray("second-connection"), QByteArray("12.34")},
                            {3, 2, 3000, QByteArray("second-connection"), QByteArray("12.35")}} &&
                    f.attempts().size() == 7,
                "Retry and conflict preserve immutable facts, first arrival and orthogonal IDs");
            require(disclosed(f).isEmpty(),
                    "Audit-only identities never become contribution inputs");
            f.no_award();
        });
    }

    void protectedPageAndProofByteEdges_data() {
        QTest::addColumn<bool>("proofEdge");
        QTest::addColumn<int>("over");
        QTest::newRow("page-262144") << false << 0;
        QTest::newRow("page-262145") << false << 1;
        QTest::newRow("proof-16384") << true << 0;
        QTest::newRow("proof-16385") << true << 1;
    }

    void protectedPageAndProofByteEdges() {
        QFETCH(bool, proofEdge);
        QFETCH(int, over);
        check([&] {
            Fixture f(true, false);
            storage::catchup(f.store.db);
            // CV1: 3 magic + 3 tags + six BE32 lengths + format (6),
            // namespace (9), lower/upper (2 each) and absent reason (0).
            constexpr int proof_overhead = 49;
            const auto proof = storage::coverage_document(
                storage::SegmentCoverage::covered, "11", "14", {},
                QByteArray((proofEdge ? 16384 + over : 16384) - proof_overhead, 'w'));
            require(proof.size() == 16384 + (proofEdge ? over : 0),
                    "Qualified range proof includes tags, bound endpoints and all frame lengths");
            QList<QByteArray> items;
            if (!proofEdge) {
                // 5 page header + 8 * 4 item lengths + 5 continuation + 4 proof length.
                items = QList<QByteArray>(7, storage::normalized_item(32768));
                items.append(storage::normalized_item(16338 + over));
            }
            const auto page = framed_page(items, proof);
            require(page.binding.page.size() == (proofEdge ? 16398 : 262144) + over,
                    "Page charges items, continuation and full encoded proof together");
            const auto before = storage::fenced_history(f.store.db);
            const auto admission = storage::transition(f.store.db, [&](const auto &session) {
                return storage::bind_page(session, page).stop;
            });
            require(admission == (over ? storage::Stop::intake_limit : storage::Stop::committed),
                    "Protected owner admits equality and refuses a single additional byte");
            if (over) {
                require(
                    storage::fenced_history(f.store.db) == before && f.attempts().isEmpty(),
                    "Over-limit input leaves exact page, cursor, gap and attempt state unchanged");
                return;
            }
            require(f.store.db.rows("SELECT page,item_count,committed_prefix FROM "
                                    "main.subathon_intake_pages") ==
                        SqlRows{{page.binding.page, items.size(), 0}},
                    "Equality binds complete framed page without processing any items");
            if (proofEdge) {
                require(storage::transition(f.store.db,
                                            [&](const auto &session) {
                                                return storage::finalize_page(session,
                                                                              page.binding);
                                            }) == storage::Stop::committed,
                        "Qualified empty equality page commits coverage in the owning CAS");
                require(f.store.db.rows("SELECT proof FROM main.subathon_intake_pages") ==
                            SqlRows{{proof}},
                        "Finalization retains the entire equality proof including its binding");
            }
        });
    }

    void protectedImportIntentByteEdges_data() {
        QTest::addColumn<int>("over");
        QTest::newRow("intent-16384") << 0;
        QTest::newRow("intent-16385") << 1;
    }

    void protectedImportIntentByteEdges() {
        QFETCH(int, over);
        check([&] {
            Fixture f(true, false);
            // Protected #760 literal IOP1 adds 165 bytes to CUT1. The fixed
            // 44-byte CUT1 structure counts both tags and every length field.
            const QByteArray transcript(16384 + over - 165 - 44, 'w');
            const auto frame = storage::import_frame(transcript);
            require(frame.size() == 16384 + over && 44 + transcript.size() < 16384,
                    "Only the full immutable intent crosses the limit, with a bounded cut");
            const auto request = storage::import_intent(transcript);
            const auto before = storage::fenced_history(f.store.db);
            const auto actual = storage::transition(f.store.db, [&](const auto &session) {
                return storage::bind_history_operation(session, request);
            });
            require(actual == (over ? storage::Stop::intake_limit : storage::Stop::committed),
                    "Owning operation entry admits exact IOP1 equality and refuses one byte more");
            if (over) {
                require(storage::fenced_history(f.store.db) == before && f.attempts().isEmpty(),
                        "Refusal adds no operation, intake and coverable prefix");
            } else {
                require(f.store.db.rows("SELECT intent,next_ordinal,slots FROM "
                                        "main.subathon_intake_operations") ==
                            SqlRows{{frame, 1, 0}},
                        "Exact owner retains full operation intent without consuming a slot");
            }
        });
    }

    void productRefusesOversizeProtectedImportIntent() {
        check([] {
            Fixture f(true, false);
            const auto selection = live_source(f);
            const auto request = history_import({2026, 11, 21});
            f.history.upper = "14";
            constexpr qsizetype ceiling = 16384;
            // CUT1: magic and endpoint tag, five BE32 lengths, position
            // presence tag, then the known profile, position and generation bytes.
            const qsizetype cut_overhead =
                4 + 1 + 5 * 4 + 1 + QByteArrayView("key-v1").size() +
                QByteArrayView("S/history").size() + f.history.upper.size() +
                selection.fence.generation.size();
            require(cut_overhead == 45, "Protected CUT1 framing has 45 bytes before proof");
            f.history.proof = QByteArray(ceiling - cut_overhead, 'p');
            require(cut_overhead + f.history.proof.size() == ceiling &&
                        4 + 4 + cut_overhead + f.history.proof.size() > ceiling,
                    "The qualified cut fits exactly, but IOP1 magic and cut length alone "
                    "make the operation intent exceed the same cap");

            const auto cursors = f.cursors();
            const auto history = storage::fenced_history(f.store.db);
            const auto protected_rows = storage::protected_data(f.store.db);
            require(history[1].isEmpty() && f.attempts().isEmpty() && f.history.cuts == 0,
                    "Initial source has no prior import, receipt attempt or cut observation");
            expect(f.submit(request, selection), S::limit_exceeded,
                   "A qualified import whose protected intent exceeds the cap is refused");
            require(f.history.cuts == 1 && f.history.pages == 0 && f.cursors() == cursors &&
                        storage::fenced_history(f.store.db) == history && f.attempts().isEmpty() &&
                        storage::protected_data(f.store.db) == protected_rows,
                    "Intent refusal leaves no operation, cursor progress, page or item work");
            f.no_award();
        });
    }

    void productRefusesOversizeProtectedPageBeforeItemWork() {
        check([] {
            Fixture f(true, false);
            f.seed_catch_up(); // C-6 (288.8)
            auto request = page({}, intake::RangeProof{intake::Coverage::contiguous, "11", "14",
                                                        "qualified-retrieval", {}});
            QList<QByteArray> documents;
            for (int index = 0; index < 8; ++index) {
                const auto key = "over-byte-" + QByteArray::number(index);
                auto input = item(key, "12." + QByteArray::number(index));
                input.activity->identity.opaque_id = key.toStdString();
                input.normalized = storage::normalized_item(32768);
                documents.append(input.normalized);
                request.items.append(std::move(input));
            }
            const auto proof = storage::coverage_document(storage::SegmentCoverage::covered,
                                                          "11", "14", {}, "qualified-retrieval");
            const auto protected_page = framed_page(documents, proof);
            require(protected_page.binding.page.size() > 262144 &&
                        request.items.size() == 8,
                    "Eight individually admissible frames exhaust the protected page budget "
                    "before counts, lengths and proof are added");

            const auto cursors = f.cursors();
            const auto history = storage::fenced_history(f.store.db);
            const auto before = storage::protected_data(f.store.db);
            expect(f.submit(request), S::limit_exceeded,
                   "Typed over-byte page refuses before starting any item unit");
            require(f.cursors() == cursors && storage::fenced_history(f.store.db) == history &&
                        f.attempts().isEmpty() && storage::protected_data(f.store.db) == before,
                    "Refusal preserves the cursor, gap, coverage and protected rows");
            f.no_award();
        });
    }

    void pageItemCountEqualityAdmitsSixteen() {
        check([] {
            Fixture f;
            auto request = gap(f, M::review);
            for (int index = 0; index < 16; ++index) {
                const auto suffix = QByteArray::number(index).rightJustified(2, '0');
                const auto key = "equal-item-" + suffix;
                auto input = item(key, "12." + suffix);
                input.activity->identity.opaque_id = key.toStdString();
                input.normalized = "I" + storage::frame_fields({"observed", key});
                request.items.append(std::move(input));
            }
            request.coverage = intake::RangeProof{
                intake::Coverage::contiguous, "11", "13", "qualified-sixteen-ordered-items", {}};
            expect(f.submit(request, live_source(f)), S::committed,
                   "A qualified 16-item page commits at the exact count cap");
            const auto cursors = f.cursors();
            require(f.store.db.rows("SELECT ordinal,item_count,committed_prefix,outcome "
                                    "FROM main.subathon_intake_pages") == SqlRows{{1, 16, 16, 1}} &&
                        cursors.size() == 1 &&
                        cursors.front().mid(0, 3) ==
                            SqlRow{2, QByteArray("token-opaque"), QByteArray("13")} &&
                        f.attempts().size() == 16,
                    "All sixteen terminal items are present before coverage and ordinal advance");
            f.no_award();
        });
    }

    void operationPageCapAdmitsOrdinal256() {
        check([] {
            Fixture f(true, false);
            f.seed_catch_up(256, 0); // C-6 (288.8)
            storage::completed_prefix(f.store.db, 255, 0);
            require(f.cursors() == SqlRows{{256, QByteArray("T"), QByteArray("11"), 0}} &&
                        f.store.db.rows("SELECT count(*),max(ordinal),sum(item_count) "
                                        "FROM main.subathon_intake_pages") ==
                            SqlRows{{255, 255, 0}},
                    "Active operation has an exact 255-page durable prefix");
            auto request = page();
            request.request.ordinal = 256;
            request.next.reset();
            expect(f.submit(request), S::committed,
                   "Otherwise qualified final page 256 commits at the exact operation cap");
            require(f.store.db.rows("SELECT ordinal,item_count,committed_prefix,outcome "
                                    "FROM main.subathon_intake_pages WHERE ordinal=256") ==
                            SqlRows{{256, 0, 0, 1}} &&
                        f.store.db.rows("SELECT count(*) FROM main.subathon_intake_pages") ==
                            SqlRows{{256}} &&
                        f.store.db.rows("SELECT next_ordinal FROM main.subathon_intake_operations "
                                        "WHERE operation_ref=X'4f'") == SqlRows{{257}} &&
                        f.attempts().isEmpty(),
                    "Final page counts exactly once without adding an empty receipt");
        });
    }

    void operationPageCapRejectsOrdinal257() {
        check([] {
            Fixture f(true, false);
            f.seed_catch_up(257, 0); // C-6 (288.8)
            storage::completed_prefix(f.store.db, 256, 0);
            const auto before = f.cursors();
            require(before == SqlRows{{257, QByteArray("T"), QByteArray("11"), 0}} &&
                        f.store.db.rows("SELECT count(*),max(ordinal),sum(item_count) "
                                        "FROM main.subathon_intake_pages") ==
                            SqlRows{{256, 256, 0}},
                    "Exact 256-page cap has a committed empty-item prefix and active gap");
            auto request = page();
            request.request.ordinal = 257;
            expect(f.submit(request), S::limit_exceeded,
                   "Otherwise valid page 257 exceeds the operation cap before item work");
            require(f.cursors() == before && f.attempts().isEmpty() &&
                        f.store.db.rows("SELECT count(*) FROM main.subathon_intake_pages") ==
                            SqlRows{{256}},
                    "Operation cap preserves exact bound cursor and old coverage");
        });
    }

    void independentReviewAndConfirmationBlockers() {
        check([] {
            Fixture f;
            auto request = gap(f, M::review);
            f.awaiting_evidence = true;
            f.missing_rate = true;
            auto original = item("H");
            original.evidence = core::PaymentEvidence::unknown;
            request.items = {original};
            expect(f.submit(request, live_source(f)), S::committed,
                   "Recovered unknown evidence retains its genuine ordinary Review closure");
            const auto projected = f.submit(intake::Inspect{QByteArray("H")}, live_source(f));
            require(projected.projection.has_value(), "Select actual admitted original");
            ReviewEntryIntent intent;
            intent.selector = {projected.projection->contribution, projected.projection->original};
            intent.milestones = std::vector<MilestoneAcceptanceChoice>{};
            const std::vector entries{intent};
            f.store.db.reopen(review_profile); // C-3
            auto review = f.store.service();
            const auto preview = f.store.preview(review, entries);
            using B = core::ContributionBlocker;
            require(preview.size() == 1 && preview.front().facts &&
                        preview.front().facts->may_decide &&
                        std::set(preview.front().facts->blockers.begin(),
                                 preview.front().facts->blockers.end()) ==
                            std::set{B::payment_evidence_required, B::missing_rate},
                    "Real ordinary Review may decide the pending review, and its application sees "
                    "the two independently derived blockers");
            const auto command = f.store.bind("accept-held", entries, preview);
            const auto accepted = f.store.execute(review, command);
            const auto &reply = f.store.reply(accepted);
            require(reply.rows.size() == 1 && reply.rows.front().outcome &&
                        reply.rows.front().outcome->status == ReviewStatus::accepted_pending &&
                        reply.rows.front().outcome->facts &&
                        std::set(reply.rows.front().outcome->facts->blockers.begin(),
                                 reply.rows.front().outcome->facts->blockers.end()) ==
                            std::set{B::payment_evidence_required, B::missing_rate},
                    "Acceptance clears only ordinary Review");
            f.store.db.reopen(work_profile); // C-3: intake resumes on the narrow profile
            auto confirmation = original;
            confirmation.key = "evidence-H";
            confirmation.identifier = confirmation.key;
            confirmation.role = "confirmation";
            confirmation.kind = ContributionObservationKind::confirmation;
            confirmation.evidence = core::PaymentEvidence::confirmed;
            expect(f.submit(confirmation, live_source(f)), S::linked,
                   "Verified confirmation links to the original");
            require(disclosed(f) ==
                        SqlRows{{blob8(projected.projection->original.value), 2, 2, 1, 0}},
                    "Confirmed evidence clears its blocker while missing rate and capture remain");
            f.no_award();
        });
    }

    void handoffRetainsPendingOriginalAndFencesOldSource() {
        check([] {
            Fixture f;
            auto request = gap(f, M::review, true);
            f.requested_ms = 60000;
            request.items = {item("H")};
            expect(f.submit(request, live_source(f)), S::committed,
                   "Old source owns exact pending original");
            const auto original = f.submit(intake::Inspect{QByteArray("H")}, live_source(f));
            require(original.projection.has_value(), "Old original has the retained capture");
            auto next = source.scope;
            next.account = "B";
            const auto target = f.enroll(next);   // F4: B's read-back head after #815 enrollment
            const auto previous = live_source(f); // A re-read after enrollment (#815 :42)
            const auto facts = storage::protected_data(f.store.db);
            intake::Baseline handoff{
                intake::CutPurpose::new_only_handoff,
                {{previous.scope, "individual", "main", "overlap", false, "old-primary"},
                 {next, "individual", "main", "overlap", true, "new-primary"}},
                M::automatic,
                previous};
            f.history.proof.clear();
            expect(f.submit(handoff, target), S::unproved,
                   "Unproved discontinuity leaves the old award configuration intact");
            f.history.proof = "proved-new-only-including-old-pending-envelope";
            f.history.upper = "14";
            f.requested_ms = 120000;
            expect(f.submit(handoff, target), S::committed,
                   "Qualified new-only proof fences both award paths in one revision");
            require(storage::protected_data(f.store.db) == facts,
                    "Handoff preserves unrelated rows and retained original without auto-claim");
            expect(f.submit(request, previous), S::stale,
                   "Old generation cannot commit bound history");
            require(f.store.db.rows("SELECT count(*) FROM main.subathon_app_claims") ==
                        SqlRows{{1}},
                    "No new claim follows the switch itself");
            f.store.head(85000, 0, 90);
            f.store.db.reopen(review_profile); // C-3
            auto review = f.store.service();
            ReviewEntryIntent selected;
            selected.selector = {original.projection->contribution, original.projection->original};
            selected.milestones = std::vector<MilestoneAcceptanceChoice>{};
            const std::vector entries{selected};
            const auto accept =
                f.store.bind("accept-old", entries, f.store.preview(review, entries));
            const auto applied = f.store.execute(review, accept);
            const auto &results = f.store.reply(applied).rows;
            require(results.size() == 1 && results.front().outcome &&
                        results.front().outcome->status == ReviewStatus::applied &&
                        f.store.db.rows("SELECT requested_units FROM main.subathon_app_effects "
                                        "ORDER BY requested_units") == SqlRows{{5000}, {60000}},
                    "Eligible old Review uses the old 60s request under current caps");
        });
    }

    void legacyAdoptionKeepsUnprovedHistoryAtIntake() {
        check([] {
            Fixture f;
            const auto legacy = storage::managed("legacy", 2000, "legacy-valuation");
            const auto durable = storage::legacy_receipt(f.store.db, legacy);
            require(storage::evidence(f.store.db, legacy, durable).contribution_id ==
                        core::ContributionId{0},
                    "Independent legacy owner created actual retained original without API-006");
            auto adoption = baseline(M::automatic);
            adoption.purpose = intake::CutPurpose::legacy_adoption;
            f.history.available = false;
            expect(f.adopt(adoption), S::unproved, // C-4 (288.6, F4)
                   "Legacy missing cursor leaves adoption pending without new-only proof");
            const auto legacy_facts = disclosed(f);
            require(legacy_facts.size() == 1 && f.attempts().size() == 1,
                    "Legacy committed accounting stays visible during pending adoption");
            f.history.available = true;
            f.history.proof = "new-only-beyond-legacy-award-envelope";
            expect(f.adopt(adoption), S::committed, // C-4 (288.6, F4)
                   "Qualified legacy baseline commits");
            auto post_cut = item("new", "11");
            post_cut.activity->identity.opaque_id = "new-only";
            f.arm_award(post_cut, 60000); // F6: the original service applies item 11
            const auto post = f.submit(post_cut, live_source(f));
            // C-2 (937.6): the legacy original took the store's first ContributionId 0 and
            // the adoption baselines admit no item (consistent with all.size() == 3 below),
            // so the next allocation (last + 1) is 1. ID 0 is valid; never test nonzero.
            require(post.status == S::applied && post.contribution &&
                        *post.contribution == core::ContributionId{1},
                    "Only proved post-cut support follows ordinary live application");

            const auto import = history_import({2026, 11, 21});
            const auto opened = f.submit(import, live_source(f));
            require(opened.status == S::committed && opened.resolved_utc_start,
                    "Scoped legacy import has immutable date and upper bound");
            auto unresolved = item("unknown-old", "8");
            unresolved.activity.reset();
            unresolved.facts.source_timestamp_utc_ms = *opened.resolved_utc_start;
            auto clear = item("disjoint-old", "9");
            clear.activity.reset();
            clear.disjointness_proof = "proved-beyond-legacy-possible-award-overlap";
            clear.facts.source_timestamp_utc_ms = *opened.resolved_utc_start + 1;
            auto historic = page({unresolved, clear});
            historic.request.source = live_source(f);
            historic.request.operation = import.key;
            historic.request.continuation.reset();
            historic.request.resolved_start_ms = opened.resolved_utc_start;
            historic.request.interval = {intake::Endpoint::inclusive, intake::Endpoint::exclusive,
                                         "date-membership", "position-order"};
            f.rebind_import(historic.request); // F1
            historic.request.upper.position = "10";
            expect(f.submit(historic, live_source(f)), S::committed,
                   "Legacy import separates qualified reviewable input from unproved historical "
                   "overlap");
            const auto all = disclosed(f);
            require(all.size() == 3 && all.first() == legacy_facts.first() &&
                        all.last()[2].toInt() == 0 &&
                        f.store.db.rows("SELECT count(*) FROM main.subathon_app_claims") ==
                            SqlRows{{1}},
                    "Unproved history contributes nothing and disjoint history enters Review");
        });
    }

    void quotaPreflightHoldsWholePageUntilResolution() {
        check([] {
            Fixture f(true, false);
            f.seed_catch_up(); // C-6 (288.8)
            const auto normalized = storage::normalized_item(18);
            f.store.db.write([&](const auto &s) {
                (void)s.execute(
                    {"WITH RECURSIVE e(n) AS (SELECT 1 UNION ALL SELECT n+1 FROM e WHERE n<256) "
                     "INSERT INTO main.subathon_intake_entries("
                     "installation,provider,account,stream,intake_ref,epoch,generation,"
                     "policy_revision,input,provenance,arrival_ms,phase,disposition,"
                     "quarantine_bytes) "
                     "SELECT X'696e7374616c6c',X'50',X'41',X'53',CAST(printf('%d',n) AS BLOB),"
                     "1,X'6733',1,?,X'70',8000,2,1,28 FROM e",
                     {normalized}});
            });
            require(f.store.db.rows("SELECT count(quarantine_bytes),sum(quarantine_bytes) "
                                    "FROM main.subathon_intake_entries") == SqlRows{{256, 7168}},
                    "Only stream entry count is saturated; both byte budgets have spare room");
            auto unknown = item("new-unidentified");
            unknown.identifier.reset();
            unknown.activity.reset();
            auto request =
                page({unknown},
                     intake::RangeProof{
                         intake::Coverage::contiguous, "11", "14", "qualified-retrieval", {}});
            const auto before = storage::fenced_history(f.store.db);
            expect(f.submit(request), S::quarantine_full,
                   "New unidentified item preflights whole page against stream quota");
            require(storage::fenced_history(f.store.db) == before && f.attempts().isEmpty(),
                    "Quarantine refusal adds no row, receipt, coverage or progress");
            const intake::QuarantineEntry existing{source.scope, "1",          normalized, "p",
                                                   8000,         source.fence, {}};
            require(storage::transition(f.store.db,
                                        [&](const auto &s) {
                                            return storage::quarantine_result(
                                                intake::stage_quarantine_resolution(
                                                    s, existing, "current-authority"));
                                        }) == storage::Stop::committed,
                    "Owning retention path frees exactly one fixture slot");
            expect(f.submit(request), S::committed,
                   "Identical page can commit its unresolved item after qualified resolution");
            require(f.store.db.rows("SELECT intake_ref FROM main.subathon_intake_entries "
                                    "WHERE operation_ref=X'4f' AND quarantine_bytes IS NOT NULL") ==
                            SqlRows{{QByteArray("new-unidentified")}} &&
                        f.store.db.rows(
                            "SELECT committed_prefix,outcome FROM main.subathon_intake_pages") ==
                            SqlRows{{1, 1}} &&
                        f.attempts().isEmpty(),
                    "Coverage can commit only with a terminal durable unidentified disposition");
        });
    }

    void civilDateUsesRetainedBasis_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("midnight-gap") << 0;
        QTest::newRow("midnight-fold") << 1;
        QTest::newRow("full-day-skip") << 2;
        QTest::newRow("unsupported-date") << 3;
    }

    void civilDateUsesRetainedBasis() {
        QFETCH(int, variant);
        check([&] {
            Fixture f(true, false);
            constexpr qint64 utc_d = 1795219200000LL;
            if (variant == 0)
                f.zone = intake::ZoneBasis{0, {{utc_d, 3600}}};
            else if (variant == 1)
                f.zone = intake::ZoneBasis{3600, {{utc_d, 0}}};
            else if (variant == 2)
                f.zone = intake::ZoneBasis{0, {{utc_d, 86400}}};
            const auto input = history_import({2026, 11, 21}, "Synthetic/Frozen");
            const auto before = f.cursors();
            const auto operations =
                f.store.db.rows("SELECT count(*) FROM main.subathon_intake_operations");
            const auto result = f.submit(input);
            if (variant == 2 || variant == 3) {
                expect(result, S::invalid_import_date,
                       "Skipped or unsupported date fails before operation");
                require(
                    f.cursors() == before &&
                        f.store.db.rows("SELECT count(*) FROM main.subathon_intake_operations") ==
                            operations,
                    "Invalid import date creates no operation or progress");
                return;
            }
            const auto expected = variant == 0 ? utc_d : utc_d - 3600000;
            require(result.status == S::committed && result.resolved_utc_start == expected,
                    "Gap takes first real instant; fold takes earlier midnight");
            auto different = input;
            different.local_date = QDate(2026, 11, 22);
            expect(f.submit(different), S::conflict,
                   "Same installation operation key cannot bind a different resolved start");
            f.zone = intake::ZoneBasis{7200, {}};
            const auto exact = f.submit(input);
            require(exact.status == S::exact_replay && exact.resolved_utc_start == expected,
                    "Exact retry reuses persisted UTC and retained zone basis");
        });
    }

    // r3 L285: "Changing a single immutable fact is a conflict with no new award"; r3
    // L252-253: "changed bound intent/accepted-page bytes return `Conflict`".
    void mutationLiveIdentified_data() { mutation::rows(); }
    void mutationLiveIdentified() {
        QFETCH(QByteArray, field);
        check([&] {
            Fixture f;
            configure(f);
            const auto base = item("base", "11");
            expect(f.submit(base, live_source(f)), S::committed, "Identified live item admitted");
            expect(f.submit(mutation::changed(base, field), live_source(f)), S::conflict,
                   mutation::named("Changed identified live field conflicts", field).c_str());
        });
    }

    // r3 L131: "Quarantine under a local intake locator, known facts and reason"; r3 L248:
    // "An exact replay of a durable intake key consumes no extra quota"; r3 L285 as above.
    void mutationLiveUnidentified_data() { mutation::rows(); }
    void mutationLiveUnidentified() {
        QFETCH(QByteArray, field);
        check([&] {
            Fixture f;
            configure(f);
            auto base = item("unidentified", "11");
            base.identifier.reset();
            expect(f.submit(base, live_source(f)), S::held, "Unidentified live item quarantined");
            expect(f.submit(mutation::changed(base, field), live_source(f)), S::conflict,
                   mutation::named("Changed quarantined live field conflicts", field).c_str());
        });
    }

    // r3 L63-64: "Retain an immutable binding to the exact page once item processing starts.
    // An exact committed page retry returns the existing disposition"; r3 L252-253.
    void mutationPage_data() {
        mutation::rows();
        for (const auto *field : {"next", "coverage.meaning", "coverage.lower", "coverage.upper",
                                  "coverage.proof", "coverage.loss_reason"})
            QTest::newRow(field) << QByteArray(field);
        // V288I-15 (288.28-288.30): the page request fields of the bound page. Page-route
        // order after authorization (288.30): shape -> InvalidInput, then comparison with the
        // retained bound intent and page bytes -> Conflict or exact replay, then environment
        // basis -> Stale, then freshly supplied proofs -> InvalidInput. Each row's class is
        // set in mutationPage below.
        for (const auto *field :
             {"request.continuation", "request.frontier", "request.interval.start",
              "request.interval.end", "request.interval.membership_basis",
              "request.interval.order_basis", "request.upper.format", "request.upper.namespace",
              "request.upper.position", "request.upper.qualified_generation", "request.upper.proof",
              "request.resolved_start_ms", "request.source.profile"})
            QTest::newRow(field) << QByteArray(field);
    }
    void mutationPage() {
        QFETCH(QByteArray, field);
        check([&] {
            Fixture f;
            auto request = gap(f, M::review);
            request.items = {item("H", "12")};
            request.coverage = intake::RangeProof{
                intake::Coverage::contiguous, "11", "14", "qualified-retrieval", {}};
            expect(f.submit(request, live_source(f)), S::committed, "Page committed");
            auto changed = request;
            if (field == "next")
                changed.next = QByteArray("token-2");
            else if (field == "coverage.meaning")
                changed.coverage->meaning = intake::Coverage::recovered;
            else if (field == "coverage.lower")
                changed.coverage->lower = "12";
            else if (field == "coverage.upper")
                changed.coverage->upper = "13";
            else if (field == "coverage.proof")
                changed.coverage->proof = "other-proof";
            else if (field == "coverage.loss_reason")
                changed.coverage->loss_reason = "other-reason";
            else if (field.startsWith("request."))
                mutation::change_request(changed.request, field);
            else
                changed.items[0] = mutation::changed(changed.items[0], field);
            // r3 L251 "invalid shape ... returns `InvalidInput`": catch-up endpoint kinds are
            // fixed (exclusive start, inclusive end) and the exact UTC start is import-only
            // (r3 L178). Every other row, the whole request.upper included, changes the
            // request bound from the retained operation intent (175 A L192-194, 288.30):
            // r3 L252-253 "changed bound intent/accepted-page bytes return `Conflict`".
            const auto expected = field == "request.interval.start" ||
                                          field == "request.interval.end" ||
                                          field == "request.resolved_start_ms"
                                      ? S::invalid_input
                                      : S::conflict;
            expect(f.submit(changed, live_source(f)), expected,
                   mutation::named("Changed accepted page field refuses", field).c_str());
        });
    }

    void mutationImport_data() {
        QTest::addColumn<QByteArray>("field");
        QTest::addColumn<int>("expected");
        // r3 S7 (L293) and L66-67: "A changed intent conflicts".
        QTest::newRow("local_date") << QByteArray("local_date") << int(S::conflict);
        QTest::newRow("zone_id") << QByteArray("zone_id") << int(S::conflict);
        QTest::newRow("zone_basis") << QByteArray("zone_basis") << int(S::conflict);
        // r3 L178: the gap ref belongs to catch-up; r3 L251: "invalid shape ... InvalidInput".
        QTest::newRow("gap") << QByteArray("gap") << int(S::invalid_input);
        // A single-field purpose change yields a catch-up without a gap: this row tests the
        // shape refusal (r3 L251), not a purpose-intent conflict.
        QTest::newRow("purpose-shape") << QByteArray("purpose") << int(S::invalid_input);
    }
    void mutationImport() {
        QFETCH(QByteArray, field);
        QFETCH(int, expected);
        check([&] {
            Fixture f;
            configure(f);
            f.history.upper = "11";
            const auto base = history_import({2026, 11, 21});
            expect(f.submit(base, live_source(f)), S::committed, "Import committed");
            auto changed = base;
            if (field == "local_date")
                changed.local_date = QDate(2026, 11, 22);
            else if (field == "zone_id")
                changed.zone_id = "Synthetic/Frozen";
            else if (field == "zone_basis")
                changed.zone_basis = "other-rules";
            else if (field == "gap")
                changed.gap = QByteArray("G");
            else
                changed.purpose = intake::HistoryPurpose::catch_up;
            expect(f.submit(changed, live_source(f)), S(expected),
                   mutation::named("Changed import field refuses", field).c_str());
        });
    }

    void mutationCatchUp_data() {
        QTest::addColumn<QByteArray>("field");
        QTest::addColumn<int>("expected");
        // r3 L66-67: "A changed intent conflicts".
        QTest::newRow("gap") << QByteArray("gap") << int(S::conflict);
        // r3 L178: local date and zone are used by import only; r3 L251: invalid shape.
        QTest::newRow("local_date") << QByteArray("local_date") << int(S::invalid_input);
        QTest::newRow("zone_id") << QByteArray("zone_id") << int(S::invalid_input);
        QTest::newRow("zone_basis") << QByteArray("zone_basis") << int(S::invalid_input);
        // A single-field purpose change yields an import carrying a gap: this row tests the
        // shape refusal (r3 L251), not a purpose-intent conflict.
        QTest::newRow("purpose-shape") << QByteArray("purpose") << int(S::invalid_input);
    }
    void mutationCatchUp() {
        QFETCH(QByteArray, field);
        QFETCH(int, expected);
        check([&] {
            Fixture f;
            (void)gap(f, M::review);
            intake::BeginHistory changed{
                "O", intake::HistoryPurpose::catch_up, QByteArray("G"), {}, {}, {}};
            if (field == "gap")
                changed.gap = QByteArray("G2");
            else if (field == "local_date")
                changed.local_date = QDate(2026, 1, 1);
            else if (field == "zone_id")
                changed.zone_id = "Europe/Zurich";
            else if (field == "zone_basis")
                changed.zone_basis = "frozen-zone-rules";
            else
                changed.purpose = intake::HistoryPurpose::import;
            expect(f.submit(changed, live_source(f)), S(expected),
                   mutation::named("Changed catch-up field refuses", field).c_str());
        });
    }

    void mutationGap_data() {
        QTest::addColumn<QByteArray>("field");
        QTest::addColumn<int>("expected");
        // No replay path. The same OpenGap repeated under a fresh selection: G stays bound to
        // its before-fence; r3 L50 "Never overwrite an old gap"; r3 L252-253 conflict.
        QTest::newRow("fresh-selection-repeat") << QByteArray("repeat") << int(S::conflict);
        // 175 A L183: "Retain observed_utc_ms=7000 only via the independent gap-observation
        // producer matching that echo"; r3 L251: an invalid supplied proof is InvalidInput.
        QTest::newRow("observed_utc_ms") << QByteArray("observed_utc_ms") << int(S::invalid_input);
    }
    void mutationGap() {
        QFETCH(QByteArray, field);
        QFETCH(int, expected);
        check([&] {
            Fixture f;
            (void)gap(f, M::review);
            const intake::OpenGap changed{"G", field == "observed_utc_ms" ? 7001 : 7000};
            expect(f.submit(changed, live_source(f)), S(expected),
                   mutation::named("Repeated OpenGap never replays", field).c_str());
        });
    }

    void mutationHandoff_data() {
        QTest::addColumn<QByteArray>("field");
        QTest::addColumn<int>("expected");
        // No replay path: a committed handoff moves both fences, so each repeat under the old
        // target selection pins "no replay -> stale" (r3 L252: "a stale basis returns
        // `Stale`"), not the binding of its field.
        for (const auto *field : {"repeat", "members", "mode", "purpose"})
            QTest::newRow((QByteArray("no-replay-") + field).constData())
                << QByteArray(field) << int(S::stale);
        // r3 L251: a handoff without its previous source is invalid shape.
        QTest::newRow("previous-shape") << QByteArray("previous") << int(S::invalid_input);
    }
    void mutationHandoff() {
        QFETCH(QByteArray, field);
        QFETCH(int, expected);
        check([&] {
            Fixture f;
            auto request = gap(f, M::review, true);
            f.requested_ms = 60000;
            request.items = {item("H")};
            expect(f.submit(request, live_source(f)), S::committed, "Old source original");
            auto next = source.scope;
            next.account = "B";
            const auto target = f.enroll(next);
            const auto previous = live_source(f);
            intake::Baseline handoff{
                intake::CutPurpose::new_only_handoff,
                {{previous.scope, "individual", "main", "overlap", false, "old-primary"},
                 {next, "individual", "main", "overlap", true, "new-primary"}},
                M::automatic,
                previous};
            f.history.proof = "proved-new-only-including-old-pending-envelope";
            f.history.upper = "14";
            expect(f.submit(handoff, target), S::committed, "Handoff committed");
            auto changed = handoff;
            if (field == "members")
                changed.members.removeLast();
            else if (field == "mode")
                changed.mode = M::review;
            else if (field == "purpose")
                changed.purpose = intake::CutPurpose::legacy_adoption;
            else if (field == "previous")
                changed.previous.reset();
            expect(f.submit(changed, target), S(expected),
                   mutation::named("Repeated handoff never replays", field).c_str());
        });
    }

    // V288I-20 (288.34): a bound live key resubmitted with the same Item under a different
    // Selection.profile. 175 A L37: "The owner revalidates the current scope, action
    // authority, full fence, registry and applicable immutable intent"; r3 L252: "a stale
    // basis returns `Stale`". The resumed row also expects no contribution and no claim.
    void boundKeyUnderOtherProfile_data() {
        QTest::addColumn<QByteArray>("bound");
        for (const auto *bound : {"identified", "unidentified", "resumed-after-receipt"})
            QTest::newRow(bound) << QByteArray(bound);
    }
    void boundKeyUnderOtherProfile() {
        QFETCH(QByteArray, bound);
        check([&] {
            Fixture f;
            configure(f);
            auto base = item("base", "11");
            if (bound == "unidentified")
                base.identifier.reset();
            if (bound == "resumed-after-receipt") {
                // Interrupt after the receipt: the fourth live check is the evidence unit's.
                const auto authority = f.inputs.current_authority;
                int checks = 0;
                f.inputs.current_authority = [&](auto action, const auto &scope) {
                    if (action == intake::Action::live && ++checks == 4)
                        return intake::Authorization::denied;
                    return authority(action, scope);
                };
                expect(f.submit(base, live_source(f)), S::denied, "Interrupted after receipt");
                f.inputs.current_authority = authority;
                require(f.attempts().size() == 1 && disclosed(f).isEmpty(),
                        "The receipt is committed and no contribution exists yet");
                f.arm_award(base, 60000);
            } else {
                expect(f.submit(base, live_source(f)),
                       bound == "identified" ? S::committed : S::held, "Live key bound");
            }
            auto other = live_source(f);
            other.profile = "wrong-profile";
            expect(f.submit(base, other), S::stale,
                   mutation::named("Bound key under another profile is stale", bound).c_str());
            require(bound != "resumed-after-receipt" ||
                        (disclosed(f).isEmpty() &&
                         f.store.db.rows("SELECT count(*) FROM main.subathon_app_claims") ==
                             SqlRows{{0}}),
                    "A stale resumption creates no contribution and no claim");
        });
    }

    // V288I-21 (288.34): two fields shift a NUL byte between them on a quarantined key. r3
    // L285 (P2) treats bytes `41 00 62` as an opaque identifier, so NUL is valid input; r3
    // L252-253: "changed bound intent/accepted-page bytes return `Conflict`".
    void quarantineNulShiftConflicts() {
        check([] {
            Fixture f;
            configure(f);
            auto base = item("nul-shift", "11");
            base.identifier.reset();
            base.activity->identity.opaque_id = std::string("K\0x", 3);
            base.activity->verification_ref = "v";
            expect(f.submit(base, live_source(f)), S::held, "Unidentified live item quarantined");
            auto shifted = base;
            shifted.activity->identity.opaque_id = "K";
            shifted.activity->verification_ref = std::string("x\0v", 3);
            expect(f.submit(shifted, live_source(f)), S::conflict,
                   "Two fields shifting a NUL byte are a changed input");
        });
    }

    // V288I-25 (288.35): one NUL-shift row per remaining joined site on a quarantined key.
    // r3 L285 (P2: bytes `41 00 62` are an opaque identifier, so NUL is valid input); r3
    // L252-253: "changed bound intent/accepted-page bytes return `Conflict`".
    void quarantineNulShiftSites_data() {
        QTest::addColumn<QByteArray>("site");
        for (const auto *site : {"payment_reference", "activity_reference"})
            QTest::newRow(site) << QByteArray(site);
    }
    void quarantineNulShiftSites() {
        QFETCH(QByteArray, site);
        check([&] {
            Fixture f;
            configure(f);
            auto base = item("nul-shift-" + site, "11");
            base.identifier.reset();
            auto shifted = base;
            auto &a = base.facts;
            auto &b = shifted.facts;
            auto &x = site == "payment_reference" ? a.payment_reference : a.activity_reference;
            auto &y = site == "payment_reference" ? b.payment_reference : b.activity_reference;
            x = core::ReceiptLinkReference{std::string("ns\0A", 4), "b"};
            y = core::ReceiptLinkReference{"ns", std::string("A\0b", 3)};
            expect(f.submit(base, live_source(f)), S::held, "Unidentified live item quarantined");
            expect(f.submit(shifted, live_source(f)), S::conflict,
                   mutation::named("Two fields shifting a NUL byte are a changed input", site)
                       .c_str());
        });
    }

    // V288I-23/V288I-24 (288.34, 288.35): unchanged request, retained qualification not
    // reconstructible (simulated by clearing it; registry revision unchanged) -> `stale`.
    // The rule is cause-independent: r3 L252 "a stale basis returns `Stale`" (288.30 step 4).
    void movedRegistryPageReplayIsStale() {
        check([] {
            Fixture f;
            auto request = gap(f, M::review);
            request.items = {item("H", "12")};
            request.coverage = intake::RangeProof{
                intake::Coverage::contiguous, "11", "14", "qualified-retrieval", {}};
            expect(f.submit(request, live_source(f)), S::committed, "Page committed");
            // Simulated by clearing the retained qualification; the registry revision is unchanged.
            f.qualified_pages.clear();
            expect(
                f.submit(request, live_source(f)), S::stale,
                "An unchanged page whose retained qualification cannot be reconstructed is stale");
        });
    }

    // V288I-30 (288.37): a null and an empty byte field are the same Item value (QByteArray
    // == treats them as equal, as the identified AIC1 path does), so a quarantined key
    // resubmitted with only that swap is an exact repeat: r3 L248 "An exact replay of a
    // durable intake key consumes no extra quota".
    void quarantineNullEqualsEmpty() {
        check([] {
            Fixture f;
            configure(f);
            auto base = item("null-empty", "11");
            base.identifier.reset();
            base.disjointness_proof = QByteArray{};
            expect(f.submit(base, live_source(f)), S::held, "Unidentified live item quarantined");
            auto same = base;
            same.disjointness_proof = QByteArray("");
            require(same.disjointness_proof.isEmpty() && !same.disjointness_proof.isNull() &&
                        base.disjointness_proof.isNull(),
                    "The resubmission differs only in null versus empty bytes");
            expect(f.submit(same, live_source(f)), S::exact_replay,
                   "Null and empty byte fields are the same quarantined input");
        });
    }

#else
    // R2, R3, D2 and D3 are controls. The other rows need AIC1\4 (intended red).
    void exactCapture_data() {
        QTest::addColumn<std::function<void()>>("row");
        const auto add = [](const char *name, std::function<void()> row) {
            QTest::newRow(name) << row;
        };
        add("R2", [] { exact::restart(2, false); });
        add("R3", [] { exact::restart(3, false); });
        add("R4", [] { exact::restart(4, false); });
        add("D2", [] { exact::restart(2, true); });
        add("D3", [] { exact::restart(3, true); });
        add("D4", [] { exact::restart(4, true); });
        add("B0", [] {
            exact::custody(exact::small(), 16171, 16572, true);
            exact::custody(exact::small(), 16172, 16573, false);
        });
        add("B2", [] { exact::custody(exact::large(), 0, 16617, true); });
        add("I", [] { exact::refused_or_vetoed(true); });
        add("A", [] { exact::refused_or_vetoed(false); });
        add("X", [] { exact::missing_context(); });
        add("W", [] { exact::foreign_context(); });
    }
    void exactCapture() {
        QFETCH(std::function<void()>, row);
        check(row);
    }

    // D and M are controls. The other rows need the exact valuation in the review (intended red).
    void exactReview_data() {
        QTest::addColumn<std::function<void()>>("row");
        const auto add = [](const char *name, std::function<void()> row) {
            QTest::newRow(name) << row;
        };
        add("R", exact::head_accepted);
        add("F", exact::head_rejected);
        add("B", exact::child_at_limit);
        add("B1", exact::child_above_limit);
        add("W", exact::child_of_other_arrival);
        add("L", exact::large_head);
        add("D", [] {
            exact::damaged_head("UPDATE main.subathon_valuation_snapshots SET document=?",
                                {"RSV2" + exact::erv1(exact::small()).last(136).sliced(4)});
        });
        add("M", [] {
            exact::damaged_head("UPDATE main.subathon_plan_revisions SET exact_snapshot_ref=NULL");
        });
        add("H", [] { exact::timer_hold(false); });
        add("J", [] { exact::timer_hold(true); });
        add("K", exact::timer_replaced);
    }
    void exactReview() {
        QFETCH(std::function<void()>, row);
        check(row);
    }
#endif
};

QTEST_GUILESS_MAIN(Api006PolicyTests)
#include "policy_tests.moc"
