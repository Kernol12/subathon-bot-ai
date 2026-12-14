// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-041 (#835) contract C1a (docs/contracts/storage-041-keyed-recovery-v1.md): one method
// per row of the §15 examples table (X1-X24, X27-X29) and per §16 obligation (L4, S2, V7 x3,
// X20 split, A1 x3), plus one per §1 refusal of advisor 835.16 (kinds 3-6 cut to #1308).
// Framing rows X1-X19 drive the admission with synthetic bodies through the acceptance seam;
// X20-X29 use real episodes admitted by the restore entry. Expected values come from the
// contract, fix2 l.49-52 and the v22 DDL, never from the implementation.
#include "fixture.hpp"

using namespace storage_041;

namespace {

// The episode admitted at S(1, 1): member revision 2 (root (2, 0), episode (2, 1), pages
// (2, 1+k)), slot revision 3 (root (3, 0)), slot S(3, 3) with pending (2, 1) (C1a L2, A2-A5).
void expect_admission(Store &store, const QByteArray &body, qsizetype pages,
                      const QByteArray &op = "W1") {
    const auto &spec = store.spec();
    const auto evidence = store.evidence();
    const auto parent = pages == 0
                            ? inline_document(body)
                            : chunked_document(quint32(body.size()), quint32(pages), sha256(body));
    // Seed root (1, 0), member root, episode, pages, slot root.
    require(qsizetype(evidence.size()) == 1 + 2 + pages + 1,
            "Seed root, two roots, episode, pages");
    const auto &member = evidence[1];
    const auto &episode = evidence[2];
    const auto &slot_root = evidence.back();
    const auto token = spec.head.token, config = spec.head.configuration;
    require(member.revision == 2 && member.ordinal == 0 && member.kind == 0 &&
                member.member_count == 2 + pages && member.scope == spec.scope &&
                member.op == sha256(parent) && member.base == token &&
                member.configuration == config && member.installation == spec.slot.installation &&
                member.timer == spec.slot.timer && member.lineage == spec.slot.lineage &&
                member.ledger == 0 &&
                member.document ==
                    root_document(spec.scope, sha256(parent), token, token, {1, 1, 2, 2}),
            "A2: member root (r+1, 0), member_count 2 + N, operation_ref SHA-256 of member 1");
    require(episode.revision == 2 && episode.ordinal == 1 && episode.kind == 1 &&
                !episode.member_count && !episode.link_revision && !episode.page_no &&
                episode.document == parent && episode.episode_ref == sha256(body) &&
                episode.base == token && episode.configuration == config &&
                episode.installation == spec.slot.installation &&
                episode.timer == spec.slot.timer && episode.lineage == spec.slot.lineage &&
                episode.scope.isEmpty() && episode.op.isEmpty(),
            "L5: episode (r+1, 1) with its framed document and episode_ref (R2)");
    for (qsizetype k = 1; k <= pages; ++k) {
        const auto &page = evidence[size_t(2 + k)];
        const auto from = (k - 1) * sd::keyed_page_bytes;
        const auto length = std::min(sd::keyed_page_bytes, body.size() - from);
        require(page.revision == 2 && page.ordinal == 1 + k && page.kind == 7 &&
                    page.link_revision == 2 && page.link_ordinal == 1 && page.page_no == k &&
                    page.document == body.mid(from, length) && page.episode_ref.isEmpty() &&
                    page.scope.isEmpty() && page.op.isEmpty() && page.base == token &&
                    page.configuration == config && page.ledger == 0 &&
                    page.installation == spec.slot.installation && page.timer == spec.slot.timer &&
                    page.lineage == spec.slot.lineage,
                QString("L6/F2: page %1 at (r+1, 1+k)").arg(k));
    }
    require(slot_root.revision == 3 && slot_root.ordinal == 0 && slot_root.member_count == 1 &&
                slot_root.op == op && slot_root.scope == spec.scope &&
                slot_root.document == root_document(spec.scope, op, token, token, {2, 2, 3, 3}),
            "A4: slot root (r+2, 0), member_count 1, the work's operation");
    auto held = spec.slot;
    held.mask |= 0x10;
    held.pending = {};
    const auto slot = store.slot();
    require(slot.generation == 3 && slot.revision == 3 && slot.pending_revision == 2 &&
                slot.pending_ordinal == 1 && slot.base == token && slot.configuration == config &&
                slot.main == spec.head.timer.main_remaining_ms &&
                slot.grace == spec.head.timer.grace_remaining_ms &&
                slot.document == slot_document(held),
            "A5: S(g+2, r+2), pending (r+1, 1), RecoveryReview set, pending durations cleared");
}

// A work run directly against the store, returning the writer's own result.
SqliteWorkResult attempt(Store &store, const std::function<void(const SqliteWorkSession &)> &body) {
    SqliteWriter writer;
    require(writer.open(store.file().path(), setup_limits) == StorageError::none,
            "The writer opens the store");
    return qt_test_support::run_work(
        writer,
        [&body](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            body(session);
            session.commit();
            return 1;
        },
        timeout_ms);
}

// The inline episode of a real admission: (2, 1)'s body.
QByteArray stored_body(Store &store) {
    const auto episode = store.at(2, 1);
    require(episode && episode->document.front() == '\0', "The real episode is inline");
    return episode->document.mid(5);
}
void store_body(Store &store, const QByteArray &body, bool recompute_episode_ref = true) {
    store.exec("UPDATE subathon_clock_evidence SET document=? WHERE revision=2 AND ordinal=1",
               {inline_document(body)});
    if (recompute_episode_ref)
        store.exec("UPDATE subathon_clock_evidence SET episode_ref=? WHERE revision=2 AND "
                   "ordinal=1",
                   {sha256(body)});
}
quint32 u32_at(const QByteArray &b, qsizetype at) {
    quint32 v = 0;
    for (int i = 0; i < 4; ++i)
        v = (v << 8) | quint8(b[at + i]);
    return v;
}
void put_u32(QByteArray &b, qsizetype at, quint32 v) {
    for (int i = 0; i < 4; ++i)
        b[at + i] = char((v >> (8 * (3 - i))) & 0xff);
}
// Offsets in the default real episode body (B1, B2; refs L, K and 16 + 32 bytes): the input
// starts at 5; basis at 9 (lineage ref 9, checkpoint ref 14, configuration ref 34, facts ref
// 39); policy 75; timer 76; config 95, its hard-end presence byte at 105; pause mask at 106.
constexpr qsizetype input_at = 5, checkpoint_ref_at = 18, facts_ref_at = 43, hard_end_at = 105,
                    mask_at = 106;
// The record starts after u32 Lr; its preview after record_ref (4 + 32) and version (4).
qsizetype record_at(const QByteArray &body) { return input_at + u32_at(body, 1) + 4; }

// C1a §1 (835.16): a restore whose input needs a kind 3-6 row is blocked before any write
// (W6.6), the store file unchanged, and returns neither an episode nor a no-Review preview.
void expect_c2_unavailable(const Facts &facts, const QString &what) {
    Store store;
    const auto before = store.seal();
    const auto o = store.restore(facts);
    expect_blocked(o, Step::c2_unavailable, sd::KeyedW6::w6_6, before, store.seal(), what);
    require(!o.admitted && !o.no_review, what + ": no episode and no no-Review preview");
}
// Schedule "A" at 00:00:10 local, nominal key 10,000 ms, first run.
const core::ScheduleOccurrenceId key_a{core::ScheduleLocalTime{std::chrono::milliseconds{10'000}},
                                       core::ScheduleFoldRun::First};

} // namespace

class Storage041Admission : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void x01_inline_body_1000() {
        row([] {
            Store store;
            const auto body = body_of(1000);
            expect_committed(store.admit_body(body), "X1 admission");
            require(inline_document(body).size() == 1005, "X1: inline document of 1,005 bytes");
            expect_admission(store, body, 0);
        });
    }
    void x02_inline_body_262139() {
        row([] {
            Store store;
            const auto body = body_of(262'139);
            expect_committed(store.admit_body(body), "X2 admission");
            require(store.at(2, 1)->length == 262'144, "X2: inline document of 262,144 bytes");
            expect_admission(store, body, 0);
        });
    }
    void x03_chunked_body_262140() {
        row([] {
            Store store;
            const auto body = body_of(262'140);
            expect_committed(store.admit_body(body), "X3 admission");
            require(store.at(2, 1)->length == 41 && store.at(2, 2)->length == 262'140,
                    "X3: chunked header of 41 bytes and one page of 262,140");
            expect_admission(store, body, 1);
        });
    }
    void x04_two_full_pages() {
        row([] {
            Store store;
            const auto body = body_of(524'288);
            expect_committed(store.admit_body(body), "X4 admission");
            expect_admission(store, body, 2);
        });
    }
    void x05_last_page_one_byte() {
        row([] {
            Store store;
            const auto body = body_of(524'289);
            expect_committed(store.admit_body(body), "X5 admission");
            require(store.at(2, 4)->length == 1, "X5: last page of 1 byte");
            expect_admission(store, body, 3);
        });
    }
    void x06_maximum_body_maximum_refs() {
        row([] {
            StoreSpec spec;
            spec.head.token = filled(4096, 'a');
            spec.head.configuration = filled(4096, 'k');
            spec.slot.installation = filled(4096, 'i');
            spec.slot.timer = filled(4096, 't');
            spec.slot.lineage = filled(4096, 'l');
            spec.scope = filled(4096, 's');
            Store store(spec);
            const auto body = body_of(sd::keyed_episode_body_max);
            const ApplicationOperationKey op{str(filled(4096, 's')), str(filled(4096, 'w'))};
            expect_committed(store.admit_body(body, StorageLimits{}, {}, op),
                             "X6: commits within open() plus the admission increment");
            const auto evidence = store.evidence(false);
            qsizetype pages = 0;
            for (const auto &e : evidence)
                if (e.kind == 7) {
                    ++pages;
                    require(e.length == (e.page_no == 97 ? 135'825 : 262'144),
                            "X6: full pages and a last page of 135,825 bytes");
                }
            require(pages == 97, "X6: N = 97");
        });
    }
    void x07_one_byte_above_bound_meter() {
        row([] {
            // The smallest open() bound limit at which X6 commits; one byte less leaves the
            // work's bound meter (open() limit plus increment) exactly one byte short.
            StoreSpec spec;
            spec.head.token = filled(4096, 'a');
            spec.head.configuration = filled(4096, 'k');
            spec.slot.installation = filled(4096, 'i');
            spec.slot.timer = filled(4096, 't');
            spec.slot.lineage = filled(4096, 'l');
            spec.scope = filled(4096, 's');
            const auto body = body_of(sd::keyed_episode_body_max);
            const ApplicationOperationKey op{str(filled(4096, 's')), str(filled(4096, 'w'))};
            const auto limits = [](qsizetype bound) {
                StorageLimits l;
                l.bound_value_bytes = bound;
                return l;
            };
            auto store = std::make_unique<Store>(spec);
            qsizetype lo = 1, hi = StorageLimits{}.bound_value_bytes;
            const auto low = store->admit_body(body, limits(lo), {}, op);
            require(low.transaction != TransactionOutcome::committed,
                    "X7 search: a one-byte open() bound limit cannot commit");
            while (hi - lo > 1) {
                const auto mid = lo + (hi - lo) / 2;
                const auto o = store->admit_body(body, limits(mid), {}, op);
                if (o.transaction == TransactionOutcome::committed) {
                    hi = mid;
                    store = std::make_unique<Store>(spec);
                } else {
                    lo = mid;
                }
            }
            const auto before = store->seal();
            const auto o = store->admit_body(body, limits(hi - 1), {}, op);
            require(o.error == WorkError::resource_limit &&
                        o.transaction == TransactionOutcome::rolled_back,
                    QString("X7: resource_limit with known rollback (error %1, transaction %2)")
                        .arg(int(o.error))
                        .arg(int(o.transaction)));
            require(store->seal() == before, "X7: the store file is unchanged");
        });
    }
    void x08_readback_differs() {
        row([] {
            Store store;
            const auto before = store.seal();
            Hooks hooks;
            hooks.before_readback = [](const SqliteWorkSession &s) {
                (void)s.execute({"UPDATE main.subathon_clock_evidence SET document=? WHERE "
                                 "revision=2 AND ordinal=3",
                                 {QByteArray(262'144, 'z')}});
            };
            const auto o = store.admit_body(body_of(524'288), StorageLimits{}, hooks);
            expect_refused(o, Step::l7, before, store.seal(), "X8: refused before COMMIT");
            require(o.transaction == TransactionOutcome::rolled_back, "X8: known rollback");
        });
    }
    void x09_second_kind1_same_episode_ref() {
        row([] {
            Store store;
            expect_committed(store.admit_body(body_of(1000)), "X9 setup admission");
            const auto episode = *store.at(2, 1);
            const auto before = store.seal();
            const auto result = attempt(store, [&](const SqliteWorkSession &s) {
                (void)s.execute({"INSERT INTO main.subathon_clock_evidence VALUES(9,1,1,?,?,?,?,?,"
                                 "0,NULL,NULL,?,NULL,NULL,NULL,NULL,NULL,NULL,NULL,1,?)",
                                 {episode.installation, episode.timer, episode.lineage,
                                  episode.base, episode.configuration, episode.episode_ref,
                                  QByteArray("\x00\x00\x00\x00\x01\x01", 6)}});
            });
            require(result.error == WorkError::sql_failure &&
                        result.transaction == TransactionOutcome::rolled_back,
                    "X9: the unique index refuses with an SQL error and known rollback");
            require(store.seal() == before, "X9: the store file is unchanged");
        });
    }
    void x10_contribution_after_admission() {
        row([] {
            Store store;
            expect_committed(store.admit_body(body_of(262'140)), "X10 setup (X3) admission");
            const auto admitted = store.slot();
            HeadSpec next;
            next.token = "B";
            next.timer.main_remaining_ms = 599'000;
            follow_head_move(store, next, {"S", "F1"});
            const auto root = store.at(4, 0);
            const auto slot = store.slot();
            require(root && root->member_count == 1 && root->base == "B",
                    "X10: main's follow appends root r+3 with member_count 1");
            require(slot.generation == 4 && slot.revision == 4 && slot.pending_revision == 2 &&
                        slot.pending_ordinal == 1 && slot.document == admitted.document &&
                        slot.base == "B",
                    "X10: the follow keeps the pending pair (r+1, 1) and the slot document");
        });
    }

    // ---- §8 V2-V4 on synthetic episodes (restore takes the reload path) ----
    void x11_x4_without_page_2() {
        row([] {
            Store store;
            expect_committed(store.admit_body(body_of(524'288)), "X11 setup (X4)");
            store.exec("DELETE FROM subathon_clock_evidence WHERE revision=2 AND ordinal=3");
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v2, sd::KeyedW6::w6_4, before, store.seal(),
                           "X11");
        });
    }
    void x12_x4_plus_page_3() {
        row([] {
            Store store;
            expect_committed(store.admit_body(body_of(524'288)), "X12 setup (X4)");
            store.exec("INSERT INTO subathon_clock_evidence SELECT revision,4,kind,"
                       "installation_ref,timer_ref,lineage_ref,base_token,configuration_ref,"
                       "ledger_revision,operation_scope,operation_ref,episode_ref,schedule_id,"
                       "nominal_ms,fold_run,member_count,link_revision,link_ordinal,3,"
                       "format_version,X'00' FROM subathon_clock_evidence WHERE revision=2 AND "
                       "ordinal=3");
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v2, sd::KeyedW6::w6_4, before, store.seal(),
                           "X12");
        });
    }
    void x13_x5_page_3_renumbered_4() {
        row([] {
            Store store;
            expect_committed(store.admit_body(body_of(524'289)), "X13 setup (X5)");
            store.exec("UPDATE subathon_clock_evidence SET page_no=4 WHERE revision=2 AND "
                       "ordinal=4");
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v2, sd::KeyedW6::w6_4, before, store.seal(),
                           "X13");
        });
    }
    void x14_header_total_above_maximum() {
        row([] {
            Store store;
            const auto body = body_of(524'288);
            expect_committed(store.admit_body(body), "X14 setup (X4)");
            store.exec(
                "UPDATE subathon_clock_evidence SET document=? WHERE revision=2 AND ordinal=1",
                {chunked_document(25'301'650, 97, sha256(body))});
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v2, sd::KeyedW6::w6_4, before, store.seal(),
                           "X14");
        });
    }
    void x15_chunked_header_total_262139() {
        row([] {
            Store store;
            const auto body = body_of(262'140);
            expect_committed(store.admit_body(body), "X15 setup (X3)");
            store.exec(
                "UPDATE subathon_clock_evidence SET document=? WHERE revision=2 AND ordinal=1",
                {chunked_document(262'139, 1, sha256(body))});
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v2, sd::KeyedW6::w6_4, before, store.seal(),
                           "X15");
        });
    }
    void x16_inline_parent_with_page() {
        row([] {
            Store store;
            expect_committed(store.admit_body(body_of(1000)), "X16 setup (X1)");
            store.exec("INSERT INTO subathon_clock_evidence SELECT revision,2,7,installation_ref,"
                       "timer_ref,lineage_ref,base_token,configuration_ref,ledger_revision,NULL,"
                       "NULL,NULL,NULL,NULL,NULL,NULL,2,1,1,1,X'01' FROM "
                       "subathon_clock_evidence WHERE revision=2 AND ordinal=1");
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v2, sd::KeyedW6::w6_4, before, store.seal(),
                           "X16");
        });
    }
    void x17_x4_page_1_short() {
        row([] {
            Store store;
            const auto body = body_of(524'288);
            expect_committed(store.admit_body(body), "X17 setup (X4)");
            store.exec(
                "UPDATE subathon_clock_evidence SET document=? WHERE revision=2 AND ordinal=2",
                {body.first(262'143)});
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v3, sd::KeyedW6::w6_4, before, store.seal(),
                           "X17");
        });
    }
    void x18_x4_page_2_other_base() {
        row([] {
            Store store;
            expect_committed(store.admit_body(body_of(524'288)), "X18 setup (X4)");
            store.exec("INSERT INTO subathon_app_states SELECT X'5a',format_ref,document,"
                       "configuration_ref,lifecycle,phase,main_remaining_ms,grace_remaining_ms,"
                       "awaiting_confirmation,time_debt_ms,balance_count FROM "
                       "subathon_app_states WHERE token=X'41'");
            store.exec("UPDATE subathon_clock_evidence SET base_token=X'5a' WHERE revision=2 AND "
                       "ordinal=3");
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v3, sd::KeyedW6::w6_4, before, store.seal(),
                           "X18");
        });
    }
    void x19_x4_page_byte_flipped() {
        row([] {
            Store store;
            auto body = body_of(524'288);
            expect_committed(store.admit_body(body), "X19 setup (X4)");
            auto page = body.mid(262'144);
            page[1000] = char(page[1000] ^ 0x01);
            store.exec(
                "UPDATE subathon_clock_evidence SET document=? WHERE revision=2 AND ordinal=3",
                {page});
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v4, sd::KeyedW6::w6_4, before, store.seal(),
                           "X19");
        });
    }

    // ---- §8 V5-V8 on real episodes ----
    void x20a_presence_byte_2() {
        row([] {
            Store store;
            admit(store);
            auto body = stored_body(store);
            require(body[hard_end_at] == '\0', "X20a fixture: the hard-end presence byte is 0");
            body[hard_end_at] = '\2';
            store_body(store, body);
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v5, sd::KeyedW6::w6_4, before, store.seal(),
                           "X20a");
        });
    }
    void x20b_trailing_byte() {
        row([] {
            Store store;
            admit(store);
            store_body(store, stored_body(store) + QByteArray(1, '\0'));
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v5, sd::KeyedW6::w6_4, before, store.seal(),
                           "X20b");
        });
    }
    void x20c_li_one_short() {
        row([] {
            Store store;
            admit(store);
            auto body = stored_body(store);
            put_u32(body, 1, u32_at(body, 1) - 1);
            store_body(store, body);
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v5, sd::KeyedW6::w6_4, before, store.seal(),
                           "X20c");
        });
    }
    void x21_mask_bit_6() {
        row([] {
            Store store;
            admit(store);
            auto body = stored_body(store);
            body[mask_at] = char(quint8(body[mask_at]) | 0x40);
            store_body(store, body);
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v5, sd::KeyedW6::w6_4, before, store.seal(),
                           "X21");
        });
    }
    void x22_preview_version_2() {
        row([] {
            Store store;
            admit(store);
            auto body = stored_body(store);
            const auto record = record_at(body);
            put_u32(body, record + 40, 2);
            body.replace(record + 4, 32, sha256(body.mid(record + 40)));
            store_body(store, body);
            const auto before = store.seal();
            const auto o = store.restore({});
            expect_blocked(o, Step::v6, sd::KeyedW6::w6_4, before, store.seal(), "X22");
            require(o.replay == core::RecoveryKeyedReplayRefusal::UnknownVersion,
                    "X22: UnknownVersion");
        });
    }
    void x23_record_ref_not_preview_hash() {
        row([] {
            Store store;
            admit(store);
            auto body = stored_body(store);
            const auto record = record_at(body);
            body[record + 4] = char(body[record + 4] ^ 0x01);
            store_body(store, body);
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v7, sd::KeyedW6::w6_4, before, store.seal(),
                           "X23");
        });
    }
    void x24_other_record_hashes_recomputed() {
        row([] {
            Store store;
            admit(store);
            auto body = stored_body(store);
            const auto record = record_at(body);
            // Preview delivery_basis_ref "B" (after its version and length) becomes "Z".
            require(body[record + 48] == 'B', "X24 fixture: preview delivery_basis_ref is B");
            body[record + 48] = 'Z';
            body.replace(record + 4, 32, sha256(body.mid(record + 40)));
            store_body(store, body);
            const auto before = store.seal();
            const auto o = store.restore({});
            expect_blocked(o, Step::v8, sd::KeyedW6::w6_4, before, store.seal(), "X24");
            require(o.replay == core::RecoveryKeyedReplayRefusal::RecordMismatch,
                    "X24: RecordMismatch");
        });
    }
    void v7_episode_ref_mismatch() {
        row([] {
            Store store;
            admit(store);
            store.exec("UPDATE subathon_clock_evidence SET episode_ref=? WHERE revision=2 AND "
                       "ordinal=1",
                       {sha256("other")});
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v7, sd::KeyedW6::w6_4, before, store.seal(),
                           "§16 V7 episode_ref");
        });
    }
    void v7_facts_bundle_ref_mismatch() {
        row([] {
            Store store;
            admit(store);
            auto body = stored_body(store);
            require(u32_at(body, facts_ref_at - 4) == 32, "Fixture: facts ref of 32 bytes");
            body[facts_ref_at] = char(body[facts_ref_at] ^ 0x01);
            store_body(store, body);
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v7, sd::KeyedW6::w6_4, before, store.seal(),
                           "§16 V7 facts_bundle_ref");
        });
    }
    void v7_checkpoint_ref_not_below() {
        row([] {
            Store store;
            admit(store);
            auto body = stored_body(store);
            require(u32_at(body, checkpoint_ref_at - 4) == 16 &&
                        body.mid(checkpoint_ref_at, 16) == be64(1) + be64(1),
                    "Fixture: checkpoint_ref names S(1, 1)");
            body.replace(checkpoint_ref_at, 16, be64(2) + be64(2));
            // R3: facts_bundle_ref is the SHA-256 of the input with an empty facts ref.
            const auto length = qsizetype(u32_at(body, 1));
            auto empty = body.mid(input_at, length);
            empty.replace(facts_ref_at - 4 - input_at, 36, be32(0));
            body.replace(facts_ref_at, 32, sha256(empty));
            store_body(store, body);
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v7, sd::KeyedW6::w6_4, before, store.seal(),
                           "§16 V7 checkpoint_ref");
        });
    }

    // ---- W6 ----
    void x27_lost_ack_reopen_new_closure() {
        row([] {
            Store store;
            const auto lost =
                store.restore({}, {"S", "R1"}, {}, {},
                              subathon::server::testing::WorkControlFault::lose_next_commit_ack);
            require(lost.transaction == TransactionOutcome::outcome_unknown &&
                        lost.error == WorkError::uncertain_outcome,
                    "X27: outcome_unknown with uncertain_outcome");
            store.restart();
            const auto rows = store.evidence_count();
            const auto before = store.seal();
            for (int reopen = 0; reopen < 2; ++reopen) {
                const auto o = store.restore({});
                expect_committed(o, "X27 reopen");
                require(!o.admitted && o.episode && o.episode->pair == sd::KeyedPair{2, 1} &&
                            o.review_hold,
                        "X27: V1-V8 pass and the Review wait returns for (r+1, 1)");
                require(store.evidence_count() == rows && store.seal() == before,
                        "X27: the reopen writes no evidence row");
            }
        });
    }
    void x28_lost_ack_reopen_old_closure() {
        row([] {
            Store store;
            Store old(store);
            const auto lost =
                store.restore({}, {"S", "R1"}, {}, {},
                              subathon::server::testing::WorkControlFault::lose_next_commit_ack);
            require(lost.transaction == TransactionOutcome::outcome_unknown,
                    "X28: outcome_unknown");
            const auto o = admit(old);
            const auto slot = old.slot();
            require(o.episode->pair == sd::KeyedPair{2, 1} && slot.generation == 3 &&
                        slot.revision == 3 && slot.pending_revision == 2,
                    "X28: a new episode at the next revisions as in X3");
        });
    }
    void x29_lost_ack_copy_without_page_2() {
        row([] {
            Store store;
            Facts facts;
            facts.large_schedules = 128;
            const auto lost =
                store.restore(facts, {"S", "R1"}, {}, {},
                              subathon::server::testing::WorkControlFault::lose_next_commit_ack);
            require(lost.transaction == TransactionOutcome::outcome_unknown,
                    "X29: outcome_unknown");
            store.restart();
            const auto page2 = store.at(2, 3, false);
            require(page2 && page2->kind == 7 && page2->page_no == 2,
                    "X29 fixture: the committed episode has a page 2");
            store.exec("DELETE FROM subathon_clock_evidence WHERE revision=2 AND ordinal=3");
            const auto before = store.seal();
            expect_blocked(store.restore(facts), Step::v2, sd::KeyedW6::w6_4, before, store.seal(),
                           "X29");
        });
    }

    // ---- §16 obligations ----
    void l4_pending_pair_and_recovery_review() {
        row([] {
            Store store;
            admit(store);
            auto held = store.spec().slot;
            held.mask |= 0x10;
            held.frontier = 12'000; // P4: the restart UTC of a closure
            const auto slot = store.slot();
            require(slot.pending_revision == 2 && slot.pending_ordinal == 1 &&
                        slot.document == slot_document(held),
                    "L4: the pending pair and the RecoveryReview bit (bit 4) are set together");
        });
    }
    void s2_body_above_maximum() {
        row([] {
            Store store;
            const auto before = store.seal();
            const auto o = store.admit_body(body_of(sd::keyed_episode_body_max + 1));
            expect_refused(o, Step::s2, before, store.seal(), "S2: refused before any SQL");
        });
    }
    void a1_pending_pair_present() {
        row([] {
            Store store;
            admit(store);
            const auto before = store.seal();
            expect_refused(store.admit_body(body_of(1000)), Step::a1_pending, before, store.seal(),
                           "A1 with a pending pair");
        });
    }
    void a1_generation_at_limit() {
        row([] {
            Store store;
            store.exec("UPDATE subathon_clock_checkpoint SET generation=?", {max_counter - 1});
            const auto before = store.seal();
            const auto o = store.restore({});
            expect_refused(o, Step::a1_limit, before, store.seal(), "A1 at g = max - 1");
            require(o.error == WorkError::resource_limit, "A1: resource_limit before any write");
        });
    }
    void a1_revision_at_limit() {
        row([] {
            Store store;
            const auto r = max_counter - 1;
            store.exec("INSERT INTO subathon_clock_evidence VALUES(?,0,0,X'49',X'54',X'4c',X'41',"
                       "X'4b',0,X'53',X'4d',NULL,NULL,NULL,NULL,1,NULL,NULL,NULL,1,?)",
                       {r, root_document("S", "M", "A", "A", {r - 1, r - 1, r, r})});
            store.exec("UPDATE subathon_clock_checkpoint SET generation=?,revision=?", {r, r});
            const auto before = store.seal();
            const auto o = store.restore({});
            expect_refused(o, Step::a1_limit, before, store.seal(), "A1 at r = max - 1");
            require(o.error == WorkError::resource_limit, "A1: resource_limit before any write");
        });
    }

    // ---- C1a §1, advisor 835.16: kinds 3-6 refuse visibly ----
    // Each input is valid for core and admitted by C1's restore without the refusal; it needs a
    // kind 3-6 row that C2 (#1308) would read or write. Schedules alone stay admitted (X29).
    void c2_delivered_key() {
        row([] {
            Facts facts; // no zone: core's schedule Coverage is unavailable, the hold is Review
            facts.schedule_at = 10'000;
            facts.delivered = {key_a};
            facts.retained_keys = 1;
            expect_c2_unavailable(facts, "835.16: a delivered #720 key (kind 3)");
        });
    }
    void c2_retained_key() {
        row([] {
            Facts facts; // expired at 7,000, before the checkpoint: no Schedule pause at the cut
            facts.retained = {{"A", key_a, {5'000, 7'000}, std::nullopt}};
            facts.retained_keys = 1;
            expect_c2_unavailable(facts, "835.16: a retained #720 key (kind 3)");
        });
    }
    void c2_retained_stop() {
        row([] {
            Facts facts;
            facts.retained = {{"A", key_a, {5'000, 70'000}, core::RecoveryUtcInstant{7'000}}};
            facts.retained_keys = 1;
            expect_c2_unavailable(facts, "835.16: a retained #720 stop (kind 4)");
        });
    }
    void c2_retained_keys_outside_input() {
        row([] {
            Facts facts; // stopped, expired, replay-only or demoted keys (kinds 3, 4, 6)
            facts.retained_keys = 3;
            expect_c2_unavailable(facts, "835.16: retained_delivery_keys above 0");
        });
    }
    void c2_zone_selects_new_key() {
        row([] {
            Facts facts; // the zone binds an epoch (kind 5) and selects key 10,000 in the gap
            facts.schedule_at = 10'000;
            facts.zone = true;
            expect_c2_unavailable(facts, "835.16: a zone that selects a new #720 key (kind 5)");
        });
    }
    void c2_no_review_restore() {
        row([] {
            Facts facts; // Freeze selects no Review hold; C2 would fence the key (kind 3)
            facts.policy = core::DowntimePolicy::Freeze;
            facts.schedule_at = 10'000;
            facts.delivered = {key_a};
            facts.retained_keys = 1;
            expect_c2_unavailable(facts, "835.16: a delivered key on the no-Review path");
        });
    }
};

QTEST_GUILESS_MAIN(Storage041Admission)
#include "admission_tests.moc"
