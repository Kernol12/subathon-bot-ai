// SPDX-License-Identifier: GPL-3.0-or-later
// #1078: one test function per row of STREAMELEMENTS_INTAKE_EXAMPLES.md. Expected values come
// from streamelements_intake_profile.hpp, advisor decisions 1078.1 to 1078.3 and 1348.1, the
// #369 contract (streamelements_astro.hpp) and the owner contracts (connector_intake.hpp,
// connector_intake_start.hpp), never from the implementation. Tokens are compared whole, with
// near-miss probes one assertion each. Each refusal row first passes its positive control.
// Synthetic values only.
#include "intake_fixture.hpp"

#include <subathon/server/streamelements_history_refusal.hpp>
#include <subathon/server/streamelements_intake_profile.hpp>
#include <subathon/server/twitch_intake_profile.hpp>

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace api_006_fixture;

namespace {
namespace se = subathon::server::streamelements_intake;
namespace astro = subathon::server::streamelements_astro;
namespace tw = subathon::server::twitch_intake;
using S = intake::IntakeStatus;
using Failure = intake::HistoryFailure;
using Relation = intake::StartupPreCutRelation;

// R of the examples table, with the scope written out.
const intake::Scope se_scope{"install", "streamelements", "room-1", "astro"};
const se::Registration R{se_scope, "se.reg.r1", "se.profile.r1", "se.cursor.v1", "g3"};

// S, and Q = the first-connect request for a selection.
intake::Selection selection(const intake::Scope &scope = se_scope,
                            const QByteArray &generation = "g3",
                            const QByteArray &profile = "se.profile.r1") {
    return {scope, {2, 2, 2, generation}, profile};
}
intake::CutRequest first_connect(const intake::Selection &source = selection()) {
    return {source, intake::CutPurpose::first_connect, std::nullopt};
}
// C(g) and its CUT1 bytes from the fixture's independent encoder (intake_fixture.hpp).
intake::QualifiedCut cut(const QByteArray &generation) {
    return {"streamelements.astro.live-only.v1", "streamelements.tip", std::nullopt, generation,
            "streamelements.astro.first-connect.v1"};
}
intake::CutObservation observation() {
    return {first_connect(), cut("g3"), intake::Endpoint::inclusive};
}
QByteArray cut1(const QByteArray &generation) {
    return cut_frame(intake::Endpoint::inclusive, cut(generation));
}
// The Twitch first-connect cut (twitch_intake_profile.hpp), for the A1 and P2 rows.
QByteArray twitch_cut1(const QByteArray &generation) {
    return cut_frame(intake::Endpoint::inclusive,
                     {"twitch.eventsub.live-only.v1", "twitch.eventsub.message", std::nullopt,
                      generation, "twitch.eventsub.first-connect.v1"});
}

// Near-miss probes of a token: a prefix, a suffix, upper-cased, empty and the Twitch value.
std::vector<std::pair<QString, QByteArray>> near_misses(const QByteArray &token,
                                                        const QByteArray &twitch) {
    const auto text = [](const char *label, const QByteArray &value) {
        return QString::fromUtf8(label) + QString::fromUtf8(value);
    };
    return {{text("prefix ", token.chopped(1)), token.chopped(1)},
            {text("suffix ", token + "2"), token + "2"},
            {text("upper-cased ", token.toUpper()), token.toUpper()},
            {"empty", QByteArray{}},
            {text("Twitch ", twitch), twitch}};
}

// T: the Attempt that shipped #369 ingest gives for a synthetic channel.tips frame.
struct Tip {
    std::string id{"tip-1"}, transaction{"transaction-1"}, amount{"4.2"}, currency{"USD"},
        username{"Synthetic Donor"}, created{"2026-01-02T04:04:05.123+01:00"}, status{"success"};
};
std::string frame_of(const Tip &tip) {
    std::string out = R"({"id":"delivery-1","ts":"2026-01-02T03:04:06Z","type":"message",)";
    out += R"("topic":"channel.tips","room":"room-1","data":{"_id":")" + tip.id;
    out += R"(","channel":"room-1","transactionId":")" + tip.transaction;
    out += R"(","provider":"synthetic-payment-provider","status":")" + tip.status;
    out += R"(","approved":"allowed","createdAt":")" + tip.created;
    out += R"(","donation":{"amount":)" + tip.amount + R"(,"currency":")" + tip.currency;
    out += R"(","user":{"username":")" + tip.username + R"("}}}})";
    return out;
}
const core::ReceiptArrival arrival{1767323050100, "connection-1", "configuration-1", "modifiers-1"};
struct Capture final : astro::HoldOwner, astro::CoverageJournal {
    std::optional<astro::Attempt> attempt;
    astro::Status submit(astro::Attempt input) override {
        attempt = std::move(input);
        return astro::Status::admitted;
    }
    astro::Status retain_overflow(astro::NumericOverflow) override { return astro::Status::held; }
    void record(astro::Gap) override {}
};
astro::Attempt attempt(const Tip &tip = {}) {
    Capture capture;
    astro::ingest(frame_of(tip), 1, {"room-1", 1, "install", "astro"}, arrival,
                  core::EvidencePolicy::accept_provider_report, capture, capture);
    require(capture.attempt.has_value(), "Shipped #369 ingests the synthetic tip frame");
    return *capture.attempt;
}

// One registration's adapter, port and profile (P rows).
struct Profile {
    se::History history{R};
    se::Live live;
    std::shared_ptr<const intake::StartupProfile> issued = se::profile(R, history, live);
};
intake::LiveItemEnvelope envelope(const intake::Selection &source = selection(),
                                  const QByteArray &position = {}) {
    const auto tip = attempt();
    return {source,
            position,
            {{"streamelements", "room-1"}, arrival, tip.receipt.facts, tip.evidence, {}},
            "streamelements.astro.tip.v1"};
}

// Owner rows. R_O binds the StreamElements profile to the fixture scope through the 1348.1
// test seam; the fixture's authority and registry accept only its own scope, profile and
// cursor. `refusing` swaps the lane's history for #374's HistoryRefusal (A2).
struct StreamElements {
    se::Registration registration{source.scope, "se.reg.r1", source.profile, cursor, "g3"};
    se::History history{registration};
    se::Live live;
    subathon::server::streamelements_history::HistoryRefusal refusal;
};
void compose(Fixture &f, StreamElements &s, bool refusing = false) {
    auto issued = se::profile(s.registration, s.history, s.live);
    if (refusing && issued)
        issued = std::make_shared<const intake::StartupProfile>(intake::StartupProfile{
            issued->scope, issued->registry_revision, issued->profile_revision,
            issued->cursor_contract, issued->generation, s.refusal, s.live, issued->validate_cut,
            issued->validate_live, issued->attest_cut, issued->attest_live,
            issued->qualify_live_item, issued->resolve_retained_live});
    f.registry.bind(source.scope, std::move(issued));
}
// A1/A2: the Twitch profile on its own scope and overlap set, next to the SE lane.
const intake::Scope twitch_scope{"install", "P", "B", "S"};
struct Twitch {
    tw::Registration registration{twitch_scope, "tw.reg.r1", source.profile, cursor, "g3"};
    tw::History history{registration};
    tw::Live live;
};
intake::Baseline pair_baseline(Fixture &f, Twitch &t) {
    f.registry.bind(twitch_scope, tw::profile(t.registration, t.history, t.live));
    auto policy = baseline();
    // Its own document: the fixture takes it as the lane ref, which must be unique.
    policy.members.append(
        {twitch_scope, "individual", "main", "twitch-overlap", true, "twitch-primary"});
    return policy;
}
intake::Selection live_source(Fixture &f) {
    return {source.scope, f.fence(source.scope), source.profile};
}
qint64 count(Fixture &f, const QString &table) {
    return f.store.db.rows("SELECT count(*) FROM main." + table)[0][0].toLongLong();
}
SqlRows source_head(Fixture &f, const intake::Scope &scope = source.scope) {
    return f.store.db.rows("SELECT cut,frontier,generation FROM main.subathon_intake_sources "
                           "WHERE installation=? AND provider=? AND account=? AND stream=?",
                           {scope.installation, scope.provider, scope.account, scope.stream});
}
// An audit-only settlement: the key's entry holds its receipt attempt and is finished (phase 2)
// without a contribution (the STORAGE-026 encoding, disjointness_tests.cpp).
void settled_observed_only(Fixture &f, const QByteArray &key, const QString &message) {
    const auto rows = f.store.db.rows("SELECT receipt_id,phase,contribution_id FROM "
                                      "main.subathon_intake_entries WHERE intake_ref=?",
                                      {key});
    require(rows.size() == 1 && !rows.front()[0].isNull() && rows.front()[1].toLongLong() == 2 &&
                rows.front()[2].isNull(),
            message);
}
} // namespace

class Api006StreamElementsIntakeTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // C1: History(R).observe_cut(Q) issues C(g3), compared field by field.
    void c1FirstConnectIssuesPositionlessCut() {
        check([] {
            se::History history{R};
            const auto result = history.observe_cut(first_connect());
            const auto *issued = std::get_if<intake::CutObservation>(&result);
            require(issued != nullptr, "C1: Q gets a cut");
            const auto want = first_connect();
            require(issued->request.source.scope == want.source.scope &&
                        issued->request.source.fence == want.source.fence &&
                        issued->request.source.profile == want.source.profile &&
                        issued->request.purpose == want.purpose &&
                        issued->request.prior_frontier == want.prior_frontier,
                    "C1: the request is echoed");
            require(issued->cut.format == "streamelements.astro.live-only.v1",
                    "C1: format streamelements.astro.live-only.v1");
            require(issued->cut.position_namespace == "streamelements.tip",
                    "C1: position namespace streamelements.tip");
            require(!issued->cut.position.has_value(), "C1: no position");
            require(issued->cut.qualified_generation == "g3", "C1: qualified generation g3");
            require(issued->cut.proof == "streamelements.astro.first-connect.v1",
                    "C1: proof streamelements.astro.first-connect.v1");
            require(issued->boundary == intake::Endpoint::inclusive, "C1: boundary inclusive");
        });
    }

    // C2: a first_connect request for another scope, profile or generation, or with a frontier.
    void c2ForeignFirstConnectIsUnproved() {
        check([] {
            se::History history{R};
            require(std::holds_alternative<intake::CutObservation>(
                        history.observe_cut(first_connect())),
                    "C2 control: Q gets a cut");
            const auto unproved = [&](const intake::CutRequest &request, const QString &message) {
                const auto result = history.observe_cut(request);
                const auto *failure = std::get_if<Failure>(&result);
                require(failure && *failure == Failure::unproved, message);
            };
            auto account = se_scope;
            account.account = "room-2";
            unproved(first_connect(selection(account)), "C2: account room-2 is unproved");
            for (const auto &[name, value] : near_misses("streamelements", "twitch")) {
                auto probe = se_scope;
                probe.provider = value;
                unproved(first_connect(selection(probe)), "C2: provider " + name + " is unproved");
            }
            for (const auto &[name, value] : near_misses("astro", "eventsub")) {
                auto probe = se_scope;
                probe.stream = value;
                unproved(first_connect(selection(probe)), "C2: stream " + name + " is unproved");
            }
            for (const auto &[name, value] : near_misses("se.profile.r1", "tw.profile.r1"))
                unproved(first_connect(selection(se_scope, "g3", value)),
                         "C2: profile " + name + " is unproved");
            for (const QByteArray generation : {"g9", "G3", ""})
                unproved(first_connect(selection(se_scope, generation)),
                         "C2: generation '" + QString::fromUtf8(generation) + "' is unproved");
            auto framed = first_connect();
            framed.prior_frontier = QByteArray("11");
            unproved(framed, "C2: a prior frontier is unproved");
        });
    }

    // C3: every other purpose and every page refuse temporarily_unavailable (1078.1 Q3).
    void c3OtherPurposesAndPagesAreUnavailable() {
        check([] {
            se::History history{R};
            require(std::holds_alternative<intake::CutObservation>(
                        history.observe_cut(first_connect())),
                    "C3 control: first_connect gets a cut");
            for (const auto purpose :
                 {intake::CutPurpose::import_upper, intake::CutPurpose::gap_upper,
                  intake::CutPurpose::new_only_handoff, intake::CutPurpose::legacy_adoption}) {
                auto request = first_connect();
                request.purpose = purpose;
                const auto result = history.observe_cut(request);
                const auto *failure = std::get_if<Failure>(&result);
                require(failure && *failure == Failure::temporarily_unavailable,
                        QString("C3: purpose %1 is temporarily_unavailable").arg(int(purpose)));
            }
            const intake::HistoryRequest page{
                selection(),
                "O",
                1,
                std::nullopt,
                std::nullopt,
                {intake::Endpoint::exclusive, intake::Endpoint::inclusive, "membership", "order"},
                cut("g3"),
                std::nullopt};
            const auto fetched = history.fetch_page(page);
            const auto *refused = std::get_if<Failure>(&fetched);
            require(refused && *refused == Failure::temporarily_unavailable,
                    "C3: fetch_page is temporarily_unavailable");
        });
    }

    // P1: validate_cut and attest_cut accept C(g3) for Q and refuse each altered field.
    void p1ValidatesAndAttestsIssuedCut() {
        check([] {
            Profile p;
            require(p.issued && p.issued->validate_cut && p.issued->attest_cut,
                    "P1: profile(R) has validate_cut and attest_cut");
            for (const auto &before :
                 {intake::Fence{1, 1, 1, "g0"}, intake::Fence{7, 7, 7, "gx"}}) {
                require(p.issued->validate_cut(before, first_connect(), observation()),
                        "P1: validate_cut accepts C(g3) for Q");
                require(p.issued->attest_cut(before, first_connect(), observation()),
                        "P1: attest_cut accepts C(g3) for Q");
            }
            std::vector<std::pair<QString, std::function<void(intake::CutObservation &)>>>
                alterations{
                    {"position 1", [](auto &o) { o.cut.position = QByteArray("1"); }},
                    {"generation g9", [](auto &o) { o.cut.qualified_generation = "g9"; }},
                    {"exclusive", [](auto &o) { o.boundary = intake::Endpoint::exclusive; }}};
            for (const auto &[name, value] :
                 near_misses("streamelements.astro.live-only.v1", "twitch.eventsub.live-only.v1"))
                alterations.push_back(
                    {"format " + name, [value](auto &o) { o.cut.format = value; }});
            for (const auto &[name, value] :
                 near_misses("streamelements.tip", "twitch.eventsub.message"))
                alterations.push_back(
                    {"namespace " + name, [value](auto &o) { o.cut.position_namespace = value; }});
            for (const auto &[name, value] : near_misses("streamelements.astro.first-connect.v1",
                                                         "twitch.eventsub.first-connect.v1"))
                alterations.push_back({"proof " + name, [value](auto &o) { o.cut.proof = value; }});
            for (const auto &[name, alter] : alterations) {
                auto altered = observation();
                alter(altered);
                require(!p.issued->validate_cut({1, 1, 1, "g0"}, first_connect(), altered),
                        "P1: validate_cut refuses " + name);
                require(!p.issued->attest_cut({1, 1, 1, "g0"}, first_connect(), altered),
                        "P1: attest_cut refuses " + name);
            }
        });
    }

    // P2 (1078.3): the matching envelope is NewSide; each mismatch, singly, is Unknown.
    void p2NewSideOnlyForMatchingEnvelope() {
        check([] {
            Profile p;
            require(p.issued && p.issued->qualify_live_item,
                    "P2: profile(R) has qualify_live_item");
            const auto &qualify = p.issued->qualify_live_item;
            require(qualify(cut1("g3"), envelope()) == Relation::NewSide,
                    "P2: the matching envelope is NewSide");
            require(qualify(cut1("g3"), envelope(selection(), "12")) == Relation::Unknown,
                    "P2: position 12 is Unknown");
            auto account = se_scope;
            account.account = "room-2";
            require(qualify(cut1("g3"), envelope(selection(account))) == Relation::Unknown,
                    "P2: account room-2 is Unknown");
            require(qualify(cut1("g3"), envelope(selection(se_scope, "g3", "se.profile.r2"))) ==
                        Relation::Unknown,
                    "P2: profile se.profile.r2 is Unknown");
            require(qualify(cut1("g3"), envelope(selection(se_scope, "g9"))) == Relation::Unknown,
                    "P2: selection generation g9 is Unknown");
            require(qualify(cut1("g9"), envelope()) == Relation::Unknown,
                    "P2: the retained CUT1(g9) is Unknown");
            require(qualify(QByteArray{}, envelope()) == Relation::Unknown,
                    "P2: an empty retained cut is Unknown");
            require(qualify(twitch_cut1("g3"), envelope()) == Relation::Unknown,
                    "P2: the retained Twitch CUT1(g3) is Unknown");
            require(qualify(cut_frame(intake::Endpoint::exclusive, cut("g3")), envelope()) ==
                        Relation::Unknown,
                    "P2: the retained C(g3) with an exclusive boundary is Unknown");
        });
    }

    // P3: the live port is unsupported; the profile's members come from R; CheckpointFirst
    // through the owner is unproved.
    void p3NoLiveFrontier() {
        check([] {
            Profile p;
            const intake::LiveProgressRequest progress{
                se_scope,
                {2, 2, 2, "g3"},
                "se.reg.r1",
                "se.profile.r1",
                "se.cursor.v1",
                {"B0", se_scope, 2, 2, 2, "g3", 2, 0, {}, {}, {}},
                {}};
            const auto observed = p.live.observe_progress(progress);
            const auto *failure = std::get_if<Failure>(&observed);
            require(failure && *failure == Failure::unsupported,
                    "P3: observe_progress is unsupported");
            require(p.issued != nullptr, "P3: profile(R) issues a profile");
            require(p.issued->scope == se_scope, "P3: scope from R");
            require(p.issued->registry_revision == "se.reg.r1", "P3: registry revision se.reg.r1");
            require(p.issued->profile_revision == "se.profile.r1",
                    "P3: profile revision se.profile.r1");
            require(p.issued->cursor_contract == "se.cursor.v1", "P3: cursor se.cursor.v1");
            require(p.issued->generation == "g3", "P3: generation g3");
            require(&p.issued->history == &p.history && &p.issued->live == &p.live,
                    "P3: history and live are borrowed");
            require(!p.issued->validate_live && !p.issued->attest_live &&
                        !p.issued->resolve_retained_live,
                    "P3: validate_live, attest_live and resolve_retained_live are empty");
            require(se::scope("install", "room-1") == se_scope,
                    "P3: scope(install, room-1) is {install, streamelements, room-1, astro}");

            Fixture f;
            StreamElements s;
            compose(f, s);
            require(f.activate(baseline()).status == S::committed, "P3: activation commits");
            const auto head = f.fence(source.scope);
            const auto outcome =
                f.startup(f.execution_account, f.startup_authority, [&](auto &owner, auto done) {
                    return intake::checkpoint_first(
                        owner, {source.scope, head, f.configuration.revision, "B0", {}, "K0", {}},
                        std::move(done));
                });
            require(outcome.result && outcome.result->status == S::unproved,
                    "P3: CheckpointFirst is unproved");
            require(f.store.db.rows("SELECT count(*) FROM main.subathon_intake_operations "
                                    "WHERE operation_ref=?",
                                    {QByteArray("K0")}) == SqlRows{{0}},
                    "P3: no checkpoint operation row");
            require(source_head(f).front()[1].isNull(), "P3: the source frontier stays absent");
        });
    }

    // M1: every Item field of to_item(T), compared whole.
    void m1MapsTip() {
        check([] {
            const auto tip = attempt();
            const auto item = se::to_item(tip);
            require(item.key == "streamelements.tip:tip-1", "M1: key streamelements.tip:tip-1");
            require(item.role == "support", "M1: role support");
            require(item.identifier_namespace == "streamelements.tip",
                    "M1: identifier namespace streamelements.tip");
            require(item.identifier == std::optional<QByteArray>("tip-1"), "M1: identifier tip-1");
            require(item.facts ==
                        core::ReceiptFacts{"streamelements.tip.completed", 1, 1767323045123,
                                           std::nullopt, "Synthetic Donor",
                                           core::ReceiptMoney{"4.2", "USD"},
                                           core::ReceiptLinkReference{"streamelements.transaction",
                                                                      "transaction-1"},
                                           std::nullopt},
                    "M1: facts are T's receipt facts");
            require(item.position.isEmpty(), "M1: empty position");
            require(item.membership_proof.isEmpty(), "M1: empty membership proof");
            require(item.disjointness_proof.isEmpty(), "M1: empty disjointness proof");
            require(!item.activity.has_value(), "M1: no activity");
            require(item.source_time == intake::SourceTimeQuality::reliable,
                    "M1: source time reliable");
            require(item.evidence == core::PaymentEvidence::confirmed, "M1: evidence confirmed");
            require(item.kind == ContributionObservationKind::support, "M1: kind support");
            require(item.award_class == "individual", "M1: award class individual");
            require(!item.aggregate_metric.has_value(), "M1: no aggregate metric");
            require(item.normalized == "streamelements.astro.tip.v1",
                    "M1: normalized streamelements.astro.tip.v1");
        });
    }

    // M2 (1078.3): transactionId set, activity stays empty, compared as a whole value.
    void m2TransactionIdIsNoActivity() {
        check([] {
            const auto tip = attempt();
            require(tip.receipt.facts.payment_reference ==
                        core::ReceiptLinkReference{"streamelements.transaction", "transaction-1"},
                    "M2 setup: T carries transactionId transaction-1");
            const auto item = se::to_item(tip);
            require(item.key == "streamelements.tip:tip-1", "M2 control: the item is T's");
            require(item.activity == std::optional<VerifiedActivityLink>{},
                    "M2: activity is absent");
        });
    }

    // M3: an absent source time and unknown evidence are kept.
    void m3KeepsAbsentTimeAndUnknownEvidence() {
        check([] {
            Tip tip;
            tip.created = "not-a-time";
            tip.status = "pending";
            const auto input = attempt(tip);
            require(input.source_time_quality == astro::SourceTimeQuality::absent &&
                        input.evidence == core::PaymentEvidence::unknown,
                    "M3 setup: #369 gives an absent time and unknown evidence");
            const auto item = se::to_item(input);
            require(item.source_time == intake::SourceTimeQuality::absent,
                    "M3: source time absent");
            require(item.evidence == core::PaymentEvidence::unknown, "M3: evidence unknown");
        });
    }

    // A1: an SE lane next to a Twitch lane activates; both cuts are retained.
    void a1ActivatesNextToTwitch() {
        check([] {
            Fixture f;
            StreamElements s;
            Twitch t;
            compose(f, s);
            const auto policy = pair_baseline(f, t);
            require(f.activate(policy).status == S::committed,
                    "A1: activation with the SE and Twitch lanes commits");
            const auto se_head = source_head(f);
            const auto twitch_head = source_head(f, twitch_scope);
            require(se_head.size() == 1 && twitch_head.size() == 1, "A1: two source heads");
            require(se_head.front()[0].toByteArray() == cut1("g3"),
                    "A1: the SE source cut is SE CUT1(g3)");
            require(twitch_head.front()[0].toByteArray() == twitch_cut1("g3"),
                    "A1: the Twitch source cut is Twitch CUT1(g3)");
            require(se_head.front()[1].isNull() && twitch_head.front()[1].isNull(),
                    "A1: both frontiers are absent");
        });
    }

    // A2: with #374's HistoryRefusal on the SE lane, activation is unavailable for both lanes.
    void a2RefusalBlocksBothLanes() {
        check([] {
            {
                Fixture f;
                StreamElements s;
                Twitch t;
                compose(f, s);
                require(f.activate(pair_baseline(f, t)).status == S::committed,
                        "A2 control: the SE History lets both lanes activate");
            }
            Fixture f;
            StreamElements s;
            Twitch t;
            compose(f, s, true);
            require(f.activate(pair_baseline(f, t)).status == S::unavailable,
                    "A2: HistoryRefusal makes the activation unavailable");
            const auto se_head = source_head(f);
            const auto twitch_head = source_head(f, twitch_scope);
            require(se_head.size() == 1 && se_head.front()[0].isNull(),
                    "A2: the SE source is not activated");
            require(twitch_head.size() == 1 && twitch_head.front()[0].isNull(),
                    "A2: the Twitch source is not activated");
        });
    }

    // L1 (1078.1 Q1, 1078.3): a StreamElements tip after activation is audit only; a second
    // tip sharing one field with it is audit only too (equal fields confer no proof).
    void l1TipIsAuditOnly_data() {
        QTest::addColumn<int>("shared");
        QTest::newRow("tip-1 alone") << 0;
        QTest::newRow("equal transactionId") << 1;
        QTest::newRow("equal amount") << 2;
        QTest::newRow("equal username") << 3;
        QTest::newRow("equal createdAt") << 4;
    }
    void l1TipIsAuditOnly() {
        QFETCH(int, shared);
        check([shared] {
            Fixture f;
            StreamElements s;
            compose(f, s);
            require(f.activate(baseline()).status == S::committed, "L1: activation commits");
            require(f.submit(se::to_item(attempt()), live_source(f)).status == S::held,
                    "L1: tip-1 is held as audit only");
            settled_observed_only(f, "streamelements.tip:tip-1",
                                  "L1: tip-1's receipt is settled observed only");
            if (shared) {
                Tip second{"tip-2",  "transaction-2", "7.5",
                           "EUR",    "Second Donor",  "2026-01-02T05:06:07.000Z",
                           "success"};
                const Tip first;
                if (shared == 1)
                    second.transaction = first.transaction;
                else if (shared == 2) {
                    second.amount = first.amount;
                    second.currency = first.currency;
                } else if (shared == 3)
                    second.username = first.username;
                else
                    second.created = first.created;
                require(f.submit(se::to_item(attempt(second)), live_source(f)).status == S::held,
                        "L1: tip-2 sharing one field with tip-1 is held as audit only");
                settled_observed_only(f, "streamelements.tip:tip-2",
                                      "L1: tip-2's receipt is settled observed only");
            }
            const qint64 tips = shared ? 2 : 1;
            require(count(f, "subathon_receipts") == tips, "L1: each tip has its receipt");
            require(count(f, "subathon_contributions") == 0, "L1: no contribution");
            require(f.disjointness_calls == 0, "L1: the disjointness hook is not consulted");
            f.no_award();
        });
    }
};

QTEST_GUILESS_MAIN(Api006StreamElementsIntakeTests)
#include "streamelements_intake_tests.moc"
