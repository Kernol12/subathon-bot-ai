// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #949 head-writer fixture (advisor 949.1 Q1, 949.2). One populated held-refund store,
// built as STORAGE-036's F1 family (storage_036/reader_stores.hpp:689-750) and carried at
// v21 to "ready to resolve": the ordinary hold is closed by the linked resolution and the
// timer is Finished, because the 867.5 probe refuses Active predecessors. The stopped store
// is then advanced by the shipped paths to v22, v23 and v25 (head, no slot). A slotted
// variant adds one slot and its kind-0 root on a separate connection. Every slot and root
// literal is encoded here field by field from the contract, never read from product output.
// T2 (H2) reuses this fixture.
#include "../storage_035/successor_support.hpp"
#include "../storage_036/reader_stores.hpp"
#include "sqlite_clock_follow_p.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>

namespace head_writers {
namespace s35 = storage_035_fixture;
using s3::blob;
using s3::integer;
using s3::sql_null;

inline constexpr qint64 max_counter = std::numeric_limits<qint64>::max();

// Big-endian fixed-width integer, written byte by byte.
inline void put_be(QByteArray &out, quint64 value, int bytes) {
    for (int shift = (bytes - 1) * 8; shift >= 0; shift -= 8)
        out.append(char((value >> shift) & 0xff));
}

// The kind-0 root document of r5 (#834 contract, as carried by PR #1003 "Governed stage"),
// laid out as the reviewed literals storage_003/structural_fixture.hpp:61-67:
//   0x00 | u32 BE body length | body,
//   body = 0x01 | four u32-BE-length-prefixed refs (operation scope, operation ref,
//          before token, after token) | four u64 BE counters (g, r, g+1, r+1).
// initTestCase checks this encoder against seed_root and applied_root.
inline QByteArray root_document(const QByteArray &scope, const QByteArray &ref,
                                const QByteArray &before, const QByteArray &after,
                                std::array<qint64, 4> counters) {
    QByteArray body(1, '\1');
    for (const auto *part : {&scope, &ref, &before, &after}) {
        put_be(body, quint64(part->size()), 4);
        body.append(*part);
    }
    for (const auto counter : counters)
        put_be(body, quint64(counter), 8);
    QByteArray document(1, '\0');
    put_be(document, quint64(body.size()), 4);
    return document + body;
}

// Advisor 949.4 (revised baseline): the slot and its roots carry the fixture principal's
// installation "install" (sqlite_financial_refunds_fixture.hpp:29), not "I", so that #834
// correction 03's typed check binds them. Old: the reviewed s3::slot_document, installation
// ref "I" (00000001 49); roots installation_ref "I". New: the same bytes with only the
// installation field replaced, encoded field by field below; roots installation_ref "install".
inline const QByteArray installation_ref = QByteArrayLiteral("install");
inline const QByteArray slot_document =
    QByteArray::fromHex("00"                       // form 0
                        "00000007" "696e7374616c6c" // installation: length 7, "install"
                        "00000001" "54"             // timer "T" (unchanged from here on)
                        "00000001" "4c"             // lineage "L"
                        "0000000150000000014f00000001430000000156"
                        "010000000000000000010000000000000000"
                        "0100000000000000000000");

// One subathon_clock_checkpoint row in the v22 column order
// (server/src/sqlite_v22_catalog.cpp:458-459).
inline SqlRow slot_row(const QByteArray &base, const QByteArray &configuration, qint64 generation,
                       qint64 revision, qint64 main, qint64 grace) {
    return {integer(1),          // singleton = 1 (CHECK(singleton=1))
            blob(base),          // base_token = the current head token (deferred FK to the head)
            blob(configuration), // configuration_ref = the head state's configuration
            integer(1),          // format_version = 1 (CHECK format_version=1)
            integer(generation), // generation g > 0
            integer(revision),   // revision r, 0 < r <= g
            integer(0),          // root_ordinal = 0 (CHECK root_ordinal=0)
            sql_null(),          // pending_revision: no pending pair
            sql_null(),          // pending_ordinal
            integer(main),       // main_ms = the head timer's Main (r5: Main/Grace equal the head)
            integer(grace),      // grace_ms = the head timer's Grace
            integer(1000),       // cadence_ms > 0, kept by every follow (r5)
            integer(0),          // ledger_revision >= 0, kept by every follow (r5)
            blob(slot_document)}; // 949.4: the reviewed slot bytes with installation "install"
}

// One kind-0 subathon_clock_evidence row in the v22 column order (sqlite_v22_catalog.cpp:460-461),
// with the nullable columns of structural_fixture.hpp:96-103.
inline SqlRow root_row(qint64 revision, const QByteArray &base, const QByteArray &configuration,
                       const QByteArray &scope, const QByteArray &ref, const QByteArray &document) {
    return {integer(revision), // revision = the slot's revision r
            integer(0),        // ordinal = 0 (kind 0 requires ordinal 0)
            integer(0),        // kind = 0, the root
            blob(installation_ref), // 949.4 (was "I"): equal to the slot document's (corr. 03)
            blob("T"),         // timer_ref, equal to the slot document's
            blob("L"),         // lineage_ref, equal to the slot document's
            blob(base),        // base_token = the head the root's transition ends at
            blob(configuration),
            integer(0),        // ledger_revision, the slot's
            blob(scope),       // operation_scope of the operation that moved the head
            blob(ref),         // operation_ref
            sql_null(), sql_null(), sql_null(), sql_null(), // episode, schedule, nominal, fold
            integer(1),                                     // member_count = 1 for kind 0
            sql_null(), sql_null(), sql_null(),             // link revision/ordinal, page
            integer(1),                                     // format_version = 1
            blob(document)};
}

// What a store looked like before a call, read on a stopped store by an independent reader.
struct Cut {
    SqlRows head, slot, evidence, resolutions;
    bool operator==(const Cut &) const = default;
};
inline Cut cut(const s3::DisposableFile &file) {
    return {s3::read_stopped(file, "SELECT singleton,token FROM subathon_app_head", 2),
            s3::read_stopped(file, "SELECT * FROM subathon_clock_checkpoint", 2),
            s3::read_stopped(file,
                             "SELECT * FROM subathon_clock_evidence ORDER BY revision,ordinal", 8),
            s3::read_stopped(file, "SELECT * FROM subathon_financial_resolutions", 8)};
}

// The head token and its state's configuration, Main and Grace (stopped store).
struct Head {
    QByteArray token, configuration;
    qint64 main{}, grace{};
};
inline Head head_of(const s3::DisposableFile &file) {
    const auto rows = s3::read_stopped(
        file,
        "SELECT h.token,s.configuration_ref,s.main_remaining_ms,s.grace_remaining_ms "
        "FROM subathon_app_head h JOIN subathon_app_states s ON s.token=h.token",
        2);
    require(rows.size() == 1, "One head with its state");
    return {rows[0][0].toByteArray(), rows[0][1].toByteArray(), rows[0][2].toLongLong(),
            rows[0][3].toLongLong()};
}

// Fixture edits to the slotted store. Each one names the r5 refusal it provokes.
struct Seed {
    qint64 main_drift{0};  // RF-1: slot Main differs from the head's
    // RF-2 (correction 4): the slot has no root of its own. With FK checks on, the slot's
    // FOREIGN KEY(revision,root_ordinal) (sqlite_v22_catalog.cpp:458-459) requires an evidence
    // row there, so the kind-0 root at the slot's revision sits on another existing state
    // (its own token and configuration, FK to subathon_app_states, :460-461) instead.
    bool foreign_root{false};
    bool exhausted{false}; // RF-3: g = r = 2^63-1
};

// Writes S(1,1) over the current head and its kind-0 root at revision 1, as W1 seeds them
// (seed_root: before = after = the head, counters 0,0,1,1; operation S/J).
inline void seed_slot(const s3::DisposableFile &file, Seed seed = {}) {
    const auto h = head_of(file);
    const qint64 r = seed.exhausted ? max_counter : 1;
    const std::array<qint64, 4> counters{r - 1, r - 1, r, r};
    auto base = h.token, configuration = h.configuration;
    if (seed.foreign_root) {
        const auto other = s3::read_stopped(
            file, "SELECT token,configuration_ref FROM subathon_app_states ORDER BY token", 64);
        const auto at = std::ranges::find_if(other, [&](const auto &row) {
            return row[0].toByteArray() != h.token;
        });
        require(at != other.end(), "RF-2: the store holds another state");
        base = (*at)[0].toByteArray();
        configuration = (*at)[1].toByteArray();
    }
    const auto root = root_row(r, base, configuration, "S", "J",
                               root_document("S", "J", base, base, counters));
    const auto slot = slot_row(h.token, h.configuration, r, r, h.main + seed.main_drift, h.grace);
    detached(file.path(), [&](QSqlQuery &q) {
        require(q.exec("PRAGMA foreign_keys=ON") && q.exec("BEGIN"), "Begin the fixture slot");
        const auto insert = [&](const char *table, const SqlRow &row) {
            QStringList marks;
            for (qsizetype i = 0; i < row.size(); ++i)
                marks << "?";
            require(q.prepare(QString("INSERT INTO %1 VALUES(%2)").arg(table, marks.join(','))),
                    "Prepare a fixture row");
            for (const auto &value : row)
                q.addBindValue(value);
            require(q.exec() && q.numRowsAffected() == 1, QString("Insert into ") + table);
        };
        insert("subathon_clock_evidence", root);
        insert("subathon_clock_checkpoint", slot);
        require(q.exec("COMMIT"), "Commit the fixture slot");
    });
}

// One writer unit. `returned` records whether the stage came back before COMMIT, which
// separates a refusal inside the stage (r5) from a failure at COMMIT (867.1).
struct Outcome {
    SqliteWorkResult result;
    bool returned{false};
    std::optional<FinancialWorkReply> reply;
};
template <class Stage> Outcome attempt(SqliteWriter &writer, Stage stage) {
    Outcome out;
    out.result = qt_test_support::run_work(
        writer,
        [&](auto context) -> QVariant {
            const auto s = context.begin();
            out.reply = stage(s);
            out.returned = true;
            s.commit();
            return 1;
        },
        10000);
    return out;
}

inline QString describe(const Outcome &o) {
    return QString(" (transaction %1, error %2, returned %3)")
        .arg(int(o.result.transaction))
        .arg(int(o.result.error))
        .arg(int(o.returned));
}

// The writer still serves an ordinary unit after a failed one.
inline void expect_reusable(SqliteWriter &writer) {
    const auto read = attempt(writer, [](const auto &s) {
        require(SqliteApplicationBundleStore(s).read_state().has_value(), "Head reads back");
        return FinancialWorkReply{};
    });
    require(read.result.transaction == TransactionOutcome::committed, "The writer is reusable");
}

// The held-refund family: the fixture that owns the hold and the authority, the H1
// command, and the stopped slotless stores at v22, v23 and v25.
struct Family {
    MigrationResult advance_report;
    std::unique_ptr<live::Fixture> fin;
    std::optional<FinancialTimerCommand> closure;
    Owned u22, u23, u25;

    void build() {
        // Steps of reader_stores.hpp:690-728 and :738-741 (F1, then F2's linked resolution).
        const live::OriginalCredit credited{
            .amount = "10", .requested = 10, .main = 10, .cap_tail = 0, .score = 100, .count = 8};
        fin = std::make_unique<live::Fixture>(credited);
        auto &file = fin->file;
        report(migrate(*file.writer,
                       {MigrationMode::advance, connector_intake_repository_manifest(), {}, {}}),
               CatalogState::current, 20, 20, 1);
        reopen_financial(file, finance::limits());
        fin->main("active-main-two", 2);
        const auto original = fin->command("held-refund", "4", 0);
        const auto first = live::accepted(fin->refund(
            original,
            live::quote(
                0, 40, 100, false, live::time(0, {0, 0}, {4, 0}, finance::fraction(4), -4, 0),
                {live::link(finance::CK::score, 2, 2, 0, 0, 40, finance::fraction(2, 5), 40, false),
                 live::link(finance::CK::whole_count, 3, 3, 0, 0, 0, finance::fraction(2, 5),
                            finance::fraction(16, 5), false)})));
        const auto hold = live::require_hold(first, live::HoldReason::deficit, 1, -4, 0);
        const auto ordinary = file.detect(file.ordinary_detection("ordinary-mixed", false));
        const auto both = file.continuation("mixed-refused", hold, {ordinary, hold.locator});
        const ApplicationHoldResolutionBatch batch{
            "ordinary-clear",
            {file.cid},
            both.expected_active,
            {{ordinary.hold_ref, ordinary.version_ref, "v2", finance::document(), {}}},
            "tester",
            "ordinary-clear",
            "Independent ordinary acceptance",
            finance::document(),
            file.ordinary_link(false, ordinary)};
        advance_financial(file);
        require(file.run_reply([&](const auto &s) {
                        return stage_financial_aware_linked_resolution(s, batch);
                    }).disposition == finance::D::ordinary_resolved,
                "Linked resolution closes only the ordinary hold");
        fin->move("finish-for-w1",
                  {core::TimerLifecycle::Finished, core::CountdownPhase::Main, 0, 0, false});
        closure = file.continuation("financial-exact", hold, {hold.locator});

        const auto p = snapshot(file.path);
        u22 = copy_of(*p);
        advance_v22(*u22);
        u23 = copy_of(*u22);
        advance_v23(*u23);
        u25 = copy_of(*u23);
        SqliteWriter writer;
        require(writer.open(u25->path(), s3::setup_profile) == StorageError::none,
                "Open the v23 copy");
        advance_report = s35::advance(writer);
        s3::shutdown_writer(writer);
    }

    // A copy of `base`, slotted with `seed`; std::nullopt leaves it slotless.
    Owned store(const Owned &base, std::optional<Seed> seed = Seed{}) const {
        auto copy = copy_of(*base);
        if (seed)
            seed_slot(*copy, *seed);
        return copy;
    }

    // H1 through stage_financial_timer_resolution (the effect-port caller).
    FinancialWorkReply resolve_port(const SqliteWorkSession &s) {
        finance::Effects effects;
        return stage_financial_timer_resolution(s, *closure, fin->file.authority, effects);
    }
    // H1 through stage_live_financial_timer_resolution (the live caller).
    FinancialWorkReply resolve_live(const SqliteWorkSession &s) { return fin->stage(s, *closure); }
};

// T2 (H2, 949.2 Q3 (a)): a fresh live store whose timer is Finished before any refund, with a
// first-refund command made at v21 and the same shipped v22/v23/v25 advances. It reuses
// Family's members and store(); `closure` stays empty.
struct RefundFamily : Family {
    std::optional<FinancialRefundCommand> refund;
    // #1139 RP-h (C1139I-1): a second refund on the same payment (EUR 2.00, payment position 1,
    // as sqlite_live_financial_refunds_tests.cpp:601-606), its raw receipt taken at v21.
    std::optional<FinancialRefundCommand> second;

    // The first-refund quote for a Finished timer, derived from the refund contract, not from
    // the product. Original credit (below): EUR 10.00 that credited Main 10 ms, no debt
    // repayment (`repayment` 0) and no cap tail, score 100 and whole count 8.
    // Refund EUR 4.00, the first on the payment: fraction 4/10 = 2/5 (specification.md:298,
    // NUM-03 :923: proportional to the actually credited effects, cumulative entitlement).
    //  - money: previous 0, accepted 4 (40 tenths of 100), not full;
    //  - time (main_delta, request ordinal 1, basis position 0): exact 2/5 x 10 = 4 ms, all of
    //    it Main because there was no debt repayment (application-transaction-bundle-v1.md
    //    :294-297 simple no-debt case); cumulative {4, 0}, residual 0, request Main -4;
    //  - score (ordinal 2, source 2): exact 2/5 x 100 = 40, cumulative 40, residual 0;
    //  - whole count (ordinal 3, source 3): exact 2/5 x 8 = 16/5, but a whole count reverses
    //    only on a full refund (specification.md:298, :642; event-state-boundaries-v1.md:73),
    //    so cumulative 0 and residual 16/5.
    // A Finished timer does not change the entitlement; it only leaves the time effect
    // unapplied (the `finished` outcome).
    static FinancialEntitlement quote() {
        return live::quote(
            0, 40, 100, false, live::time(0, {0, 0}, {4, 0}, finance::fraction(4), -4, 0),
            {live::link(finance::CK::score, 2, 2, 0, 0, 40, finance::fraction(2, 5), 40, false),
             live::link(finance::CK::whole_count, 3, 3, 0, 0, 0, finance::fraction(2, 5),
                        finance::fraction(16, 5), false)});
    }

    // The second-refund quote, derived the same way. Refund EUR 2.00 after the accepted EUR
    // 4.00 (payment position 1): cumulative fraction (4 + 2)/10 = 3/5 over the previous 2/5.
    //  - money: previous 4 (40 tenths), accepted is cumulative, 4 + 2 = 6 (60 tenths; the
    //    writer's money_matches, sqlite_financial_refunds.cpp:491-495, and order_quote,
    //    sqlite_live_financial_refunds_tests.cpp:48-61, use the cumulative value), not full;
    //  - time (main_delta, request ordinal 1, basis position 1): exact 3/5 x 10 = 6 ms, all
    //    Main (no debt repayment); previous cumulative {4, 0} is the first refund's
    //    entitlement, which a Finished timer leaves unchanged; cumulative {6, 0}, residual 0,
    //    request Main 4 - 6 = -2;
    //  - score (ordinal 2, source 2, prior position 1): exact 3/5 x 100 = 60, prior 40,
    //    cumulative 60 (a further 20), residual 0;
    //  - whole count (ordinal 3, source 3, prior position 1): exact 3/5 x 8 = 24/5, still not
    //    a full refund, so prior 0, cumulative 0 and residual 24/5.
    static FinancialEntitlement second_quote() {
        return live::quote(
            40, 60, 100, false, live::time(1, {4, 0}, {6, 0}, finance::fraction(6), -2, 0),
            {live::link(finance::CK::score, 2, 2, 1, 40, 60, finance::fraction(3, 5), 60, false),
             live::link(finance::CK::whole_count, 3, 3, 1, 0, 0, finance::fraction(3, 5),
                        finance::fraction(24, 5), false)});
    }

    void build() {
        const live::OriginalCredit credited{
            .amount = "10", .requested = 10, .main = 10, .cap_tail = 0, .score = 100, .count = 8};
        fin = std::make_unique<live::Fixture>(credited);
        auto &file = fin->file;
        report(migrate(*file.writer,
                       {MigrationMode::advance, connector_intake_repository_manifest(), {}, {}}),
               CatalogState::current, 20, 20, 1);
        reopen_financial(file, finance::limits());
        fin->move("finish-before-refund",
                  {core::TimerLifecycle::Finished, core::CountdownPhase::Main, 0, 0, false});
        refund = fin->command("first-refund", "4", 0);
        second = fin->command("second-refund", "2", 1);
        advance_financial(file);

        const auto p = snapshot(file.path);
        u22 = copy_of(*p);
        advance_v22(*u22);
        u23 = copy_of(*u22);
        advance_v23(*u23);
        u25 = copy_of(*u23);
        SqliteWriter writer;
        require(writer.open(u25->path(), s3::setup_profile) == StorageError::none,
                "Open the v23 copy");
        advance_report = s35::advance(writer);
        s3::shutdown_writer(writer);
    }

    // H2 through stage_financial_refund (the effect-port caller).
    FinancialWorkReply accept_port(const SqliteWorkSession &s) {
        finance::Effects effects;
        return stage_financial_refund(s, *refund, quote(), fin->file.authority, effects);
    }
    // H2 through stage_live_financial_refund (the live caller).
    FinancialWorkReply accept_live(const SqliteWorkSession &s) {
        return fin->stage(s, *refund, quote());
    }

    // The second refund through the same caller, after the first. Its receipt and payment
    // position are fixed at v21; the expected head and contribution state are selected in the
    // staging session, as fin->command selects them (sqlite_financial_refunds_fixture.hpp
    // :521-545). The v21 selection would be the pre-first-refund head and refuse stale_state.
    FinancialWorkReply accept_second(const SqliteWorkSession &s, bool live) {
        const auto selected = SqliteApplicationBundleStore(s).read_inputs(
            finance::original_plan, ApplicationSubjectKind::contribution);
        require(selected.disposition == SqliteBundleInputDisposition::ready && selected.inputs &&
                    selected.inputs->current_contribution,
                "Select the current contribution and head for the second refund");
        auto command = *second;
        command.expected_state_token = selected.inputs->current_state.token;
        command.expected_contribution = selected.inputs->current_contribution->contribution.state;
        if (live)
            return fin->stage(s, command, second_quote());
        finance::Effects effects;
        return stage_financial_refund(s, command, second_quote(), fin->file.authority, effects);
    }
};

// H2's unchanged set: T1's cut plus the refund's own rows.
struct RefundCut {
    Cut base;
    SqlRows refunds, operations;
    bool operator==(const RefundCut &) const = default;
};
inline RefundCut refund_cut(const s3::DisposableFile &file) {
    return {cut(file), s3::read_stopped(file, "SELECT * FROM subathon_financial_refunds", 8),
            s3::read_stopped(file,
                             "SELECT operation_scope,operation_ref FROM subathon_app_operations "
                             "ORDER BY operation_scope,operation_ref",
                             64)};
}

} // namespace head_writers
