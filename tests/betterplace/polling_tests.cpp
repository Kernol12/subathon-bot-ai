// SPDX-License-Identifier: GPL-3.0-or-later
#include <QTest>
#include <betterplace/public_polling.hpp>

namespace {
using namespace subathon;
using namespace subathon::betterplace;
using namespace subathon::server;
using Failure = PollFailure;
using Payload = std::variant<PublicFrame, TransportFailure>;

// Only the released portions of the frozen r2 examples. No intake, comparison or recovery.
class PublicPollingTests final : public QObject {
    Q_OBJECT
  private Q_SLOTS:
    void B1_reportedSnapshots();
    void B2_nullableTotalsAndZero();
    void B3_publicOpinions();
    void B4_projectionAndIndependentTimes();
    void B5_currentVisibilityWithoutBackfill();
    void B6_paginationAndDrift();
    void B7_exactRouteAndBoundedFrames();
    void B8_sharedWaitAndStaleResponse();
    void sharedSpacingAndClockBasis();
    void B10_roundLimitsAndUnqualifiedCurrency();
    void B11_dateWaitRequiresReceiptUtc();
    void B11_elapsedLeapSecond_data();
    void B11_elapsedLeapSecond();
    void B11_leapSecondEvidence();
    void routeFailuresAndCancellation();
    void B12_passiveReportAndSuppliedGap();
};

Elapsed tick(std::int64_t ms) { return {"clock-A", ms}; }

// Frozen r2 model coordinates only. Each HTTP request has its own supplied reservation.
PublicPollSelection detail(std::string key) {
    return {"I", "42", 1, 1, 1, "g1", "C1", "public", std::move(key), Route::detail, Intent::due};
}

PublicPollSelection opinions(std::string key, int size = 3, int page = 1) {
    auto selection = detail(std::move(key));
    selection.route = Route::opinions;
    selection.page = page;
    selection.per_page = size;
    return selection;
}

PublicFrame json(std::string body) {
    const auto bytes = body.size();
    return {200, {}, std::move(body), bytes};
}

PublicFrame page(int number, int size, int offset, int entries, int pages, std::string rows) {
    return json(R"({"current_page":)" + std::to_string(number) + R"(,"per_page":)" +
                std::to_string(size) + R"(,"offset":)" + std::to_string(offset) +
                R"(,"total_entries":)" + std::to_string(entries) + R"(,"total_pages":)" +
                std::to_string(pages) + R"(,"data":[)" + rows + "]}");
}

const std::string first = R"({"id":42,"donated_amount_in_cents":12000,"donations_count":3})";
const std::string nine =
    R"({"id":9,"donated_amount_in_cents":125,)"
    R"("confirmed_at":"2026-01-01T01:00:01+01:00","author":{"name":"Donor A"}})";
const std::string eight =
    R"({"id":8,"donated_amount_in_cents":null,"matched_amount_in_cents":125,)"
    R"("confirmed_at":"2026-01-01T00:00:01Z","author":{"id":500,"name":null}})";
const std::string seven = R"({"id":7,"created_at":"2026-01-01T00:00:00Z"})";

PublicFrame publicRows(bool hidden = false) {
    const std::string middle = hidden ? R"("donated_amount_in_cents":null,"author":{"name":null})"
                                      : R"("donated_amount_in_cents":250,"author":{"name":"A"})";
    return page(1, 3, 0, 3, 1,
                R"({"id":22,"confirmed_at":"2026-01-01T00:00:01Z","donated_amount_in_cents":null,)"
                R"("author":{"name":null}},{"id":21,"confirmed_at":"2026-01-01T00:00:01Z",)" +
                    middle +
                    R"(},{"id":20,"confirmed_at":"2026-01-01T00:00:01Z",)"
                    R"("donated_amount_in_cents":100,"author":{"name":null}})");
}

struct FakeHttp final : PublicHttpPort {
    std::vector<PublicRequest> requests;
    Payload reply;
    std::optional<Elapsed> received;
    std::optional<std::int64_t> utc;

    PublicHttpResult exchange(const PublicRequest &request) override {
        requests.push_back(request);
        return {request, std::move(reply), received, utc};
    }
};

const std::string base = "https://api.betterplace.org/de/api_v4/fundraising_events/";
const std::string opinionPath =
    "42/opinions.json?order=confirmed_at%3ADESC%7Cid%3ADESC&page=1&per_page=3";

struct Poll {
    PublicPollState state;
    FakeHttp http;
    PublicRequest request{};

    Dispatch next(const PublicPollSelection &selection, std::int64_t at) {
        state.selection = selection;
        return next_public_poll(state, tick(at));
    }

    bool dispatch(const PublicPollSelection &selection, std::int64_t at) {
        const auto result = next(selection, at);
        const auto *out = std::get_if<PublicRequest>(&result);
        if (!out)
            return false;
        request = *out;
        return state.in_flight == request && request.selection == selection &&
               request.sent == tick(at);
    }

    // Directly exercise completion against a supplied dispatch, independently of the gate.
    void admitted(const PublicPollSelection &selection, std::int64_t at, std::string path) {
        state.selection = selection;
        request = {selection, tick(at), base + path, 8192, 262144, 262144, 10000};
        state.last_send = state.last_sample = request.sent;
        state.in_flight = request;
    }

    PublicHttpResult receive(Payload payload, std::optional<Elapsed> at,
                             std::optional<std::int64_t> utc = {}) {
        http.reply = std::move(payload);
        http.received = at;
        http.utc = utc;
        return http.exchange(request);
    }

    PollResult finish(Payload payload, std::int64_t at, std::optional<std::int64_t> utc = {}) {
        return complete_public_poll(state, receive(std::move(payload), tick(at), utc));
    }
};

bool refused(const PollResult &result, Failure failure) {
    const auto *actual = std::get_if<Failure>(&result);
    return actual && *actual == failure;
}

bool blocked(const Dispatch &dispatch, DispatchRefusal expected) {
    const auto *actual = std::get_if<DispatchRefusal>(&dispatch);
    return actual && *actual == expected;
}

void PublicPollingTests::B1_reportedSnapshots() {
    for (const bool qualified : {false, true}) {
        Poll p;
        auto selection = detail("r1");
        if (qualified) {
            selection.profile_revision = "synthetic-eur";
            selection.qualified_currency = "EUR";
        }
        p.admitted(selection, 0, "42.json");
        const auto one = p.finish(json(first), 10, 1000);
        const DetailObservation initial{selection, 1000, 12000, 3};
        QVERIFY(std::get_if<DetailObservation>(&one));
        QVERIFY(std::get<DetailObservation>(one) == initial);
        selection.reservation = "r2";
        p.admitted(selection, 60000, "42.json");
        const auto two = p.finish(
            json(R"({"id":42,"donated_amount_in_cents":12500,"donations_count":4})"), 60010, 61000);
        const DetailObservation later{selection, 61000, 12500, 4};
        QVERIFY(std::get_if<DetailObservation>(&two));
        QVERIFY(std::get<DetailObservation>(two) == later);
        QVERIFY(std::get<DetailObservation>(one) == initial);
    }
}

void PublicPollingTests::B2_nullableTotalsAndZero() {
    Poll p;
    struct Sample {
        const char *key;
        std::int64_t at;
        const char *body;
        std::optional<std::int64_t> total, count;
        std::optional<std::int64_t> utc{};
    };
    const Sample samples[]{
        {"r1", 0, first.c_str(), 12000, 3, 1000},
        {"r2", 60000, R"({"id":42,"donated_amount_in_cents":12500,"donations_count":4})", 12500, 4,
         61000},
        {"r3", 120000, R"({"id":42,"donated_amount_in_cents":12300,"donations_count":4})", 12300,
         4},
        {"r4", 180000, R"({"id":42,"donated_amount_in_cents":null,"donations_count":4})", {}, 4},
        {"r5", 240000, R"({"id":42,"donated_amount_in_cents":12500,"donations_count":5})", 12500,
         5}};
    for (const auto &sample : samples) {
        auto selection = detail(sample.key);
        selection.profile_revision = "synthetic-eur";
        selection.qualified_currency = "EUR";
        p.admitted(selection, sample.at, "42.json");
        const auto result = p.finish(json(sample.body), sample.at + 10, sample.utc);
        const DetailObservation expected{selection, sample.utc, sample.total, sample.count};
        QVERIFY(std::get_if<DetailObservation>(&result));
        QVERIFY(std::get<DetailObservation>(result) == expected);
    }
    Poll fresh;
    fresh.admitted(detail("r1"), 0, "42.json");
    const auto zero =
        fresh.finish(json(R"({"id":42,"donated_amount_in_cents":0,"donations_count":0})"), 10);
    const DetailObservation expected{detail("r1"), {}, 0, 0};
    QVERIFY(std::get_if<DetailObservation>(&zero));
    QVERIFY(std::get<DetailObservation>(zero) == expected);
}

void PublicPollingTests::B3_publicOpinions() {
    Poll p;
    const auto selection = opinions("p1");
    p.admitted(selection, 0, opinionPath);
    const auto result = p.finish(page(1, 3, 0, 3, 1, nine + "," + eight + "," + seven), 10);
    const auto *out = std::get_if<OpinionPage>(&result);
    QVERIFY(out && out->selection == selection && out->rows.size() == 3);
    QCOMPARE(out->round, RoundStatus::complete);
    const auto &rows = out->rows;
    QVERIFY(rows[0].opinion_id == "9" && rows[0].donated_amount_in_cents == 125);
    QVERIFY(rows[0].observation.facts.actor_display_name == "Donor A");
    QVERIFY(rows[1].opinion_id == "8" && !rows[1].donated_amount_in_cents);
    QVERIFY(rows[2].opinion_id == "7" && !rows[2].donated_amount_in_cents);
    QVERIFY(!rows[1].observation.facts.actor_display_name);
    QVERIFY(!rows[2].observation.facts.actor_display_name);
    QVERIFY(rows[0].observation.facts.source_timestamp_utc_ms == 1767225601000);
    QVERIFY(rows[1].observation.facts.source_timestamp_utc_ms == 1767225601000);
    QVERIFY(!rows[2].observation.facts.source_timestamp_utc_ms);
    for (const auto &row : rows) {
        const auto &observation = row.observation;
        const auto &facts = observation.facts;
        QVERIFY(facts.event_type == "betterplace.public.opinion.v1" && facts.schema_version == 1);
        QVERIFY(!facts.actor_id && !facts.money && !facts.activity_reference &&
                !facts.payment_reference);
        QVERIFY(!observation.event && !observation.delivery && !observation.refund_target);
        QCOMPARE(observation.evidence, core::PaymentEvidence::unknown);
    }
}

// Only currency is supplied here. Donation evidence, verified activity and cut stay held.
void PublicPollingTests::B4_projectionAndIndependentTimes() {
    Poll p;
    auto selection = opinions("p1");
    selection.profile_revision = "synthetic-eur";
    selection.qualified_currency = "EUR";
    p.admitted(selection, 0, opinionPath);
    const auto result = p.finish(publicRows(), 10, 1767225602000);
    const auto *out = std::get_if<OpinionPage>(&result);
    QVERIFY(out && out->receipt_utc_ms == 1767225602000 && out->rows.size() == 3);
    const auto &rows = out->rows;
    QVERIFY(rows[0].opinion_id == "22" && !rows[0].donated_amount_in_cents &&
            !rows[0].observation.facts.money);
    QVERIFY(rows[1].opinion_id == "21" && rows[1].donated_amount_in_cents == 250);
    QVERIFY(rows[2].opinion_id == "20" && rows[2].donated_amount_in_cents == 100);
    const core::ReceiptArrival arrival{1767225602123, "connection", "C1", "context"};
    const auto projected =
        describe_connector_event({"betterplace", "42"}, arrival, rows[1].observation);
    QVERIFY(projected.facts.actor_display_name == "A");
    QVERIFY((projected.facts.money == core::ReceiptMoney{"2.50", "EUR"}));
    QVERIFY(projected.facts.source_timestamp_utc_ms == 1767225601000);
    QVERIFY(projected.arrival == arrival);
    QVERIFY(projected.identifiers.empty());
    QCOMPARE(projected.evidence, core::PaymentEvidence::unknown);
}

void PublicPollingTests::B5_currentVisibilityWithoutBackfill() {
    Poll p;
    for (const auto &[at, hidden] :
         {std::pair{0, false}, {60000, false}, {120000, true}, {180000, true}}) {
        auto selection = opinions("page-" + std::to_string(at));
        selection.profile_revision = "synthetic-eur";
        selection.qualified_currency = "EUR";
        QVERIFY(p.dispatch(selection, at));
        const auto result = p.finish(publicRows(hidden), at + 10);
        const auto *out = std::get_if<OpinionPage>(&result);
        QVERIFY(out && out->rows.size() == 3 && out->selection == selection);
        const auto &row = out->rows[1];
        QVERIFY(row.opinion_id == "21");
        const auto &facts = row.observation.facts;
        if (hidden) {
            QVERIFY(!facts.actor_display_name && !facts.money && !row.donated_amount_in_cents);
        } else {
            QVERIFY(facts.actor_display_name == "A" && row.donated_amount_in_cents == 250);
            QVERIFY((facts.money == core::ReceiptMoney{"2.50", "EUR"}));
        }
    }
}

void PublicPollingTests::B6_paginationAndDrift() {
    Poll p;
    QVERIFY(p.dispatch(opinions("p1", 2), 0));
    QVERIFY(p.request.url ==
            base + "42/opinions.json?order=confirmed_at%3ADESC%7Cid%3ADESC&page=1&per_page=2");
    const auto one = p.finish(page(1, 2, 0, 3, 2, nine + "," + eight), 10);
    const auto *start = std::get_if<OpinionPage>(&one);
    QVERIFY(start && start->rows.size() == 2 && start->round == RoundStatus::more);
    QVERIFY(start->rows[0].opinion_id == "9" && start->rows[1].opinion_id == "8");
    const auto second = opinions("p2", 2, 2);
    Poll valid = p;
    QVERIFY(valid.dispatch(second, 60000));
    QVERIFY(valid.request.url ==
            base + "42/opinions.json?order=confirmed_at%3ADESC%7Cid%3ADESC&page=2&per_page=2");
    const auto two = valid.finish(page(2, 2, 2, 3, 2, seven), 60010);
    const auto *end = std::get_if<OpinionPage>(&two);
    QVERIFY(end && end->selection == second && end->round == RoundStatus::complete);
    QVERIFY(end->rows.size() == 1 && end->rows.front().opinion_id == "7");
    for (const auto &bad : {page(2, 2, 2, 4, 2, eight + "," + seven), page(2, 2, 2, 3, 2, eight),
                            page(2, 2, 2, 4, 2, seven + R"(,{"id":6})"), page(2, 2, 2, 3, 2, "")}) {
        Poll fork = p;
        QVERIFY(fork.dispatch(second, 60000));
        QVERIFY(refused(fork.finish(bad, 60010), Failure::unproved_page));
        QVERIFY(fork.state.opinions.last_success == tick(10));
        QVERIFY(!fork.state.round);
    }
    for (const auto &bad : {nine + "," + nine, eight + "," + nine}) {
        Poll invalid;
        QVERIFY(invalid.dispatch(opinions("p1", 2), 0));
        QVERIFY(refused(invalid.finish(page(1, 2, 0, 2, 1, bad), 10), Failure::unproved_page));
    }
}

void PublicPollingTests::B7_exactRouteAndBoundedFrames() {
    std::string many = R"({"id":42,"extra":[0)";
    for (int i = 1; i < 8192; ++i)
        many += ",0";
    many += "]}";
    const auto nested =
        R"({"id":42,"extra":)" + std::string(24, '[') + "0" + std::string(24, ']') + "}";
    struct BadFrame {
        Payload response;
        Failure expected;
    };
    const BadFrame cases[]{
        {json(R"({"id":43})"), Failure::invalid_document},
        {json(R"({"id":42,"donated_amount_in_cents":1,"donated_amount_in_cents":1})"),
         Failure::invalid_document},
        {json(R"({"id":42,"donated_amount_in_cents":1e2})"), Failure::invalid_document},
        {json(R"({"id":42,"donations_count":"3"})"), Failure::invalid_document},
        {json(R"({"id":42,"donations_count":9223372036854775808})"), Failure::invalid_document},
        {json(R"({"id":42)"), Failure::invalid_document},
        {json(nested), Failure::resource_limit},
        {json(many), Failure::resource_limit},
        {PublicFrame{302, {{"Location", "https://example.invalid/"}}, "", 0},
         Failure::http_failure},
        {PublicFrame{200, {{"X", std::string(8192, 'a')}}, first, first.size()},
         Failure::resource_limit},
        {PublicFrame{200, {}, first, 262145}, Failure::resource_limit},
        {PublicFrame{200, {}, first + std::string(262145 - first.size(), ' '), 120},
         Failure::resource_limit},
        {TransportFailure::resource_limit, Failure::resource_limit}};
    for (const auto &bad : cases) {
        Poll p;
        p.admitted(detail("r1"), 0, "42.json");
        QVERIFY(refused(p.finish(bad.response, 10), bad.expected));
        QCOMPARE(p.http.requests.size(), 1U);
        QVERIFY(!p.state.detail.last_success);
    }

    auto large = detail("r1");
    large.fundraiser_id = "9007199254740993";
    Poll p;
    QVERIFY(p.dispatch(large, 0));
    const PublicRequest expected{large,  tick(0), base + "9007199254740993.json", 8192, 262144,
                                 262144, 10000};
    QVERIFY(p.request == expected);
    Poll alias = p;
    QVERIFY(
        refused(alias.finish(json(R"({"id":9007199254740992})"), 10), Failure::invalid_document));
    const auto result = p.finish(json(R"({"id":9007199254740993})"), 10);
    const DetailObservation observation{large, {}, {}, {}};
    QVERIFY(std::get_if<DetailObservation>(&result));
    QVERIFY(std::get<DetailObservation>(result) == observation);
    QVERIFY(p.http.requests.size() == 1 && p.http.requests.front() == expected);

    Poll expired;
    QVERIFY(expired.dispatch(detail("r1"), 0));
    QVERIFY(refused(expired.finish(json(first), 10000), Failure::expired));
}

void PublicPollingTests::B8_sharedWaitAndStaleResponse() {
    Poll p;
    const auto initial = detail("r1");
    QVERIFY(p.dispatch(initial, 1000));
    auto manual = opinions("manual");
    manual.intent = Intent::manual;
    QVERIFY(blocked(p.next(manual, 1001), DispatchRefusal::already_in_flight));
    p.state.selection = initial;
    const PublicFrame limited{429, {{"Retry-After", "120"}}, "", 0};
    Poll missing = p;
    QVERIFY(refused(complete_public_poll(missing.state, missing.receive(limited, {}, 100000)),
                    Failure::limited));
    QVERIFY(blocked(missing.next(manual, 121010), DispatchRefusal::elapsed_unavailable));
    QVERIFY(refused(p.finish(limited, 1010, 100000), Failure::limited));
    QVERIFY(p.state.detail.provider_wait_ms == 120000 && p.state.detail.retry_at_ms == 121010);
    Poll reselected = p;
    auto g2 = detail("r2");
    g2.generation = "g2";
    QVERIFY(blocked(reselected.next(g2, 121009), DispatchRefusal::not_due));
    QVERIFY(blocked(p.next(manual, 121009), DispatchRefusal::not_due));
    QVERIFY(p.dispatch(detail("r2"), 121010));
    Poll stale = p;
    stale.state.selection = g2;
    QVERIFY(refused(stale.finish(json(first), 121020), Failure::stale_selection));
    QVERIFY(!stale.state.detail.last_success);
    QVERIFY(stale.state.detail.retry_at_ms == 121010);
    Poll wrong = p;
    auto response = wrong.receive(json("truncated"), tick(121020));
    response.request.selection.reservation = "other";
    QVERIFY(
        refused(complete_public_poll(wrong.state, std::move(response)), Failure::stale_selection));
    QVERIFY(wrong.state.in_flight == p.request && !wrong.state.detail.last_success);
    QVERIFY(refused(p.finish(PublicFrame{503, {{"Retry-After", "junk"}}, "", 0}, 121020),
                    Failure::unavailable));
    QVERIFY(!p.state.detail.provider_wait_ms && p.state.detail.retry_at_ms == 421020);
    QVERIFY(blocked(p.next(manual, 421019), DispatchRefusal::not_due));
    QVERIFY(p.dispatch(detail("r3"), 421020));
}

void PublicPollingTests::sharedSpacingAndClockBasis() {
    Poll p;
    QVERIFY(p.dispatch(detail("r1"), 0));
    QVERIFY(std::holds_alternative<DetailObservation>(p.finish(json(first), 10)));
    auto manual = opinions("manual");
    manual.intent = Intent::manual;
    QVERIFY(blocked(p.next(manual, 59999), DispatchRefusal::not_due));
    Poll regressed = p;
    QVERIFY(blocked(regressed.next(manual, 59998), DispatchRefusal::elapsed_unavailable));
    Poll other = p;
    QVERIFY(blocked(next_public_poll(other.state, Elapsed{"clock-B", 60000}),
                    DispatchRefusal::elapsed_unavailable));
    QVERIFY(p.dispatch(manual, 60000));
    QVERIFY(p.request.url == base + opinionPath);
}

void PublicPollingTests::B10_roundLimitsAndUnqualifiedCurrency() {
    const auto rows = [](int high, int low) {
        std::string text;
        for (int id = high; id >= low; --id) {
            if (!text.empty())
                text += ",";
            text += R"({"id":)" + std::to_string(id) + "}";
        }
        return text;
    };
    Poll p;
    QVERIFY(p.dispatch(opinions("p1", 16), 0));
    Poll oversized = p;
    QVERIFY(
        refused(oversized.finish(page(1, 16, 0, 17, 2, rows(17, 1)), 10), Failure::resource_limit));
    QVERIFY(!oversized.state.opinions.last_success);
    const auto full = p.finish(page(1, 16, 0, 16, 1, rows(16, 1)), 10);
    const auto *out = std::get_if<OpinionPage>(&full);
    QVERIFY(out && out->round == RoundStatus::complete && out->rows.size() == 16);

    Poll round;
    struct Chunk {
        int number, offset, high, low, send;
        RoundStatus expected;
    };
    const Chunk chunks[]{{1, 0, 65, 50, 0, RoundStatus::more},
                         {2, 16, 49, 34, 60000, RoundStatus::more},
                         {3, 32, 33, 18, 120000, RoundStatus::more},
                         {4, 48, 17, 2, 180000, RoundStatus::round_limit}};
    std::vector<std::string> seen;
    for (const auto &chunk : chunks) {
        const auto selection = opinions("p" + std::to_string(chunk.number), 16, chunk.number);
        QVERIFY(round.dispatch(selection, chunk.send));
        const auto result =
            round.finish(page(chunk.number, 16, chunk.offset, 65, 5, rows(chunk.high, chunk.low)),
                         chunk.send + 10);
        const auto *part = std::get_if<OpinionPage>(&result);
        QVERIFY(part && part->selection == selection && part->rows.size() == 16);
        QCOMPARE(part->round, chunk.expected);
        for (const auto &row : part->rows)
            seen.push_back(row.opinion_id);
    }
    QCOMPARE(seen.size(), 64U);
    for (std::size_t i = 0; i < seen.size(); ++i)
        QVERIFY(seen[i] == std::to_string(65 - i));

    Poll hints;
    auto selection = opinions("p1", 1);
    selection.installation = "I-EUR";
    hints.admitted(selection, 0,
                   "42/opinions.json?order=confirmed_at%3ADESC%7Cid%3ADESC&page=1&per_page=1");
    const auto result = hints.finish(
        page(1, 1, 0, 1, 1,
             R"({"id":21,"donated_amount_in_cents":250,"confirmed_at":"2026-01-01T00:00:01Z",)"
             R"("currency":"EUR","url":"https://example.invalid/EUR"})"),
        10);
    const auto *unqualified = std::get_if<OpinionPage>(&result);
    QVERIFY(unqualified && unqualified->rows.size() == 1);
    const auto &row = unqualified->rows[0];
    QVERIFY(row.donated_amount_in_cents == 250 && !row.observation.facts.money);
    QVERIFY(row.observation.facts.source_timestamp_utc_ms == 1767225601000);
}

void PublicPollingTests::B11_dateWaitRequiresReceiptUtc() {
    Poll p;
    QVERIFY(p.dispatch(detail("r1"), 0));
    const PublicFrame date{503, {{"Retry-After", "Thu, 01 Jan 2026 00:02:00 GMT"}}, "", 0};
    Poll unknown = p;
    QVERIFY(refused(unknown.finish(date, 10), Failure::unavailable));
    QVERIFY(blocked(unknown.next(detail("r2"), 120010), DispatchRefusal::elapsed_unavailable));
    QVERIFY(refused(p.finish(date, 10, 1767225600000), Failure::unavailable));
    QVERIFY(p.state.detail.provider_wait_ms == 120000 && p.state.detail.retry_at_ms == 120010);
    QVERIFY(blocked(p.next(detail("r2"), 120009), DispatchRefusal::not_due));
    QVERIFY(p.dispatch(detail("r2"), 120010));
}

void PublicPollingTests::B11_elapsedLeapSecond_data() {
    QTest::addColumn<QByteArray>("date");
    QTest::addColumn<qint64>("receipt");
    QTest::newRow("imf") << QByteArray("Sat, 31 Dec 2016 23:59:60 GMT") << 1767225600000LL;
    QTest::newRow("rfc850") << QByteArray("Saturday, 31-Dec-16 23:59:60 GMT") << 1767225600000LL;
    QTest::newRow("asctime") << QByteArray("Sat Dec 31 23:59:60 2016") << 1767225600000LL;
    // At 2066-12-31 23:59:59.999 UTC, 2116's :60 would be over 50 years ahead.
    QTest::newRow("rfc850-century")
        << QByteArray("Saturday, 31-Dec-16 23:59:60 GMT") << 3061065599999LL;
}

void PublicPollingTests::B11_elapsedLeapSecond() {
    QFETCH(QByteArray, date);
    QFETCH(qint64, receipt);
    Poll p;
    QVERIFY(p.dispatch(detail("r1"), 0));
    const PublicFrame busy{503, {{"Retry-After", date.toStdString()}}, "", 0};
    QVERIFY(refused(p.finish(busy, 10, receipt), Failure::unavailable));
    auto manual = opinions("manual");
    manual.intent = Intent::manual;
    const auto early = p.next(manual, 60009);
    QVERIFY(p.dispatch(detail("r2"), 60010));
    QVERIFY(blocked(early, DispatchRefusal::not_due));
    QVERIFY(p.state.detail.provider_wait_ms == 0 && p.state.detail.retry_at_ms == 60010);
}

void PublicPollingTests::B11_leapSecondEvidence() {
    const PublicFrame limited{429, {{"Retry-After", "Sat, 31 Dec 2016 23:59:60 GMT"}}, "", 0};
    constexpr std::int64_t midnight = 1483228800000; // 2017-01-01 00:00:00 UTC
    Poll p;
    QVERIFY(p.dispatch(opinions("p1"), 0));
    auto manual = detail("manual");
    manual.intent = Intent::manual;
    for (const auto utc : {std::optional<std::int64_t>{}, std::optional{midnight - 1}}) {
        Poll uncertain = p;
        QVERIFY(refused(uncertain.finish(limited, 10, utc), Failure::limited));
        QVERIFY(blocked(uncertain.next(manual, 60010), DispatchRefusal::elapsed_unavailable));
    }
    Poll missing = p;
    QVERIFY(refused(complete_public_poll(missing.state, missing.receive(limited, {}, midnight)),
                    Failure::limited));
    QVERIFY(blocked(missing.next(manual, 60010), DispatchRefusal::elapsed_unavailable));

    Poll malformed = p;
    const PublicFrame invalid{429, {{"Retry-After", "Sat, 31 Dec 2016 23:59:61 GMT"}}, "", 0};
    QVERIFY(refused(malformed.finish(invalid, 10, midnight), Failure::limited));
    QVERIFY(!malformed.state.opinions.provider_wait_ms);
    QVERIFY(malformed.dispatch(manual, 60010));

    QVERIFY(refused(p.finish(limited, 10, midnight), Failure::limited));
    QVERIFY(p.state.opinions.provider_wait_ms == 0);
    QVERIFY(blocked(p.next(detail("due"), 60009), DispatchRefusal::not_due));
    QVERIFY(p.dispatch(manual, 60010));
}

void PublicPollingTests::routeFailuresAndCancellation() {
    Poll p;
    QVERIFY(p.dispatch(detail("r1"), 0));
    QVERIFY(std::holds_alternative<DetailObservation>(p.finish(json(first), 10)));
    QVERIFY(p.dispatch(opinions("p1"), 60000));
    QVERIFY(refused(p.finish(TransportFailure::timeout, 60010), Failure::timeout));
    QCOMPARE(p.state.report().connection, ConnectorConnection::disconnected);
    QVERIFY(p.dispatch(detail("r2"), 120010));
    QVERIFY(std::holds_alternative<DetailObservation>(p.finish(json(first), 120020)));
    QCOMPARE(p.state.report().connection, ConnectorConnection::disconnected);
    QVERIFY(p.dispatch(opinions("p2"), 180010));
    QVERIFY(std::holds_alternative<OpinionPage>(p.finish(page(1, 3, 0, 0, 0, ""), 180020)));
    QCOMPARE(p.state.report().connection, ConnectorConnection::connected);
    QVERIFY(p.dispatch(detail("r3"), 240010));
    QVERIFY(refused(p.finish(TransportFailure::cancelled, 240020), Failure::cancelled));
    QVERIFY(p.state.detail.last_success == tick(120020));
    QCOMPARE(p.state.report().connection, ConnectorConnection::connected);
}

void PublicPollingTests::B12_passiveReportAndSuppliedGap() {
    Poll p;
    const auto absent = p.state.report();
    QCOMPARE(absent.installation, ConnectorInstallation::missing);
    QCOMPARE(absent.account_consent, ConnectorConsent::not_required);
    QCOMPARE(absent.connection, ConnectorConnection::unknown);
    QCOMPARE(absent.gap, ConnectorGap::unknown);
    QCOMPARE(read_connector_status(p.state, {}).health, ConnectorHealth::setup_required);

    p.state.selection = detail("r1");
    QCOMPARE(p.state.report().connection, ConnectorConnection::unknown);
    QCOMPARE(p.state.report().gap, ConnectorGap::unknown);
    p.state.supplied_gap = ConnectorGap::none;
    QVERIFY(p.dispatch(detail("r1"), 0));
    QCOMPARE(p.state.report().connection, ConnectorConnection::connecting);
    const auto check = [&](ConnectorConnection connection, ConnectorHealth health, ConnectorGap gap,
                           std::size_t requests) {
        const auto report = p.state.report();
        QCOMPARE(report.installation, ConnectorInstallation::not_required);
        QCOMPARE(report.account_consent, ConnectorConsent::not_required);
        QCOMPARE(report.connection, connection);
        QCOMPARE(report.gap, gap);
        const auto &caps = report.capabilities;
        constexpr auto event = "betterplace.public.opinion.v1";
        using Field = ConnectorEventField;
        using Support = ConnectorSupport;
        QCOMPARE(caps.event_support(event), Support::supported);
        QCOMPARE(caps.event_support("other"), Support::unknown);
        QCOMPARE(caps.field_support(event, Field::source_timestamp), Support::supported);
        QCOMPARE(caps.field_support(event, Field::actor_display_name), Support::supported);
        for (const auto field :
             {Field::actor_id, Field::money, Field::payment_evidence, Field::delivery_id,
              Field::event_id, Field::activity_id, Field::payment_id, Field::refund_target})
            QCOMPARE(caps.field_support(event, field), Support::unknown);
        using Feature = ConnectorFeature;
        for (const auto feature :
             {Feature::history, Feature::gap_replay, Feature::refunds, Feature::api_key_setup,
              Feature::webhook_setup, Feature::browser_link, Feature::application_registration,
              Feature::public_client_setup, Feature::send_chat})
            QCOMPARE(caps.feature_support(feature), Support::unknown);
        const auto status = read_connector_status(p.state, {});
        QCOMPARE(status.health, health);
        QCOMPARE(status.gap, gap);
        QCOMPARE(p.http.requests.size(), requests);
        QVERIFY(!p.state.in_flight);
    };
    QVERIFY(std::holds_alternative<DetailObservation>(p.finish(json(first), 10)));
    check(ConnectorConnection::connected, ConnectorHealth::connected, ConnectorGap::none, 1);
    QVERIFY(p.state.detail.last_success == tick(10));
    QVERIFY(p.dispatch(detail("r2"), 60000));
    QVERIFY(refused(p.finish(TransportFailure::transport, 60010), Failure::transport));
    QVERIFY(p.state.supplied_gap == ConnectorGap::none);
    p.state.supplied_gap = ConnectorGap::open;
    check(ConnectorConnection::disconnected, ConnectorHealth::disconnected, ConnectorGap::open, 2);
    QVERIFY(p.state.detail.last_success == tick(10));
    QVERIFY(blocked(p.next(detail("r3"), 120009), DispatchRefusal::not_due));
    QVERIFY(p.dispatch(detail("r3"), 120010));
    QVERIFY(std::holds_alternative<DetailObservation>(p.finish(json(first), 120020)));
    check(ConnectorConnection::connected, ConnectorHealth::connected, ConnectorGap::open, 3);
    QVERIFY(p.state.detail.last_success == tick(120020));
}
} // namespace

QTEST_APPLESS_MAIN(PublicPollingTests)
#include "polling_tests.moc"
