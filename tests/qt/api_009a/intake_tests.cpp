// SPDX-License-Identifier: GPL-3.0-or-later
#include "connector_intake_owner_p.hpp"
#include "credit_fixture.hpp"
#include "sqlite_receipt_read.hpp"
#ifdef WRITER_PROFILE_889
#include "program/writer_profile.hpp"
#endif
#include <subathon/server/streamelements_intake_profile.hpp>

using namespace api009a4;
namespace {
namespace ws = websocket_client;
namespace se = streamelements_intake;
namespace astro = streamelements_astro;
using Verdict = astro::Status;
using Proof = ci::DisjointnessVerdict;
const ci::Scope twitchScope{"I", "twitch", "1001", "eventsub"};
const ci::Scope astroScope{"I", "streamelements", "room-1", "astro"};

std::string notification(std::string type, std::string fields, std::string id = "m1") {
    return R"({"metadata":{"message_id":")" + id +
           R"(","message_type":"notification","subscription_type":")" + type +
           R"(","subscription_version":"1"},"payload":{"subscription":{"type":")" + type +
           R"(","version":"1","condition":{"broadcaster_user_id":"1001"}},"event":{)"
           R"("broadcaster_user_id":"1001","user_id":"2001","user_name":"Viewer",)" +
           fields + "}}}";
}
std::string tip(std::string id = "one", std::string status = "success",
                std::string currency = "EUR", std::string amount = "4.20") {
    return R"({"type":"message","topic":"channel.tips","room":"room-1","id":"event-)" + id +
           R"(","data":{"channel":"room-1","_id":")" + id +
           R"(","transactionId":"shared","createdAt":"2026-01-02T03:04:05.123Z","status":")" +
           status + R"(","donation":{"amount":)" + amount + R"(,"currency":")" + currency +
           R"(","user":{"username":"Viewer"}}}})";
}

// Independent #369 forwarding for C06. Never promote an item to eligible
// just to observe a capture that audit-only intake need not materialize.
struct Forward final : astro::HoldOwner, astro::CoverageJournal {
    std::optional<ci::Item> item;
    Verdict submit(astro::Attempt a) override {
        item = se::to_item(a);
        return Verdict::admitted;
    }
    Verdict retain_overflow(astro::NumericOverflow) override { return Verdict::held; }
    void record(astro::Gap) override { throw std::runtime_error("unexpected item gap"); }
    ci::Item parse(const std::string &frame) {
        auto result = astro::ingest(frame, 1, {"room-1", 1, "I", "astro"},
                                    {1000, "connection", "R", "context"},
                                    core::EvidencePolicy::require_evidence_review, *this, *this);
        require(result == Verdict::admitted && item.has_value(), "forwarded tip");
        return *item;
    }
};

// #1348 and #1078 CUT1: inclusive, no position, planned generation.
QByteArray cut(const ci::Selection &s) {
    auto field = [](QByteArray value) {
        auto n = value.size();
        return QByteArray(1, char(n >> 24)) + char(n >> 16) + char(n >> 8) + char(n) + value;
    };
    bool tw = s.scope == twitchScope;
    return QByteArray("CUT1") + char(1) +
           field(tw ? "twitch.eventsub.live-only.v1" : "streamelements.astro.live-only.v1") +
           field(tw ? "twitch.eventsub.message" : "streamelements.tip") + char(0) +
           field(s.fence.generation) +
           field(tw ? "twitch.eventsub.first-connect.v1" : "streamelements.astro.first-connect.v1");
}

struct Providers final : twitch::HttpPort {
    Credit c;
    QThread thread;
    QObject worker;
    std::optional<std::string> broadcaster{"1001"};
    std::function<void(ws::Event)> twitchSink, astroSink;
    std::function<void()> retry;
    std::int64_t now{};
    std::string nonce;
    std::uint64_t connection{};
    std::atomic<int> opens{}, creates{};
    std::atomic<bool> afterActivation{true};
    int selected;
    IntakePolicy policy;
    std::unique_ptr<Intake> intake;

    struct Socket final : ws::Port {
        Providers &p;
        explicit Socket(Providers &owner) : p(owner) {}
        void execute(const ws::Command &cmd) override {
            if (auto open = std::get_if<ws::Open>(&cmd)) {
                // A separate reader at the first Open can see only committed cuts.
                if (p.c.r.count("subathon_intake_sources WHERE cut IS NOT NULL "
                                "AND frontier IS NULL") != p.selected)
                    p.afterActivation = false;
                ++p.opens;
                if (open->url == streamelements_astro_session::endpoint)
                    p.connection = open->id;
            } else if (auto send = std::get_if<ws::Send>(&cmd)) {
                auto json = QJsonDocument::fromJson(QByteArray::fromStdString(send->text)).object();
                auto data = json["data"].toObject();
                if (json["type"] == "subscribe" && data["room"] == "room-1" &&
                    data["topic"] == "channel.tips" && data["token"] == QString(12, 'x'))
                    p.nonce = json["nonce"].toString().toStdString();
            }
        }
    };
    std::variant<twitch::HttpResponse, twitch::TransportFailure>
    exchange(const twitch::HttpRequest &r) override {
        auto body = QJsonDocument::fromJson(QByteArray::fromStdString(r.form_body)).object();
        if (QThread::currentThread() != &thread ||
            body["condition"].toObject()["broadcaster_user_id"] != "1001")
            return twitch::TransportFailure::not_sent;
        ++creates;
        return twitch::HttpResponse{
            202,
            {},
            R"({"data":[{"type":")" + body["type"].toString().toStdString() +
                R"(","version":"1","status":"enabled","transport":{"session_id":"room"}}]})"};
    }
    void authorize(std::function<void(BroadcasterGrant)> start) {
        QMetaObject::invokeMethod(
            &worker,
            [start] {
                start({[](auto) {},
                       [](const twitch::ScopeSet &scopes) -> twitch::Outcome<TwitchLease> {
                           const std::vector<unsigned char> access(12, 'a');
                           return TwitchLease{
                               {twitch::SecretBytes::copy_of(access), 1, "1001", scopes}, "client"};
                       },
                       [](auto generation) { return generation == 1; }, [](auto) {}, [](auto) {},
                       [] { return ConnectorReport{}; }});
            },
            Qt::QueuedConnection);
    }
    explicit Providers(bool twitch = false, bool astro = true, QByteArray trigger = {},
                       bool wait = false)
        : c(providerFile(twitch, astro, trigger)), selected(int(twitch) + int(astro)) {
        require(c.follows(80000) && c.r.program->providers().is_open(), "acknowledged W1");
        if (wait)
            broadcaster.reset();
        setup();
        attach();
    }
#ifdef WRITER_PROFILE_889
    struct BeforeStart {};
    Providers(bool twitch, bool astro, BeforeStart)
        : c(providerFile(twitch, astro), false), selected(int(twitch) + int(astro)) {
        setup();
    }
#endif
    void setup() {
        worker.moveToThread(&thread);
        thread.start();
        policy = {"I",
                  [this] { return broadcaster; },
                  nullptr,
                  rs::ChainStoreLimits{},
                  [](auto use) { use(std::vector<unsigned char>(12, 'x')); },
                  [this](auto start) { authorize(start); }};
    }
    void attach() {
        ProviderIO io{[this](auto sink) {
                          (QThread::currentThread() == &thread ? twitchSink : astroSink) =
                              std::move(sink);
                          return std::make_unique<Socket>(*this);
                      },
                      *this, [this] { return twitch_eventsub_session::Now{now, 1000 + now}; },
                      [this](auto at, auto wake) {
                          if (QThread::currentThread() != &thread)
                              retry = at ? std::move(wake) : std::function<void()>{};
                      }};
        intake = std::make_unique<Intake>(*c.r.program, io, policy);
        intake->enroll();
    }
    void detach() {
        bool drained = false;
        intake->stop([&] { drained = true; });
        if (!QTest::qWaitFor([&] { return drained; }, 10000))
            qFatal("Intake did not drain");
        intake.reset();
    }
    ~Providers() {
        if (intake)
            detach();
        auto qt = QThread::currentThread();
        QMetaObject::invokeMethod(
            &worker, [&] { worker.moveToThread(qt); }, Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait();
    }
    IntakeResult drive() {
        return awaitResult<IntakeResult>([&](auto done) { intake->drive(done); });
    }
    bool activate() {
        auto result = drive();
        if (!result.lanes || result.lanes->configuration.execution_principal != "A" ||
            result.lanes->activation.sources.size() != selected ||
            !QTest::qWaitFor([&] { return opens == selected; }, 5000) || !afterActivation)
            return false;
        auto &set = *result.lanes;
        for (const auto &lane : set.configuration.lanes) {
            bool tw = lane.member.scope == twitchScope;
            if ((tw && !set.twitch) || (!tw && !set.astro))
                return false;
            auto s = tw ? set.twitch->active : set.astro->source;
            if (s.scope != (tw ? twitchScope : astroScope) || lane.member.scope != s.scope ||
                !lane.member.primary || lane.planned_generation != s.fence.generation ||
                lane.profile_revision != s.profile || s.profile.isEmpty() ||
                !std::ranges::any_of(set.activation.sources, [&](const auto &row) {
                    return row.scope == s.scope && row.fence == s.fence && row.cut == cut(s) &&
                           !row.frontier;
                }))
                return false;
        }
        return set.configuration.lanes.size() == selected;
    }
    void event(ws::Event input) {
        QMetaObject::invokeMethod(
            &worker,
            [&] {
                if (twitchSink)
                    twitchSink(std::move(input));
            },
            Qt::BlockingQueuedConnection);
    }
    bool welcome() {
        if (!activate())
            return false;
        event(ws::Opened{1});
        event(ws::Text{
            1,
            R"({"metadata":{"message_type":"session_welcome"},"payload":{"session":{"id":"room","keepalive_timeout_seconds":10}}})"});
        return creates == 4;
    }
    bool ack() {
        if (!astroSink || !connection)
            return false;
        nonce.clear();
        astroSink(ws::Opened{connection});
        astroSink(ws::Text{connection, R"({"type":"welcome"})"});
        if (nonce.empty())
            return false;
        astroSink(
            ws::Text{connection, R"({"type":"response","nonce":")" + nonce +
                                     R"(","data":{"topic":"channel.tips","room":"room-1"}})"});
        auto report = intake->status().astro;
        return report && report->connector.connection == ConnectorConnection::connected;
    }
    bool final(std::string frame, std::uint64_t count, Verdict verdict) {
        astroSink(ws::Text{connection, std::move(frame)});
        auto r = drive().astro;
        if (!r || r->completions != count || !r->terminal || r->terminal->verdict != verdict)
            return false;
        auto &o = r->terminal->intake;
        if (!o.completion || !o.result || o.result->contribution)
            return false;
        auto w = std::get_if<SqliteWorkResult>(&*o.completion);
        return w && w->transaction == Tx::committed && w->error == WorkError::none &&
               o.result->hold == (verdict == Verdict::held
                                      ? std::optional(ci::HoldReason::numeric_overflow)
                                      : std::nullopt);
    }
    bool audit(int originals) {
        drive();
        auto entries = c.r.inspect("SELECT provenance FROM subathon_intake_entries");
        if (entries.size() != originals)
            return false;
        for (auto &row : entries) {
            auto captured = ci::owner::decode_capture(row[0].toByteArray());
            if (!captured || !captured->item.position.isEmpty() ||
                !captured->item.disjointness_proof.isEmpty())
                return false;
        }
        return c.r.count("subathon_receipts") == originals &&
               c.r.count("subathon_intake_entries WHERE phase=2 AND receipt_id IS NOT NULL "
                         "AND contribution_id IS NULL") == originals &&
               !c.r.count("subathon_contributions") && !c.r.count("subathon_rule_intake") &&
               !c.r.count("subathon_intake_holds") && !c.r.count("subathon_app_operations") &&
               c.follows(80000);
    }
};

ci::Item cheer() {
    auto frame = notification("channel.cheer", R"("is_anonymous":false,"bits":250)");
    return tw::to_item(
        std::get<es::Event>(es::normalize(frame, {"1001"}, {1000, "connection", "R", "context"})));
}
IntakeResult receive(Providers &p, ci::Selection s, ci::Item item) {
    auto binding = p.intake->status().lanes->twitch.value();
    return awaitResult<IntakeResult>([&](auto done) {
        p.intake->receive(
            s, item, {1000, "connection", binding.configuration, binding.modifier_context}, done);
    });
}

bool capture(bool confirmed, bool setting, bool foreign) {
    const std::string currency = foreign ? "USD" : "EUR";
    auto item = Forward{}.parse(tip("one", confirmed ? "success" : "unknown", currency));
    require(item.evidence ==
                (confirmed ? core::PaymentEvidence::confirmed : core::PaymentEvidence::unknown),
            "reported evidence");
    Providers p;
    if (!p.activate() || !p.ack())
        return false;
    auto ctx = p.intake->status().lanes->astro.value();
    auto &file = p.c.file;
    if (ctx.policy != core::EvidencePolicy::require_evidence_review ||
        ctx.authority != astro::SourceAuthority::authoritative ||
        ctx.evidence_policy_ref == file.configuration_ref ||
        ctx.evidence_policy_ref == file.file_ref ||
        ctx.arrival.configuration_ref != file.configuration_ref || !ctx.settlement ||
        ctx.settlement->policy_ref != file.file_ref ||
        ctx.settlement->policy != core::SettlementPolicy::accept_provider_settlement)
        return false;
    p.c.work([&](auto &s) {
        SqliteRetainedContextStore store(s);
        auto policy = store.find({RetainedKind::configuration, ctx.evidence_policy_ref});
        auto r2 = store.find({RetainedKind::configuration, file.file_ref});
        auto modifiers =
            store.find({RetainedKind::arrival_context, ctx.arrival.modifier_context_ref});
        require(policy && !policy->document.isEmpty() && r2 && r2->document == file.file_document &&
                    modifiers &&
                    modifiers->configuration == ConfigurationReference{file.configuration_ref},
                "retained source, R2 and R-linked modifier context");
    });
    if (!setting)
        ctx.settlement.reset();
    auto value = p.intake->capture(ctx, item);
    auto result = std::get_if<std::optional<ci::CapturedSupport>>(&value);
    if (!result || !*result)
        return false;
    auto &facts = (**result).conditions;
    using Reason = core::UnresolvedSettlementReason;
    core::SettlementAdmission expected{};
    if (setting)
        expected = {core::SettlementPolicy::accept_provider_settlement,
                    file.file_ref,
                    confirmed ? Reason::refund_coverage_unverified : Reason::unclassified,
                    {}};
    return (**result).arrival == ctx.arrival &&
           facts.evidence_admission ==
               core::EvidenceAdmission{
                   core::EvidencePolicy::require_evidence_review, ctx.evidence_policy_ref, {}} &&
           facts.settlement == core::SettlementGate::unresolved &&
           facts.settlement_admission == expected && facts.valuation.monetary &&
           facts.valuation.original_money == core::ReceiptMoney{"4.20", currency} &&
           facts.valuation.missing_rate == foreign &&
           facts.valuation.resolution_ref.has_value() != foreign &&
           (!foreign ||
            ((**result).valuation.state == core::PlanValuationState::missing_historical &&
             !(**result).valuation.historical && !(**result).valuation.exact));
}

bool admittedBoth(Providers &p) {
    if (!p.activate() || !p.ack())
        return false;
    const auto set = *p.intake->status().lanes;
    if (!set.twitch || !set.astro || set.twitch->active.scope != twitchScope ||
        set.astro->source.scope != astroScope ||
        set.twitch->active.profile == set.astro->source.profile)
        return false;
    const auto item = cheer();
    auto proof = p.intake->validate(set.twitch->active, item);
    if (std::get_if<Proof>(&proof) == nullptr || std::get<Proof>(proof) != Proof::proved)
        return false;
    auto out = receive(p, set.twitch->active, item);
    if (!out.intake || !out.intake->result ||
        out.intake->result->status != ci::IntakeStatus::committed)
        return false;
    p.drive();
    return p.c.follows(85000) && p.c.r.count("subathon_contributions") == 1 &&
           p.final(tip(), 1, Verdict::recorded) && p.c.r.count("subathon_receipts") == 2 &&
           p.c.r.count("subathon_contributions") == 1 && p.c.follows(85000);
}
} // namespace

class IntakeTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void C02a_exact_cohort() {
        row([] {
            Providers p(true, true, {}, true);
            auto pending = p.drive();
            QVERIFY(pending.state == IntakeState::waiting && !p.opens &&
                    !p.c.r.count("subathon_intake_sources"));
            p.broadcaster = "1001";
            QVERIFY(admittedBoth(p));
            auto set = *p.intake->status().lanes;
            IntakeAuthority auth(p.c.r.db, p.policy, p.c.file, set);
            auto allowed = [&](ci::Action action, ci::Scope scope) {
                auto value = auth.current(action, scope);
                auto decision = std::get_if<ci::Authorization>(&value);
                return decision && *decision == ci::Authorization::allowed;
            };
            QVERIFY(allowed(ci::Action::live, twitchScope) &&
                    allowed(ci::Action::resume, astroScope));
            auto other = astroScope;
            other.installation = "other";
            QVERIFY(!allowed(ci::Action::live, other));
            other = astroScope;
            other.account = "room-2";
            QVERIFY(!allowed(ci::Action::resume, other));
            QVERIFY(!allowed(ci::Action::gap, twitchScope) &&
                    !allowed(ci::Action::import, astroScope));
            p.c.work([](auto &s) {
                (void)s.execute({"UPDATE subathon_accounts SET application_access_enabled=0 "
                                 "WHERE account_ref=X'41'",
                                 {}});
            });
            QVERIFY(!allowed(ci::Action::live, twitchScope) &&
                    !allowed(ci::Action::resume, astroScope));
        });
    }
    void C02b_changed_broadcaster() {
        row([] {
            Providers p(true, true);
            QVERIFY(p.activate() && p.intake->status().lanes->twitch);
            auto old = p.intake->status().lanes->twitch->active;
            p.broadcaster = "1002";
            auto result = p.drive();
            QVERIFY(result.state == IntakeState::refused &&
                    result.reason == IntakeReason::source_changed);
            QVERIFY(receive(p, old, cheer()).state == IntakeState::refused);
            QVERIFY(!p.c.r.count("subathon_receipts") && p.c.follows(80000));
        });
    }
    void C02c_substituted_proof() {
        row([] {
            Providers p(true, true);
            QVERIFY(p.activate() && p.intake->status().lanes->astro);
            auto lanes = *p.intake->status().lanes;
            auto item = cheer();
            auto unproved = [&](const ci::Selection &s) {
                auto value = p.intake->validate(s, item);
                auto proof = std::get_if<Proof>(&value);
                return proof && *proof == Proof::unproved;
            };
            QVERIFY(unproved(lanes.astro->source));
            auto wrong = lanes.twitch->active;
            wrong.profile = lanes.astro->source.profile;
            QVERIFY(unproved(wrong));
            item.disjointness_proof = "twitch.eventsub:channel.subscribe.v1";
            QVERIFY(unproved(lanes.twitch->active));
            receive(p, lanes.twitch->active, item);
            p.drive();
            QVERIFY(!p.c.r.count("subathon_contributions") && p.c.follows(80000));
        });
    }
    void C02d_old_selection() {
        row([] {
            Providers p(true, false);
            QVERIFY(p.activate() && p.intake->status().lanes->twitch);
            auto old = p.intake->status().lanes->twitch->active;
            old.fence.generation =
                p.intake->status().lanes->configuration.lanes.front().enrollment_generation;
            --old.fence.revision;
            auto out = receive(p, old, cheer());
            QVERIFY(out.intake && out.intake->result &&
                    out.intake->result->status == ci::IntakeStatus::stale);
            QVERIFY(!p.c.r.count("subathon_receipts") && p.c.follows(80000));
        });
    }
    void C04a_unknown_tier() {
        row([] {
            Providers p(
                true, false,
                R"({"kind":"subscription","condition":[{"text":{"field":"subscription_tier","op":"equal","value":"1000"}}]})");
            QVERIFY(p.welcome());
            p.event(ws::Text{
                1, notification("channel.subscribe", R"("tier":"other","is_gift":false)")});
            p.drive();
            QVERIFY(p.c.r.count("subathon_receipts") == 1 && !p.c.r.count("subathon_app_effects") &&
                    p.c.follows(80000));
            auto rows = p.c.r.inspect("SELECT input,provenance FROM subathon_intake_entries");
            QCOMPARE(rows.size(), 1);
            auto input = es::rule_input(rows.front()[0].toByteArray().toStdString());
            auto facts = std::get_if<es::RuleInput>(&input);
            QVERIFY(facts && std::ranges::none_of(facts->facts, [](const auto &fact) {
                        auto text = std::get_if<core::RuleText>(&fact);
                        return text && text->field == core::RuleTextField::subscription_tier;
                    }));
            auto kept = ci::owner::decode_capture(rows.front()[1].toByteArray());
            QVERIFY(kept && kept->item.evidence == core::PaymentEvidence::not_applicable &&
                    !kept->support.conditions.valuation.monetary &&
                    kept->support.valuation.state == core::PlanValuationState::not_applicable);
            p.c.work([](auto &s) {
                auto receipt = read_receipt(s, {1});
                require(receipt && !receipt->original_facts.money, "no guessed cash");
            });
        });
    }
    void C04b_bundle_and_recipient() {
        row([] {
            Providers p(
                true, false,
                R"({"kind":"gift_bundle","condition":[{"count":{"field":"gift_count","op":"equal","value":3}}]})");
            QVERIFY(p.welcome());
            p.event(ws::Text{1, notification("channel.subscription.gift",
                                             R"("tier":"1000","total":3,"is_anonymous":false)")});
            p.drive();
            QVERIFY(p.c.follows(85000) && p.c.r.count("subathon_app_effects") == 1);
            p.event(ws::Text{
                1, notification("channel.subscribe", R"("tier":"1000","is_gift":true)", "m2")});
            p.drive();
            QVERIFY(p.c.r.count("subathon_receipts") == 2 &&
                    p.c.r.count("subathon_contributions") == 1 &&
                    p.c.r.count("subathon_app_effects") == 1 && p.c.follows(85000));
        });
    }
    void C05a_replay() {
        row([] {
            Providers p;
            QVERIFY(p.activate() && p.ack() && p.final(tip(), 1, Verdict::recorded));
            QVERIFY(p.final(tip(), 2, Verdict::retry) && p.audit(1));
        });
    }
    void C05b_shared_transaction() {
        row([] {
            Providers p;
            QVERIFY(p.activate() && p.ack() && p.final(tip(), 1, Verdict::recorded) &&
                    p.final(tip("two"), 2, Verdict::recorded));
            QVERIFY(p.audit(2));
            p.c.work([](auto &s) {
                auto a = read_receipt(s, {1}), b = read_receipt(s, {2});
                require(
                    a && b && a->identity.opaque_id == "one" && b->identity.opaque_id == "two" &&
                        a->original_facts.payment_reference ==
                            core::ReceiptLinkReference{"streamelements.transaction", "shared"} &&
                        a->original_facts.payment_reference ==
                            b->original_facts.payment_reference &&
                        !a->original_facts.activity_reference &&
                        !b->original_facts.activity_reference,
                    "distinct tips without activity identity");
            });
        });
    }
    void C06a_confirmed() {
        row([] { QVERIFY(capture(true, true, false)); });
    }
    void C06b_unknown() {
        row([] { QVERIFY(capture(false, true, false)); });
    }
    void C06c_absent_setting() {
        row([] { QVERIFY(capture(true, false, false)); });
    }
    void C06d_foreign() {
        row([] { QVERIFY(capture(true, true, true)); });
    }
    void C07a_provisional() {
        row([] {
            Providers p;
            QVERIFY(p.activate() && p.ack());
            // No Qt turn between submission and the provisional observation.
            p.astroSink(ws::Text{p.connection, tip()});
            auto before = p.intake->status().astro;
            QVERIFY(before && before->admission == se::DeliveryAdmission{StorageError::none} &&
                    !before->terminal && !before->completions);
            auto after = p.drive().astro;
            QVERIFY(after && after->terminal && after->terminal->verdict == Verdict::recorded &&
                    after->terminal->intake.completion && after->completions == 1);
            auto &work = std::get<SqliteWorkResult>(*after->terminal->intake.completion);
            QVERIFY(work.transaction == Tx::committed && work.error == WorkError::none &&
                    p.audit(1));
            QCOMPARE(p.intake->status().astro->completions, 1u);
        });
    }
    void C07b_retired() {
        row([] {
            Providers p;
            QVERIFY(p.activate() && p.ack() && p.connection == 1);
            p.astroSink(ws::Closed{1, {1001, {}, {}}});
            p.now = 1000;
            QVERIFY(p.retry);
            std::exchange(p.retry, {})();
            QVERIFY(p.connection == 2 && p.ack());
            auto before = p.intake->status().astro.value();
            p.astroSink(ws::Text{1, tip()});
            auto r = p.drive().astro.value();
            QVERIFY(r.retired == before.retired + 1 && r.item_gaps == before.item_gaps + 1 &&
                    !r.completions && r.gaps == before.gaps && p.audit(0));
        });
    }
    void C07c_gap_history() {
        row([] {
            Providers p;
            QVERIFY(p.activate() && p.ack());
            for (int i = 1; i <= 257; ++i) {
                p.astroSink(ws::Closed{p.connection, {1001, {}, {}}});
                p.now += 1000;
                QVERIFY(p.retry);
                std::exchange(p.retry, {})();
                QVERIFY(p.ack());
            }
            auto r = p.intake->status().astro.value();
            QVERIFY(r.gaps.size() == 256 && r.dropped == 1 && !r.gaps.back().open &&
                    r.connector.gap == ConnectorGap::unrecoverable && !r.completions && p.audit(0));
        });
    }
    void C07d_overflow() {
        row([] {
            Providers p;
            auto huge = tip("large", "success", "EUR", "1" + std::string(599, '0'));
            QVERIFY(p.activate() && p.ack() && p.final(huge, 1, Verdict::held));
            auto report = p.intake->status().astro.value();
            QVERIFY(!report.item_gaps && report.gaps.empty() &&
                    p.c.r.count("subathon_intake_holds WHERE reason=1 AND amount_length=600") ==
                        1 &&
                    !p.c.r.count("subathon_contributions") && !p.c.r.count("subathon_receipts") &&
                    p.c.follows(80000));
        });
    }
};
#ifdef WRITER_PROFILE_889
namespace {
// #889 QP is code-derived, not measured. Exercise the real handoff on an independently
// pinned writer, including a second launch on the same started store.
constexpr StorageLimits opening{136, 4096, 65536, 33554432, 8192, 33554432};

void launchAt(Credit &c, StorageLimits writer) {
    c.rules.reset();
    c.r.stop();
    require(c.r.launch(writer).status == Status::ready, "profile writer ready");
}
void qualified(Providers &p) {
    p.policy.limits = production_chain_limits(*p.c.r.writer);
    p.attach();
}
} // namespace

class ProfileIntakeTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void I2_lanes_data() {
        QTest::addColumn<bool>("tw");
        QTest::addColumn<bool>("seLane");
        QTest::newRow("twitch") << true << false;
        QTest::newRow("astro") << false << true;
        QTest::newRow("both") << true << true;
    }
    void I2_lanes() {
        QFETCH(bool, tw);
        QFETCH(bool, seLane);
        row([&] {
            Providers p(tw, seLane, Providers::BeforeStart{});
            launchAt(p.c, opening);
            if (tw)
                p.broadcaster.reset();
            qualified(p);
            auto before = p.drive();
            QVERIFY(before.state == IntakeState::waiting && !p.opens && !p.creates &&
                    !p.c.r.count("subathon_intake_sources"));
            p.c.begin();
            if (tw) {
                auto waiting = p.drive();
                QVERIFY(waiting.state == IntakeState::waiting &&
                        waiting.reason == IntakeReason::missing_identity && !p.opens &&
                        !p.c.r.count("subathon_intake_sources"));
                p.broadcaster = "1001";
            }
            QVERIFY(p.activate());
            if (seLane)
                QVERIFY(p.ack() && p.final(tip(), 1, Verdict::recorded) && p.audit(1));
            if (!tw)
                return;
            const auto source = p.intake->status().lanes->twitch->active;
            auto first = receive(p, source, cheer());
            QVERIFY(first.intake && first.intake->result &&
                    first.intake->result->status == ci::IntakeStatus::committed);
            p.drive();
            auto once = [&] {
                return p.c.follows(85000) && p.c.r.count("subathon_receipts") == 1 + int(seLane) &&
                       p.c.r.count("subathon_contributions") == 1 &&
                       p.c.r.count("subathon_app_effects") == 1;
            };
            QVERIFY(once());
            const auto effect = p.c.r.inspect("SELECT * FROM subathon_app_effects");
            auto replay = receive(p, source, cheer());
            QVERIFY(replay.intake && replay.intake->result &&
                    replay.intake->result->status == ci::IntakeStatus::exact_replay);
            p.drive();
            QVERIFY(once() && p.c.r.inspect("SELECT * FROM subathon_app_effects") == effect);
            p.detach();
            launchAt(p.c, opening);
            p.opens = 0;
            qualified(p);
            QVERIFY(p.activate() && once() &&
                    p.c.r.inspect("SELECT * FROM subathon_app_effects") == effect);
        });
    }

    void I2_authority_data() {
        QTest::addColumn<bool>("changed");
        QTest::newRow("changed-cohort") << true;
        QTest::newRow("disabled-owner") << false;
    }
    void I2_authority() {
        QFETCH(bool, changed);
        row([&] {
            Providers p(true, true, Providers::BeforeStart{});
            launchAt(p.c, opening);
            p.c.begin();
            qualified(p);
            QVERIFY(p.activate());
            if (changed)
                p.broadcaster = "1002";
            else
                p.c.work([](auto &s) {
                    (void)s.execute({"UPDATE subathon_accounts SET application_access_enabled=0 "
                                     "WHERE account_ref=X'41'", {}});
                });
            auto result = p.drive();
            QCOMPARE(result.state, IntakeState::refused);
            QCOMPARE(result.reason, changed ? IntakeReason::source_changed : IntakeReason::authority);
            QVERIFY(!p.c.r.count("subathon_receipts") && p.c.follows(80000));
        });
    }

    void I3_restart_data() {
        QTest::addColumn<bool>("held");
        QTest::addColumn<bool>("undersized");
        QTest::newRow("receipt") << false << false;
        QTest::newRow("hold") << true << false;
        QTest::newRow("short-before-rules") << false << true;
    }
    void I3_restart() {
        QFETCH(bool, held);
        QFETCH(bool, undersized);
        row([&] {
            std::optional<bool> settledAtConnect;
            Providers p(true, false, Providers::BeforeStart{});
            p.c.begin();
            {
                Cheer lane(p.c);
                p.policy.enrollment = IntakePolicy::Enrollment{
                    lane.cfg, lane.reg.registry_revision, "activation"};
                if (held)
                    missingAuthor(lane);
                else
                    QCOMPARE(lane.receive(), ci::IntakeStatus::committed);
            }
            auto phase = [&] { return p.c.r.inspect("SELECT phase FROM subathon_rule_intake"); };
            const SqlRows pending{{held ? 2 : 0}};
            QCOMPARE(phase(), pending);
            auto writer = opening;
            if (undersized)
                --writer.statements_per_batch;
            launchAt(p.c, writer);
            QVERIFY(p.c.r.program->providers().is_open() && p.c.follows(80000));
            const auto before = p.c.r.image();
            // This handoff runs on Qt before creating the Twitch driver. Observe only
            // committed state through a separate reader, before the first connection.
            p.policy.on_authorization_thread = [&](auto start) {
                if (!settledAtConnect)
                    settledAtConnect = phase() == SqlRows{{held ? 2 : 4}} &&
                                       p.c.r.count("subathon_app_effects") == (held ? 0 : 1);
                p.authorize(std::move(start));
            };
            if (undersized)
                p.attach(); // Supply the chain directly to exercise Intake's own guard.
            else
                qualified(p);
            auto result = p.drive();
            if (undersized) {
                QVERIFY(result.state == IntakeState::refused && result.reason == IntakeReason::limits &&
                        !result.lanes && !result.review && !settledAtConnect && !p.opens &&
                        p.c.r.image() == before);
                return;
            }
            QCOMPARE(result.state, held ? IntakeState::held : IntakeState::committed);
            QVERIFY(settledAtConnect.value_or(false) &&
                    QTest::qWaitFor([&] { return p.opens == 1; }, 5000));
            for (int pass = 0; pass < 2; ++pass) {
                QVERIFY(result.review && result.review->held);
                const auto &holds = *result.review->held;
                if (held) {
                    QVERIFY(holds.size() == 1 && holds.front().receipt == core::ReceiptId{1} &&
                            holds.front().reason == rs::HoldReason::no_root_capture &&
                            phase() == pending && p.c.follows(80000) &&
                            !p.c.r.count("subathon_app_operations"));
                } else {
                    QVERIFY(holds.empty() && phase() == SqlRows{{4}} && p.c.follows(85000) &&
                            p.c.r.count("subathon_receipts") == 1 &&
                            p.c.r.count("subathon_contributions") == 1 &&
                            p.c.r.count("subathon_app_effects") == 1);
                }
                if (!pass)
                    result = p.drive();
            }
        });
    }
};
QTEST_GUILESS_MAIN(ProfileIntakeTests)
#else
QTEST_GUILESS_MAIN(IntakeTests)
#endif
#include "intake_tests.moc"
