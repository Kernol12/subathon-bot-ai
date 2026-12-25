// SPDX-License-Identifier: GPL-3.0-or-later
#include "providers.hpp"
#include "sqlite_receipt_read.hpp"
#ifdef WRITER_PROFILE_889
#include "program/writer_profile.hpp"
#endif

using namespace api009a4;
namespace {
using Proof = ci::DisjointnessVerdict;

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

// #1690: the first Cheer is credited, so the clock reads its head again at its next step. Then one
// support event waits in the Qt event loop, as a delivery of either provider does.
struct Waiting {
    using Originals = std::vector<std::pair<std::string, std::int64_t>>;
    QObject here;
    Providers p{true, true};
    explicit Waiting(std::function<void()> turn = {}) {
        if (turn) { // called on the Qt thread whenever a lane asks for its permission
            p.policy.broadcaster = [this, turn] {
                turn();
                return p.broadcaster;
            };
            p.detach();
            p.attach();
        }
        require(p.welcome() && p.ack(), "both lanes connected");
        cheer("m1");
        p.now = 500;
    }
    void credited() {
        p.drive();
        require(p.c.follows(85000) && p.c.r.wake, "the first Cheer is credited");
    }
    void cheer(std::string id) {
        p.event(ws::Text{
            1, notification("channel.cheer", R"("is_anonymous":false,"bits":250)", std::move(id))});
    }
    void post(bool twitch) {
        if (twitch)
            return cheer("m2");
        QMetaObject::invokeMethod(
            &here, [this] { p.astroSink(ws::Text{p.connection, tip()}); }, Qt::QueuedConnection);
    }
    bool wake() {
        auto armed = std::exchange(p.c.r.wake, {});
        if (armed)
            armed();
        return bool(armed);
    }
    // Each expected receipt in its order, as (id of the source, first arrival), with one entry.
    void kept(const Originals &expected) {
        p.drive();
        Originals found;
        p.c.work([&](auto &s) {
            for (std::uint64_t id = 1; auto r = read_receipt(s, {id}); ++id)
                found.emplace_back(r->identity.opaque_id,
                                   r->original_arrival.server_timestamp_utc_ms);
        });
        require(found == expected, "every event is kept once, as it arrived");
        require(p.c.r.count("subathon_intake_entries") == std::ssize(expected), "one entry each");
    }
    void once(bool twitch, std::int64_t main) {
        kept({{"m1", 1000}, {twitch ? "m2" : "one", 1500}});
        require(p.c.follows(main), "the timer after the event");
        if (twitch)
            return;
        auto lane = p.intake->status().astro.value();
        require(lane.completions == 1 && lane.terminal &&
                    lane.terminal->verdict == Verdict::recorded &&
                    p.c.r.count("subathon_contributions") == 1,
                "the tip is recorded only");
    }
    std::optional<core::TimerClockStep> heartbeat() {
        auto slot = awaitResult<sd::LiveReadOutcome>([&](auto done) {
            require(sd::LiveClockStore::read(*p.c.r.writer, done) == StorageError::none, "slot");
        });
        return slot.cut.value().heartbeat;
    }
};
// #1692: the first Cheer (85,000 at 0) is credited and the clock has adopted its head. The wake at
// 1,000 finds the writer's queue full, so the clock's read is refused and tried again.
struct Retrying : Waiting {
    Retrying() {
        credited();
        auto &program = *p.c.r.program;
        require(std::holds_alternative<sd::LiveCut>(program.project(p.c.head())), "head adopted");
        refuse(1000);
    }
    void at(std::int64_t ms) {
        p.now = ms;
        p.c.r.now = {ms, 1000 + ms};
    }
    void refuse(std::int64_t ms) {
        at(ms);
        auto &r = p.c.r;
        int admitted = 0, done = 0;
        auto last = StorageError::none;
        while ((last = r.writer->enqueue_work([](SqliteWorkContext) -> QVariant { return {}; },
                                              [&](SqliteWorkResult) { ++done; })) ==
               StorageError::none)
            ++admitted;
        const bool woken = wake(), available = !r.program->unavailable(), armed = bool(r.wake);
        require(QTest::qWaitFor([&] { return done == admitted; }, 10000), "the queue drains");
        require(last == StorageError::queue_full && woken, "the wake meets a full queue");
        require(available, "the clock runs on");
        require(armed, "the clock tries again");
    }
    bool fire(std::int64_t ms) {
        p.now = ms;
        return p.c.r.fire({ms, 1000 + ms});
    }
    // The successful read writes nothing; the due wake after it stores `main`.
    void recovers(std::int64_t ms, std::int64_t elapsed, std::int64_t main) {
        require(fire(ms) && !heartbeat() && !p.c.r.program->unavailable(), "the read only");
        require(fire(ms), "the due wake");
        auto beat = heartbeat();
        require(beat && beat->elapsed_ms == elapsed, "one checkpoint at its actual time");
        require(p.c.r.inspect("SELECT main_ms FROM subathon_clock_checkpoint") ==
                    SqlRows{{qlonglong(main)}},
                "the time that is left");
    }
    // `credits` Cheers of 5,000 each, and nothing twice.
    void credited(const Originals &receipts, int credits, std::int64_t head) {
        kept(receipts);
        require(p.c.r.count("subathon_contributions") == credits &&
                    p.c.r.count("subathon_app_effects") == credits &&
                    p.c.head().timer.main_remaining_ms == head,
                "every Cheer is credited once");
    }
    using Waiting::credited;
};
void lanes() {
    QTest::addColumn<bool>("twitch");
    QTest::newRow("twitch") << true;
    QTest::newRow("astro") << false;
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
    // #1690: an event that waits while the clock reads its head again is handled once.
    void waitingAtWake_data() { lanes(); }
    void waitingAtWake() {
        QFETCH(bool, twitch);
        row([&] {
            Waiting w;
            w.credited();
            w.post(twitch);
            QVERIFY(w.p.c.r.fire({0, 1000}));
            w.once(twitch, twitch ? 90000 : 85000);
            w.p.detach();
        });
    }
    void twoWaitingAtWake() {
        row([] {
            Waiting w;
            w.credited();
            w.cheer("m2");
            w.p.now = 600;
            w.cheer("m3");
            QVERIFY(w.p.c.r.fire({0, 1000}));
            w.kept({{"m1", 1000}, {"m2", 1500}, {"m3", 1600}});
            QVERIFY(w.p.c.follows(95000));
            w.p.detach();
        });
    }
    void waitingAtPause_data() { lanes(); }
    void waitingAtPause() {
        QFETCH(bool, twitch);
        row([&] {
            bool woken = false;
            Waiting w;
            w.credited();
            w.post(twitch);
            // The old wake comes while the read of the pause still waits.
            QMetaObject::invokeMethod(&w.here, [&] { woken = w.wake(); }, Qt::QueuedConnection);
            w.p.c.manual(true);
            w.once(twitch, 85000);
            if (twitch)
                QVERIFY(w.p.c.r.count("subathon_rule_intake WHERE phase=3 AND receipt_id="
                                      "X'0000000000000002'") == 1);
            QVERIFY(woken);
            // The clock runs again after the pause and writes its next checkpoint.
            w.p.c.manual(false);
            QVERIFY(w.p.c.r.fire({2000, 3000}));
            auto beat = w.heartbeat();
            QVERIFY(beat && beat->elapsed_ms == 2000);
            w.p.detach();
        });
    }
    // While the read of a pause waits, the writer's queue fills up and the clock is asked again.
    void fullQueueAtPause_data() {
        QTest::addColumn<bool>("on");     // the timer runs, so a request for "off" writes nothing
        QTest::addColumn<bool>("second"); // a second request, otherwise the old wake
        QTest::newRow("wake") << true << false;
        QTest::newRow("wake-nothing-to-write") << false << false;
        QTest::newRow("second-pause") << true << true;
    }
    void fullQueueAtPause() {
        QFETCH(bool, on);
        QFETCH(bool, second);
        row([&] {
            Waiting w;
            w.credited();
            auto &r = w.p.c.r;
            auto admitted = StorageError::none;
            std::string answer;
            bool woken = false;
            auto again = [&] {
                while (admitted == StorageError::none)
                    admitted = r.writer->enqueue_work(
                        [](SqliteWorkContext) -> QVariant { return {}; }, [](SqliteWorkResult) {});
                if (second)
                    answer = r.call(Route::manual_pause, api009a3::pause(true, "04"));
                else
                    woken = w.wake();
            };
            QMetaObject::invokeMethod(&w.here, again, Qt::QueuedConnection);
            const auto first = r.call(Route::manual_pause, api009a3::pause(on));
            QCOMPARE(first, disposition(on ? "applied" : "unchanged"));
            QVERIFY(!r.program->unavailable());
            QVERIFY(admitted == StorageError::queue_full && woken != second);
            QCOMPARE(answer, second ? unavailable : std::string());
            if (on) {
                r.now = {1000, 2000};
                w.p.c.manual(false);
            }
            // 85,000 less the time since the first credit without the pause; the Cheer adds 5,000.
            r.now = {3000, 4000};
            w.post(true);
            w.once(true, on ? 88000 : 87000);
            // One wake reads the head again, the next one writes the checkpoint.
            QVERIFY(r.fire({5000, 6000}) && r.fire({5000, 6000}));
            auto beat = w.heartbeat();
            QVERIFY(beat && beat->elapsed_ms == 2000);
            w.p.detach();
        });
    }
    // The clock's checkpoint still carries the head before the credit, so it is refused.
    void waitingAtStaleCheckpoint_data() { lanes(); }
    void waitingAtStaleCheckpoint() {
        QFETCH(bool, twitch);
        row([&] {
            Waiting *rig = nullptr;
            bool met = false;
            Waiting w([&] {
                if (met || !rig || !rig->p.c.r.count("subathon_app_effects"))
                    return;
                rig->p.c.r.now = {6000, 7000};
                met = rig->wake();
                rig->post(twitch);
            });
            rig = &w;
            w.p.drive();
            QVERIFY(met);
            // 85,000 less the 6,000 since the first credit; the second Cheer adds 5,000.
            w.once(twitch, twitch ? 84000 : 85000);
            // Nothing was written by the checkpoint, and the clock is armed again.
            QVERIFY(!w.heartbeat() && w.p.c.r.wake);
            auto last = sd::clock_head::decode_sas1(w.p.c.head().envelope.document).value();
            QCOMPARE(last.clock.segments.size(), 1u);
            QCOMPARE(last.clock.segments.front().elapsed_ms, twitch ? 6000 : 0);
            w.p.detach();
        });
    }
    // The wake comes after 1, 2, ... works of the writer, until the Cheer is stored before it.
    void acceptedBeforeWake() {
        row([] {
            bool stored = false;
            for (int turns = 1; !stored && turns <= 20; ++turns) {
                Waiting w;
                w.credited();
                w.cheer("m2");
                int left = turns;
                std::function<void()> next = [&] {
                    require(w.p.c.r.writer->enqueue_work(
                                [](SqliteWorkContext) -> QVariant { return {}; },
                                [&](SqliteWorkResult) {
                                    if (--left)
                                        return next();
                                    stored = w.p.c.r.count("subathon_receipts") == 2;
                                    w.wake();
                                }) == StorageError::none,
                            "writer turn");
                };
                next();
                QVERIFY(QTest::qWaitFor([&] { return !left; }, 5000));
                w.once(true, 90000);
                w.p.detach();
            }
            QVERIFY(stored);
        });
    }
    void latchedClockRefuses() {
        row([] {
            Waiting w;
            w.credited();
            w.p.c.r.qualified = false;
            QVERIFY(w.p.c.r.fire({0, 1000}));
            QVERIFY(w.p.c.r.program->unavailable() == sd::LiveUnavailable::unqualified);
            // The refusal of the one Cheer, before a drive reports the latch itself.
            auto refused = [&] {
                auto now = w.p.intake->status();
                return now.state == IntakeState::refused && now.reason == IntakeReason::authority;
            };
            QVERIFY(!refused());
            w.post(true);
            QVERIFY(QTest::qWaitFor(refused, 5000));
            w.post(false);
            w.kept({{"m1", 1000}});
            auto result = w.p.intake->status();
            QVERIFY(result.state == IntakeState::refused &&
                    result.reason == IntakeReason::authority && result.astro &&
                    result.astro->admission == se::DeliveryAdmission{StorageError::invalid_work} &&
                    !result.astro->completions);
            w.p.detach();
        });
    }
    // #1692: while the clock tries its read again, it serves as it did during the read.
    void retryingReplies() { // I1
        row([] {
            Retrying w;
            auto &r = w.p.c.r;
            QCOMPARE(r.call(Route::state),
                     api009a3::state("active", "main", 85000, 120000, "[]", 1000));
            const auto before = r.image();
            QCOMPARE(r.call(Route::manual_pause, api009a3::pause(true, "04")), unavailable);
            QCOMPARE(r.call(Route::manual_pause, api009a3::pause(false, "05")), unavailable);
            QVERIFY(r.image() == before);
            w.recovers(2000, 2000, 83000);
            QCOMPARE(r.call(Route::state),
                     api009a3::state("active", "main", 83000, 120000, "[]", 3000));
            w.p.detach();
        });
    }
    void retryingCheer() { // I2: 85,000 - 1,500 + 5,000, then - 750 + 5,000
        row([] {
            Retrying w;
            w.at(1500);
            w.cheer("m2");
            w.credited({{"m1", 1000}, {"m2", 2500}}, 2, 88500);
            QVERIFY(w.fire(2000));
            QVERIFY(!w.p.c.r.program->unavailable() && w.p.c.r.wake && !w.heartbeat());
            w.credited({{"m1", 1000}, {"m2", 2500}}, 2, 88500);
            w.at(2250);
            w.cheer("m3");
            w.credited({{"m1", 1000}, {"m2", 2500}, {"m3", 3250}}, 3, 92750);
            w.p.detach();
        });
    }
    void retryingTip() { // I3
        row([] {
            Retrying w;
            w.at(1500);
            w.post(false);
            auto recorded = [&] {
                w.credited({{"m1", 1000}, {"one", 2500}}, 1, 85000);
                auto lane = w.p.intake->status().astro.value();
                QVERIFY(lane.completions == 1 && lane.terminal &&
                        lane.terminal->verdict == Verdict::recorded);
            };
            recorded();
            w.recovers(2000, 2000, 83000);
            recorded();
            w.p.detach();
        });
    }
    void retryingCheerThenDue() { // I5: the read fails again, then 88,500 - 1,500
        row([] {
            Retrying w;
            w.at(1500);
            w.cheer("m2");
            w.credited({{"m1", 1000}, {"m2", 2500}}, 2, 88500);
            w.refuse(2000);
            w.recovers(3000, 1500, 87000);
            w.credited({{"m1", 1000}, {"m2", 2500}}, 2, 88500);
            w.p.detach();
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

    // #1678: the owner edits the file between the provisioning and the first Start.
    void I3_edited_file() {
        row([] {
            Providers p(true, false, Providers::BeforeStart{});
            p.c.r.bytes = edit(p.c.r.bytes, "80000", "90000");
            launchAt(p.c, opening);
            p.c.begin();
            qualified(p);
            const auto active = p.drive();
            const auto name = [](const IntakeResult &r) {
                return QString(r.state == IntakeState::refused     ? "refused"
                               : r.state == IntakeState::committed ? "committed"
                                                                   : "another state") +
                       (r.reason == IntakeReason::authority ? " authority"
                        : r.reason == IntakeReason::none    ? " none"
                                                            : " another reason");
            };
            QCOMPARE(name(active), QString("committed none"));
            QVERIFY(p.activate());
            auto credit = receive(p, p.intake->status().lanes->twitch->active, cheer());
            QVERIFY(credit.intake && credit.intake->result &&
                    credit.intake->result->status == ci::IntakeStatus::committed);
            p.drive();
            QCOMPARE(p.c.head().timer.main_remaining_ms, 95000);
            QCOMPARE(p.c.r.count("subathon_app_effects"), qint64(1));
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
