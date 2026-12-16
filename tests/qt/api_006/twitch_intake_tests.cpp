// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-005b (#1348): one test function per row of TWITCH_INTAKE_EXAMPLES.md. Expected values
// come from twitch_intake_profile.hpp, advisor decision 1348.1, the #335 contract
// (twitch_eventsub.hpp) and the owner contracts (connector_intake.hpp,
// connector_intake_start.hpp), never from the implementation. Tokens are compared whole. Each
// refusal row first passes its positive control, so a profile that refuses everything fails
// it. Synthetic values only.
#include "intake_fixture.hpp"

#include <subathon/server/twitch_intake_profile.hpp>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

using namespace api_006_fixture;

namespace {
namespace tw = subathon::server::twitch_intake;
namespace es = subathon::server::twitch_eventsub;
using S = intake::IntakeStatus;
using V = intake::DisjointnessVerdict;
using Relation = intake::StartupPreCutRelation;

// R of the examples table, with the Q1 scope written out.
const intake::Scope twitch_scope{"install", "twitch", "1001", "eventsub"};
const tw::Registration R{twitch_scope, "tw.reg.r1", "tw.profile.r1", "tw.cursor.v1", "g3"};

// S, and Q = the first-connect request for a selection.
intake::Selection selection(const intake::Scope &scope = twitch_scope,
                            const QByteArray &generation = "g3",
                            const QByteArray &profile = "tw.profile.r1") {
    return {scope, {2, 2, 2, generation}, profile};
}
intake::CutRequest first_connect(const intake::Selection &source = selection()) {
    return {source, intake::CutPurpose::first_connect, std::nullopt};
}
// C(g): the positionless cut the header issues, and its CUT1 bytes from the fixture's
// independent encoder (intake_fixture.hpp cut_frame).
intake::QualifiedCut cut(const QByteArray &generation) {
    return {"twitch.eventsub.live-only.v1", "twitch.eventsub.message", std::nullopt, generation,
            "twitch.eventsub.first-connect.v1"};
}
intake::CutObservation observation() {
    return {first_connect(), cut("g3"), intake::Endpoint::inclusive};
}
QByteArray cut1(const QByteArray &generation) {
    return cut_frame(intake::Endpoint::inclusive, cut(generation));
}

// N(T): a #335 notification frame (the tests/twitch_002 shape), normalized by #335.
const core::ReceiptArrival arrival{1767323050100, "connection-1", "configuration-1", "modifiers-1"};
std::string notification(std::string_view id, std::string_view type, std::string_view event) {
    std::string out = R"({"metadata":{"message_id":")";
    out += id;
    out += R"(","message_type":"notification","message_timestamp":"2026-01-02T03:04:05.1Z",)";
    out += R"("subscription_type":")";
    out += type;
    out += R"(","subscription_version":"1"},"payload":{"subscription":{"id":"subscription-0001",)";
    out += R"("status":"enabled","type":")";
    out += type;
    out += R"(","version":"1","cost":0,"condition":{"broadcaster_user_id":"1001"},)";
    out += R"("transport":{"method":"websocket","session_id":"session-0001"},)";
    out += R"("created_at":"2026-01-02T03:00:00.0Z"},"event":)";
    out += event;
    out += "}}";
    return out;
}
constexpr std::string_view viewer =
    R"("user_id":"2001","user_login":"syntheticviewer","user_name":"SyntheticViewer",)"
    R"("broadcaster_user_id":"1001","broadcaster_user_login":"syntheticchannel",)"
    R"("broadcaster_user_name":"SyntheticChannel",)";
std::string event_body(es::Type type, bool gifted) {
    switch (type) {
    case es::Type::subscribe:
        return "{" + std::string(viewer) + R"("tier":"1000","is_gift":)" +
               (gifted ? "true}" : "false}");
    case es::Type::subscription_gift:
        return "{" + std::string(viewer) +
               R"("total":5,"tier":"2000","cumulative_total":null,"is_anonymous":false})";
    case es::Type::subscription_message:
        return "{" + std::string(viewer) +
               R"("tier":"3000","message":{"text":"Synthetic resub text","emotes":[]},)"
               R"("cumulative_months":15,"streak_months":4,"duration_months":6})";
    case es::Type::cheer:
        return "{" + std::string(viewer) +
               R"("is_anonymous":false,"message":"Synthetic cheer text","bits":250})";
    }
    return {};
}
std::string_view type_text(es::Type type) {
    switch (type) {
    case es::Type::subscribe:
        return "channel.subscribe";
    case es::Type::subscription_gift:
        return "channel.subscription.gift";
    case es::Type::subscription_message:
        return "channel.subscription.message";
    case es::Type::cheer:
        return "channel.cheer";
    }
    return {};
}
es::Event normalized_event(es::Type type, std::string_view id = "m-1", bool gifted = false) {
    const auto normalized = es::normalize(
        notification(id, type_text(type), event_body(type, gifted)), {"1001"}, arrival);
    const auto *result = std::get_if<es::Event>(&normalized);
    require(result != nullptr, "Shipped #335 normalizes the synthetic notification");
    return *result;
}
intake::Item N(es::Type type, std::string_view id = "m-1") {
    return tw::to_item(normalized_event(type, id));
}
V verdict(const intake::Selection &source, const intake::Item &item) {
    return tw::validator(R)(source, item);
}

// One registration's adapter, port and profile (P rows).
struct Profile {
    tw::History history{R};
    tw::Live live;
    std::shared_ptr<const intake::StartupProfile> issued = tw::profile(R, history, live);
};
intake::LiveItemEnvelope envelope(const intake::Selection &source = selection(),
                                  const QByteArray &position = {}) {
    const auto item = N(es::Type::cheer);
    return {source,
            position,
            {{"twitch", "1001"}, arrival, item.facts, item.evidence, {}},
            item.normalized};
}

// O rows. R_O binds the Twitch profile to the fixture scope through the 1348.1 test seam; the
// fixture's authority and registry accept only its own scope, profile and cursor. The owner's
// validator is validator(R_O), counted. Setup: #335 reports no cash (evidence not_applicable),
// so the capture is non-monetary.
struct Twitch {
    tw::Registration registration{source.scope, "tw.reg.r1", source.profile, cursor, "g3"};
    tw::History history{registration};
    tw::Live live;
    int calls{};
};
void compose(Fixture &f, Twitch &t) {
    f.registry.bind(source.scope, tw::profile(t.registration, t.history, t.live));
    f.inputs.disjointness = [&t, decide = tw::validator(t.registration)](
                                const intake::Selection &selected, const intake::Item &input) {
        ++t.calls;
        return decide(selected, input);
    };
    f.inputs.capture = [base = f.inputs.capture](const intake::Item &input) {
        auto support = base(input);
        support.conditions.valuation.monetary = false;
        support.conditions.valuation.original_money.reset();
        support.conditions.valuation.resolution_ref.reset();
        support.conditions.valuation.missing_rate = false;
        support.valuation.state = core::PlanValuationState::not_applicable;
        support.valuation.historical.reset();
        return support;
    };
}
intake::Selection live_source(Fixture &f) {
    return {source.scope, f.fence(source.scope), source.profile};
}
intake::Item live_item(std::string_view id = "m-1") { return N(es::Type::cheer, id); }
qint64 count(Fixture &f, const QString &table) {
    return f.store.db.rows("SELECT count(*) FROM main." + table)[0][0].toLongLong();
}
SqlRows source_head(Fixture &f) {
    const auto &scope = source.scope;
    return f.store.db.rows("SELECT cut,frontier,generation FROM main.subathon_intake_sources "
                           "WHERE installation=? AND provider=? AND account=? AND stream=?",
                           {scope.installation, scope.provider, scope.account, scope.stream});
}
} // namespace

class Api006TwitchIntakeTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // V1: the cheer item under S with its own type's proof is proved.
    void v1ProvesCheer() {
        check([] {
            require(verdict(selection(), N(es::Type::cheer)) == V::proved,
                    "V1: validator(R) proves a cheer item with the cheer proof");
        });
    }

    // V2: each subscription type with its own proof is proved (three data tags).
    void v2ProvesEachSubscriptionType_data() {
        QTest::addColumn<int>("type");
        QTest::newRow("subscribe") << int(es::Type::subscribe);
        QTest::newRow("subscription_gift") << int(es::Type::subscription_gift);
        QTest::newRow("subscription_message") << int(es::Type::subscription_message);
    }
    void v2ProvesEachSubscriptionType() {
        QFETCH(int, type);
        check([type] {
            require(verdict(selection(), N(es::Type(type))) == V::proved,
                    "V2: validator(R) proves the item with its own type's proof");
        });
    }

    // V3 (Q2): another type's proof on the cheer item.
    void v3OtherTypesProofIsUnproved() {
        check([] {
            auto item = N(es::Type::cheer);
            require(verdict(selection(), item) == V::proved, "V3 control: the cheer proof proves");
            item.disjointness_proof = "twitch.eventsub:channel.subscribe.v1";
            require(verdict(selection(), item) == V::unproved,
                    "V3: the subscribe proof on a cheer item is unproved");
        });
    }

    // V4: a selection scope other than the registered one.
    void v4OtherScopeIsUnproved() {
        check([] {
            const auto item = N(es::Type::cheer);
            require(verdict(selection(), item) == V::proved, "V4 control: the scope R proves");
            auto account = twitch_scope;
            account.account = "1002";
            require(verdict(selection(account), item) == V::unproved,
                    "V4: broadcaster account 1002 is unproved");
            auto provider = twitch_scope;
            provider.provider = "Q";
            require(verdict(selection(provider), item) == V::unproved,
                    "V4: provider Q is unproved");
            auto stream = twitch_scope;
            stream.stream = "chat";
            require(verdict(selection(stream), item) == V::unproved, "V4: stream chat is unproved");
        });
    }

    // V5: a selection profile other than the registered revision.
    void v5OtherProfileRevisionIsUnproved() {
        check([] {
            const auto item = N(es::Type::cheer);
            require(verdict(selection(), item) == V::proved,
                    "V5 control: profile tw.profile.r1 proves");
            require(verdict(selection(twitch_scope, "g3", "tw.profile.r2"), item) == V::unproved,
                    "V5: profile tw.profile.r2 is unproved");
        });
    }

    // V6: near-miss identifier namespaces, one assertion each.
    void v6NearMissNamespaceIsUnproved() {
        check([] {
            auto item = N(es::Type::cheer);
            require(verdict(selection(), item) == V::proved,
                    "V6 control: twitch.eventsub.message proves");
            item.identifier_namespace = "twitch.eventsub.message2";
            require(verdict(selection(), item) == V::unproved,
                    "V6: namespace twitch.eventsub.message2 is unproved");
            item.identifier_namespace = "twitch.eventsub";
            require(verdict(selection(), item) == V::unproved,
                    "V6: namespace twitch.eventsub is unproved");
            item.identifier_namespace = QByteArray{};
            require(verdict(selection(), item) == V::unproved,
                    "V6: an empty namespace is unproved");
        });
    }

    // V7: a non-individual award class.
    void v7NonIndividualAwardIsUnproved() {
        check([] {
            auto item = N(es::Type::cheer);
            require(verdict(selection(), item) == V::proved, "V7 control: individual proves");
            item.award_class = "gift_recipient";
            require(verdict(selection(), item) == V::unproved,
                    "V7: award class gift_recipient is unproved");
            item.award_class = "aggregate";
            require(verdict(selection(), item) == V::unproved,
                    "V7: award class aggregate is unproved");
        });
    }

    // V8: near-miss proof bytes, one assertion each.
    void v8NearMissProofIsUnproved() {
        check([] {
            auto item = N(es::Type::cheer);
            require(verdict(selection(), item) == V::proved,
                    "V8 control: twitch.eventsub:channel.cheer.v1 proves");
            item.disjointness_proof = "twitch.eventsub:channel.cheer.v2";
            require(verdict(selection(), item) == V::unproved, "V8: the .v2 proof is unproved");
            item.disjointness_proof = "twitch.eventsub:channel.cheer.v1 ";
            require(verdict(selection(), item) == V::unproved,
                    "V8: the proof with a trailing space is unproved");
            item.disjointness_proof = "twitch.eventsub:";
            require(verdict(selection(), item) == V::unproved,
                    "V8: the bare prefix twitch.eventsub: is unproved");
            item.disjointness_proof = "TWITCH.EVENTSUB:CHANNEL.CHEER.V1";
            require(verdict(selection(), item) == V::unproved,
                    "V8: the upper-cased proof is unproved");
            item.disjointness_proof = QByteArray{};
            require(verdict(selection(), item) == V::unproved, "V8: an empty proof is unproved");
        });
    }

    // V9: an absent or empty identifier.
    void v9MissingIdentifierIsUnproved() {
        check([] {
            auto item = N(es::Type::cheer);
            require(verdict(selection(), item) == V::proved, "V9 control: identifier m-1 proves");
            item.identifier.reset();
            require(verdict(selection(), item) == V::unproved,
                    "V9: an absent identifier is unproved");
            item.identifier = QByteArray{};
            require(verdict(selection(), item) == V::unproved,
                    "V9: an empty identifier is unproved");
        });
    }

    // A1: History(R).observe_cut(Q) issues C(g), compared field by field.
    void a1FirstConnectIssuesPositionlessCut() {
        check([] {
            tw::History history{R};
            const auto result = history.observe_cut(first_connect());
            const auto *cut = std::get_if<intake::CutObservation>(&result);
            require(cut != nullptr, "A1: Q gets a cut");
            const auto want = first_connect();
            require(cut->request.source.scope == want.source.scope &&
                        cut->request.source.fence == want.source.fence &&
                        cut->request.source.profile == want.source.profile &&
                        cut->request.purpose == want.purpose &&
                        cut->request.prior_frontier == want.prior_frontier,
                    "A1: the request is echoed");
            require(cut->cut.format == "twitch.eventsub.live-only.v1",
                    "A1: format twitch.eventsub.live-only.v1");
            require(cut->cut.position_namespace == "twitch.eventsub.message",
                    "A1: position namespace twitch.eventsub.message");
            require(!cut->cut.position.has_value(), "A1: no position");
            require(cut->cut.qualified_generation == "g3", "A1: qualified generation g3");
            require(cut->cut.proof == "twitch.eventsub.first-connect.v1",
                    "A1: proof twitch.eventsub.first-connect.v1");
            require(cut->boundary == intake::Endpoint::inclusive, "A1: boundary inclusive");
        });
    }

    // A2: every purpose other than first_connect is unsupported.
    void a2OtherPurposesAreUnsupported() {
        check([] {
            tw::History history{R};
            require(std::holds_alternative<intake::CutObservation>(
                        history.observe_cut(first_connect())),
                    "A2 control: first_connect gets a cut");
            for (const auto purpose :
                 {intake::CutPurpose::import_upper, intake::CutPurpose::gap_upper,
                  intake::CutPurpose::new_only_handoff, intake::CutPurpose::legacy_adoption}) {
                auto request = first_connect();
                request.purpose = purpose;
                const auto result = history.observe_cut(request);
                const auto *failure = std::get_if<intake::HistoryFailure>(&result);
                require(failure && *failure == intake::HistoryFailure::unsupported,
                        QString("A2: purpose %1 is unsupported").arg(int(purpose)));
            }
        });
    }

    // A3: a first_connect request for another scope, profile or generation, or with a frontier.
    void a3ForeignFirstConnectIsUnproved() {
        check([] {
            tw::History history{R};
            require(std::holds_alternative<intake::CutObservation>(
                        history.observe_cut(first_connect())),
                    "A3 control: Q gets a cut");
            const auto unproved = [&](const intake::CutRequest &request, const char *message) {
                const auto result = history.observe_cut(request);
                const auto *failure = std::get_if<intake::HistoryFailure>(&result);
                require(failure && *failure == intake::HistoryFailure::unproved, message);
            };
            auto account = twitch_scope;
            account.account = "1002";
            unproved(first_connect(selection(account)), "A3: account 1002 is unproved");
            unproved(first_connect(selection(twitch_scope, "g3", "x")),
                     "A3: profile x is unproved");
            unproved(first_connect(selection(twitch_scope, "g9")), "A3: generation g9 is unproved");
            auto framed = first_connect();
            framed.prior_frontier = QByteArray("11");
            unproved(framed, "A3: a prior frontier is unproved");
        });
    }

    // A4: pages and live progress are unsupported.
    void a4PagesAndLiveProgressAreUnsupported() {
        check([] {
            tw::History history{R};
            tw::Live live;
            require(std::holds_alternative<intake::CutObservation>(
                        history.observe_cut(first_connect())),
                    "A4 control: the same History issues the first cut");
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
            const auto *refused = std::get_if<intake::HistoryFailure>(&fetched);
            require(refused && *refused == intake::HistoryFailure::unsupported,
                    "A4: fetch_page is unsupported");
            const intake::LiveProgressRequest progress{
                twitch_scope,
                {2, 2, 2, "g3"},
                "tw.reg.r1",
                "tw.profile.r1",
                "tw.cursor.v1",
                {"B0", twitch_scope, 2, 2, 2, "g3", 2, 0, {}, {}, {}},
                {}};
            const auto observed = live.observe_progress(progress);
            const auto *failure = std::get_if<intake::HistoryFailure>(&observed);
            require(failure && *failure == intake::HistoryFailure::unsupported,
                    "A4: observe_progress is unsupported");
        });
    }

    // P1: validate_cut and attest_cut accept C(g) for Q, with any before-fence.
    void p1ValidatesAndAttestsIssuedCut() {
        check([] {
            Profile p;
            require(p.issued && p.issued->validate_cut && p.issued->attest_cut,
                    "P1: profile(R) has validate_cut and attest_cut");
            for (const auto &before :
                 {intake::Fence{1, 1, 1, "g0"}, intake::Fence{7, 7, 7, "gx"}}) {
                require(p.issued->validate_cut(before, first_connect(), observation()),
                        "P1: validate_cut accepts C(g) for Q");
                require(p.issued->attest_cut(before, first_connect(), observation()),
                        "P1: attest_cut accepts C(g) for Q");
            }
        });
    }

    // P2: any altered field of C(g) is refused by both members.
    void p2RefusesAlteredCut() {
        check([] {
            Profile p;
            require(p.issued && p.issued->validate_cut && p.issued->attest_cut &&
                        p.issued->validate_cut({1, 1, 1, "g0"}, first_connect(), observation()) &&
                        p.issued->attest_cut({1, 1, 1, "g0"}, first_connect(), observation()),
                    "P2 control: both members accept C(g)");
            const std::vector<std::pair<QString, std::function<void(intake::CutObservation &)>>>
                alterations{
                    {"position 1", [](auto &o) { o.cut.position = QByteArray("1"); }},
                    {"another proof", [](auto &o) { o.cut.proof = "another-proof"; }},
                    {"generation g9", [](auto &o) { o.cut.qualified_generation = "g9"; }},
                    {"exclusive", [](auto &o) { o.boundary = intake::Endpoint::exclusive; }},
                    {"another format", [](auto &o) { o.cut.format = "another-format"; }},
                    {"another namespace",
                     [](auto &o) { o.cut.position_namespace = "another-namespace"; }}};
            for (const auto &[name, alter] : alterations) {
                auto altered = observation();
                alter(altered);
                require(!p.issued->validate_cut({1, 1, 1, "g0"}, first_connect(), altered),
                        "P2: validate_cut refuses " + name);
                require(!p.issued->attest_cut({1, 1, 1, "g0"}, first_connect(), altered),
                        "P2: attest_cut refuses " + name);
            }
        });
    }

    // P3: the retained CUT1(g) and a matching envelope with an empty position are NewSide.
    void p3NewSideForMatchingEnvelope() {
        check([] {
            Profile p;
            require(p.issued && p.issued->qualify_live_item,
                    "P3: profile(R) has qualify_live_item");
            require(p.issued->qualify_live_item(cut1("g3"), envelope()) == Relation::NewSide,
                    "P3: the matching envelope is NewSide");
        });
    }

    // P4: any other envelope or retained cut is Unknown.
    void p4UnknownOtherwise() {
        check([] {
            Profile p;
            require(p.issued && p.issued->qualify_live_item &&
                        p.issued->qualify_live_item(cut1("g3"), envelope()) == Relation::NewSide,
                    "P4 control: the matching envelope is NewSide");
            const auto &qualify = p.issued->qualify_live_item;
            require(qualify(cut1("g3"), envelope(selection(), "12")) == Relation::Unknown,
                    "P4: position 12 is Unknown");
            auto account = twitch_scope;
            account.account = "1002";
            require(qualify(cut1("g3"), envelope(selection(account))) == Relation::Unknown,
                    "P4: account 1002 is Unknown");
            require(qualify(cut1("g3"), envelope(selection(twitch_scope, "g3", "tw.profile.r2"))) ==
                        Relation::Unknown,
                    "P4: profile tw.profile.r2 is Unknown");
            require(qualify(cut1("g9"), envelope()) == Relation::Unknown,
                    "P4: the retained CUT1(g9) is Unknown");
            require(qualify(QByteArray{}, envelope()) == Relation::Unknown,
                    "P4: an empty retained cut is Unknown");
        });
    }

    // P5: the profile's members come from R; the live members are empty (S2).
    void p5MembersFromRegistration() {
        check([] {
            Profile p;
            require(p.issued != nullptr, "P5: profile(R) issues a profile");
            require(p.issued->scope == twitch_scope, "P5: scope from R");
            require(p.issued->registry_revision == "tw.reg.r1", "P5: registry revision tw.reg.r1");
            require(p.issued->profile_revision == "tw.profile.r1",
                    "P5: profile revision tw.profile.r1");
            require(p.issued->cursor_contract == "tw.cursor.v1", "P5: cursor tw.cursor.v1");
            require(p.issued->generation == "g3", "P5: generation g3");
            require(&p.issued->history == &p.history && &p.issued->live == &p.live,
                    "P5: history and live are borrowed");
            require(!p.issued->validate_live && !p.issued->attest_live &&
                        !p.issued->resolve_retained_live,
                    "P5: validate_live, attest_live and resolve_retained_live are empty");
            require(tw::scope("install", "1001") == twitch_scope,
                    "P5 (Q1): scope(install, 1001) is {install, twitch, 1001, eventsub}");
        });
    }

    // M1: every Item field of to_item(N(cheer)), compared whole.
    void m1MapsCheerEvent() {
        check([] {
            const auto notified = normalized_event(es::Type::cheer);
            const auto item = tw::to_item(notified);
            require(item.key == "twitch.eventsub.message:m-1", "M1: key is the intake key");
            require(item.role == "support", "M1: role support");
            require(item.identifier_namespace == "twitch.eventsub.message",
                    "M1: identifier namespace twitch.eventsub.message");
            require(item.identifier == std::optional<QByteArray>("m-1"), "M1: identifier m-1");
            require(item.facts == core::ReceiptFacts{"twitch.channel.cheer", 1, std::nullopt,
                                                     "2001", "SyntheticViewer", std::nullopt,
                                                     std::nullopt, std::nullopt},
                    "M1: facts are the #335 receipt facts");
            require(item.position.isEmpty(), "M1: empty position");
            require(item.membership_proof.isEmpty(), "M1: empty membership proof");
            require(item.disjointness_proof == "twitch.eventsub:channel.cheer.v1",
                    "M1: proof twitch.eventsub:channel.cheer.v1");
            require(!item.activity.has_value(), "M1: no activity");
            require(item.source_time == intake::SourceTimeQuality::absent,
                    "M1: source time absent");
            require(item.evidence == core::PaymentEvidence::not_applicable,
                    "M1: evidence not_applicable");
            require(item.kind == ContributionObservationKind::support, "M1: kind support");
            require(item.award_class == "individual", "M1: award class individual");
            require(!item.aggregate_metric.has_value(), "M1: no aggregate metric");
            require(item.normalized == QByteArray::fromStdString(notified.normalized),
                    "M1: normalized is the Event's");
        });
    }

    // M2: a gifted subscribe keeps #335's gift_recipient class and its own type's proof.
    void m2MapsGiftedSubscribe() {
        check([] {
            const auto item = tw::to_item(normalized_event(es::Type::subscribe, "m-1", true));
            require(item.award_class == "gift_recipient", "M2: award class gift_recipient");
            require(item.disjointness_proof == "twitch.eventsub:channel.subscribe.v1",
                    "M2: proof twitch.eventsub:channel.subscribe.v1");
        });
    }

    // O1: activation retains the positionless cut and no frontier.
    void o1ActivationRetainsPositionlessCut() {
        check([] {
            Fixture f;
            Twitch t;
            compose(f, t);
            require(f.activate(baseline()).status == S::committed,
                    "O1: activation with the Twitch profile commits");
            const auto head = source_head(f);
            require(head.size() == 1, "O1: one source head");
            require(head.front()[0].toByteArray() == cut1("g3"), "O1: the source cut is CUT1(g3)");
            require(head.front()[1].isNull(), "O1: the source frontier is absent");
            require(head.front()[2].toByteArray() == "g3", "O1: the source is at generation g3");
        });
    }

    // O2: a live cheer item commits on validator(R_O)'s verdict.
    void o2LiveCheerCommits() {
        check([] {
            Fixture f;
            Twitch t;
            compose(f, t);
            require(f.activate(baseline()).status == S::committed, "O2: activation commits");
            require(f.submit(live_item(), live_source(f)).status == S::committed,
                    "O2: the live cheer item commits");
            require(count(f, "subathon_contributions") == 1, "O2: exactly one contribution");
            require(t.calls == 1, "O2: the validator is consulted once");
        });
    }

    // O3: the exact retry replays without consulting the validator again.
    void o3RetryReplaysWithoutValidator() {
        check([] {
            Fixture f;
            Twitch t;
            compose(f, t);
            require(f.activate(baseline()).status == S::committed, "O3: activation commits");
            require(f.submit(live_item(), live_source(f)).status == S::committed,
                    "O3: the first submission commits");
            require(f.submit(live_item(), live_source(f)).status == S::exact_replay,
                    "O3: the retry with the same key replays");
            require(t.calls == 1 && count(f, "subathon_contributions") == 1,
                    "O3: no further validator call and still one contribution");
        });
    }

    // O4 (Q2): another type's proof holds the live item as audit only.
    void o4OtherTypesProofIsHeld() {
        check([] {
            Fixture f;
            Twitch t;
            compose(f, t);
            require(f.activate(baseline()).status == S::committed, "O4: activation commits");
            auto item = live_item();
            item.disjointness_proof = "twitch.eventsub:channel.subscribe.v1";
            require(f.submit(item, live_source(f)).status == S::held,
                    "O4: the cheer item with the subscribe proof is held");
            require(count(f, "subathon_contributions") == 0 && t.calls == 1,
                    "O4: no contribution after the validator's refusal");
            f.no_award();
        });
    }

    // O5: a live item with a position is unproved and writes nothing.
    void o5PositionedItemIsUnproved() {
        check([] {
            Fixture f;
            Twitch t;
            compose(f, t);
            require(f.activate(baseline()).status == S::committed, "O5: activation commits");
            auto item = live_item();
            item.position = "12";
            require(f.submit(item, live_source(f)).status == S::unproved,
                    "O5: a positioned live item is unproved");
            require(count(f, "subathon_intake_entries") == 0 &&
                        count(f, "subathon_receipts") == 0 && t.calls == 0,
                    "O5: no entry, no receipt and no validator call");
        });
    }

    // O6: CheckpointFirst is unproved; no operation row, no frontier.
    void o6CheckpointIsUnproved() {
        check([] {
            Fixture f;
            Twitch t;
            compose(f, t);
            require(f.activate(baseline()).status == S::committed, "O6: activation commits");
            const auto head = f.fence(source.scope);
            const auto outcome =
                f.startup(f.execution_account, f.startup_authority, [&](auto &owner, auto done) {
                    return intake::checkpoint_first(
                        owner, {source.scope, head, f.configuration.revision, "B0", {}, "K0", {}},
                        std::move(done));
                });
            require(outcome.result && outcome.result->status == S::unproved,
                    "O6: CheckpointFirst is unproved");
            require(f.store.db.rows("SELECT count(*) FROM main.subathon_intake_operations "
                                    "WHERE operation_ref=?",
                                    {QByteArray("K0")}) == SqlRows{{0}},
                    "O6: no checkpoint operation row");
            require(source_head(f).front()[1].isNull(), "O6: the source frontier stays absent");
        });
    }

    // O7: OpenGap is unproved and writes no gap row.
    void o7OpenGapIsUnproved() {
        check([] {
            Fixture f;
            Twitch t;
            compose(f, t);
            require(f.activate(baseline()).status == S::committed, "O7: activation commits");
            f.gap_observed = 7000;
            require(f.submit(intake::OpenGap{"G", 7000}, live_source(f)).status == S::unproved,
                    "O7: OpenGap is unproved");
            require(count(f, "subathon_intake_gaps") == 0, "O7: zero rows in subathon_intake_gaps");
        });
    }

    // O8: an import is unsupported and writes nothing.
    void o8ImportIsUnsupported() {
        check([] {
            Fixture f;
            Twitch t;
            compose(f, t);
            require(f.activate(baseline()).status == S::committed, "O8: activation commits");
            const auto operations = count(f, "subathon_intake_operations");
            require(f.submit(history_import(QDate(2026, 1, 2)), live_source(f)).status ==
                        S::unsupported,
                    "O8: BeginHistory import is unsupported");
            require(count(f, "subathon_intake_operations") == operations &&
                        count(f, "subathon_intake_entries") == 0,
                    "O8: no operation row and no entry");
        });
    }

    // O9 (E2): before activation the pending fence cannot match the profile bound at g3.
    void o9BeforeActivationIsStale() {
        check([] {
            Fixture f;
            Twitch t;
            compose(f, t);
            f.register_cohort(baseline(), "g3");
            const auto bound = f.registry.select(source.scope, source.profile, cursor);
            require(bound && bound->generation == "g3",
                    "O9: the Twitch profile is bound at the planned generation g3");
            require(f.submit(live_item(), live_source(f)).status == S::stale,
                    "O9: a live item before activation is stale");
            require(count(f, "subathon_intake_entries") == 0 &&
                        count(f, "subathon_receipts") == 0 && t.calls == 0,
                    "O9: no entry, no receipt and no validator call");
        });
    }

    // O10: the cut and the profile survive a writer reopen.
    void o10ReopenKeepsCutAndProfile() {
        check([] {
            Fixture f;
            Twitch t;
            compose(f, t);
            require(f.activate(baseline()).status == S::committed, "O10: activation commits");
            require(f.submit(live_item(), live_source(f)).status == S::committed,
                    "O10: the first live item commits");
            f.store.db.reopen(work_profile);
            f.arrival = 9000;
            require(f.submit(live_item("m-2"), live_source(f)).status == S::committed,
                    "O10: a new live item after the reopen commits");
            require(count(f, "subathon_contributions") == 2 && t.calls == 2,
                    "O10: two contributions, each on the validator's verdict");
        });
    }
};

QTEST_GUILESS_MAIN(Api006TwitchIntakeTests)
#include "twitch_intake_tests.moc"
