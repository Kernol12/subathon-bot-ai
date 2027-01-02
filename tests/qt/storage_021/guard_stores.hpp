// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #738: the stores of server_storage_021_guard, the versions 1 to 3 of the domain list (K23 of
// sqlite-successor-catalog-v1.md). Version 1 comes from the frozen release and its own owners: the
// 128 donor plans alone (bare), with W1 (clock), with capture A, plan P and its holds (owning), and
// with the rate edits too (rates). Version 2 adds the literal step, and the real guarded advance
// makes version 3. The stopped v23 stores that control_tests.cpp, linked to a list of format 1,
// writes in a process of its own are only compared with them.
#include "../storage_035/format2/store_digest.hpp"

#include <QProcess>
#include <map>

namespace {
namespace domain = storage_035_domain;
namespace s35 = storage_035_fixture;
using domain::Observer;
enum class Kind { bare, clock, owning, rates };
QString pinned_donor; // the v22 donor of STORAGE-021, from the command line

// A whole store: first its files, then every row, schema object, header and history, read through
// a connection of its own that checkpoints nothing beside an open writer.
struct Image {
    FileState files;
    bool journal = false;
    domain::Tables tables;
    SqlRows schema, header, history;
    bool operator==(const Image &) const = default;
};
Image image(const QString &path) {
    const FileState files{main_digest(path), wal_bytes(path)};
    const bool journal = QFileInfo::exists(path + "-journal");
    Observer db(path);
    return {files,
            journal,
            domain::contents(path),
            db.rows(domain::schema),
            db.rows("SELECT * FROM subathon_catalog"),
            db.rows(select_history)};
}
void open(SqliteWriter &writer, const QString &path, StorageError expected = StorageError::none) {
    const auto got = writer.open(path, setup_profile);
    require(got == expected, QString("Open gives %1, not %2").arg(int(got)).arg(int(expected)));
}

const DisposableFile &donor(Kind kind) {
    static std::map<Kind, DisposableFile> made;
    const bool first = !made.contains(kind);
    const auto &file = made[kind];
    if (!first)
        return file;
    QString program = SUBATHON_GUARD_PLAIN_PROGRAM;
#ifdef SUBATHON_GUARD_RATES_PROGRAM
    if (kind == Kind::rates)
        program = SUBATHON_GUARD_RATES_PROGRAM;
#endif
    const QString name = kind == Kind::bare ? "bare" : kind == Kind::owning ? "owning" : "rates";
    require(!QFileInfo::exists(file.path()) &&
                QProcess::execute(program, {pinned_donor, "--export-v23", name, file.path()}) == 0,
            "The producer of the v23 store exits normally");
    authenticate_stopped_v23(file, kind == Kind::bare ? 128 : 131);
    expect_v23_inspection(file, MigrationReason::none); // exactly the 294 objects, unchanged
    return file;
}

void expect_contents(const QString &path, Kind kind, bool exact = false);

// The linked list against numbers of their own. The identities, prefixes and sizes come from a
// separate script over the frozen objects, the seeds and the statements of the two later steps, the
// limits and both allowances from K23.
void expect_list() {
    QStringList steps;
    for (const auto &e : sqlite_successor_catalog().entries)
        steps << QString("%1 %2 %3 %4 %5 %6")
                     .arg(e.version)
                     .arg(domain::text(e.id))
                     .arg(e.statements.size())
                     .arg(e.projection.size())
                     .arg(domain::text(e.step_sha256_hex), domain::text(e.prefix_sha256_hex));
    require(steps ==
                QStringList{"1 release-bootstrap-v1 195 408 "
                            "45248f907e42e94f6dec4028281cd6a2447246171b37647ef25537e0fda2ca17 "
                            "da48dda1a347a3e6ab834a96e0cf5893a273a7ee1d1a104a5ad9ba72fbd2fa48",
                            "2 fixture-domain-two 1 410 "
                            "143a2e9348b39c6b5e9ec1934bac734b64d148ad4922dcf63cdab857e42380d7 "
                            "eb445ed53aaa31784b8731b15b12341ddfd319d828ed6e5c30cc30608aec11ba",
                            "3 fixture-domain-three 9 424 "
                            "c2e453f790d0a6954ca53f75c0723e942e404c62a4a7ab541926a7e2caff3a74 "
                            "8b12bf937cbf8f52e4300520a62f563bcea496097537e2c89671f271764427e7"},
            "The linked list: " + steps.join(", "));
    domain::require_seals({{3, 20, 424, 825'239}, {24, 277, 860, 955'012}},
                          {221, 8'804, 432, 477'529});
}

// The 128 donor plans with their receipt, configuration and context, as bounds_tests.cpp spells
// them for the v22 donor.
constexpr const char *donor_plans[]{
    "INSERT INTO subathon_retained_configurations VALUES(X'4b',X'01')",
    "INSERT INTO subathon_retained_contexts VALUES(X'43',X'01',X'4b')",
    "INSERT INTO subathon_receipts(receipt_id,provider,source_account,identifier_namespace,"
    "opaque_id,event_type,schema_version,server_timestamp_utc_ms,connection_ref,configuration_ref,"
    "modifier_context_ref) VALUES(X'0000000000000001',X'50',X'41',X'4e',X'49',X'45',1,0,X'53',"
    "X'4b',X'43')",
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<128) INSERT INTO "
    "subathon_plan_headers(plan_ref,event_ref,root_event_ref,receipt_id,head_revision) SELECT "
    "CAST(printf('plan-%03d',i) AS BLOB),X'45',X'45',X'0000000000000001',X'0000000000000001' FROM "
    "n ORDER BY i",
    "INSERT INTO subathon_plan_revisions(plan_ref,revision,payment_evidence,monetary,missing_rate,"
    "review,evidence_policy,policy_ref,application,reversal,settlement,valuation_state) SELECT "
    "plan_ref,head_revision,0,0,0,0,0,X'50',0,0,0,0 FROM subathon_plan_headers ORDER BY plan_ref"};

// The real W1 on an empty version 1 of its own, because it refuses a store with rows. Its five rows
// then go beside the plans, W after K. The quote in the path shows that ATTACH binds it.
void add_w1(const QString &path) {
    const QTemporaryDir directory(QDir::tempPath() + "/w1's-XXXXXX");
    const auto source = directory.filePath("store.sqlite"), name = QUuid::createUuid().toString();
    domain::write_first(source);
    auto empty = domain::contents(source), expected = domain::contents(path);
    SqliteWriter writer;
    open(writer, source);
    require(attempt_w1(writer) ==
                decltype(attempt_w1(writer)){SqliteBundleInitialDisposition::inserted},
            "W1 initializes an empty version 1");
    shutdown_writer(writer);
    auto rows = domain::contents(source);
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path);
        require(db.open(), "Open the stopped store with the plans");
        QSqlQuery q(db);
        require(q.prepare("ATTACH ? AS w1"), "Prepare the store of W1");
        q.addBindValue(source);
        require(q.exec(), "Attach the store of W1");
        // The checkpoint before the head, as the trigger of the head demands.
        for (const QByteArray table :
             {"subathon_retained_configurations", "subathon_app_states", "subathon_clock_evidence",
              "subathon_clock_checkpoint", "subathon_app_head"}) {
            require(q.exec("INSERT INTO main." + table + " SELECT * FROM w1." + table),
                    QString(table));
            auto &row = rows.at(table).at(0);
            if (table == "subathon_retained_configurations")
                row[0].bytes = "2";
            expected[table].push_back(row);
            require(rows.at(table).size() == 1 && empty.at(table).empty(), "One row of W1");
            rows.at(table).clear();
        }
    }
    QSqlDatabase::removeDatabase(name);
    require(rows == empty && domain::contents(path) == expected,
            "W1 writes these five rows alone, and they stand unchanged beside the plans");
}

// Version 1 as a stopped store, without any older store: the plans by SQL on release 1, then W1,
// then the owners of the release through the real writer. Each kind adds to the one before.
const DisposableFile &first(Kind kind) {
    static std::map<Kind, DisposableFile> made;
    if (const auto found = made.find(kind); found != made.end())
        return found->second;
    const auto &file = made[kind];
    if (kind == Kind::bare) {
        expect_list();
        domain::write_first(file.path());
        Observer db(file.path());
        for (const auto *sql : donor_plans)
            (void)db.rows(sql);
    } else {
        first(Kind(int(kind) - 1)).copy_to(file);
        if (kind == Kind::clock) {
            add_w1(file.path());
        } else {
            SqliteWriter writer;
            open(writer, file.path());
#ifdef SUBATHON_RATES_015_V24
            kind == Kind::rates ? seed_rates(writer) : seed_owning_rows(writer);
#else
            seed_owning_rows(writer);
#endif
            shutdown_writer(writer);
        }
    }
    {
        Observer db(file.path());
        account_sessions_fixture::healthy(db);
    }
    domain::require_version(file.path(), 1);
    return file;
}
// --export-h1, for the programs that start from these rows.
[[maybe_unused]] void export_first(const QString &kind, const QString &path) {
    require(!QFileInfo::exists(path) && (kind == "clock" || kind == "owning"),
            "A known kind of store and an unused path");
    const auto &file = first(kind == "clock" ? Kind::clock : Kind::owning);
    const auto seal = file.seal();
    SqliteWriter writer;
    open(writer, file.path());
    expect_contents(file.path(), kind == "clock" ? Kind::clock : Kind::owning);
    shutdown_writer(writer);
    require(file.seal() == seal && QFile::copy(file.path(), path) && main_digest(path) == seal,
            "Write the stopped store");
}

// The stopped version 1 of `kind`, opened by the real writer and before any step: unchanged by the
// open, the literals below, and column by column and row by row the old stopped v23 store. Both
// have the digest that was computed from the v23 store alone (#738), which stays when that store
// goes.
void expect_first(const DisposableFile &file, Kind kind) {
    const auto before = image(file.path());
    const auto &old = donor(kind);
    const auto seal = old.seal();
    const auto rows = domain::contents(old.path());
    const auto digest =
        kind == Kind::bare     ? "2e1dff76a4b136f754abf1ce102def74a61ecce26326c9f3abcca002d96b27be"
        : kind == Kind::owning ? "b6f5ab1b63b6cd0fa071b6cb730e5b3de81d9b652112556bef0099e6f89e7788"
                               : "9272ad1c6d0d3f297b3bf222654fe401a7bafa752cf4738e62d0f511f0dddd83";
    domain::expect_digest(old.path(), rows, digest);
    domain::expect_digest(file.path(), before.tables, digest);
    SqliteWriter writer;
    open(writer, file.path());
    require(image(file.path()) == before, "The open changes nothing");
    expect_contents(file.path(), kind);
    expect_contents(old.path(), kind); // seed_rates writes both, so equality alone proves no value
    Observer now(file.path()), then(old.path());
    for (const auto &[table, unused] : rows)
        require(before.tables.contains(table), QString(table) + " is in the release");
    for (const auto &[table, own] : before.tables) {
        const auto columns = "SELECT * FROM pragma_table_info('" + QString(table) + "')";
        require(rows.contains(table)
                    ? own == rows.at(table) && now.rows(columns) == then.rows(columns)
                    : own.empty(),
                QString(table) + " has exactly the rows of the v23 store, or is new and empty");
    }
    shutdown_writer(writer);
    require(image(file.path()) == before && old.seal() == seal, "Both stores keep their bytes");
}

const DisposableFile &master(Kind kind, int version) {
    static std::map<std::pair<Kind, int>, DisposableFile> made;
    if (const auto found = made.find({kind, version}); found != made.end())
        return found->second;
    const auto &from = version == 1 ? first(kind) : master(kind, 1);
    const auto &file = made[{kind, version}];
    from.copy_to(file);
    if (version == 1) {
        expect_first(file, kind);
    } else {
        auto expected = domain::contents(file.path());
        if (version == 2) {
            domain::add_second(file);
            expected["fixture_domain_a"] = {};
            require(domain::contents(file.path()) == expected, "The step adds one empty table");
        } else {
            SqliteWriter writer;
            open(writer, file.path());
            expect_contents(file.path(), kind);
            domain::advance(writer, file.path(), 1);
        }
    }
    domain::require_version(file.path(), version);
    return file;
}

// The literal contents of a store: the number of rows of every table that is not empty, used by a
// receipt or not, then the rows themselves. `exact` is a store after install_exact.
void expect_contents(const QString &path, Kind kind, bool exact) {
    Observer db(path);
    const auto expect = [&db](const QString &sql, const QString &expected) {
        QStringList lines;
        for (const auto &row : db.rows(sql))
            lines << row[0].toString();
        require(lines.join(", ") == expected, lines.join(", ") + " instead of " + expected);
    };
    QStringList counts;
    for (const auto &[table, rows] : domain::contents(path))
        if (!rows.empty())
            counts << QString("%1 %2").arg(table.mid(9)).arg(rows.size());
    QString expected =
        "contribution_allocator 1, plan_headers 128, plan_revisions 128, rate_head 1, "
        "rate_revisions 1, receipt_allocator 1, receipts 1, retained_configurations 1, "
        "retained_contexts 1";
    if (kind == Kind::clock) // W1 alone
        expected = "app_head 1, app_states 1, clock_checkpoint 1, clock_evidence 1, "
                   "contribution_allocator 1, plan_headers 128, plan_revisions 128, rate_head 1, "
                   "rate_revisions 1, receipt_allocator 1, receipts 1, retained_configurations 2, "
                   "retained_contexts 1";
    else if (kind != Kind::bare)
        expected =
            "app_head 1, app_states 1, clock_checkpoint 1, clock_evidence 1, "
            "contribution_allocator 1, contribution_observations 1, contributions 1, "
            "hold_cause_observations 3, hold_causes 3, hold_detection_observations 3, "
            "hold_detections 3, hold_heads 3, hold_mutations 3, hold_occurrences 3, "
            "hold_versions 3, plan_headers 129, plan_requests 3, plan_revisions 131, "
            "plan_rules 3, rate_head 1, rate_revisions 1, receipt_allocator 1, receipt_attempts 1, "
            "receipts 2, reference_initial_captures 1, retained_configurations 3, "
            "retained_contexts 3";
    if (kind == Kind::rates) // E, then S by O, T by Q, R by O2 and U by the removal of O2
        expected.replace("rate_head 1, rate_revisions 1", "rate_decisions 4, rate_head 1, "
                                                          "rate_occurrences 3, rate_revisions 5");
    expected += exact ? ", valuation_snapshots 1" : "";
    require(counts.join(", ") == expected, "The rows of every table: " + counts.join(", "));
    if (kind == Kind::rates) { // and the original value of each override, O and O2 removed since
        expect("SELECT concat_ws(' after ',snapshot_ref,parent_ref) FROM subathon_rate_revisions "
               "ORDER BY rowid",
               "E, S after E, T after S, R after T, U after R");
        // The four length bytes too, so a longer decimal with the same first characters fails.
        expect("SELECT concat_ws(' ',override_ref,revision_ref,hex(substr(body,20+"
               "length(override_ref),4)),CAST(substr(body,24+length(override_ref),4) AS TEXT)) "
               "FROM subathon_rate_occurrences ORDER BY rowid",
               "O S 00000004 1.25, Q T 00000004 0.50, O2 R 00000004 1.50");
    }
    const bool bare = kind == Kind::bare || kind == Kind::clock; // No receipt but that of the plans
    if (kind != Kind::bare) {
        expect("SELECT concat_ws(' ',h.token,format_ref,document,configuration_ref,lifecycle,phase,"
               "main_remaining_ms,grace_remaining_ms,awaiting_confirmation,time_debt_ms,"
               "balance_count) FROM subathon_app_head h JOIN subathon_app_states USING(token)",
               "A E active W 1 0 10000 0 0 0 0");
        expect("SELECT concat_ws(' ',base_token,configuration_ref,format_version,generation,"
               "revision,root_ordinal,main_ms,grace_ms,cadence_ms,ledger_revision,hex(document)) "
               "FROM subathon_clock_checkpoint",
               "A W 1 1 1 0 10000 0 1000 0 "
               "0000000001490000000154000000014C0000000150000000014F000000014300000001560100000000"
               "000000000100000000000000000100000000000000000000");
        expect("SELECT concat_ws(' ',revision,ordinal,kind,installation_ref,timer_ref,lineage_ref,"
               "base_token,configuration_ref,ledger_revision,operation_scope,operation_ref,"
               "hex(document)) FROM subathon_clock_evidence",
               "1 0 0 I T L A W 0 S J "
               "0000000035010000000153000000014A00000001410000000141000000000000000000000000000000"
               "0000000000000000010000000000000001");
    }
    const QString money = exact ? " 10 EUR" : "";
    expect("SELECT concat_ws(' ',ltrim(hex(receipt_id),'0'),hex(configuration_ref),"
           "hex(modifier_context_ref),(SELECT count(*) FROM subathon_plan_headers h WHERE "
           "h.receipt_id=r.receipt_id),CAST(money_original_decimal AS TEXT),CAST(money_currency "
           "AS TEXT)) FROM subathon_receipts r ORDER BY receipt_id",
           bare ? QString("1 4B 43 128") : "1 4B 43 128, 7 43 58 1" + money);
    expect("SELECT concat_ws(' ',ltrim(hex(receipt_id),'0'),ordinal,CAST(money_original_decimal AS "
           "TEXT),CAST(money_currency AS TEXT)) FROM subathon_receipt_attempts",
           bare ? QString() : "7 1" + money);
    expect("SELECT concat_ws(' ',hex(reference),length(document),hex(substr(document,1,4))) FROM "
           "subathon_retained_configurations ORDER BY reference",
           kind == Kind::bare    ? "4B 1 01"
           : kind == Kind::clock ? "4B 1 01, 57 13 636F6E66"
                                 : "43 116 53524331, 4B 1 01, 57 13 636F6E66");
    expect("SELECT concat_ws(' ',hex(reference),length(document),hex(substr(document,1,4)),"
           "hex(configuration_ref)) FROM subathon_retained_contexts ORDER BY reference",
           bare ? "43 1 01 4B" : "43 1 01 4B, 58 157 53524131 43, 59 138 53525831 43");
    expect("WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<128) SELECT "
           "count(*) FROM n JOIN subathon_plan_headers h ON h.plan_ref=CAST(printf('plan-%03d',i) "
           "AS BLOB) JOIN subathon_plan_revisions r USING(plan_ref) WHERE "
           "h.receipt_id=X'0000000000000001' AND h.event_ref=X'45' AND h.root_event_ref=X'45' AND "
           "h.head_revision=X'0000000000000001' AND r.revision=X'0000000000000001' AND "
           "r.parent_revision IS NULL AND r.policy_ref=X'50' AND r.valuation_state=0 AND "
           "r.valuation_format=0",
           "128");
    expect("SELECT concat_ws(' ',ltrim(hex(r.revision),'0'),'parent',ltrim(hex(r.parent_revision),"
           "'0'),CAST(c.hold_ref AS TEXT),o.finalized_units) FROM subathon_plan_revisions r JOIN "
           "subathon_hold_causes c ON c.plan_ref=r.plan_ref AND c.plan_revision=r.revision JOIN "
           "subathon_hold_occurrences o USING(hold_ref) JOIN subathon_hold_detections "
           "USING(hold_ref) JOIN subathon_hold_heads USING(hold_ref) WHERE r.plan_ref=X'50' "
           "ORDER BY r.revision",
           bare ? ""
                : "1 parent  hold-1 600000, 2 parent 1 hold-2 600000, 3 parent 2 hold-3 600000");
}

// The exact rows of plan P in a stopped store of one version, as verify_exact reads them at v23.
auto exact_rows(int version) {
    return [version](const DisposableFile &file, const char *tags) {
        domain::require_store(file.path(), version);
        const QString of = " FROM subathon_plan_revisions WHERE plan_ref=X'50' ";
        expect_rows(read_stopped(file,
                                 "SELECT group_concat(valuation_format,'') FROM (SELECT "
                                 "valuation_format" +
                                     of + "ORDER BY revision)",
                                 1),
                    {{QString::fromLatin1(tags)}}, "Exact expected legacy/exact revision order");
        for (const auto &row :
             read_stopped(file,
                          "SELECT exact_format_ref,exact_document,exact_snapshot_ref,"
                          "historical_resolution_ref,effective_rate_decimal" +
                              of + "AND valuation_format=1",
                          3))
            expect_rows({row},
                        {{blob(exact_key_format), blob(snapshot_evk), blob(snapshot_key), {}, {}}},
                        "Exact BLOBs, linked snapshot and absent legacy valuation scalars");
    };
}

// A copy of one master. Its picture is that of the stopped file and stays the reference. The open
// by the real writer changes nothing in it: of the files it only adds an empty WAL, which FileState
// reads as no bytes, as it reads a missing one. Then the literals, before any step.
struct Store {
    Store(int from, Kind kind = Kind::bare) : version(from) {
        master(kind, from).copy_to(file);
        before = image(path());
        open(writer, path());
        unchanged();
        expect_contents(path(), kind);
        settings = owner_settings(writer);
    }
    QString path() const { return file.path(); }
    FileState file_state() const { return {main_digest(path()), wal_bytes(path())}; }
    void require_unchanged(const FileState &files) const {
        require(file_state() == files && image(path()) == before,
                "No file, row, schema object, header or history changes");
    }
    void unchanged() const { require_unchanged(before.files); }
    void stop() {
        shutdown_writer(writer);
        unchanged();
    }

    const int version;
    DisposableFile file;
    std::unique_ptr<SqliteWriter> owner = std::make_unique<SqliteWriter>();
    SqliteWriter &writer = *owner;
    Image before;
    QList<SqlRows> settings; // owner TEMP and spill values before any run
};
} // namespace
