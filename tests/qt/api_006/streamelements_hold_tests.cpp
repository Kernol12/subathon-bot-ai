// SPDX-License-Identifier: GPL-3.0-or-later
// #1392, decisions 1392.1 and 1392.2. A and B exercise routing, C capture, F failure and
// projection.
#include "streamelements_hold_fixture.hpp"
#include <thread>

using namespace hold_fixture;

class StreamElementsHoldTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
#ifndef SUBATHON_OLD_STORE_CASES // The old-store program has only B9.
    void A1_audit_capture() {
        check([] {
            Holds f(M::review, false);
            AstroStore s(f);
            auto r = s.send();
            QVERIFY(r.admission == se::DeliveryAdmission{StorageError::none});
            QVERIFY(audit(f, r, {}, s.ctx));
            QVERIFY((f.counts() == Counts{0, 0, 1, 1, 1}));
            QVERIFY(s.journal.gaps.empty());
            QCOMPARE(s.sampled.size(), 1u);
            const auto &i = s.sampled.front();
            const core::ReceiptFacts expected{
                "streamelements.tip.completed",
                1,
                1767323045123LL,
                {},
                "Synthetic Donor",
                core::ReceiptMoney{"4.20", "USD"},
                core::ReceiptLinkReference{"streamelements.transaction", "transaction-1"},
                {}};
            QVERIFY(i.key == "streamelements.tip:tip-1" && i.role == "support" &&
                    i.identifier_namespace == "streamelements.tip" &&
                    i.identifier == QByteArray("tip-1") && i.facts == expected &&
                    i.position.isEmpty() && i.membership_proof.isEmpty() &&
                    i.disjointness_proof.isEmpty() && !i.activity &&
                    i.source_time == intake::SourceTimeQuality::reliable &&
                    i.evidence == core::PaymentEvidence::confirmed &&
                    i.kind == ContributionObservationKind::support &&
                    i.award_class == "individual" && !i.aggregate_metric &&
                    i.normalized == "streamelements.astro.tip.v1");
        });
    }

    void A2_shared_fields() {
        check([] {
            for (int shared = 0; shared < 4; ++shared) {
                Holds f(M::review, false);
                AstroStore s(f);
                QVERIFY(audit(f, s.send(), {}, s.ctx));
                Tip b{"tip-2", "transaction-9", "7.50",
                      "EUR",   "Second Donor",  "2026-01-02T03:04:06.123Z"};
                b.delivery = "delivery-2";
                b.provider = "synthetic-other";
                if (shared == 0)
                    b.transaction = "transaction-1";
                if (shared == 1)
                    b.name = Tip{}.name;
                if (shared == 2) {
                    b.amount = "4.20";
                    b.currency = "USD";
                }
                if (shared == 3)
                    b.created = Tip{}.created;
                s.ctx.arrival = late;
                QVERIFY(audit(f, s.send(b), b, s.ctx));
                QVERIFY((f.counts() == Counts{0, 0, 2, 2, 2}));
            }
        });
    }

    void A3_immutable_replay() {
        check([] {
            Holds f(M::review, false);
            AstroStore s(f);
            auto first = s.send();
            QVERIFY(audit(f, first, {}, s.ctx));
            const auto saved = snapshot(f);
            s.ctx.arrival = late;
            Tip meta;
            meta.delivery = "delivery-2";
            meta.moderation = "rejected";
            meta.provider = "synthetic-other";
            auto replay = s.send(meta);
            QVERIFY(replay.matches(S::exact_replay, A::retry));
            QVERIFY(replay.result().attempt == first.result().attempt);
            QVERIFY(snapshot(f) == saved);
            for (int field = 0; field < 3; ++field) {
                Tip changed;
                if (field == 0)
                    changed.amount = "4.2";
                if (field == 1)
                    changed.transaction = "transaction-9";
                if (field == 2)
                    changed.status = "unknown";
                auto conflict = s.send(changed);
                QVERIFY(conflict.matches(S::conflict, A::conflict));
                QVERIFY(!conflict.result().attempt && snapshot(f) == saved);
            }
            QCOMPARE(s.sampled.size(), 1u);
        });
    }

    void A4_audit_beside_overflow() {
        check([] {
            for (bool reverse : {false, true}) {
                Holds f(M::review, false);
                AstroStore s(f);
                Tip b{"tip-2", "transaction-9"};
                if (reverse)
                    QVERIFY(audit(f, s.send(b), b, s.ctx));
                auto g = s.send(giant);
                QVERIFY(held(g));
                if (!reverse)
                    QVERIFY(audit(f, s.send(b), b, s.ctx));
                QVERIFY(held_rows(f, giant.expected()));
                QVERIFY((f.counts() == Counts{1, 1, 1, 1, 1}));
            }
        });
    }

    void A5_excluded_deliveries() {
        check([] {
            Holds f(M::review, false);
            AstroStore s(f);
            const auto before = snapshot(f);
            using G = astro::Gap;
            auto excluded = [&](Tip tip, A status, std::vector<G> gaps = {},
                                unsigned generation = 1) {
                s.journal.gaps.clear();
                auto r = s.send(tip, generation);
                return r.refused(status) && s.journal.gaps == gaps && !s.consultations &&
                       s.sampled.empty() && snapshot(f) == before;
            };
            QVERIFY(excluded({}, A::coverage_gap, {G::retired_delivery}, 0));
            Tip t;
            t.room = "room-2";
            QVERIFY(excluded(t, A::source_binding_failure));
            t = {};
            t.id.clear();
            QVERIFY(excluded(t, A::coverage_gap, {G::missing_tip_identity}));
            t = {};
            t.transaction.clear();
            QVERIFY(excluded(t, A::coverage_gap, {G::missing_transaction}));
            t = {};
            t.amount = "0";
            QVERIFY(excluded(t, A::coverage_gap, {G::invalid_amount}));
            t = giant;
            t.currency = "usd";
            QVERIFY(excluded(t, A::coverage_gap, {G::invalid_currency}));
            t = {};
            t.topic = "channel.other";
            QVERIFY(excluded(t, A::ignored));
            t = giant;
            t.amount = one_zeros(262143).toStdString();
            QVERIFY(excluded(t, A::coverage_gap, {G::unclassifiable_text}));
        });
    }

    void A6_wrong_selection() {
        check([] {
            Holds f(M::review, false);
            AstroStore s(f);
            const auto before = snapshot(f);
            for (auto field : {&intake::Scope::installation, &intake::Scope::provider,
                               &intake::Scope::account, &intake::Scope::stream}) {
                s.ctx.source.scope = scope;
                (s.ctx.source.scope.*field) += "-other";
                for (const auto &t : {Tip{}, giant}) {
                    QVERIFY(s.send(t).refused(A::source_binding_failure));
                    QVERIFY(!s.consultations && s.sampled.empty() && s.journal.gaps.empty() &&
                            snapshot(f) == before);
                }
            }
        });
    }

    void A7_queued_contexts() {
        check([] {
            for (bool same : {false, true}) {
                Holds f(M::review, false);
                AstroStore s(f);
                const auto original = s.ctx;
                const auto first = s.send();
                s.ctx.arrival = late;
                s.ctx.policy = Evidence::require_evidence_review;
                s.ctx.evidence_policy_ref = "synthetic-policy-r2";
                s.ctx.settlement =
                    astro::SettlementSetting{Policy::record_only, "synthetic-file-r3"};
                Tip b = same ? Tip{} : Tip{"tip-2", "transaction-9", "7.50", "EUR"};
                const auto second = s.send(b);
                QVERIFY(first.deferred && second.deferred && first.state->calls == 0 &&
                        second.state->calls == 0);
                QVERIFY(audit(f, first, {}, original));
                if (same) {
                    QVERIFY(second.matches(S::exact_replay, A::retry));
                    QVERIFY(second.result().attempt == first.result().attempt);
                    QVERIFY((f.counts() == Counts{0, 0, 1, 1, 1}));
                } else {
                    QVERIFY(audit(f, second, b, s.ctx));
                    QVERIFY((f.counts() == Counts{0, 0, 2, 2, 2}));
                }
                // Both initial reads may precede the first commit. A3 and F5 test a
                // replay after commit, when resampling is forbidden.
                if (!same)
                    QCOMPARE(s.sampled.size(), 2u);
                else
                    QVERIFY(!s.sampled.empty() && s.sampled.size() <= 2);
                QCOMPARE(first.state->calls, 1);
                QCOMPARE(second.state->calls, 1);
            }
        });
    }

    void B1_framed_overflow() {
        check([] {
            Holds f(M::review, false);
            AstroStore s(f);
            QVERIFY(held(s.send(giant)));
            QVERIFY(held_rows(f, giant.expected()));
            QVERIFY((f.counts() == Counts{1, 1, 0, 0, 0}));
            QVERIFY(no_credit(f) && s.sampled.empty() && !f.disjointness_calls &&
                    s.journal.gaps.empty());
        });
    }

    void B2_overflow_replay() {
        check([] {
            Holds f(M::review, false);
            AstroStore s(f);
            QVERIFY(held(s.send(giant)));
            const auto saved = snapshot(f);
            s.ctx.arrival = late;
            for (int field = 0; field < 4; ++field) {
                auto changed = giant;
                if (field == 1)
                    changed.amount.back() = '1';
                if (field == 2)
                    changed.currency = "EUR";
                if (field == 3)
                    changed.transaction = "transaction-1";
                const auto r = s.send(changed);
                QVERIFY(r.matches(field ? S::conflict : S::exact_replay,
                                  field ? A::conflict : A::retry, HR::numeric_overflow));
                QVERIFY(!r.result().attempt && snapshot(f) == saved &&
                        held_rows(f, giant.expected()));
            }
        });
    }

    void B3_competing_owners() {
        check([] {
            for (int prior = 0; prior < 4; ++prior) {
                Holds f(M::review, false);
                AstroStore s(f);
                Tip ordinary = giant;
                ordinary.amount = "4.20";
                if (prior == 0)
                    QVERIFY(audit(f, s.send(ordinary), ordinary, s.ctx));
                if (prior == 1)
                    QVERIFY(held(s.send(giant)));
                if (prior >= 2) {
                    auto other = giant.expected();
                    other.key = "other";
                    auto unknown = from_astro(ordinary);
                    unknown.identifier.reset();
                    intake::Command seed =
                        prior == 2 ? intake::Command{unknown} : intake::Command{other};
                    Reply receipt;
                    auto cb = receipt.callback();
                    receipt.admission = intake::submit(s.owner, s.ctx.source, seed,
                                                       [cb](auto i) { cb({std::move(i), {}}); });
                    receipt.deferred = receipt.state->calls == 0;
                    QVERIFY(receipt.matches(S::held, {},
                                            prior == 2 ? Hold{} : Hold{HR::numeric_overflow}));
                }
                const auto saved = snapshot(f);
                auto r = s.send(prior == 1 ? ordinary : giant);
                QVERIFY(r.matches(S::conflict, A::conflict,
                                  prior == 1 ? Hold{HR::numeric_overflow} : Hold{}));
                QVERIFY(!r.result().attempt && snapshot(f) == saved && no_credit(f));
            }
        });
    }

    void B4_primary_and_cut() {
        check([] {
            for (bool absent : {false, true}) {
                Holds f(M::review, false);
                AstroStore s(f);
                int calls = 0;
                if (absent)
                    s.qualifier({});
                else
                    s.qualifier([&](const auto &, const auto &) {
                        ++calls;
                        return intake::StartupPreCutRelation::BeforeCut;
                    });
                QVERIFY(held(s.send(giant)));
                QVERIFY(!calls && held_rows(f, giant.expected()));
            }
            const auto g = overflow("K", "tip-3", T);
            for (auto lane : {Lane::mirror, Lane::aggregate}) {
                Holds f(M::review, false);
                activate_with(f, lane);
                auto other = g;
                other.identity = identity("tip-3", "B");
                const auto before = snapshot(f);
                const auto r = direct(f, other, Call::retain_overflow, account_b());
                QVERIFY(r.matches(S::held, {}) && !r.result().attempt && snapshot(f) == before);
            }
            Holds f;
            f.checkpoint();
            QVERIFY(held(direct(f, g)));
            const auto target = f.enroll(account_b());
            const auto previous = f.selection();
            f.history.proof = "proved-new-only-including-old-pending-envelope";
            f.history.upper = "14";
            const intake::Baseline handoff{
                intake::CutPurpose::new_only_handoff,
                {{previous.scope, "individual", "main", "overlap", false, "old-primary"},
                 {account_b(), "individual", "main", "overlap", true, "new-primary"}},
                M::review,
                previous};
            QVERIFY(f.submit(handoff, target).status == S::committed);
            const auto saved = snapshot(f);
            QVERIFY(direct(f, g).matches(S::exact_replay, A::retry, HR::numeric_overflow));
            QVERIFY(snapshot(f) == saved);
        });
    }

    void B5_decimal_limits() {
        check([] {
            const std::pair<QByteArray, bool> cases[] = {{one_zeros(255), false},
                                                         {one_zeros(256), true},
                                                         {"1e256", false},
                                                         {"1e257", true},
                                                         {"1e-256", false},
                                                         {"1e-257", true},
                                                         {"1e" + QByteArray(510, '0'), false},
                                                         {"1e" + QByteArray(511, '0'), true},
                                                         {one_zeros(511), true},
                                                         {one_zeros(512), true}};
            for (const auto &[amount, over] : cases) {
                Holds f(M::review, false);
                AstroStore s(f);
                Tip t = giant;
                t.amount = amount.toStdString();
                const auto r = s.send(t);
                if (over) {
                    QVERIFY(held(r) && held_rows(f, t.expected()) && s.sampled.empty());
                    QVERIFY((f.counts() == Counts{1, 1, 0, 0, 0}));
                } else {
                    QVERIFY(audit(f, r, t, s.ctx));
                    QVERIFY((f.counts() == Counts{0, 0, 1, 1, 1}));
                }
                QVERIFY(no_credit(f));
            }
        });
    }

    void B6_raw_amount_limits() {
        check([] {
            Holds f;
            const auto g = overflow("K", "tip-3", one_zeros(262143));
            QVERIFY(held(direct(f, g)));
            QVERIFY(held_rows(f, g, source.scope));
            const auto saved = snapshot(f);
            for (auto amount : {one_zeros(262144), malformed600(), QByteArray("4.2")}) {
                const auto r = direct(f, overflow("next", "tip-2", amount));
                QVERIFY(
                    r.matches(amount.size() > 262144 ? S::limit_exceeded : S::invalid_input, {}));
                QVERIFY(snapshot(f) == saved);
            }
        });
    }

    void B7_field_bounds() {
        check([] {
            for (int field = 0; field < 3; ++field) {
                Holds f(M::review, false);
                AstroStore s(f);
                auto t = giant;
                if (field == 0)
                    t.id.assign(4077, 'i');
                if (field == 1)
                    t.transaction.assign(4096, 't');
                if (field == 2)
                    s.ctx.arrival.connection_ref.assign(4096, 'c');
                auto expected = t.expected();
                expected.arrival = s.ctx.arrival;
                QVERIFY(held(s.send(t)));
                QVERIFY(held_rows(f, expected));
                const auto saved = snapshot(f);
                t.id = field == 0 ? t.id + "i" : "tip-2";
                if (field == 1)
                    t.transaction += "t";
                if (field == 2)
                    s.ctx.arrival.connection_ref += "c";
                QVERIFY(s.send(t).matches(S::limit_exceeded, {}));
                QVERIFY(snapshot(f) == saved);
            }
            for (int field = 0; field < 2; ++field) {
                Holds f;
                auto g = overflow("K", "tip-3", T);
                if (field == 0)
                    g.payment->identifier_namespace.assign(4096, 'n');
                else
                    g.currency = QByteArray(4096, 'C');
                QVERIFY(held(direct(f, g)));
                QVERIFY(held_rows(f, g, source.scope));
                const auto saved = snapshot(f);
                g.key = "next";
                g.identity = identity("tip-2");
                if (field == 0)
                    g.payment->identifier_namespace += "n";
                else
                    g.currency += "C";
                QVERIFY(direct(f, g).matches(S::limit_exceeded, {}));
                g.identity = identity("tip-2", "B");
                QVERIFY(direct(f, g).matches(S::conflict, A::conflict));
                QVERIFY(snapshot(f) == saved);
            }
            Holds f(M::review, false);
            AstroStore s(f);
            const auto before = snapshot(f);
            for (const auto &ref : {"", "missing"}) {
                for (auto field : {&core::ReceiptArrival::configuration_ref,
                                   &core::ReceiptArrival::modifier_context_ref}) {
                    s.ctx.arrival = early;
                    s.ctx.arrival.*field = ref;
                    QVERIFY(s.send(giant).matches(S::conflict, A::conflict));
                    QVERIFY(snapshot(f) == before);
                }
            }
        });
    }

    void B8_capacity() {
        check([] {
            for (bool installation : {false, true}) {
                Holds f;
                if (installation)
                    for (auto stream : {"s1", "s2", "s3"})
                        seed_overflows(f, copy_source(f, stream), 256,
                                       "Seed full neighbouring stream");
                const auto lane = installation ? copy_source(f, "s4") : source.scope;
                f.store.db.write([&](const auto &session) {
                    for (int i = 0; i < 255; ++i) {
                        const auto id = lane.stream + "-" + QByteArray::number(i);
                        (void)session.execute(
                            {"INSERT INTO "
                             "main.subathon_intake_holds(installation,provider,account,stream,"
                             "intake_ref,reason,origin_provider,origin_account,identifier_"
                             "namespace,opaque_id,"
                             "arrival_ms,connection_ref,configuration_ref,modifier_context_ref,"
                             "currency,"
                             "amount_length,amount_head,amount_sha256) "
                             "VALUES(?,?,?,?,?,1,?,?,?,?,8000,?,?,?,?,600,?,?)",
                             {lane.installation, lane.provider, lane.account, lane.stream,
                              "seed-" + id, lane.provider, lane.account, receipt_namespace(), id,
                              QByteArray("connection"), QByteArray("cfg"), QByteArray("arrival-L"),
                              QByteArray("CHF"), T.first(512), sha256(T)}});
                    }
                });
                const int limit = installation ? 1024 : 256;
                QCOMPARE(f.counts().holds, limit - 1);
                auto g = overflow("K", "tip-3", T);
                QVERIFY(held(direct(f, g)));
                QCOMPARE(f.counts().holds, limit);
                QVERIFY(f.keys() == SqlRows{key_hold("tx-9", "K")});
                const auto saved = snapshot(f);
                QVERIFY(direct(f, overflow("next", "tip-2", T)).matches(S::quarantine_full, {}));
                QVERIFY(snapshot(f) == saved);
                QVERIFY(direct(f, overflow("other", "tip-3", T)).matches(S::conflict, A::conflict));
                QVERIFY(direct(f, g).matches(S::exact_replay, A::retry, HR::numeric_overflow));
                g.amount.back() = '1';
                QVERIFY(direct(f, g).matches(S::conflict, A::conflict, HR::numeric_overflow));
                QVERIFY(snapshot(f) == saved && no_credit(f));
            }
        });
    }

#else
    void B9_before_v28() {
        check([] {
            Holds f(Holds::Below{}, M::review, false);
            AstroStore s(f);
            s.ctx.settlement.reset();
            const auto before = snapshot(f);
            QVERIFY(s.send(giant).matches(S::unavailable, {}));
            QVERIFY(snapshot(f) == before);
            QVERIFY(audit(f, s.send(), {}, s.ctx));
            QVERIFY((f.counts() == Counts{-1, -1, 1, 1, 1}));
        });
    }
#endif

#ifndef SUBATHON_OLD_STORE_CASES
    void C1_settlement_policies() {
        check([] {
            Holds f;
            Tip t;
            t.moderation = "rejected";
            const auto input = from_astro(t);
            QVERIFY(input.disjointness_proof.isEmpty() &&
                    input.evidence == core::PaymentEvidence::confirmed);
            using Block = core::ContributionBlocker;
            for (auto policy : {Policy::require_settlement_review,
                                Policy::accept_provider_settlement, Policy::record_only}) {
                auto ctx = context();
                ctx.settlement->policy = policy;
                auto hook = se::bind_capture(ctx, f.inputs.capture);
                QVERIFY(hook);
                const auto c = hook(input);
                QVERIFY(c.arrival == early &&
                        c.conditions == expected_conditions(ctx, {"4.20", "USD"}));
                std::set<Block> expected;
                if (policy != Policy::accept_provider_settlement)
                    expected.insert(Block::settlement_review_required);
                if (policy == Policy::record_only)
                    expected.insert(Block::settlement_record_only);
                QVERIFY(core::assess_contribution_eligibility({input.evidence, c.conditions})
                            .blockers == expected);
            }
        });
    }

    void C2_unclassified_and_refused() {
        check([] {
            Holds f;
            for (int variant = 0; variant < 4; ++variant) {
                Tip t;
                auto ctx = context();
                if (variant == 0)
                    t.status.clear();
                if (variant == 1)
                    t.status = "unknown";
                if (variant == 2)
                    ctx.settlement.reset();
                if (variant == 3)
                    ctx.settlement->policy_ref.clear();
                const auto evidence =
                    variant < 2 ? core::PaymentEvidence::unknown : core::PaymentEvidence::confirmed;
                const auto input = from_astro(t);
                QVERIFY(input.evidence == evidence);
                auto hook = se::bind_capture(ctx, f.inputs.capture);
                QVERIFY(hook);
                const auto c = hook(input);
                QVERIFY(c.arrival == early &&
                        c.conditions == expected_conditions(ctx, {"4.20", "USD"}, evidence));
            }
        });
    }

    void C3_authority_and_valuation() {
        check([] {
            Holds f;
            Tip t;
            t.currency = "EUR";
            const auto input = from_astro(t);
            for (auto role : {Role::mirror, Role::unselected, Role::authoritative}) {
                for (bool missing : {false, true}) {
                    auto ctx = context();
                    ctx.authority = role;
                    ctx.arrival = late;
                    if (missing) {
                        ctx.policy = Evidence::require_evidence_review;
                        ctx.evidence_policy_ref = "synthetic-policy-r2";
                        ctx.settlement->policy_ref = "synthetic-file-r3";
                    }
                    f.missing_rate = missing;
                    auto base = f.inputs.capture(input);
                    base.conditions.application = core::ContributionApplication::applied;
                    base.conditions.reversal = core::ContributionReversal::full;
                    base.conditions.review = core::ContributionReview::rejected;
                    auto hook = se::bind_capture(ctx, [base](const auto &) { return base; });
                    QVERIFY(hook);
                    const auto c = hook(input);
                    QVERIFY(c.arrival == late && same_plan(c, base));
                    QVERIFY(c.conditions == expected_conditions(ctx, {"4.20", "EUR"},
                                                                core::PaymentEvidence::confirmed,
                                                                missing));
                }
            }
        });
    }

    void C4_overflow_without_valuation() {
        check([] {
            Holds f(M::review, false);
            AstroStore s(f);
            auto input = from_astro({});
            input.facts.money->original_decimal = giant.amount;
            auto hook = se::bind_capture(s.ctx, s.inputs.capture);
            QVERIFY(hook);
            const auto captured = hook(input);
            QVERIFY(captured.arrival == early && s.sampled.empty());
            QVERIFY(!captured.valuation.historical && !captured.valuation.exact &&
                    !captured.conditions.valuation.resolution_ref);
            QVERIFY(held(s.send(giant)) && s.sampled.empty());
        });
    }

    void C5_eligible_repeat_after_overflow() {
        check([] {
            Holds f;
            const auto tx = pay("transaction-9", payment_ns);
            auto ctx = context(f.selection());
            auto hook = se::bind_capture(ctx, f.inputs.capture);
            QVERIFY(hook);
            const auto g = overflow("G", "tip-3", T, tx);
            QVERIFY(held(direct(f, g)));
            const auto registry = f.keys();
            QVERIFY(held_rows(f, g, source.scope));
            const auto b = eligible("tip-2", tx);
            const auto r = direct(f, b, Call::submit, source.scope, hook);
            QVERIFY(r.matches(S::held, A::held, HR::repeated_payment_reference));
            QVERIFY(pending(f, r, b, ctx));
            QVERIFY((f.holds() == SqlRows{hold1(g), hold0(b.key, f.receipt("tip-2"))}));
            QVERIFY(f.keys() == registry && no_credit(f, 1) && f.disjointness_calls == 1);
        });
    }

    void C6_eligible_replay_and_origin() {
        check([] {
            Holds f(M::review, false);
            auto policy = baseline();
            policy.members.append({account_b(), "individual", "main", "overlap-b", true, "other"});
            QVERIFY(f.activate(policy).status == S::committed);
            const auto tx = pay("transaction-1", payment_ns);
            auto ctx = context(f.selection());
            ctx.authority = Role::unselected;
            auto first = se::bind_capture(ctx, f.inputs.capture);
            QVERIFY(first);
            const auto a = eligible("tip-1", tx);
            const auto ra = direct(f, a, Call::submit, source.scope, first);
            QVERIFY(ra.matches(S::pending_review, A::pending_review));
            QVERIFY(pending(f, ra, a, ctx));
            const auto key = key_receipt("transaction-1", f.receipt("tip-1"), payment_ns);
            QVERIFY(f.keys() == SqlRows{key} && f.holds() == SqlRows{});
            ctx.authority = Role::authoritative;
            auto hook = se::bind_capture(ctx, f.inputs.capture);
            QVERIFY(hook);
            const auto b = eligible("tip-2", tx);
            const auto rb = direct(f, b, Call::submit, source.scope, hook);
            QVERIFY(rb.matches(S::held, A::held, HR::repeated_payment_reference));
            QVERIFY(pending(f, rb, b, ctx));
            const auto reason = hold0(b.key, f.receipt("tip-2"));
            QVERIFY(f.keys() == SqlRows{key} && f.holds() == SqlRows{reason} && no_credit(f, 2));
            const auto saved = snapshot(f);
            auto replay = direct(f, b, Call::submit, source.scope, hook);
            QVERIFY(replay.matches(S::exact_replay, A::retry, HR::repeated_payment_reference));
            QVERIFY(replay.result().attempt == rb.result().attempt && snapshot(f) == saved);
            ctx.source = f.selection(account_b());
            ctx.authority = Role::unselected;
            auto other = se::bind_capture(ctx, f.inputs.capture);
            QVERIFY(other);
            const auto rc = direct(f, a, Call::submit, account_b(), other);
            QVERIFY(rc.matches(S::pending_review, A::pending_review));
            QVERIFY(pending(f, rc, a, ctx));
            QVERIFY((f.keys() == SqlRows{key, key_receipt("transaction-1", f.receipt("tip-1", "B"),
                                                          payment_ns, "B")}));
            QVERIFY(f.holds() == SqlRows{reason} && no_credit(f, 3));
        });
    }

    void F1_immediate_refusals() {
        check([] {
            Holds f(M::review, false);
            AstroStore s(f);
            const auto before = snapshot(f);
            const auto empty = s.send({}, 1, true);
            Reply worker;
            std::thread other([&] { worker = s.send(); });
            other.join();
            QCoreApplication::processEvents();
            QCOMPARE(empty.state->calls, 0);
            QCOMPARE(worker.state->calls, 0);
            QVERIFY(empty.refused(StorageError::invalid_work));
            QVERIFY(worker.refused(StorageError::wrong_thread));
            const auto saved = s.inputs.current_authority;
            s.inputs.current_authority = {};
            QVERIFY(s.send().refused(StorageError::invalid_work));
            s.inputs.current_authority = saved;
            s.ctx.evidence_policy_ref.clear();
            QVERIFY(s.send().refused(StorageError::invalid_work));
            QVERIFY(!s.consultations && s.sampled.empty() && s.journal.gaps.empty() &&
                    snapshot(f) == before);
            s.ctx.evidence_policy_ref = "synthetic-policy-r1";
            s.ctx.settlement.reset();
            QVERIFY(audit(f, s.send(), {}, s.ctx));
            QCOMPARE(worker.state->calls, 0);
            QCOMPARE(empty.state->calls, 0);
        });
    }

    void F2_authority_and_selection() {
        check([] {
            for (const auto &tip : {Tip{}, giant}) {
                Holds f(M::review, false);
                AstroStore s(f);
                const auto before = snapshot(f);
                f.authority = intake::Authorization::denied;
                QVERIFY(s.send(tip).matches(S::denied, {}, {}, false));
                f.authority = intake::Authorization::unavailable;
                QVERIFY(s.send(tip).matches(S::unavailable, {}, {}, false));
                f.authority = intake::Authorization::allowed;
                ++s.ctx.source.fence.revision;
                QVERIFY(s.send(tip).matches(S::stale, {}));
                QVERIFY(snapshot(f) == before && s.sampled.empty());
            }
            {
                Holds f;
                AstroStore s(f, true);
                const auto before = snapshot(f);
                for (const auto &tip : {Tip{}, giant})
                    QVERIFY(s.send(tip).matches(S::stale, {}));
                QVERIFY(snapshot(f) == before);
            }
            Holds f(M::review, false);
            AstroStore s(f);
            const auto before = snapshot(f);
            s.ctx.source.profile += "2";
            QVERIFY(s.send().matches(S::stale, {}));
            s.ctx.source.profile = source.profile;
            s.qualifier({});
            QVERIFY(s.send().matches(S::stale, {}));
            s.qualifier([](const auto &, const auto &) {
                return intake::StartupPreCutRelation::BeforeCut;
            });
            QVERIFY(s.send().matches(S::baseline_only, {}));
            s.qualifier(
                [](const auto &, const auto &) { return intake::StartupPreCutRelation::Unknown; });
            QVERIFY(s.send().matches(S::unproved, {}));
            QVERIFY(snapshot(f) == before && no_credit(f));
        });
    }

    void F3_incomplete_work() {
        check([] {
            using Tx = TransactionOutcome;
            for (bool lose : {true, false}) {
                Holds f(M::review, false);
                AstroStore s(f);
                if (lose)
                    f.arm_loss();
                auto r = s.send(giant);
                QVERIFY(r.admission == se::DeliveryAdmission{StorageError::none});
                if (!lose)
                    QVERIFY(f.store.db.writer().shutdown([] {}) == StorageError::none);
                QVERIFY(r.completed());
                const auto &o = r.state->out;
                QVERIFY(!o.verdict && !o.intake.result && s.journal.gaps.empty());
                if (lose) {
                    QVERIFY(o.intake.admission == StorageError::none && o.intake.completion);
                    auto w = std::get_if<SqliteWorkResult>(&*o.intake.completion);
                    QVERIFY(w && w->transaction == Tx::outcome_unknown &&
                            w->error == WorkError::uncertain_outcome && !w->value);
                    QCOMPARE(s.consultations, 2);
                } else {
                    QVERIFY(o.intake.admission == StorageError::shutting_down &&
                            !o.intake.completion);
                    QCOMPARE(s.consultations, 1);
                }
            }
            for (const auto &work :
                 {SqliteWorkResult{Tx::rolled_back, WorkError::not_committed, {}},
                  SqliteWorkResult{Tx::committed, WorkError::work_exception, {}},
                  SqliteWorkResult{Tx::committed, WorkError::none, QVariant(true)}}) {
                auto o = se::project(Call::submit, {StorageError::none, work, {}});
                QVERIFY(!o.verdict && o.intake.admission == StorageError::none &&
                        !o.intake.result && o.intake.completion);
                const auto *kept = std::get_if<SqliteWorkResult>(&*o.intake.completion);
                QVERIFY(kept && kept->transaction == work.transaction &&
                        kept->error == work.error && kept->value == work.value);
            }
        });
    }

    void F4_terminal_projection() {
        check([] {
            using Tx = TransactionOutcome;
            const SqliteWorkResult committed{Tx::committed, WorkError::none, QVariant(42)};
            const std::pair<S, Verdict> statuses[] = {{S::held, {}},
                                                      {S::exact_replay, A::retry},
                                                      {S::conflict, A::conflict},
                                                      {S::record_only, A::recorded},
                                                      {S::pending_review, A::pending_review},
                                                      {S::applied, A::admitted},
                                                      {S::not_implemented, {}},
                                                      {S::committed, {}},
                                                      {S::baseline_only, {}},
                                                      {S::pending_original, {}},
                                                      {S::linked, {}},
                                                      {S::denied, {}},
                                                      {S::unavailable, {}},
                                                      {S::invalid_input, {}},
                                                      {S::stale, {}},
                                                      {S::busy, {}},
                                                      {S::unproved, {}},
                                                      {S::unsupported, {}},
                                                      {S::invalid_import_date, {}},
                                                      {S::limit_exceeded, {}},
                                                      {S::quarantine_full, {}}};
            for (const auto call : {Call::submit, Call::retain_overflow}) {
                for (const auto &[status, submit] : statuses) {
                    for (const auto reason : {Hold{HR::repeated_payment_reference},
                                              Hold{HR::numeric_overflow}, Hold{}}) {
                        for (bool observed : {false, true}) {
                            intake::IntakeResult result{status};
                            result.hold = reason;
                            if (observed)
                                result.attempt = intake::AttemptLocator{{42}, 3};
                            Verdict expected = submit;
                            if (call == Call::retain_overflow && status != S::exact_replay &&
                                status != S::conflict)
                                expected.reset();
                            if (status == S::held) {
                                if (reason == (call == Call::submit ? HR::repeated_payment_reference
                                                                    : HR::numeric_overflow))
                                    expected = A::held;
                                if (call == Call::submit && !reason && observed)
                                    expected = A::recorded;
                            }
                            auto out = se::project(call, {StorageError::none, committed, result});
                            QVERIFY(out.verdict == expected);
                            QVERIFY(out.intake.admission == StorageError::none &&
                                    out.intake.completion && out.intake.result);
                            const auto &kept = *out.intake.result;
                            QVERIFY(kept.status == status && kept.attempt == result.attempt &&
                                    kept.hold == reason && !kept.contribution &&
                                    !kept.resolved_utc_start && !kept.projection &&
                                    !kept.aggregate_delta);
                            const auto *work =
                                std::get_if<SqliteWorkResult>(&*out.intake.completion);
                            QVERIFY(work && work->transaction == Tx::committed &&
                                    work->error == WorkError::none &&
                                    work->value == committed.value);
                        }
                    }
                }
            }
            intake::IntakeResult applied{
                S::applied,
                intake::AttemptLocator{{42}, 3},
                core::ContributionId{4},
                8000,
                intake::IntakeProjection{{4},
                                         {42},
                                         core::PaymentEvidence::confirmed,
                                         intake::SourceTimeQuality::reliable,
                                         7000,
                                         8000,
                                         100,
                                         20,
                                         30,
                                         false},
                core::ReceiptMoney{"4.20", "USD"}};
            ApplicationServiceCompletion service{
                Tx::committed,
                WorkError::none,
                {},
                ApplicationServiceResponse{ApplicationServiceDisposition::applied, {}}};
            const auto out = se::project(Call::submit, {StorageError::none, service, applied});
            QVERIFY(out.verdict == A::admitted && out.intake.admission == StorageError::none &&
                    out.intake.completion && out.intake.result);
            const auto *unit = std::get_if<ApplicationServiceCompletion>(&*out.intake.completion);
            QVERIFY(unit && unit->transaction == Tx::committed &&
                    unit->work_error == WorkError::none && !unit->failure && unit->response &&
                    unit->response->disposition == ApplicationServiceDisposition::applied &&
                    std::holds_alternative<std::monostate>(unit->response->payload));
            const auto &kept = *out.intake.result;
            QVERIFY(kept.status == S::applied && kept.attempt == applied.attempt &&
                    kept.contribution == applied.contribution && kept.resolved_utc_start == 8000 &&
                    kept.aggregate_delta == applied.aggregate_delta && kept.projection &&
                    !kept.hold);
            const auto &p = *kept.projection;
            QVERIFY(p.contribution.value == 4 && p.original.value == 42 &&
                    p.evidence == core::PaymentEvidence::confirmed &&
                    p.source_time == intake::SourceTimeQuality::reliable &&
                    p.source_utc_ms == 7000 && p.arrival_utc_ms == 8000 &&
                    p.credited_time_ms == 100 && p.credited_score == 20 &&
                    p.credited_progression == 30 && !p.authoritative_verified_record_only);
            service.failure = ApplicationServiceFailure{};
            QVERIFY(!se::project(Call::submit, {StorageError::none, service, applied}).verdict);
            service.failure.reset();
            service.response.reset();
            QVERIFY(!se::project(Call::submit, {StorageError::none, service, applied}).verdict);
            QVERIFY(!se::project(Call::submit, {StorageError::busy, committed, applied}).verdict);
            QVERIFY(!se::project(Call::submit, {StorageError::none, {}, applied}).verdict);
            for (const auto &bad :
                 {SqliteWorkResult{Tx::committed, WorkError::none, {}},
                  SqliteWorkResult{Tx::rolled_back, WorkError::none, QVariant(true)},
                  SqliteWorkResult{Tx::committed, WorkError::work_exception, QVariant(true)}})
                QVERIFY(!se::project(Call::submit, {StorageError::none, bad, applied}).verdict);
        });
    }

    void F5_required_plan_and_replay() {
        check([] {
            Holds f(M::review, false);
            AstroStore s(f);
            const auto before = snapshot(f);
            auto plan = std::exchange(s.inputs.capture, {});
            QVERIFY(!se::bind_capture(s.ctx, {}));
            QVERIFY(s.send().refused(StorageError::invalid_work));
            QVERIFY(snapshot(f) == before && !s.consultations);
            s.ctx.evidence_policy_ref.clear();
            QVERIFY(!se::bind_capture(s.ctx, plan));
            s.ctx.evidence_policy_ref = "synthetic-policy-r1";
            s.inputs.capture = plan;
            s.ctx.settlement.reset();
            const auto first = s.send();
            QVERIFY(audit(f, first, {}, s.ctx));
            const auto saved = snapshot(f);
            int replacement = 0;
            s.inputs.capture = [&](const auto &i) {
                ++replacement;
                return f.inputs.capture(i);
            };
            s.ctx = context(s.ctx.source);
            s.ctx.arrival = late;
            f.missing_rate = true;
            const auto replay = s.send();
            QVERIFY(replay.matches(S::exact_replay, A::retry));
            QVERIFY(first.result().attempt == replay.result().attempt && snapshot(f) == saved);
            QCOMPARE(replacement, 0);
            QCOMPARE(s.sampled.size(), 1u);
        });
    }
#endif
};

QTEST_GUILESS_MAIN(StreamElementsHoldTests)
#include "streamelements_hold_tests.moc"
