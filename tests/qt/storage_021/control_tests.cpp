// SPDX-License-Identifier: GPL-3.0-or-later
#include "owning_port_fixture.hpp"
#ifdef SUBATHON_RATES_015_V24
#include "../storage_035/v35_entry.hpp"
#endif

namespace {

class ReviewGrant final : public ContributionReviewFacts {
  public:
    AccessDecision check(const ApplicationReferenceReadView &, const ReviewAuthorityQuery &q) override {
        checks.push_back(q.use);
        return ApplicationAccessAllowed{"permission"};
    }
    std::optional<ReviewPolicyFacts> policy(const ApplicationReferenceReadView &,
                                           const ReviewSelector &) override {
        ++policy_calls;
        return std::nullopt;
    }
    std::vector<ReviewAuthorityUse> checks;
    int policy_calls = 0;
};

ContributionReview::PreviewResult review_preview(SqliteWriter &writer, ReviewGrant &grant) {
    ContributionReview review(writer, grant);
    const auto result = std::make_shared<std::optional<ContributionReview::PreviewResult>>();
    ReviewEntryIntent entry;
    entry.selector = {{0}, {7}};
    review.preview({{ApplicationPrincipalKind::account, "I", "reviewer"}, {entry}}, "proof",
                   [result](auto outcome) { *result = std::move(outcome); });
    require(QTest::qWaitFor([result] { return result->has_value(); }, 10000),
            "Review preview delivers a completion");
    return std::move(result->value());
}

// STORAGE-036 §4a revised baseline (867.3 = A, contract r4). Authentic v23 takes
// each reader's v21 branch over the same seed. Typed refusals of forged, unknown
// and drifted heads live in the storage_036 suite. These replace the frozen
// 609.14 reader refusals (867.14).
//
// T2 derivation (R867-10). scope() asks {session, batch_key}. project() then
// reads one row: execute_row and disclose_row are allowed. The seed anchors
// contribution 0 to receipt 7, and plan P has a head, so policy() runs once and
// returns nullopt. Without a policy plan_row cannot apply: it returns at the
// blockers or the closures of the seed's active holds, or calculate() refuses.
// The final execute_row/disclose_row checks then disclose the row.
void review_routed(SqliteWriter &writer) {
    using U = ReviewAuthorityUse;
    ReviewGrant grant;
    const auto result = review_preview(writer, grant);
    const auto *rows = std::get_if<std::vector<ReviewPreviewRow>>(&result);
    const auto *facts = rows && rows->size() == 1 ? &rows->front().facts : nullptr;
    require(facts && rows->front().ordinal == 1 && *facts &&
                (*facts)->selector == ReviewSelector{{0}, {7}} && !(*facts)->basis.isEmpty() &&
                !(*facts)->may_apply && (*facts)->prospective_effects.empty() &&
                (*facts)->occurrences.empty() && !(*facts)->reached_deficit &&
                grant.checks == std::vector{U::session, U::batch_key, U::execute_row,
                                            U::disclose_row, U::execute_row, U::disclose_row} &&
                grant.policy_calls == 1,
            "T2: routed Review discloses the v21 row and calls policy() once");
}

void reader_refusals(auto run) {
    const auto read = [&](const char *name, auto body) {
        run(name, [body](auto &w) { committed_work(w, body); });
    };
    read("terminal partition", [](const auto &s) { // T1: interruption class
        require(terminal_partition::selected(s) &&
                    terminal_partition::catalog(s) == terminal_partition::Catalog::interruption,
                "T1: v23 selects the interruption partition");
    });
    run("Contribution Review", review_routed); // T2
    read("milestone", [](const auto &s) {      // T3: the seed has no groups
        require(SqliteMilestoneGroupStore(s).pending().empty(), "T3: no pending groups");
    });
    read("refund", [](const auto &s) { // T4: the seed has no refunds
        require(!SqliteFinancialRefundStore(s).lookup({"scope", "refund"}), "T4: absent refund");
    });
    read("modifier", [](const auto &s) { // T5: the seed has no modifiers
        require(!SqliteModifierActivationStore(s).current_definition("modifier"),
                "T5: absent modifier definition");
    });
    read("rates", [](const auto &s) { // T6: the v17 step seeds the empty root E
        const auto head = SqliteRateOverrideUnit(s).head();
        const auto *root = std::get_if<core::EffectiveRateSnapshot>(&head);
        require(root && root->data().snapshot_ref == "E" && !root->data().parent_snapshot_ref &&
                    root->data().overrides.empty(),
                "T6: rate head is the migration's root revision E");
    });
}

// RATES-009, SC §6. install_exact links the independently frozen RSV1-02.
void check_exact_history(SqliteWriter &writer) {
    committed_work(writer, [](auto s) {
        const auto plan = SqliteApplicationPlanStore(s).find("P");
        require(plan && plan->plan_ref == "P" && plan->revisions.size() == 3 &&
                    plan->revisions[1].revision == 2,
                "Complete mixed history includes revision two");
        const auto &v = plan->revisions[1].captured.valuation;
        require(v.state == core::PlanValuationState::resolved && !v.historical && v.exact,
                "Only the exact alternative is present");
        const auto &d = v.exact->data();
        const auto *basis = std::get_if<core::SnapshotValuationBasis>(&d.basis);
        require(d.resolution_ref == "R" && d.original_money == core::ReceiptMoney{"10", "EUR"} &&
                    d.comparison_currency == "USD" && d.effective_numerator == "6" &&
                    d.effective_denominator == "5" && basis,
                "Exact EUR to USD valuation and resolution");
        const auto &snapshot = basis->snapshot.data();
        require(snapshot.snapshot_ref == std::string("S\0\xff", 3) &&
                    snapshot.parent_snapshot_ref == "P" && snapshot.constructed_at_utc_ms == -1 &&
                    snapshot.sources.size() == 1 && snapshot.overrides.size() == 1 &&
                    snapshot.constraints.size() == 2 && snapshot.components.size() == 1,
                "Hydrated RSV1-02 snapshot");
        const auto &source = snapshot.sources.front().data();
        const auto &c = source.context;
        require(c.observation_ref == "o" && c.provider_ref == std::string("p\0\x80", 3) &&
                    c.configuration_ref == "c" && c.request_ref == "r" &&
                    c.source_evidence_ref == "e" && c.provider_snapshot_ref == "v" &&
                    c.fetched_at_utc_ms == 0 &&
                    c.source_rate_time.original_text == std::string("t\0", 2) &&
                    !c.source_rate_time.utc_ms && c.publication_time.original_text == "" &&
                    c.publication_time.utc_ms == -2,
                "Independent time evidence and provenance");
        const auto &q = source.quotes;
        require(q.size() == 2 && q[0].from_currency == "EUR" && q[0].to_currency == "USD" &&
                    q[0].rate.original() == "9.99" && q[0].rate.value() == core::Exact(999) / 100 &&
                    q[1].from_currency == "EUR" && q[1].to_currency == "GBP" &&
                    q[1].rate.original() == "9.0e-1" && q[1].rate.value() == core::Exact(9) / 10,
                "Fetched quotes retain their order and spellings");
        const auto &m = snapshot.overrides.front();
        require(m.override_ref == "m" && m.kind == core::RateOverrideKind::pinned &&
                    m.from_currency == "EUR" && m.to_currency == "USD" &&
                    m.rate.original() == "1.2000" && m.rate.value() == core::Exact(6) / 5 &&
                    m.decision_ref == "d" && m.actor_ref == "a" &&
                    m.reason == std::string("R\0\xff", 3) && m.recorded_at_utc_ms == -3,
                "Pinned rate and its audit fields");
        const auto &f = std::get<core::FetchedRateConstraint>(snapshot.constraints[0]);
        const auto &a = std::get<core::ManualRateConstraint>(snapshot.constraints[1]);
        const auto &w = snapshot.components.front().members;
        require(f.observation_ref == "o" && f.quote_ordinal == 2 && a.override_ref == "m" &&
                    w.size() == 3 && w[0].currency == "EUR" && w[0].weight == 1 &&
                    w[1].currency == "GBP" && w[1].weight == core::Exact(9) / 10 &&
                    w[2].currency == "USD" && w[2].weight == core::Exact(6) / 5,
                "Ordered constraints and exact component weights");
    });
}

void owning_port_controls(Fixture &f) {
    seed_owning_ports(f);
    commit_v23(f);
    shutdown_writer(f.writer);
    expect_v23_inspection(f.file, MigrationReason::none);
    bool passed = true;
    const auto run = [&](const char *name, const char *stage, auto body, const DisposableFile *copy = nullptr) {
        try {
            const auto &file = copy ? *copy : f.file;
            const FileState before{main_digest(file.path()), wal_bytes(file.path())};
            SqliteWriter writer;
            require(writer.open(file.path(), setup_profile) == StorageError::none, "Normal v23 reopen");
            std::exception_ptr failure;
            try {
                body(writer);
            } catch (...) {
                failure = std::current_exception();
            }
            shutdown_writer(writer);
            require(FileState{main_digest(file.path()), wal_bytes(file.path())} == before &&
                        !QFileInfo::exists(file.path() + "-journal"), "Main and WAL bytes are unchanged and no rollback journal remains");
            if (failure)
                std::rethrow_exception(failure);
            qInfo().noquote() << name << stage << "passed";
        } catch (const std::exception &failure) {
            qCritical().noquote() << name << stage << failure.what();
            passed = false;
        }
    };
    for (const auto &p : owning_ports)
        run(p.name, "legacy", [&](auto &w) { committed_work(w, [&](auto s) { p.read(s, 3, false); }); });
    reader_refusals([&](auto name, auto body) { run(name, "reader refusal", body); });
    DisposableFile reference_exact;
    f.file.copy_to(reference_exact);
    install_exact(reference_exact, 1, true);
    install_exact(f.file, 2, true);
    verify_exact(f.file, "010");
    run("hold", "legacy before exact", [](auto &w) { committed_work(w, [](auto s) { hold_port(s, 1, false); }); });
    for (const auto &p : std::span(owning_ports).first(3))
        run(p.name, "mixed", [&](auto &w) { committed_work(w, [&](auto s) { p.read(s, 3, false); }); });
    run("plan", "exact-dependent complete history", check_exact_history);
    run("hold", "exact-dependent captured revision", [&](auto &w) { owning_ports[2].refuse(w, hold_port, 2, false); });
    install_exact(f.file, 3, false);
    verify_exact(f.file, "011");
    run("bundle", "exact-dependent current revision", [&](auto &w) { owning_ports[1].refuse(w, bundle_port, 3, false); });
    verify_exact(reference_exact, "100");
    run("plan", "legacy with exact anchor", [](auto &w) { committed_work(w, [](auto s) { plan_port(s, 2, false); }); }, &reference_exact);
    run("reference capture", "exact-dependent initial revision", [&](auto &w) { owning_ports[3].refuse(w, capture_port, 1, false); }, &reference_exact);
    require(passed, "All v23 owning-port and reader controls");
}

#ifdef SUBATHON_RATES_015_V24
// RATES-015 (#872) tests stage, contract rate-sync-publication-v1.md r2: controls (1)-(3) and
// the upgrade controls R1-R6 and R14 on the seeded store, reopened by a normal writer. Revised
// baseline 776.96 (K17, 872.18): since RULES-007's v25 the head-24 rows build the sealed v24
// head (rates_015::build_v24) and the mechanism rows run the shipped v23 -> N advance through
// SuccessorAdvanceAccess; since ACCT-012's v26 (1046.14) N = 26, since ACCESS-001a's v27
// (#1387) N = 27, since API-882's v28 (#882, 882.11) N = 28, and since #1682 N = 35.
// R7-R13 are storage_036's S24 cells.
namespace v24 = rates_015;
namespace v25 = rules_007_v25;
namespace v26 = acct_012_v26;
namespace v27 = access_001a_v27;
namespace v28 = api_882_v28;
namespace v29 = twitch_963_v29;
namespace v30 = rule_intake_v30;
namespace v31 = overlay_v31;
namespace v32 = scene_v32;
namespace v33 = history_v33;
namespace v34 = rate_state_v34;
namespace v35 = setup_sections_v35;
namespace s35 = storage_035_fixture;
using RecognitionCharge = std::array<qsizetype, 5>;

// Closes a writer that the committed advance left open (a verify-only advance at v23).
void release(SqliteWriter &writer) {
    if (writer.enqueue_work({}, {}) != StorageError::not_open)
        shutdown_writer(writer);
}

// Revised baseline (776.96, K17, 872.18): since RULES-007's v25 entry the production advance
// from v23 applies v24 and v25. The head-24 rows build the sealed v24 head on the stopped v23
// store (rates_015::build_v24) and keep their v24 history assertion; only the report of an
// advance that stopped at 24 is gone. The mechanism rows run the shipped v23 -> N advance.
void build_head24(Fixture &f) {
    commit_v23(f);
    shutdown_writer(f.writer);
    v24::build_v24(f.file);
}

// Commits f's v23 rebuild, then runs the successor advance on f's writer (v23 -> v35).
MigrationResult to_v25(Fixture &f) {
    commit_v23(f);
    return s35::advance(f.writer);
}

void require_v24(const DisposableFile &file) {
    expect_rows(read_stopped(file, select_history, 25), v24::history24(),
                "History gains exactly (24, rate-sync-publications-v1, digest)");
}

void require_v25(const DisposableFile &file, const MigrationResult &advanced) {
    expect_current(advanced, 35, 12);
    expect_rows(read_stopped(file, select_history, 36), v35::history35(),
                "History gains exactly the v24 through v35 rows");
}

// Every table's rows by name, and the schema as (type, name, tbl_name, sql).
std::map<QString, SqlRows> dump(const DisposableFile &file) {
    std::map<QString, SqlRows> out{
        {"sqlite_schema",
         read_stopped(file, "SELECT type,name,tbl_name,sql FROM sqlite_schema ORDER BY type,name",
                      512)}};
    // I872T-9: each row becomes one exact key, a NULL marker or its type, then its bytes, per
    // cell; NULL versus '' and integer versus real differ. Keys sorted: a stable order.
    const auto key = [](const SqlRow &row) {
        QByteArray bytes;
        for (const auto &cell : row)
            bytes += QByteArray(cell.isNull() ? "NULL" : cell.typeName()) + ':' +
                     cell.toByteArray().toHex() + ';';
        return bytes;
    };
    for (const auto &row :
         read_stopped(file, "SELECT name FROM sqlite_schema WHERE type='table'", 512)) {
        SqlRows keys;
        for (const auto &cells :
             read_stopped(file, "SELECT * FROM \"" + row[0].toString() + "\"", 4096))
            keys.append(SqlRow{key(cells)});
        std::ranges::sort(keys, {}, [](const SqlRow &k) { return k[0].toByteArray(); });
        out[row[0].toString()] = keys;
    }
    return out;
}

void insert_history(const DisposableFile &file, qint64 version, const QString &id,
                    const QByteArray &digest) {
    const auto name = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto db = QSqlDatabase::addDatabase("QSQLITE", name);
    const auto remove = qScopeGuard([&] {
        db = {};
        QSqlDatabase::removeDatabase(name);
    });
    db.setDatabaseName(file.path());
    QSqlQuery query(db);
    require(db.open() && query.prepare("INSERT INTO subathon_migration_history VALUES(?,?,?)"),
            "Prepare one detached history row");
    query.addBindValue(version);
    query.addBindValue(id);
    query.addBindValue(digest);
    require(query.exec() && query.numRowsAffected() == 1, "Write one detached history row");
}

// I872T-2, populated-upgrade oracle row 1: the reviewed RATES-013 temporary example
// (rate_override_removal/oracle.hpp) through the shipped owner at v22. Introduction O makes
// S and introduction Q makes T. I872T-7: O2 then names O as its replacement on O's pair
// (as rate_override_removal/tests.cpp:331-333) and makes R, and the removal of O2 makes U.
void seed_rates(SqliteWriter &writer) {
    namespace rm = removal_test;
    const auto example = rm::example(rm::Start::temporary);
    const auto trust = rate_fixture::literal_rate_trust();
    auto replacement = example.introductions.front();
    replacement.operation = "L2";
    replacement.base = "T";
    replacement.successor = "R";
    replacement.override_input.override_ref = "O2";
    replacement.override_input.decision_ref = "J2";
    replacement.override_input.original_decimal = "1.50";
    replacement.replacement = "O";
    auto edits = example.introductions;
    edits.push_back(replacement);
    for (const auto &input : edits)
        committed_work(writer, [&](const auto &s) {
            const SqliteRateOverrideUnit unit(s);
            rate_fixture::Authority source(rm::permitted());
            const auto preview = unit.preview(source, trust, input, example.basis);
            const auto *p = std::get_if<RateEditPreview>(&preview);
            require(p && std::holds_alternative<RateReceiptSelection>(
                             unit.save(source, trust, p->edit, *p, p->basis,
                                       [] { return std::optional<std::int64_t>{0}; })),
                    "The rate owner saves each introduction and the replacement");
        });
    auto expected = example.expected_preview();
    expected.edit.base = "R";
    expected.edit.removed_override_ref = "O2";
    committed_work(writer, [&](const auto &s) {
        const SqliteRateOverrideUnit unit(s);
        rate_fixture::Authority source(rm::permitted()), saver(rm::permitted());
        const auto preview = unit.preview_removal(source, trust, expected.edit, expected.basis);
        const auto *p = std::get_if<RateRemovalPreview>(&preview);
        require(p && std::holds_alternative<RateRemovalReceiptSelection>(
                         unit.save_removal(saver, trust, p->edit, *p, p->basis,
                                           [] { return std::optional<std::int64_t>{}; })),
                "The rate owner saves the removal");
        const auto head = unit.head();
        const auto *u = std::get_if<core::EffectiveRateSnapshot>(&head);
        require(u && u->data().snapshot_ref == "U" && u->data().parent_snapshot_ref == "R" &&
                    u->data().overrides.size() == 1,
                "The head is U after R, with only Q left");
    });
}

// Control (1) and R3: W1 clock rows, the rate rows above, legacy plans 1 and 3, exact plan 2,
// holds and a reference capture advance; every earlier row stays byte-equal, the step adds
// one empty table and its two autoindexes, and the owning ports read as at v23.
void populated_advance(Fixture &f) {
    require(v24::statement.size() == 812 &&
                QCryptographicHash::hash(QByteArray(v24::statement.data(), 812) + ";\n",
                                         QCryptographicHash::Sha256)
                        .toHex() ==
                    "3b80b74c3bc798d0450bdfb0fc7210e41fb85e34882493f334e689d0e393a121",
            "The DDL literal is the contract block");
    seed_owning_ports(f);
    seed_rates(f.writer);
    commit_v23(f);
    shutdown_writer(f.writer);
    install_exact(f.file, 2, true);
    verify_exact(f.file, "010");
    auto before = dump(f.file);
    SqliteWriter owner;
    f.open(owner);
    const auto advanced = s35::advance(owner);
    release(owner);
    auto after = dump(f.file);
    const auto table = v24::qtext(v24::table);
    const auto relation = after.find(table);
    const bool empty = relation != after.end() && relation->second.isEmpty();
    SqlRows schema;
    qsizetype added = 0, added_v25 = 0, added_v26 = 0, added_v27 = 0, added_v28 = 0, added_v29 = 0,
              added_v30 = 0, added_v31 = 0, added_v32 = 0, added_v33 = 0, added_v34 = 0,
              added_v35 = 0;
    for (const auto &row : after.at("sqlite_schema")) {
        if (v25::v25_table(row[2].toString())) {
            ++added_v25;
            continue;
        }
        if (v26::v26_table(row[2].toString())) {
            ++added_v26;
            continue;
        }
        if (v27::v27_table(row[2].toString())) {
            ++added_v27;
            continue;
        }
        if (v28::v28_table(row[2].toString())) {
            ++added_v28;
            continue;
        }
        if (v35::owns(row[2].toString())) {
            ++added_v35;
            continue;
        }
        if (v34::owns(row[2].toString())) {
            ++added_v34;
            continue;
        }
        if (v33::owns(row[2].toString())) {
            ++added_v33;
            continue;
        }
        if (v32::owns(row[2].toString())) {
            ++added_v32;
            continue;
        }
        if (v31::owns(row[2].toString())) {
            ++added_v31;
            continue;
        }
        if (row[2].toString() == v24::qtext(v30::table)) {
            ++added_v30;
            continue;
        }
        if (v29::v29_table(row[2].toString())) {
            ++added_v29;
            continue;
        }
        if (row[2].toString() != table) {
            schema.append(row);
            continue;
        }
        ++added;
        require(row[0].toString() == "table" ? row[3].toString() == v24::qtext(v24::statement)
                                             : row[3].isNull(),
                "The table keeps the step's SQL; its autoindexes have NULL SQL");
    }
    expect_rows(schema, before.at("sqlite_schema"), "Every earlier schema object is unchanged");
    for (auto it = after.begin(); it != after.end();) {
        if (!v25::v25_table(it->first) && !v26::v26_table(it->first) &&
            !v27::v27_table(it->first) && !v28::v28_table(it->first) &&
            !v29::v29_table(it->first) && it->first != v24::qtext(v30::table) &&
            !v31::owns(it->first) && !v32::owns(it->first) && !v33::owns(it->first) &&
            !v34::owns(it->first) && !v35::owns(it->first)) {
            ++it;
            continue;
        }
        require(it->second.isEmpty(), "Every v25 through v35 table is empty");
        it = after.erase(it);
    }
    for (auto *rows : {&before, &after})
        for (const auto &name :
             {QString("sqlite_schema"), QString("subathon_migration_history"), table})
            rows->erase(name);
    require(after == before, "Every earlier row is byte-equal: clock, rate, plan, hold, capture");
    // R3 on a normal writer: the reads owning_port_controls makes at v23 on the same "010" rows.
    SqliteWriter reader;
    f.open(reader);
    committed_work(reader, [](auto s) { hold_port(s, 1, false); });
    for (const auto &p : std::span(owning_ports).first(3))
        committed_work(reader, [&](auto s) { p.read(s, 3, false); });
    check_exact_history(reader);
    owning_ports[2].refuse(reader, hold_port, 2, false);
    shutdown_writer(reader);
    require(empty && added == 3, "The step adds one empty table and its two autoindexes");
    require(added_v25 == v25::objects, "v25 adds its 41 schema objects");
    require(added_v26 == v26::objects, "v26 adds its 8 schema objects");
    require(added_v27 == v27::objects, "v27 adds its 11 schema objects");
    require(added_v28 == v28::objects, "v28 adds its 7 schema objects");
    require(added_v30 == v30::objects, "v30 adds its 5 schema objects");
    require(added_v31 == v31::objects, "v31 adds four schema objects");
    require(added_v32 == v32::objects, "v32 adds five schema objects");
    require(added_v33 == v33::objects, "v33 adds eight schema objects");
    require(added_v34 == v34::objects, "v34 adds two schema objects");
    require(added_v35 == v35::objects, "v35 adds two schema objects");
    require(added_v29 == v29::objects, "v29 adds its 2 schema objects");
    require_v25(f.file, advanced);
}

// Populated-upgrade oracle row 2 on the production entry (I872T-8; #943 E18 is the mechanism
// row on the fixture list): the v24 advance, cancelled at before_commit after its DDL, rolls
// back. The prior catalog and every existing row remain and the publication relation and both
// autoindexes are absent. A clean retry creates the three objects once.
void precommit_retry(Fixture &f) {
    seed_owning_ports(f);
    seed_rates(f.writer);
    commit_v23(f);
    shutdown_writer(f.writer);
    const auto before = dump(f.file);
    SqliteWriter owner;
    f.open(owner);
    bool reached = false;
    const auto cancelled =
        s35::advance(owner, {}, {[&reached](const MigrationProgress &p) {
                         return reached = p.checkpoint == MigrationCheckpoint::before_commit;
                     }});
    expect_migration_rollback(cancelled, MigrationReason::cancelled);
    require(reached && s35::head(owner) == 23, "Cancelled at before_commit; writer open at v23");
    shutdown_writer(owner);
    require(dump(f.file) == before,
            "The prior catalog and every row remain; the relation and its indexes are absent");
    SqliteWriter retry;
    f.open(retry);
    const auto retried = s35::advance(retry);
    release(retry);
    const auto after = dump(f.file);
    const auto table = v24::qtext(v24::table);
    SqlRows schema;
    for (const auto &row : after.at("sqlite_schema"))
        if (row[2].toString() != table && !v25::v25_table(row[2].toString()) &&
            !v26::v26_table(row[2].toString()) && !v27::v27_table(row[2].toString()) &&
            !v28::v28_table(row[2].toString()) && !v29::v29_table(row[2].toString()) &&
            row[2].toString() != v24::qtext(v30::table) && !v31::owns(row[2].toString()) &&
            !v32::owns(row[2].toString()) && !v33::owns(row[2].toString()) &&
            !v34::owns(row[2].toString()) && !v35::owns(row[2].toString()))
            schema.append(row);
    require(after.at("sqlite_schema").size() == schema.size() + 3 + v25::objects + v26::objects +
                                                    v27::objects + v28::objects + v29::objects +
                                                    v30::objects + v31::objects + v32::objects +
                                                    v33::objects + v34::objects + v35::objects &&
                after.contains(table) && after.at(table).isEmpty(),
            "The retry creates the empty table, its two autoindexes, the 41 v25 objects, the 8 "
            "v26 objects, the 11 v27 objects, the 7 v28 objects and the 2 v29 and 5 v30 and 4 v31 "
            "and 5 v32 and 8 v33 and 2 v34 and 2 v35 objects "
            "exactly once");
    expect_rows(schema, before.at("sqlite_schema"), "Every earlier schema object is unchanged");
    require_v25(f.file, retried);
}

// Control (2), R2 and R3's gate: after the completion returns, the same SqliteWriter reopens
// the store through the normal open path, verifies head 35, reads plans through the
// {23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35} gate and refuses W1 staging without writing.
void same_writer_reopen(Fixture &f) {
    seed_owning_ports(f);
    const auto advanced = to_v25(f);
    require(f.writer.open(f.file.path(), setup_profile) == StorageError::none,
            "The writer that ran the advance reopens the store");
    require(s35::head(f.writer) == 35, "The reopened writer verifies head 35");
    committed_work(f.writer, [](auto s) { plan_port(s, 3, false); });
    const auto before = f.file_state();
    const auto staged = attempt_w1(f.writer);
    f.require_unchanged(before);
    shutdown_writer(f.writer);
    require(std::get_if<WorkError>(&staged) &&
                std::get<WorkError>(staged) == WorkError::invalid_statement,
            "R2: clock initial staging returns invalid_statement at v35");
    require_v25(f.file, advanced);
}

// R1: a normal open recognizes head 24 as governing, admits a batch and charges the
// contract's v24 recognition {10, 1,009, 328, 3,747, 352,983} (v23's E27 charge plus three
// schema rows and one history row, derived in the PR body).
void recognition(Fixture &f) {
    build_head24(f);
    SqliteWriter owner;
    f.open(owner);
    const auto head = s35::head(owner);
    (void)owner_pragmas(owner, {{"PRAGMA foreign_keys", {}}});
    const auto charge = s35::Fixture::recognition_charge(owner);
    shutdown_writer(owner);
    require(head == 24, "R1: head 24, governing");
    require(charge == RecognitionCharge{10, 1009, 328, 3747, 352'983},
            "R1: the v24 recognition charge");
    require_v24(f.file);
}

// R1: the v24 ID with a wrong digest is a forged known head (catalog_mismatch, 02.2).
void forged_head(Fixture &f) {
    commit_and_stop_v23(f);
    auto digest = QByteArray::fromHex(QByteArray(v24::digest.data(), 64));
    digest[0] = char(static_cast<unsigned char>(digest.at(0)) ^ 1);
    insert_history(f.file, 24, v24::qtext(v24::id), digest);
    refuse_v23_reopen(f.file, MigrationReason::catalog_mismatch);
}

// R4, R14 and control (3) on the upgraded store; none of them mutates it.
void runner_entries(Fixture &f, bool via31) {
    if (via31) {
        seed_owning_ports(f);
        commit_and_stop_v23(f, 131); // 128 donor revisions plus three revisions of plan P.
        v35::upgrade(f.file);
    } else
        build_head24(f);
    const auto before = f.file.seal();
    SqliteWriter owner;
    f.open(owner);
    auto v1_v23 = compiled_successor();
    v1_v23.steps.append(s35::to_step(sqlite_v23_step_data()));
    v1_v23.supported_starting_versions.append(23);
    auto v1_v24 = v1_v23;
    auto step = s35::to_step(sqlite_v23_step_data());
    step = {24, v24::qtext(v24::id), {v24::qtext(v24::statement)}, step.expected_schema};
    const auto name = v24::qtext(v24::table);
    step.expected_schema.append({"table", name, name, v24::qtext(v24::statement)});
    for (const auto *suffix : {"_1", "_2"})
        step.expected_schema.append({"index", "sqlite_autoindex_" + name + suffix, name, {}});
    v1_v24.steps.append(step);
    v1_v24.supported_starting_versions.append(24);
    for (const auto &manifest : {v1_v23, v1_v24})
        for (const auto mode : {MigrationMode::inspect, MigrationMode::advance})
            expect_admission(
                SqliteMigrationRunner::enqueue(owner, request(mode, manifest), [](auto) {}),
                invalid);
    const auto inspected = migrate(owner, request(MigrationMode::inspect, compiled_successor()));
    const auto advanced_v22 = migrate(owner, request(MigrationMode::advance, compiled_successor()));
    const auto host = reference_authority_repository_manifest();
    const auto at_host = migrate(owner, {MigrationMode::inspect, host, {}, {}});
    const auto calls = std::make_shared<int>(0);
    const auto gate = enqueue_successor_advance(owner, {}, [calls](auto) { ++*calls; });
    QCoreApplication::processEvents();
    shutdown_writer(owner);
    require(inspected.reason == MigrationReason::unsupported_version &&
                advanced_v22.reason == MigrationReason::unsupported_version,
            "R4: canonical v22 inspect and advance complete with unsupported_version");
    require(at_host.reason == MigrationReason::unsupported_version &&
                !(at_host.report && at_host.report->state == CatalogState::current),
            "R14: the API host's v10 inspection is not current (operation_refused/unavailable)");
    expect_admission(gate, {StorageError::invalid_options, MigrationReason::resource_limit});
    require(*calls == 0 && f.file.seal() == before, "No completion; the store is unchanged");
    if (!via31)
        require_v24(f.file);
    else
        expect_rows(read_stopped(f.file, select_history, 36), v35::history35(),
                    "Full scene history");
}

// R5 and R6 on the stopped upgraded store: clock pre-open, guarded clock advance and the
// private v22/v23 inspections all refuse unsupported_version without mutation; production
// inspect_v23_pre_open keeps resource_limit.
void clock_and_private(Fixture &f, bool via31) {
    if (via31) {
        seed_owning_ports(f);
        commit_and_stop_v23(f, 131);
        v35::upgrade(f.file);
    } else
        build_head24(f);
    const auto before = f.file.seal();
    const auto probe = probe_stopped(f.file, setup_profile);
    SqliteWriter owner;
    f.open(owner);
    const auto guarded = advance(owner, request(MigrationMode::advance, compiled_successor()),
                                 {clock_predecessor_version, ClockPredecessor::ready, "A", "K"});
    shutdown_writer(owner);
    const auto v22 = inspect_v22_pre_open(f.file.path(), setup_profile);
    const auto production = inspect_v23_pre_open(f.file.path(), StorageLimits{});
    require(probe.disposition == ClockPreOpenResult::Disposition::unavailable &&
                probe.reason == MigrationReason::unsupported_version && !probe.witness,
            "R5: the clock pre-open probe refuses unsupported_version");
    require(guarded.migration.reason == MigrationReason::unsupported_version &&
                guarded.refusal == ClockAdvanceRefusal::none,
            "R5: the guarded clock advance refuses before changed_basis");
    require(std::get_if<MigrationReason>(&v22) &&
                std::get<MigrationReason>(v22) == MigrationReason::unsupported_version &&
                std::get_if<MigrationReason>(&production) &&
                std::get<MigrationReason>(production) == MigrationReason::resource_limit &&
                f.file.seal() == before,
            "R6: v22 pre-open unsupported_version, production v23 resource_limit, no mutation");
    expect_v23_inspection(f.file, MigrationReason::unsupported_version);
    if (!via31)
        require_v24(f.file);
    else
        expect_rows(read_stopped(f.file, select_history, 36), v35::history35(),
                    "Full scene history");
}

// I872T-1, R3: the owning_port_controls reads whose result depends on the {23, 24} plan gate,
// on the v24 store. "100" (reference_exact): plan revision 2 reads only if the exact revision 1
// anchor is recognized (sqlite_application_plans.cpp:473); the capture's exact initial
// revision refuses. "011": the bundle refuses its exact current revision. The capture's
// legacy read runs before any exact row.
void exact_ports(Fixture &f, bool via31) {
    seed_owning_ports(f);
    if (via31) {

        commit_and_stop_v23(f, 131);
        v35::upgrade(f.file);
    } else
        build_head24(f);
    const auto tags = [](const DisposableFile &file, const char *expected) {
        expect_rows(read_stopped(file,
                                 "SELECT group_concat(valuation_format,'') FROM (SELECT "
                                 "valuation_format FROM subathon_plan_revisions WHERE "
                                 "plan_ref=X'50' ORDER BY revision)",
                                 1),
                    {{QString::fromLatin1(expected)}}, "Exact legacy/exact revision order");
    };
    const auto read = [](const DisposableFile &file, auto body) {
        SqliteWriter writer;
        require(writer.open(file.path(), setup_profile) == StorageError::none, "Normal reopen");
        std::exception_ptr failure;
        try {
            body(writer);
        } catch (...) {
            failure = std::current_exception();
        }
        shutdown_writer(writer);
        if (failure)
            std::rethrow_exception(failure);
    };
    read(f.file, [](auto &w) { committed_work(w, [](auto s) { capture_port(s, 1, false); }); });
    DisposableFile reference_exact;
    f.file.copy_to(reference_exact);
    install_exact(reference_exact, 1, true);
    install_exact(f.file, 2, true);
    install_exact(f.file, 3, false);
    tags(f.file, "011");
    tags(reference_exact, "100");
    read(f.file, [](auto &w) { owning_ports[1].refuse(w, bundle_port, 3, false); });
    read(reference_exact,
         [](auto &w) { committed_work(w, [](auto s) { plan_port(s, 2, false); }); });
    read(reference_exact, [](auto &w) { owning_ports[3].refuse(w, capture_port, 1, false); });
    if (!via31)
        require_v24(f.file);
    else
        expect_rows(read_stopped(f.file, select_history, 36), v35::history35(),
                    "Full scene history");
}

void full_find_budget(Fixture &f) {
    seed_owning_ports(f);
    commit_v23(f);
    shutdown_writer(f.writer);
    full_find_at(f.file, "v23");
    SqliteWriter owner;
    f.open(owner);
    const auto advanced = s35::advance(owner);
    release(owner);
    // The plan gate now holds at the #1470 head too (verified heads {23, 24, 25, 26, 27, 28, 29,
    // 30, 31, 32, 33, 34, 35}, K19, 1046.14, #1387, #882, #963); the label keeps its v25 name.
    full_find_at(f.file, "v25");
    require_v25(f.file, advanced);
}

void v24_controls(auto run) {
    run("v32 populated plans", [](Fixture &f) {
        seed_owning_ports(f);
        commit_and_stop_v23(f, 131);
        v35::upgrade(f.file);
        full_find_at(f.file, "v32");
        install_exact(f.file, 2, true);
        SqliteWriter owner;
        f.open(owner);
        committed_work(owner, [](auto s) { hold_port(s, 1, false); });
        for (const auto &port : std::span(owning_ports).first(3))
            committed_work(owner, [&](auto s) { port.read(s, 3, false); });
        const auto before = f.file_state();
        const auto staged = attempt_w1(owner);
        f.require_unchanged(before);
        shutdown_writer(owner);
        require(std::get_if<WorkError>(&staged) &&
                    std::get<WorkError>(staged) == WorkError::invalid_statement,
                "Populated clock refusal");
    });
    run("v24 populated advance", populated_advance);
    run("v24 precommit rollback and retry", precommit_retry);
    run("v24 same-writer reopen", same_writer_reopen);
    run("v24 recognition", recognition);
    run("v24 forged head", forged_head);
    run("v24 runner and successor entries", [](Fixture &f) { runner_entries(f, false); });
    run("v32 runner_entries", [](Fixture &f) { runner_entries(f, true); });
    run("v24 clock and private inspections", [](Fixture &f) { clock_and_private(f, false); });
    run("v32 clock_and_private", [](Fixture &f) { clock_and_private(f, true); });
    run("v24 exact-dependent ports", [](Fixture &f) { exact_ports(f, false); });
    run("v32 exact_ports", [](Fixture &f) { exact_ports(f, true); });
    run("v24 full-find budget", full_find_budget);
}
#endif

void require_frameless_wal(const QString &path) {
    const auto wal = wal_bytes(path);
    require(wal.isEmpty() || wal.size() == 32, "WAL is empty or contains only its header");
}

void cancel_before_begin(Fixture &f, V23StoppedWriterLease lease, Ops02UpdateHold hold,
                         V23RebuildBudget budget = {}) {
    const auto path = f.file.path();
    const auto before = cancelled_main_bytes(path);
    require_frameless_wal(path);
    struct Observation {
        QList<MigrationCheckpoint> checkpoints;
        int completions = 0;
        std::optional<MigrationResult> result;
    };
    auto observed = std::make_shared<Observation>();
    expect_admission(enqueue_v23_rebuild(
                         f.witness, std::move(hold), std::move(lease), budget,
                         [observed](const MigrationProgress &progress) {
                             observed->checkpoints.append(progress.checkpoint);
                             return true;
                         },
                         [observed](auto result) {
                             ++observed->completions;
                             observed->result = std::move(result);
                         }),
                     {});
    require(QTest::qWaitFor([observed] { return observed->result.has_value(); }, 10000),
            "Admitted rebuild delivers cancellation completion");
    QCoreApplication::processEvents();
    const auto &result = *observed->result;
    require(observed->checkpoints == QList{MigrationCheckpoint::before_begin} &&
                observed->completions == 1 && result.reason == MigrationReason::cancelled &&
                result.work.transaction == TransactionOutcome::not_started && !result.report &&
                !result.work.value,
            "One before_begin probe and one cancelled completion without a transaction or value");
    require(cancelled_main_bytes(path) == before, "Cancellation preserves main file contents");
    require_frameless_wal(path);
    require(!QFileInfo::exists(path + "-journal"), "Cancellation leaves no rollback journal");
    {
        auto replacement = f.reserve();
    }
    require_restored_owner(f.writer, f.settings);
}

// After a writer stops, the stopped store is exactly the authentic v22 predecessor.
void require_stopped_v22(const DisposableFile &file) {
    expect_rows(read_stopped(file, select_history, 24), expected_history(22),
                "The durable history is exactly v22");
    require(
        std::holds_alternative<V22PreOpenWitness>(inspect_v22_pre_open(file.path(), setup_profile)),
        "The stopped store authenticates as v22");
}

// r8 B7/B8: cancellation inside BEGIN IMMEDIATE, before a frozen statement,
// history or COMMIT, rolls back, restores the owner and leaves exact v22.
void cancel_in_transaction(Fixture &f, MigrationCheckpoint checkpoint, qsizetype statement = 0) {
    const auto path = f.file.path();
    const auto before = cancelled_main_bytes(path);
    auto seen = std::make_shared<QList<MigrationProgress>>();
    const auto result = collect_migration<MigrationResult>([&](auto done) {
        return enqueue_v23_rebuild(
            f.witness, FakeOps02UpdateHoldIssuer::issue(), f.reserve(), {},
            [seen, checkpoint, statement](const MigrationProgress &progress) {
                seen->append(progress);
                return progress.checkpoint == checkpoint &&
                       (checkpoint != MigrationCheckpoint::before_statement ||
                        progress.statement == statement);
            },
            std::move(done));
    });
    require(!seen->isEmpty() && seen->front().checkpoint == MigrationCheckpoint::before_begin &&
                seen->back().checkpoint == checkpoint && seen->back().version == 23 &&
                (checkpoint != MigrationCheckpoint::before_statement ||
                 seen->back().statement == statement),
            "The last probe is the requested v23 checkpoint");
    require(result.reason == MigrationReason::cancelled &&
                result.work.transaction == TransactionOutcome::rolled_back && !result.report &&
                !result.work.value,
            "Cancellation inside the transaction rolls back without a report or value");
    require(cancelled_main_bytes(path) == before && !QFileInfo::exists(path + "-journal"),
            "Rollback preserves main file contents and leaves no rollback journal");
    require_frameless_wal(path);
    {
        auto replacement = f.reserve();
    }
    require_restored_owner(f.writer, f.settings);
    shutdown_writer(f.writer);
    require_stopped_v22(f.file);
}

// r8 B7/B8: one lost COMMIT or ROLLBACK acknowledgement, armed while idle,
// is uncertain and retires the owner; normal reopen identifies the durable head.
void lost_acknowledgement(Fixture &f, bool commit) {
    using subathon::server::testing::SqliteWriterWorkAccess;
    using subathon::server::testing::WorkControlFault;
    require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                f.writer, commit ? WorkControlFault::lose_next_commit_ack
                                 : WorkControlFault::lose_next_rollback_ack) == StorageError::none,
            "Arm one acknowledgement loss on the idle writer");
    V23Cancellation cancel;
    if (!commit)
        cancel = [](const MigrationProgress &progress) {
            return progress.checkpoint == MigrationCheckpoint::before_commit;
        };
    const auto result = collect_migration<MigrationResult>([&](auto done) {
        return enqueue_v23_rebuild(f.witness, FakeOps02UpdateHoldIssuer::issue(), f.reserve(), {},
                                   std::move(cancel), std::move(done));
    });
    require(result.reason == MigrationReason::uncertain_outcome &&
                result.work.transaction == TransactionOutcome::outcome_unknown && !result.report &&
                !result.work.value,
            "A lost acknowledgement is uncertain, without a report or value");
    require_retired(f.writer);
    shutdown_writer(f.writer);
    f.file.restart();
    SqliteWriter reopened;
    f.open(reopened);
    require_restored_owner(reopened, f.settings);
    shutdown_writer(reopened);
    if (commit)
        authenticate_stopped_v23(f.file);
    else
        require_stopped_v22(f.file);
}

void zero_budget(Fixture &f, V23RebuildBudget budget) {
    const auto before = f.file_state();
    struct Observation {
        int calls = 0;
        std::optional<MigrationResult> result;
    };
    auto observed = std::make_shared<Observation>();
    expect_admission(enqueue_v23_rebuild(f.witness, FakeOps02UpdateHoldIssuer::issue(), f.reserve(),
                                         budget, {},
                                         [observed](auto result) {
                                             ++observed->calls;
                                             observed->result = std::move(result);
                                         }),
                     {});
    require(QTest::qWaitFor([observed] { return observed->result.has_value(); }, 10000),
            "Explicit zero budget delivers the resource refusal");
    QCoreApplication::processEvents();
    const auto &result = *observed->result;
    require(observed->calls == 1 && result.reason == MigrationReason::resource_limit &&
                result.work.transaction == TransactionOutcome::not_started && !result.report &&
                !result.work.value,
            "Zero budget refuses before a transaction");
    f.require_unchanged(before);
    auto replacement = f.reserve();
}

// Frozen r8 staging is max(2 * 1024, 4, 8 * 128) = 2048 pages.
// The r3 schedule charges five donor and five post-staging extents.
constexpr std::uint64_t donor_pages = 1024;
constexpr std::uint64_t staged_extent = donor_pages + 2048;
constexpr std::uint64_t exact_scan_pages = 5 * donor_pages + 5 * staged_extent;
static_assert(staged_extent == 3072 && exact_scan_pages == 20'480);

void scan_budget(Fixture &f, bool exact_fit) {
    const QStorageInfo volume(QFileInfo(f.file.path()).absolutePath());
    require(volume.isValid() && volume.isReady() && volume.bytesAvailable() > 33'562'624,
            "Filesystem has headroom over the reviewed donor disk charge");
    // Reviewed disk and memory charges are 33,562,624 and 58,720,256 bytes.
    V23RebuildBudget budget{83'886'080, 184'549'376, exact_scan_pages};
    if (exact_fit) {
        commit_v23(f, budget);
        shutdown_writer(f.writer);
        authenticate_stopped_v23(f.file);
        expect_v23_inspection(f.file, MigrationReason::none);
        return;
    }

    budget.scan_pages = 20'479;
    require_restored_owner(f.writer, f.settings);
    const auto before = f.file_state();
    auto checkpoints = std::make_shared<QList<MigrationCheckpoint>>();
    auto completions = std::make_shared<QList<MigrationResult>>();
    expect_admission(enqueue_v23_rebuild(
                         f.witness, FakeOps02UpdateHoldIssuer::issue(), f.reserve(), budget,
                         [checkpoints](const MigrationProgress &progress) {
                             checkpoints->append(progress.checkpoint);
                             return true;
                         },
                         [completions](auto result) { completions->append(std::move(result)); }),
                     {});
    require(QTest::qWaitFor([completions] { return !completions->isEmpty(); }, 10000),
            "One page below the scan allowance completes");
    QCoreApplication::processEvents();
    const auto &result = completions->front();
    require(result.reason == MigrationReason::resource_limit,
            QString("Expected scan resource_limit (%1), got reason %2 after %3 checkpoint(s)")
                .arg(static_cast<int>(MigrationReason::resource_limit))
                .arg(static_cast<int>(result.reason))
                .arg(checkpoints->size()));
    require(completions->size() == 1 && checkpoints->isEmpty() &&
                result.work.transaction == TransactionOutcome::not_started && !result.report &&
                !result.work.value,
            "Scan refusal precedes the rebuild window and preserves empty transaction evidence");
    f.require_unchanged(before);
    {
        auto replacement = f.reserve();
    }
    require_restored_owner(f.writer, f.settings);
}

enum class OrdinaryCase { advance, changed_starts, changed_prefix, caller_id, inspect };

void ordinary_v23(Fixture &f, OrdinaryCase specimen) {
    auto manifest = compiled_successor();
    // Supply a structurally valid caller manifest. The projected schema stays
    // identical and the only v23 SQL is a read-only statement.
    const auto schema = manifest.steps.back().expected_schema;
    manifest.steps.append({23, "exact-valuation-parent-rebuild-v1", {"SELECT 1"}, schema});
    if (specimen == OrdinaryCase::caller_id)
        manifest.steps.back().id = "caller-owned-v23";
    manifest.supported_starting_versions.append(23);
    if (specimen == OrdinaryCase::changed_starts)
        manifest.supported_starting_versions.removeAt(1);
    if (specimen == OrdinaryCase::changed_prefix)
        manifest.steps[21].id = "caller-edited-v22";
    const auto mode =
        specimen == OrdinaryCase::inspect ? MigrationMode::inspect : MigrationMode::advance;
    auto command = request(mode, std::move(manifest));
    struct Observation {
        int probes = 0;
        int completions = 0;
    };
    auto observed = std::make_shared<Observation>();
    // An unexpected admission drains only this disposable writer job. Cancel
    // before BEGIN to prevent even a migration-history write.
    command.cancel = [observed](const auto &) {
        ++observed->probes;
        return true;
    };
    const auto before = f.file_state();
    const auto admission = SqliteMigrationRunner::enqueue(
        f.writer, std::move(command), [observed](auto) { ++observed->completions; });
    const bool drained = admission.error != StorageError::none ||
                         QTest::qWaitFor([observed] { return observed->completions > 0; }, 10000);
    QCoreApplication::processEvents();
    // Diagnose an admission regression at the admission boundary even if drain
    // also timed out or the unexpected job changed the disposable copy.
    if (admission.error == StorageError::none) {
        qCritical() << "Unexpected ordinary admission, drained:" << drained
                    << "probes:" << observed->probes << "completions:" << observed->completions
                    << "file unchanged:" << (f.file_state() == before)
                    << "journal exists:" << QFileInfo::exists(f.file.path() + "-journal");
    }
    expect_admission(admission, invalid);
    require(observed->probes == 0 && observed->completions == 0,
            "Ordinary refusal invokes neither cancellation nor completion");
    f.require_unchanged(before);
}

void exclusion(Fixture &f) {
    const WriteBatch batch{{"SELECT 1", {}}};
    struct Observation {
        int batches = 0;
        int bodies = 0;
        int work = 0;
        StorageError batch_error = StorageError::not_open;
        V23StoppedWriterLease during_work;
    };
    auto observed = std::make_shared<Observation>();
    auto batch_done = [observed](WriteResult result) {
        observed->batch_error = result.error;
        ++observed->batches;
    };
    auto body = [observed](SqliteWorkContext) {
        ++observed->bodies;
        return QVariant{};
    };
    auto work_done = [observed](SqliteWorkResult) { ++observed->work; };

    {
        auto lease = f.reserve();
        require(f.writer.enqueue(batch, batch_done) == StorageError::busy &&
                    f.writer.enqueue_work(body, work_done) == StorageError::busy &&
                    !ContributionReviewWriterAccess::acquire(f.writer),
                "Live reservation excludes batch, work and review");
        f.reject(V23RebuildAccess::acquire(f.writer), FakeOps02UpdateHoldIssuer::issue(), invalid);
        require(observed->batches == 0 && observed->bodies == 0 && observed->work == 0,
                "Blocked work never ran");
        require(f.writer.enqueue(batch, batch_done) == StorageError::busy,
                "Competing lease refusal preserves original reservation");
    }

    require(f.writer.enqueue(batch, batch_done) == StorageError::none,
            "Batch admitted after lease release");
    f.reject(V23RebuildAccess::acquire(f.writer), FakeOps02UpdateHoldIssuer::issue(), invalid);
    require(QTest::qWaitFor([observed] { return observed->batches == 1; }) &&
                observed->batch_error == StorageError::none,
            "Admitted batch drains once");

    require(f.writer.enqueue_work(
                [observed, body, &writer = f.writer](auto context) {
                    observed->during_work = V23RebuildAccess::acquire(writer);
                    return body(context);
                },
                work_done) == StorageError::none,
            "Work admitted after lease release");
    f.reject(V23RebuildAccess::acquire(f.writer), FakeOps02UpdateHoldIssuer::issue(), invalid);
    require(QTest::qWaitFor([observed] { return observed->work == 1; }) && observed->bodies == 1,
            "Admitted work drains once");
    f.reject(std::move(observed->during_work), FakeOps02UpdateHoldIssuer::issue(), invalid);

    require(ContributionReviewWriterAccess::acquire(f.writer),
            "Review admitted after lease release");
    f.reject(V23RebuildAccess::acquire(f.writer), FakeOps02UpdateHoldIssuer::issue(), invalid);
    ContributionReviewWriterAccess::release(f.writer);
    auto lease = f.reserve();
}

void idle_owner_work_exclusion(Fixture &f) {
    int bodies = 0;
    const auto work = [&](SqliteWorkContext context) {
        ++bodies;
        context.begin().commit();
        return QVariant{};
    };

    {
        auto lease = f.reserve();
        const auto refused = f.writer.run_idle_owner_work(work);
        require(refused.transaction == TransactionOutcome::not_started &&
                    refused.error == WorkError::protocol_error,
                QString("Live reservation must refuse idle owner work as not_started/protocol_error "
                        "(transaction=%1, error=%2, body calls=%3)")
                    .arg(static_cast<int>(refused.transaction))
                    .arg(static_cast<int>(refused.error))
                    .arg(bodies));
        require(bodies == 0, "Refused idle owner work never ran its body");
    }

    const auto admitted = f.writer.run_idle_owner_work(work);
    require(admitted.transaction == TransactionOutcome::committed &&
                admitted.error == WorkError::none && bodies == 1,
            "Idle owner work runs and commits once after lease release");
}
} // namespace

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    const auto args = application.arguments();
    if (args.size() != 2) {
        qCritical("Usage: server_storage_021_stage1_controls pinned-v22-1024.sqlite");
        return 1;
    }
    bool passed = true;
    constexpr auto max_pages = std::numeric_limits<std::uint64_t>::max();
    if (estimate_v23_fixture_scan_pages(donor_pages, staged_extent) != exact_scan_pages) {
        qCritical("Scan calculator must count the donor and successor passes");
        passed = false;
    }
    if (estimate_v23_fixture_scan_pages(0, max_pages / 5) != max_pages) {
        qCritical("Scan calculator must admit an exact UINT64_MAX result");
        passed = false;
    }
    if (estimate_v23_fixture_scan_pages(1, max_pages / 5).has_value()) {
        qCritical("Scan calculator must refuse when the sum overflows");
        passed = false;
    }
    const auto run = [&](const char *name, auto check, bool scan_control = false) {
        try {
            Fixture fixture(args[1], scan_control);
            check(fixture);
        } catch (const std::exception &failure) {
            qCritical().noquote() << name << failure.what();
            passed = false;
        }
    };

    run("both omitted", [](Fixture &f) {
        cancel_before_begin(f, f.reserve(), FakeOps02UpdateHoldIssuer::issue());
    });
    run("disk omitted", [](Fixture &f) {
        cancel_before_begin(f, f.reserve(), FakeOps02UpdateHoldIssuer::issue(), {{}, 184'549'376});
    });
    run("memory omitted", [](Fixture &f) {
        cancel_before_begin(f, f.reserve(), FakeOps02UpdateHoldIssuer::issue(), {83'886'080, {}});
    });
    run("disk compiled plus one", [](Fixture &f) {
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(), invalid, {83'886'081, {}});
    });
    run("memory compiled plus one", [](Fixture &f) {
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(), invalid, {{}, 184'549'377});
    });
    for (qsizetype statement = 1; statement <= 5; ++statement)
        run(qPrintable(QString("cancel before statement %1").arg(statement)),
            [statement](Fixture &f) {
                cancel_in_transaction(f, MigrationCheckpoint::before_statement, statement);
            });
    run("cancel before history",
        [](Fixture &f) { cancel_in_transaction(f, MigrationCheckpoint::before_history); });
    run("cancel before commit",
        [](Fixture &f) { cancel_in_transaction(f, MigrationCheckpoint::before_commit); });
    run("uncertain commit", [](Fixture &f) { lost_acknowledgement(f, true); });
    run("uncertain rollback", [](Fixture &f) { lost_acknowledgement(f, false); });
    run("zero disk", [](Fixture &f) { zero_budget(f, {0, {}}); });
    run("zero memory", [](Fixture &f) { zero_budget(f, {{}, 0}); });
    run("scan exact fit", [](Fixture &f) { scan_budget(f, true); }, true);
    run("scan one page less", [](Fixture &f) { scan_budget(f, false); }, true);
    run("invalid lease",
        [](Fixture &f) { f.reject({}, FakeOps02UpdateHoldIssuer::issue(), invalid); });
    run("moved lease", [](Fixture &f) {
        auto source = f.reserve();
        auto owner = std::move(source);
        f.reject(std::move(source), FakeOps02UpdateHoldIssuer::issue(), invalid);
        cancel_before_begin(f, std::move(owner), FakeOps02UpdateHoldIssuer::issue());
    });
    run("destroyed writer lease", [&](Fixture &f) {
        V23StoppedWriterLease stale;
        {
            Fixture owner(args[1]);
            stale = owner.reserve();
        }
        f.reject(std::move(stale), FakeOps02UpdateHoldIssuer::issue(), invalid);
    });
    run("foreign thread", [](Fixture &f) {
        auto lease = f.reserve();
        const auto before = f.file_state();
        MigrationAdmission admission;
        auto calls = std::make_shared<int>(0);
        auto witness = f.witness;
        auto hold = FakeOps02UpdateHoldIssuer::issue();
        std::thread foreign([&] {
            admission = enqueue_v23_rebuild(std::move(witness), std::move(hold), std::move(lease),
                                            {}, {}, [calls](auto) { ++*calls; });
        });
        foreign.join();
        expect_admission(admission, invalid);
        QCoreApplication::processEvents();
        require(*calls == 0, "Foreign call delivers no completion");
        f.require_unchanged(before);
        auto replacement = f.reserve();
    });
    run("empty hold", [](Fixture &f) { f.reject(f.reserve(), {}, invalid); });
    run("moved hold", [](Fixture &f) {
        auto source = FakeOps02UpdateHoldIssuer::issue();
        auto owner = std::move(source);
        f.reject(f.reserve(), std::move(source), invalid);
        cancel_before_begin(f, f.reserve(), std::move(owner));
    });
    run("null completion", [](Fixture &f) {
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(),
                 {StorageError::invalid_work, MigrationReason::none}, {}, true);
    });
    run("invalid authority precedes null completion",
        [](Fixture &f) { f.reject({}, FakeOps02UpdateHoldIssuer::issue(), invalid, {}, true); });
    run("null completion precedes over-ceiling budget", [](Fixture &f) {
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(),
                 {StorageError::invalid_work, MigrationReason::none}, {83'886'081, {}}, true);
    });
    run("tampered witness version", [](Fixture &f) {
        ++f.witness.version;
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(), invalid);
    });
    run("tampered witness prefix", [](Fixture &f) {
        // Keep the original digest width and change one byte.
        f.witness.prefix[0] = static_cast<char>(f.witness.prefix.at(0) ^ 1);
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(), invalid);
    });
    run("tampered witness projection count", [](Fixture &f) {
        ++f.witness.projection_objects;
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(), invalid);
    });
    run("ordinary exact v22 advance", [](Fixture &f) {
        expect_current(migrate(f.writer, request(MigrationMode::advance, compiled_successor())), 22,
                       0);
    });
    run("ordinary exact v22 inspect", [](Fixture &f) {
        expect_current(migrate(f.writer, request(MigrationMode::inspect, compiled_successor())), 22,
                       0);
    });
    run("ordinary v23 advance", [](Fixture &f) { ordinary_v23(f, OrdinaryCase::advance); });
    run("ordinary v23 advance with changed starts",
        [](Fixture &f) { ordinary_v23(f, OrdinaryCase::changed_starts); });
    run("ordinary v23 advance with changed prefix",
        [](Fixture &f) { ordinary_v23(f, OrdinaryCase::changed_prefix); });
    run("ordinary v23 advance with caller-chosen ID",
        [](Fixture &f) { ordinary_v23(f, OrdinaryCase::caller_id); });
    run("ordinary v23 inspect", [](Fixture &f) { ordinary_v23(f, OrdinaryCase::inspect); });
    run("mutual exclusion", exclusion);
    run("idle owner work exclusion", idle_owner_work_exclusion);
    run("shutdown revokes reservation", [](Fixture &f) {
        auto lease = f.reserve();
        auto stopped = std::make_shared<int>(0);
        require(f.writer.shutdown([stopped] { ++*stopped; }) == StorageError::none,
                "Shutdown remains available with a live reservation");
        auto while_stopping = V23RebuildAccess::acquire(f.writer);
        f.reject(std::move(lease), FakeOps02UpdateHoldIssuer::issue(), invalid);
        f.reject(std::move(while_stopping), FakeOps02UpdateHoldIssuer::issue(), invalid);
        f.reject(V23RebuildAccess::acquire(f.writer), FakeOps02UpdateHoldIssuer::issue(), invalid);
        require(QTest::qWaitFor([stopped] { return *stopped == 1; }), "Shutdown completed once");
    });
    run("normal v23 reopen", normal_v23_reopen);
    run("v23 inspection without a fixture profile", [](Fixture &f) {
        commit_and_stop_v23(f);
        const auto path = f.file.path();
        const auto before = f.file.seal();
        const auto missing = path + "/absent.sqlite";
        require(QFileInfo(path).isFile() && !QFileInfo::exists(missing),
                "The stopped main file cannot contain a child database");

        const auto ordinary = inspect_v23_pre_open(path, StorageLimits{});
        const auto absent = inspect_v23_pre_open(missing, StorageLimits{});
        const auto fixture_limits = inspect_v23_pre_open(path, setup_profile);
        require(f.file.seal() == before && !QFileInfo::exists(path + "-journal"),
                "Ordinary inspection leaves the stopped database unchanged");
        const auto *ordinary_reason = std::get_if<MigrationReason>(&ordinary);
        const auto *absent_reason = std::get_if<MigrationReason>(&absent);
        require(ordinary_reason && *ordinary_reason == MigrationReason::resource_limit &&
                    absent_reason && *absent_reason == MigrationReason::resource_limit,
                QString("Missing production limits must refuse before inspecting either path "
                        "(stopped database reason %1, absent path reason %2; -1 is an observation)")
                    .arg(ordinary_reason ? static_cast<int>(*ordinary_reason) : -1)
                    .arg(absent_reason ? static_cast<int>(*absent_reason) : -1));
        require(std::get_if<MigrationReason>(&fixture_limits) &&
                    std::get<MigrationReason>(fixture_limits) == MigrationReason::resource_limit,
                "Ordinary inspection refuses even with the fixture's limits");
    });
    run("private read-only v23 inspection", [](Fixture &f) {
        commit_and_stop_v23(f);
        expect_v23_inspection(f.file, MigrationReason::none);
    });
    for (const auto &[name, drift] : {std::pair{"digest drift", V23Drift::digest},
                                      {"projection drift", V23Drift::projection},
                                      {"unknown head", V23Drift::future}}) {
        const auto specimen = [](V23Drift kind, auto check) {
            return [kind, check](Fixture &f) {
                commit_and_stop_v23(f);
                DisposableFile altered;
                f.file.copy_to(altered);
                check(altered, prepare_v23_drift(altered, kind));
            };
        };
        // 872.17: the normal reopen's unknown head follows every sealed successor entry.
        const auto reopened = drift == V23Drift::future ? V23Drift::past_list : drift;
        run(qPrintable(QString("normal reopen: %1").arg(name)),
            specimen(reopened, refuse_v23_reopen));
        run(qPrintable(QString("private inspection: %1").arg(name)),
            specimen(drift, expect_v23_inspection));
    }
    run("v22 W1 valid-input control", [](Fixture &f) {
        w1_v22_positive(f);
        qInfo("Passed v22 W1 valid-input control");
    });
    run("v23 W1 staging refusal control", [](Fixture &f) {
        w1_refuses_v23(f);
        qInfo("Passed v23 W1 staging refusal control");
    });
    run("v23 port and reader controls", owning_port_controls);
#ifdef SUBATHON_RATES_015_V24
    v24_controls(run);
#endif
    return passed ? 0 : 1;
}
