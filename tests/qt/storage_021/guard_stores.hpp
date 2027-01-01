// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #738: the stores of server_storage_021_guard, the versions 1 to 3 of the domain list (K23 of
// sqlite-successor-catalog-v1.md). control_tests.cpp, linked to a list of format 1, makes the
// stopped v23 donors in a process of its own: the 128 donor plans alone (bare), with W1, capture A
// and plan P (owning), and with the rate edits too (rates). Version 1 takes every row of its donor
// by SQL alone, version 2 adds the literal step, and the real guarded advance makes version 3.
#include "../storage_035/format2/domain_advance.hpp"

#include <QProcess>
#include <map>

namespace {
namespace domain = storage_035_domain;
namespace s35 = storage_035_fixture;
using domain::Observer;
enum class Kind { bare, owning, rates };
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

// Version 1 in the empty `file` with every row of the stopped `from`: rowids, storage classes and
// bytes, the same columns in the same order, and the triggers of the release as they were.
void write_first(const DisposableFile &file, const DisposableFile &from) {
    const auto seal = from.seal();
    const auto rows = domain::contents(from.path());
    domain::write_first(file.path());
    {
        Observer db(file.path());
        (void)db.rows("ATTACH '" + from.path().replace("'", "''") + "' AS donor");
        (void)db.rows("BEGIN");
        const auto triggers = db.rows("SELECT name,sql FROM sqlite_schema WHERE type='trigger'");
        for (const auto &trigger : triggers)
            (void)db.rows("DROP TRIGGER main." + trigger[0].toString());
        for (const auto &[name, unused] : rows) {
            const QString table = name, info = "SELECT * FROM pragma_table_info('%1','%2')";
            const auto own = db.rows(info.arg(table, "main"));
            require(!own.isEmpty() && own == db.rows(info.arg(table, "donor")),
                    table + " keeps its columns");
            QString columns = "rowid";
            for (const auto &column : own)
                columns += ',' + column[1].toString();
            (void)db.rows("DELETE FROM main." + table);
            (void)db.rows("INSERT INTO main." + table + '(' + columns + ") SELECT " + columns +
                          " FROM donor." + table);
        }
        for (const auto &trigger : triggers)
            (void)db.rows(trigger[1].toString());
        (void)db.rows("COMMIT");
        account_sessions_fixture::healthy(db);
    }
    for (const auto &[table, now] : domain::contents(file.path()))
        require(rows.contains(table) ? now == rows.at(table) : now.empty(),
                QString(table) + " has exactly the rows of the donor, or is new and empty");
    require(from.seal() == seal, "The donor keeps its bytes");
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

const DisposableFile &master(Kind kind, int version) {
    static std::map<std::pair<Kind, int>, DisposableFile> made;
    if (const auto found = made.find({kind, version}); found != made.end())
        return found->second;
    const auto &first = version == 1 ? donor(kind) : master(kind, 1);
    const auto &file = made[{kind, version}];
    if (version == 1) {
        expect_list();
        write_first(file, first);
    } else {
        first.copy_to(file);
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
    if (kind != Kind::bare)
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
    const bool bare = kind == Kind::bare;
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
           bare ? "4B 1 01" : "43 116 53524331, 4B 1 01, 57 13 636F6E66");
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
