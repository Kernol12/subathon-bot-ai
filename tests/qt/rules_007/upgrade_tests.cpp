// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-007 examples C1-C43, C30b, C38b and A1 (776.33). Expected values come from
// docs/contracts/rule-chain-state-v1.md §7, r3 G1-G10 and specification v0.45.
// Part (a) target server_rules_007_upgrade (776.86): C15 and the #941 reader controls, C21.
#include "chain_state_cases.hpp"

namespace {
// The store is still `whole`: beside its writer, after the regular shutdown and after the restart.
// The shutdown moves what this writer `wrote` from the WAL to the main file; the rest stays equal,
// the lasting settings of the file included.
bool still(Scenario &s, decltype(picture({})) whole, [[maybe_unused]] bool wrote = false) {
    const bool open = picture(s.path()) == whole;
#ifdef SUBATHON_RULES_007_RELEASES
    const auto settings = [&s] {
        return Observer(s.path()).rows(
            "SELECT * FROM pragma_user_version,pragma_application_id,pragma_page_size");
    };
    const auto set = settings();
#endif
    s.host.reset();
    storage_003_fixture::shutdown_writer(*s.writer);
    QCoreApplication::processEvents();
    s.writer.reset();
    const auto now = picture(s.path());
#ifdef SUBATHON_RULES_007_RELEASES
    if (settings() != set)
        return false;
    if (wrote && now.files[1].isEmpty())
        whole.files = now.files;
#endif
    const bool stopped = now == whole;
    return s.restart() == ChainRefusal::none && open && stopped && picture(s.path()) == whole;
}
class RulesChainState : public QObject {
    Q_OBJECT
  private slots:
    void c15CatalogControls() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.host.reset();
        const auto whole = picture(s.path());
        const auto old =
            migrate(*s.writer, MigrationMode::inspect, FakeSuccessorCatalog::predecessor());
        QVERIFY(old.reason == per_list(MigrationReason::unsupported_catalog_format,
                                       MigrationReason::unsupported_version));
        QVERIFY(!old.report);
        // R1: a changed vN digest at vN's L2 position, presented to successor recognition on a
        // stopped copy (776.65; the runner refuses manifests past v22, sqlite_migrations.cpp:620).
        auto changed =
            s.successor.manifest({0,
                                  "rule-chain-state-changed",
                                  {"CREATE TABLE changed(x)"},
                                  {{"table", "changed", "changed", "CREATE TABLE changed(x)"}}});
        s.copy_store(s.path(), s.path() + ".changed");
        QVERIFY(FakeSuccessorCatalog::recognize(s.path() + ".changed", changed.steps.back()) ==
                MigrationReason::catalog_mismatch);
        // R2: one step above vN. The runner refuses any manifest longer than 22 steps before SQL
        // (sqlite_migrations.cpp:622-625), so `changed` (25 steps) is refused already.
        auto above = changed.steps.back();
        above.version += 1;
        above.id = "above-vn";
        changed.steps.append(above);
        changed.supported_starting_versions.append(above.version);
        const auto bytes = [&] { // R2: refused before SQL, so the store bytes are unchanged
            QFile file(s.path()), wal(s.path() + "-wal");
            return file.open(QIODevice::ReadOnly)
                       ? file.readAll() +
                             (wal.open(QIODevice::ReadOnly) ? wal.readAll() : QByteArray())
                       : QByteArray();
        };
        const auto before = bytes();
        QVERIFY(migrate(*s.writer, MigrationMode::advance, changed).reason ==
                MigrationReason::invalid_manifest);
        QVERIFY(!before.isEmpty() && bytes() == before);
        QVERIFY(still(s, whole));
        // #941 R1, R2, R4-R6 and the above-vN companion: c15Upgrade* (tests PR 2a, 776.68);
        // R3 and R7-R13: tests PR 2b. vN sits at the fixture list's L2 position (776.56).
        CHAIN_OK(s.restart());
    }
    void b3SelectsTheRules007FixtureList();
    // Tests PR 2a (776.68), defined below.
    void c15UpgradeR1WriterRecognizesVn();
    void c15UpgradeAboveVnRefusedBySuccessorAdmission();
    void c15UpgradeR2ClockStagingRefused();
    void c15UpgradeR4CallerManifestsRefused();
    void c15UpgradeR5ClockPredecessorReadersRefuse();
    void c15UpgradeR6PreOpenInspectionsRefuse();
    void c21aReceiptIntakeRefusesReservedOrigin();
    void c21bManagedReceiptWriteRefusesReservedOrigin();
    void c21cReferenceIntakeRefusesReservedOrigin();
    void c21dAstroAdapterSubmitsNoReservedOrigin();
    void c21eIntakeRetryOnInternalReceiptRefused();
    // Tests PR 2b (776.68), defined below.
    void c15UpgradeR3R7ToR13Readers_data();
    void c15UpgradeR3R7ToR13Readers();
    void k19VerifiedV24FalseAtFixtureHeads();
};
} // namespace

// B3 witness (K18, V776F-1). It is defined here, after every frozen case, so no frozen line
// moves. This executable links the real leaf under SUBATHON_SUCCESSOR_FIXTURE_CATALOG, so the
// selected list is the rules_007 fixture list (K19): the rates copy at v24 and fixture vN at
// v25. The production list fails it.
#include "sqlite_successor_catalog.hpp"
#include "successor/rule_chain_vn_ddl.hpp"

namespace {
void RulesChainState::b3SelectsTheRules007FixtureList() {
    namespace sd = subathon::server::detail;
#ifdef SUBATHON_RULES_007_RELEASES
    expect_rules_list();
#else
    const auto &list = sd::sqlite_successor_catalog();
    QCOMPARE(list.entries.size(), std::size_t{2});
    QVERIFY(list.entries.front().id == rules_007_successor::rates_copy_id);
    QCOMPARE(list.entries.front().version, sd::sqlite_v23_step_data().version + 1);
    QCOMPARE(list.entries.back().version, sd::sqlite_v23_step_data().version + 2);
    QVERIFY(list.entries.back().id == rules_007_successor::vn_id);
#endif
}
} // namespace

#include "../storage_035/w1_heads.hpp"
#include "chain_state_pr2a.hpp"

namespace {
// successor_refuses(), and the whole stopped store is as it was before its open. Then once more on
// a writer of its own: the same store beside it after the open and after the refusal, a journal
// included, and no completion through its shutdown.
bool refused_unchanged(const QString &path, MigrationAdmission expected) {
    const auto whole = picture(path);
    if (!successor_refuses(path, expected) || picture(path) != whole)
        return false;
    const auto calls = std::make_shared<int>(0);
    SqliteWriter writer;
    const bool open = writer.open(path, {}) == StorageError::none && picture(path) == whole;
    const auto admitted = sqlite_detail::testing::SuccessorAdvanceFixture::enqueue(
        writer, {}, [calls](MigrationResult) { ++*calls; });
    const bool refused = admitted.error == expected.error && admitted.reason == expected.reason &&
                         picture(path) == whole;
    s3::shutdown_writer(writer);
    QCoreApplication::processEvents();
    return open && refused && *calls == 0 && picture(path) == whole;
}
// #941 R1: open() recognizes head vN, governing: a governed batch commits, and a batch writing
// migration history is refused invalid_batch, which only a governing writer refuses (#943 E16;
// allowed_governing_sql, sqlite_writer.cpp:327-343, applied only when governing). A forged vN row
// (fixture ID, wrong digest) is refused by recognition: catalog_mismatch (#943 E10, §7.6).
void RulesChainState::c15UpgradeR1WriterRecognizesVn() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.host.reset();
    QCOMPARE(s.scalar("SELECT max(version) FROM subathon_migration_history"),
             per_list<qint64>(3, 25));
    bool v22 = true, v23 = true;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            v22 = sqlite_detail::CatalogWriterAccess::verified_v22(session);
            v23 = sqlite_detail::CatalogWriterAccess::verified_v23(session);
            return QVariant(1);
        },
        10000);
    QVERIFY(!v22 && !v23);
    (void)s3::owner_pragmas(*s.writer, {{"INSERT INTO rules007_jobs(job) VALUES (X'52')", {}}});
    QCOMPARE(s.scalar("SELECT count(*) FROM rules007_jobs WHERE job=X'52'"), qint64(1));
    const auto whole = picture(s.path());
    QVERIFY(s.writer->enqueue({{"INSERT INTO main.subathon_migration_history(version,migration_id,"
                                "content_sha256) VALUES (?,'fixture-rule-chain-above-v1',"
                                "zeroblob(32))",
                                {per_list<qint64>(4, 26)}}},
                              [](auto) {}) == StorageError::invalid_batch);
    QVERIFY(picture(s.path()) == whole);
    QCOMPARE(s.scalar("SELECT count(*) FROM subathon_migration_history WHERE version>?",
                      {per_list<qint64>(3, 25)}),
             qint64(0));
    QVERIFY(still(s, whole, true));
    QVERIFY(refused_unchanged(
        stopped_copy(s, ".forged",
                     QString("UPDATE subathon_migration_history SET content_sha256=zeroblob(32) "
                             "WHERE version=%1")
                         .arg(per_list(3, 25))),
        {StorageError::invalid_options, MigrationReason::catalog_mismatch}));
}
// 776.66b, after #943 E11: a history row vN + 1 beyond the fixture list. The successor
// admission refuses {invalid_options, unsupported_version} (#943 §7.6, "a head past the list").
void RulesChainState::c15UpgradeAboveVnRefusedBySuccessorAdmission() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.host.reset();
    QVERIFY(refused_unchanged(
        stopped_copy(
            s, ".above",
            QString("INSERT INTO subathon_migration_history(version,migration_id,content_sha256) "
                    "VALUES (%1,'fixture-rule-chain-above-v1',zeroblob(32))")
                .arg(per_list(4, 26))),
        {StorageError::invalid_options, MigrationReason::unsupported_version}));
}
// #941 R2: W1's clock initial staging (sqlite_application_bundle.cpp:124) needs verified_v22,
// so at vN it returns invalid_statement and writes no rows.
void RulesChainState::c15UpgradeR2ClockStagingRefused() {
    using namespace subathon::core;
    Scenario s;
    CHAIN_OK(s.vn());
    s.host.reset();
    const auto rows = [&] {
        return s.scalar("SELECT (SELECT count(*) FROM subathon_clock_checkpoint)+(SELECT count(*) "
                        "FROM subathon_app_states)+(SELECT count(*) FROM "
                        "subathon_retained_configurations)");
    };
    const auto before = rows();
    const auto whole = picture(s.path());
    std::optional<std::variant<SqliteBundleInitialDisposition, WorkError>> staged;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            const ApplicationStateSnapshot snapshot{
                "A", {"E", "active"},
                "W", {TimerLifecycle::Active, CountdownPhase::Main, 10000, 0, false},
                0,   {}};
            staged = sqlite_detail::stage_clock_checkpoint_initial(
                session, {{RetainedKind::configuration, "W"}, "configuration", {}}, snapshot,
                {"I", "T", "L", {"S", "J"}, 1000, 0, s3::slot_document, s3::seed_root});
            session.commit();
            return QVariant(1);
        },
        10000);
    QVERIFY(staged && std::get_if<WorkError>(&*staged) &&
            std::get<WorkError>(*staged) == WorkError::invalid_statement);
    QCOMPARE(rows(), before);
    QVERIFY(still(s, whole));
}
// #941 R4: caller v1-v23 and v1-vN manifests are refused at admission with
// {invalid_options, invalid_manifest} and no completion, in both modes. The
// canonical v22 inspect completes unsupported_version; the canonical v22 advance takes the
// dequeue refusal unsupported_version (sqlite_migrations.cpp:253-255). Nothing mutates.
// #738: on format 2 the callers bring the whole list, release 1 alone and the two long lists of
// format 1, and the inspect with v22 meets another format.
void RulesChainState::c15UpgradeR4CallerManifestsRefused() {
    Scenario s;
#ifndef SUBATHON_RULES_007_RELEASES
    // A real store of version 23 is one version past v22.
    const auto at_23 = migrate(*s.writer, MigrationMode::inspect, s3::compiled_successor());
    QVERIFY(at_23.reason == MigrationReason::unsupported_version && !at_23.report);
#endif
    CHAIN_OK(s.vn());
    s.host.reset();
    const auto before = store_bytes(s.path());
    const auto whole = picture(s.path());
    auto to_vn = FakeSuccessorCatalog::manifest(std::get<sqlite_detail::CompiledSuccessorCatalog>(
                                                    sqlite_detail::compiled_successor_catalog())
                                                    .manifest.steps.back());
    QCOMPARE(to_vn.steps.size(), per_list<qsizetype>(3, 25));
    auto to_v23 = to_vn; // v1-v23: without the rates copy and vN (K19)
    for (int i = 0; i < 2; ++i) {
        to_v23.steps.removeLast();
        to_v23.supported_starting_versions.removeLast();
    }
    std::vector<MigrationManifest> manifests{to_vn, to_v23};
#ifdef SUBATHON_RULES_007_RELEASES
    auto longer = s3::compiled_successor();
    for (int version = 23; version <= 25; ++version) {
        auto step = longer.steps.back();
        const auto table = QString("caller_%1").arg(version), sql = "CREATE TABLE " + table + "(x)";
        step.version = version;
        step.id = table;
        step.sql = {sql};
        step.expected_schema.append({"table", table, table, sql});
        longer.steps.append(step);
        longer.supported_starting_versions.append(version);
        if (version != 24)
            manifests.push_back(longer);
    }
#endif
    const auto completions = std::make_shared<int>(0);
    for (const auto mode : {MigrationMode::inspect, MigrationMode::advance}) {
        for (const auto &manifest : manifests) {
            const auto admitted =
                SqliteMigrationRunner::enqueue(*s.writer, s3::request(mode, manifest),
                                               [completions](MigrationResult) { ++*completions; });
            QVERIFY(admitted.error == StorageError::invalid_options &&
                    admitted.reason == MigrationReason::invalid_manifest);
        }
        QCoreApplication::processEvents();
        QCOMPARE(*completions, 0);
        QVERIFY(migrate(*s.writer, mode, s3::compiled_successor()).reason ==
                (mode == MigrationMode::inspect
                     ? per_list(MigrationReason::unsupported_catalog_format,
                                MigrationReason::unsupported_version)
                     : MigrationReason::unsupported_version));
    }
    // The canonical v22 advance is admitted, and its one completion refuses.
    const auto dequeued = std::make_shared<std::vector<MigrationReason>>();
    const auto admitted = SqliteMigrationRunner::enqueue(
        *s.writer, s3::request(MigrationMode::advance, s3::compiled_successor()),
        [dequeued](MigrationResult r) { dequeued->push_back(r.reason); });
    QVERIFY(admitted.error == StorageError::none && admitted.reason == MigrationReason::none &&
            dequeued->empty());
    QVERIFY(QTest::qWaitFor([dequeued] { return !dequeued->empty(); }, 10000));
    QCoreApplication::processEvents();
    QVERIFY(*dequeued == std::vector{MigrationReason::unsupported_version});
    QVERIFY(store_bytes(s.path()) == before);
    QVERIFY(still(s, whole));
}
// #941 R5: the clock pre-open probe (v21 manifest, sqlite_clock_checkpoint.cpp:165-172) and the
// guarded clock advance (compiled v22 manifest) both refuse unsupported_version, unmutated; the
// advance refuses before changed_basis (storage_021/control_tests.cpp:1033-1043 precedent).
void RulesChainState::c15UpgradeR5ClockPredecessorReadersRefuse() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.host.reset();
    const auto copy = stopped_copy(s, ".stopped");
    const auto stopped = store_bytes(copy);
    const auto whole = picture(copy), open = picture(s.path());
    const auto probe = sqlite_detail::probe_clock_checkpoint_predecessor(copy, s3::setup_profile);
    QVERIFY(probe.disposition == sqlite_detail::ClockPreOpenResult::Disposition::unavailable &&
            probe.reason == per_list(MigrationReason::unsupported_catalog_format,
                                     MigrationReason::unsupported_version) &&
            !probe.witness);
    QVERIFY(store_bytes(copy) == stopped && picture(copy) == whole);
#ifndef SUBATHON_RULES_007_RELEASES
    // #738: a real store of version 22 is one version past v21, for the probe and for the runner.
    const s3::DisposableFile v22;
    storage_035_fixture::build_empty_v22(v22);
    const auto seal = v22.seal();
    const auto past =
        sqlite_detail::probe_clock_checkpoint_predecessor(v22.path(), s3::setup_profile);
    QVERIFY(past.disposition == sqlite_detail::ClockPreOpenResult::Disposition::unavailable &&
            past.reason == MigrationReason::unsupported_version && !past.witness &&
            v22.seal() == seal);
    SqliteWriter writer;
    QVERIFY(writer.open(v22.path(), s3::setup_profile) == StorageError::none);
    const auto at_22 = migrate(writer, MigrationMode::inspect, FakeSuccessorCatalog::predecessor());
    QVERIFY(at_22.reason == MigrationReason::unsupported_version && !at_22.report);
    s3::shutdown_writer(writer);
    QVERIFY(v22.seal() == seal);
#endif
    const auto before = store_bytes(s.path());
    auto result = std::make_shared<std::optional<sqlite_detail::ClockAdvanceResult>>();
    const auto admitted = sqlite_detail::enqueue_clock_checkpoint_advance(
        *s.writer, s3::request(MigrationMode::advance, s3::compiled_successor()),
        {sqlite_detail::clock_predecessor_version, sqlite_detail::ClockPredecessor::ready, "A",
         "K"},
        [result](sqlite_detail::ClockAdvanceResult r) { *result = std::move(r); });
    QVERIFY(admitted.error == StorageError::none && admitted.reason == MigrationReason::none);
    QVERIFY(QTest::qWaitFor([result] { return result->has_value(); }, 10000));
    QVERIFY((*result)->migration.reason == per_list(MigrationReason::unsupported_catalog_format,
                                                    MigrationReason::unsupported_version) &&
            (*result)->refusal == sqlite_detail::ClockAdvanceRefusal::none);
    QVERIFY(store_bytes(s.path()) == before);
    QVERIFY(still(s, open));
}
// #941 R6: inspect_v22_pre_open and the v23 inspection fixture refuse unsupported_version; the
// production inspect_v23_pre_open keeps resource_limit (sqlite_v23_rebuild.cpp:603-607).
void RulesChainState::c15UpgradeR6PreOpenInspectionsRefuse() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.host.reset();
    const auto copy = stopped_copy(s, ".stopped");
    const auto before = store_bytes(copy);
    const auto whole = picture(copy);
    const auto other_format =
        per_list(MigrationReason::unsupported_catalog_format, MigrationReason::unsupported_version);
    const auto reason = [](const auto &v) {
        return std::holds_alternative<MigrationReason>(v) ? std::get<MigrationReason>(v)
                                                          : MigrationReason::none;
    };
    QVERIFY(reason(sqlite_detail::inspect_v22_pre_open(copy, s3::setup_profile)) == other_format);
    QVERIFY(reason(sqlite_detail::testing::V23InspectionFixture::inspect(copy)) == other_format);
    QVERIFY(reason(sqlite_detail::inspect_v23_pre_open(copy, StorageLimits{})) ==
            MigrationReason::resource_limit);
    QVERIFY(store_bytes(copy) == before && picture(copy) == whole);
#ifdef SUBATHON_RULES_007_RELEASES
    // #738: the public entries refuse before they look at a file or a writer, and the admission
    // refuses a stopped store one version past the list.
    QVERIFY(reason(sqlite_detail::inspect_v23_pre_open(copy + ".absent", StorageLimits{})) ==
                MigrationReason::resource_limit &&
            !QFile::exists(copy + ".absent"));
    const auto open = picture(s.path());
    SqliteWriter closed;
    for (auto *writer : {&closed, s.writer.get()})
        storage_035_fixture::refuse(
            s.path(), {StorageError::invalid_options, MigrationReason::resource_limit},
            [&](auto done) { return sqlite_detail::enqueue_successor_advance(*writer, {}, done); });
    QVERIFY(still(s, open));
    QVERIFY(
        refused_unchanged(stopped_copy(s, ".past",
                                       "INSERT INTO subathon_migration_history VALUES "
                                       "(4,'unknown-future-head',zeroblob(32))"),
                          {StorageError::invalid_options, MigrationReason::unsupported_version}));
#endif
}

// C21 per §3.3 (a), one case per write path: receipt_intake.cpp:5 (C21a),
// sqlite_receipts.cpp:777-830 (C21b), reference_intake.cpp:280 (C21c) and
// streamelements_astro.hpp:44 (C21d).
void RulesChainState::c21aReceiptIntakeRefusesReservedOrigin() {
    Scenario s;
    CHAIN_OK(s.vn());
    const auto whole = picture(s.path());
    std::optional<SqliteReceiptInputError> refused;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            SqliteReceiptRepository repository(ctx);
            try {
                (void)ReceiptIntake(repository).ingest(Scenario::receipt("X", reserved));
            } catch (const SqliteReceiptInputFailure &failure) {
                refused = failure.error();
            }
            return QVariant(1);
        },
        10000);
    QVERIFY(refused == SqliteReceiptInputError::invalid_identity);
    QVERIFY(picture(s.path()) == whole);
    QCOMPARE(
        s.scalar("SELECT count(*) FROM subathon_receipts WHERE opaque_id=?", {QByteArray("id-X")}),
        0);
    QVERIFY(still(s, whole));
}
void RulesChainState::c21bManagedReceiptWriteRefusesReservedOrigin() {
    Scenario s;
    CHAIN_OK(s.vn());
    // 776.48: rejecting the reserved provider here is new behaviour that reuses the shipped
    // throw type. write_managed_receipt reaches owner.find_original
    // (sqlite_receipts.cpp:818-820), whose validate_identity (:215-216) throws invalid_identity
    // (:121-126, :109).
    const auto whole = picture(s.path());
    std::optional<SqliteReceiptInputError> refused;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            try {
                (void)write_managed_receipt(
                    session, Scenario::receipt("Y", reserved),
                    [](const auto &, const auto *) { return true; },
                    [](const auto &, auto, auto, auto) { return true; });
            } catch (const SqliteReceiptInputFailure &failure) {
                refused = failure.error();
            }
            return QVariant(1);
        },
        10000);
    QVERIFY(refused == SqliteReceiptInputError::invalid_identity);
    QVERIFY(picture(s.path()) == whole);
    QCOMPARE(
        s.scalar("SELECT count(*) FROM subathon_receipts WHERE opaque_id=?", {QByteArray("id-Y")}),
        0);
    QVERIFY(still(s, whole));
}
// The reference connector's origin is its configuration's synthetic origin; with the reserved
// provider there, the receipt is refused at intake (refusal present, gate not pinned: 776.70 A2)
// and no reserved row is written (C21). The default origin is accepted (positive control).
void RulesChainState::c21cReferenceIntakeRefusesReservedOrigin() {
    Scenario s;
    CHAIN_OK(s.vn());
    const auto ordinary = reference_receipt_with_origin("synthetic.reference.v1");
    QVERIFY(!ordinary.refused && ordinary.receipt_returned);
    const auto observed = reference_receipt_with_origin(reserved);
    QVERIFY(observed.refused && !observed.receipt_returned);
    QCOMPARE(observed.reserved_rows, qint64(0));
}
// The Astro adapter hands its HoldOwner the receipt at :44. A tip frame naming the reserved
// provider (room, channel and reported provider) reaches the owner once, with no attempt whose
// origin is reserved.
void RulesChainState::c21dAstroAdapterSubmitsNoReservedOrigin() {
    namespace astro = subathon::server::streamelements_astro;
    Scenario s;
    CHAIN_OK(s.vn());
    struct Owner final : astro::HoldOwner, astro::CoverageJournal {
        std::vector<astro::Attempt> calls;
        astro::Status submit(astro::Attempt a) override {
            calls.push_back(std::move(a));
            return astro::Status::admitted;
        }
        astro::Status retain_overflow(astro::NumericOverflow) override {
            return astro::Status::held;
        }
        void record(astro::Gap) override {}
    };
    const auto ingest = [](Owner &owner, const std::string &room) {
        const auto frame =
            R"({"id":"d-1","type":"message","topic":"channel.tips","room":")" + room +
            R"(","data":{"_id":"tip-1","channel":")" + room +
            R"(","transactionId":"t-1","provider":"subathon.internal","status":"success",)"
            R"("donation":{"amount":4.2,"currency":"USD","user":{"username":"d"}}}})";
        (void)astro::ingest(frame, 1, {room, 1, "I", "stream"}, {1000, "connection", "c", "ctx"},
                            core::EvidencePolicy::accept_provider_report, owner, owner);
    };
    Owner internal_room;
    ingest(internal_room, reserved);
    QCOMPARE(internal_room.calls.size(), std::size_t{1});
    QVERIFY(std::ranges::none_of(internal_room.calls, [](const astro::Attempt &a) {
        return a.receipt.identity.origin.provider == reserved;
    }));
}
// I776A-1 (§3.3 (a)): an intake retry of an existing internal receipt is refused too. The
// internal receipt is seeded by SQL as one complete, constraint-checked receipt with its first
// attempt and the allocator advanced to it (288.13 pattern); ingesting the same identity must
// throw invalid_identity and add no attempt and no receipt.
void RulesChainState::c21eIntakeRetryOnInternalReceiptRefused() {
    Scenario s;
    CHAIN_OK(s.vn());
    // The §3.3 internal identity: {subathon.internal, installation I}, namespace
    // rule-chain.event, the 64-character lowercase hex 776.50 digest (N776D-1).
    auto input = Scenario::receipt("Z", reserved);
    input.identity = internal("rule-chain.event", "Z", "E1");
    QVERIFY(input.identity.opaque_id.size() == 64);
    const auto seeded = qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            const auto last =
                session.execute({"SELECT last_allocated FROM subathon_receipt_allocator", {}})
                    .at(0)
                    .at(0)
                    .toByteArray();
            std::uint64_t value = 0;
            for (const auto byte : last)
                value = (value << 8) | static_cast<unsigned char>(byte);
            const auto id = encode_receipt_uint64(value + 1);
            const auto b = [](const std::string &text) { return QByteArray::fromStdString(text); };
            const auto &facts = input.facts;
            const auto &arrival = input.arrival;
            const QList<QVariant> tail{b(arrival.connection_ref), b(arrival.configuration_ref),
                                       b(arrival.modifier_context_ref)};
            QList<QVariant> receipt{id,
                                    b(input.identity.origin.provider),
                                    b(input.identity.origin.source_account),
                                    b(input.identity.identifier_namespace),
                                    b(input.identity.opaque_id),
                                    b(facts.event_type),
                                    qint64(facts.schema_version),
                                    QVariant(),
                                    QVariant(),
                                    QVariant(),
                                    QVariant(),
                                    QVariant(),
                                    QVariant(),
                                    QVariant(),
                                    QVariant(),
                                    QVariant(),
                                    qint64(arrival.server_timestamp_utc_ms)};
            receipt.append(tail);
            QList<QVariant> attempt{id, qint64(1), b(facts.event_type),
                                    qint64(facts.schema_version)};
            for (int i = 0; i < 9; ++i)
                attempt.append(QVariant());
            attempt.append(qint64(arrival.server_timestamp_utc_ms));
            attempt.append(tail);
            attempt.append(qint64(0));
            (void)session.execute({"INSERT INTO subathon_receipts VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,"
                                   "?,?,?,?,?,?,?)",
                                   receipt});
            (void)session.execute({"INSERT INTO subathon_receipt_attempts VALUES(?,?,?,?,?,?,?,?,"
                                   "?,?,?,?,?,?,?,?,?,?)",
                                   attempt});
            (void)session.execute(
                {"UPDATE subathon_receipt_allocator SET last_allocated=? WHERE singleton=1", {id}});
            session.commit();
            return QVariant(1);
        },
        10000);
    QVERIFY(seeded.transaction == TransactionOutcome::committed && seeded.error == WorkError::none);
    const auto counts = [&s] {
        return std::pair{s.scalar("SELECT count(*) FROM subathon_receipts"),
                         s.scalar("SELECT count(*) FROM subathon_receipt_attempts")};
    };
    const auto before = counts();
    const auto whole = picture(s.path());
    std::optional<SqliteReceiptInputError> refused;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            SqliteReceiptRepository repository(ctx);
            try {
                (void)ReceiptIntake(repository).ingest(input);
            } catch (const SqliteReceiptInputFailure &failure) {
                refused = failure.error();
            }
            return QVariant(1);
        },
        10000);
    QVERIFY(refused == SqliteReceiptInputError::invalid_identity);
    QVERIFY(picture(s.path()) == whole);
    QVERIFY(counts() == before);
    QVERIFY(still(s, whole, true));
}
} // namespace

// Tests PR 2b (776.68, 776.72): #941 R3 (vn_owning_ports.cpp) and R7-R13
// (vn_reader_controls.cpp), one row per reader read, each on its populated store advanced to
// fixture vN. PR 1's lines stay put; the slot declarations shift the PR 2a rows by +3 (C36 +1
// net, after C776P2a-1), and each shifted failure line is still CHAIN_OK(s.vn()).
#include "vn_owning_ports.hpp"
#include "vn_reader_controls.hpp"

namespace {
void RulesChainState::c15UpgradeR3R7ToR13Readers_data() {
    QTest::addColumn<int>("row");
    auto rows = vn_owning_port_rows();
    for (auto &row : vn_reader_rows())
        rows.push_back(std::move(row));
    for (std::size_t i = 0; i < rows.size(); ++i)
        QTest::newRow(rows[i].c_str()) << int(i);
}
void RulesChainState::c15UpgradeR3R7ToR13Readers() {
    QFETCH(int, row);
    const auto owning = vn_owning_port_rows().size();
    try {
        if (std::size_t(row) < owning)
            run_vn_owning_port_row(std::size_t(row));
        else
            run_vn_reader_row(std::size_t(row) - owning);
    } catch (const std::exception &failure) {
        QFAIL(failure.what());
    }
}
} // namespace

// K19 control (776.79, 776.83): verified_v24 binds the sealed rates identity, so it is false at
// the list's fixture-rates-v24 head (24) and at the RULES-007 head (25). At 24 the reader
// routing also stays false, since verified_rules007 binds only the RULES-007 entry.
#include "../rates_015/v24_statement.hpp"
#include "sqlite_successor_readers.hpp"

namespace {
// verified_v24 and routed_successor in one session on `writer`, after requiring that the writer
// is governing at an authenticated catalog head (V776T-2); a non-governing session reports
// {true, true}, which fails every caller.
std::pair<bool, bool> witnesses(SqliteWriter &writer) {
    std::pair<bool, bool> out{true, true};
    (void)qt_test_support::run_work(
        writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            if (sqlite_detail::CatalogWriterAccess::governing(session))
                out = {sqlite_detail::CatalogWriterAccess::verified_v24(session),
                       sqlite_detail::routed_successor(session)};
            return QVariant(1);
        },
        10000);
    return out;
}
void RulesChainState::k19VerifiedV24FalseAtFixtureHeads() {
    Scenario s; // the v23 base
#ifdef SUBATHON_RULES_007_RELEASES
    // #738: version 2 of the releases governs and is no release, so nothing routes there.
    const s3::DisposableFile staged;
    const auto v24 = staged.path();
    s.copy_store(s.path(), v24);
    add_effects(staged);
    expect_head(v24, 2);
#else
    const auto v24 = s.path() + ".v24";
    s.copy_store(s.path(), v24);
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", "rules007_k19_v24");
        db.setDatabaseName(v24);
        QSqlQuery query(db);
        const auto &copy = sqlite_detail::sqlite_successor_catalog().entries.front();
        require(db.open() && query.exec(QString::fromUtf8(rates_015::statement.data(),
                                                          qsizetype(rates_015::statement.size()))),
                "Apply the rates copy's statement");
        query.prepare("INSERT INTO subathon_migration_history(version,migration_id,"
                      "content_sha256) VALUES (24,?,?)");
        query.addBindValue(QString::fromUtf8(copy.id.data(), qsizetype(copy.id.size())));
        query.addBindValue(QByteArray::fromHex(QByteArray(copy.step_sha256_hex.data(), 64)));
        require(query.exec(), "Append the rates copy's history row");
    }
    QSqlDatabase::removeDatabase("rules007_k19_v24");
#endif
    {
        SqliteWriter writer;
        QVERIFY(writer.open(v24, {}) == StorageError::none);
        QVERIFY(witnesses(writer) == std::pair(false, false));
    }
    CHAIN_OK(s.vn()); // the host's advance (I776T-3)
    QCOMPARE(s.scalar("SELECT max(version) FROM subathon_migration_history"),
             per_list<qint64>(3, 25));
    QVERIFY(!witnesses(*s.writer).first);
    QVERIFY(witnesses(*s.writer).second);
}
} // namespace

QTEST_GUILESS_MAIN(RulesChainState)
#include "upgrade_tests.moc"
