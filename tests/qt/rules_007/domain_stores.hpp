// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #738: the stores of the RULES-007 programs on domain/successor_fixture_entries.inc. Version 1 is
// the real release 1, made by SQL alone and given its clock checkpoint by the real W1. Version 2
// adds the effects table, and only the real guarded advance makes version 3, the last one. The
// expected values are literals of their own; the setup takes its statements from the linked list.
#include "../storage_035/format2/store_digest.hpp"

#include <QProcess>

namespace rules_007 {
using namespace subathon::server;
using qt_test_support::require;
namespace domain = storage_035_domain;
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;
using domain::Observer;
using domain::Tables;

// A whole store: its files, then every row, schema object, header and history, read through a
// connection of its own that checkpoints nothing beside an open writer.
struct Picture {
    std::array<QByteArray, 2> files; // The main file and the WAL; a missing WAL has no bytes.
    bool journal = false;
    Tables tables;
    SqlRows schema, header, history;
    bool operator==(const Picture &) const = default;
};
inline Picture picture(const QString &path) {
    Picture out;
    for (const auto &[to, name] : {std::pair{&out.files[0], path}, {&out.files[1], path + "-wal"}})
        if (QFile file(name); file.exists()) {
            require(file.open(QIODevice::ReadOnly), "Read a file of the store");
            *to = file.readAll();
        }
    out.journal = QFileInfo::exists(path + "-journal");
    Observer db(path);
    out.tables = domain::contents(path);
    out.schema = db.rows(domain::schema);
    out.header = db.rows("SELECT * FROM subathon_catalog");
    out.history = db.rows(s3::select_history);
    return out;
}

// The linked list and its releases against the numbers of the separate script.
inline void expect_rules_list() {
    QStringList steps;
    for (const auto &e : sd::sqlite_successor_catalog().entries)
        steps << QString("%1 %2 %3 %4 %5 %6")
                     .arg(e.version)
                     .arg(domain::text(e.id))
                     .arg(e.statements.size())
                     .arg(e.projection.size())
                     .arg(domain::text(e.step_sha256_hex), domain::text(e.prefix_sha256_hex));
    for (const auto &r : sd::sqlite_successor_catalog().releases)
        steps << QString("release %1 %2 %3")
                     .arg(r.version)
                     .arg(domain::text(r.id), domain::text(r.step_sha256_hex));
    require(steps ==
                QStringList{"1 release-bootstrap-v1 195 408 "
                            "45248f907e42e94f6dec4028281cd6a2447246171b37647ef25537e0fda2ca17 "
                            "da48dda1a347a3e6ab834a96e0cf5893a273a7ee1d1a104a5ad9ba72fbd2fa48",
                            "2 fixture-rules-effects 1 409 "
                            "915726f15feff7ccaf9296cf31b042a128307c8938f98db493ef0a9f4f98b319 "
                            "9d17a755a7e5f24f856d2d533510706f4508ca7e9501776af556ebcb2f73a19e",
                            "3 fixture-rules-owners 3 412 "
                            "a61b676bd1d67b5f976ade7d8ed92e11e97d3be7db69b0887cd68add5eccdfaf "
                            "55b77648c260b52b33017750dd19cf21cae7419ba03abadbea4c05d075d5702d",
                            "release 1 release-bootstrap-v1 "
                            "45248f907e42e94f6dec4028281cd6a2447246171b37647ef25537e0fda2ca17",
                            "release 3 fixture-rules-owners "
                            "a61b676bd1d67b5f976ade7d8ed92e11e97d3be7db69b0887cd68add5eccdfaf"},
            "The linked list: " + steps.join(", "));
    domain::require_seals({{3, 21, 412, 822'068}, {18, 187, 836, 944'824}},
                          {215, 8'804, 420, 472'435});
}

// The store is exactly version `head`: header, history, whole schema, integrity and references.
inline void expect_head(const QString &path, int head) {
    static const auto release = domain::whole_schema(1);
    Observer db(path);
    s3::expect_rows(db.rows("SELECT * FROM subathon_catalog"),
                    {{s3::integer(1), s3::integer(2), "subathon.sqlite-store"}}, "The header");
    const auto hex = [](const char *digest) { return s3::blob(QByteArray::fromHex(digest)); };
    s3::expect_rows(
        db.rows(s3::select_history),
        SqlRows{{s3::integer(1), "release-bootstrap-v1",
                 hex("45248f907e42e94f6dec4028281cd6a2447246171b37647ef25537e0fda2ca17")},
                {s3::integer(2), "fixture-rules-effects",
                 hex("915726f15feff7ccaf9296cf31b042a128307c8938f98db493ef0a9f4f98b319")},
                {s3::integer(3), "fixture-rules-owners",
                 hex("a61b676bd1d67b5f976ade7d8ed92e11e97d3be7db69b0887cd68add5eccdfaf")}}
            .first(head),
        "The exact history");
    auto schema = release;
    auto at = std::ranges::find(schema, QVariant("table"), [](const auto &o) { return o[0]; });
    const auto table = [&](const QString &name, const QString &columns) {
        at =
            schema.insert(at, SqlRow{"table", name, name, "CREATE TABLE " + name + columns, 0}) + 1;
    };
    if (head >= 2)
        table("rules007_effects", "(rule BLOB NOT NULL, event BLOB NOT NULL, ms INTEGER NOT NULL "
                                  "CHECK(ms<>13))");
    if (head == 3) {
        table("rules007_groups", "(source BLOB NOT NULL, occurrence BLOB NOT NULL, queue_order "
                                 "INTEGER NOT NULL, state INTEGER NOT NULL)");
        table("rules007_jobs", "(job BLOB NOT NULL)");
        table("rules007_modifiers", "(name BLOB NOT NULL, active INTEGER NOT NULL)");
    }
    require(db.rows(domain::schema) == schema, "The whole schema, NULL SQL included");
    account_sessions_fixture::healthy(db);
}
// Version 2 on the stopped version 1: the step of the linked list and its history row.
inline void add_effects(const s3::DisposableFile &file) {
    const auto &step = sd::sqlite_successor_catalog().entries[1];
    session_016_v26::apply_step(file, step.statements, 2, step.id, step.step_sha256_hex);
}
// After an advance: every earlier row with its rowid, types and bytes, and the new tables empty.
inline void expect_advanced(const QString &path, Tables tables) {
    for (const auto *table :
         {"rules007_effects", "rules007_modifiers", "rules007_jobs", "rules007_groups"})
        tables[table] = {};
    require(domain::contents(path) == tables, "Every earlier row, and the new tables are empty");
    expect_head(path, 3);
}

// What a Scenario holds before its first step, by the path of its base: every table of the v23
// store that the program of format 1 makes of the same head, the digest computed from that store
// alone, which stays when the store goes, and the literals of the head's state, its Main and its
// balances.
struct Donor {
    Tables tables;
    const char *digest;
    QString counts, state, main, balances;
};
inline std::map<QString, Donor> &donors() {
    static std::map<QString, Donor> made;
    return made;
}
inline void make_donor(const QString &base, const ApplicationStateSnapshot &head) {
    const bool track = !head.balances.empty();
    const auto hex = [](const auto &text) {
        return QByteArray(text.data(), qsizetype(text.size())).toHex();
    };
    const s3::DisposableFile old;
    require(QProcess::execute(SUBATHON_RULES_V23_PROGRAM,
                              {"--export-v23", old.path(), hex(head.envelope.format_ref),
                               hex(head.envelope.document),
                               QString::number(head.timer.main_remaining_ms),
                               QString::number(track)}) == 0,
            "The producer of the v23 store exits normally");
    const auto *digest = head.envelope.format_ref != "E"
                             ? "9fe4afbca16b0b9e4e4279a2d0f620d109062510844b53d32420d2fc7d5b2f91"
                         : track
                             ? "c5689c42f16edd22aed498044256f8d233b344806de0359901c2544f0691602e"
                             : "1f321d219263390910340a1e6419a4f89f9f276105505308462528a53d79f1e6";
    const auto tables = domain::contents(old.path());
    domain::expect_digest(old.path(), tables, digest);
    donors()[base] = {tables,
                      digest,
                      track ? "app_balances 1, " : "",
                      head.envelope.format_ref == "E"
                          ? "E 6 acti"
                          : "subathon.internal.application-state.v1 88 SAS1",
                      track ? "3600000" : "10000",
                      track ? "A 2 track-a 0" : ""};
}
inline void expect_before_steps(const QString &path, const QString &base) {
    const auto &[tables, digest, balance_count, state, main, balances] = donors().at(base);
    const auto actual = domain::contents(path);
    domain::expect_digest(path, actual, digest);
    expect_head(path, 1); // the columns of the empty tables too
    require(tables.size() == 108, "The v23 store has its 108 tables");
    QStringList counts;
    for (const auto &[table, rows] : tables)
        require(actual.contains(table) && actual.at(table) == rows,
                QString(table) + " has every row of the v23 store of this head");
    for (const auto &[table, rows] : actual) {
        require(rows.empty() || tables.contains(table), QString(table) + " is new and empty");
        if (!rows.empty())
            counts << QString("%1 %2").arg(table.mid(9)).arg(rows.size());
    }
    require(counts.join(", ") ==
                balance_count +
                    "app_head 1, app_operations 1, app_states 3, clock_checkpoint 1, "
                    "clock_evidence 1, contribution_allocator 1, plan_headers 1, plan_revisions 1, "
                    "rate_head 1, rate_revisions 1, receipt_allocator 1, receipt_attempts 1, "
                    "receipts 1, retained_configurations 2, retained_contexts 1",
            "The rows of every table: " + counts.join(", "));
    Observer db(path);
    const auto expect = [&db](const QString &columns, const QString &from,
                              const QString &expected) {
        QStringList lines;
        for (const auto &row : db.rows("SELECT concat_ws(' '," + columns + ") FROM subathon_" +
                                       from + " ORDER BY rowid"))
            lines << row[0].toString();
        require(lines.join(", ") == expected, lines.join(", ") + " instead of " + expected);
    };
    expect("token", "app_head", "A");
    expect(
        "token,format_ref,length(document),CAST(substr(document,1,4) AS TEXT),configuration_ref,"
        "lifecycle,phase,main_remaining_ms,grace_remaining_ms,awaiting_confirmation,time_debt_ms,"
        "balance_count",
        "app_states",
        QString("A %1 W 1 0 %2 0 0 0 %3, seed-before seed-state 19 seed arrival-cfg 0 0 0 0 0 0 "
                "0, seed-after seed-state 19 seed arrival-cfg 0 0 0 0 0 0 0")
            .arg(state, main, balances.isEmpty() ? "0" : "1"));
    expect("token,balance_kind,target_ref,units", "app_balances", balances);
    expect("base_token,configuration_ref,format_version,generation,revision,root_ordinal,main_ms,"
           "grace_ms,cadence_ms,ledger_revision,hex(document)",
           "clock_checkpoint",
           "A W 1 1 1 0 " + main +
               " 0 1000 0 "
               "00000000014900000001540000"
               "00014C0000000150000000014F00000001430000000156010000000000000000010000000000000000"
               "0100000000000000000000");
    expect("revision,ordinal,kind,installation_ref,timer_ref,lineage_ref,base_token,"
           "configuration_ref,ledger_revision,operation_scope,operation_ref,hex(document)",
           "clock_evidence",
           "1 0 0 I T L A W 0 S J "
           "0000000035010000000153000000014A000000014100000001410000000000000000000000000000000000"
           "000000000000010000000000000001");
    expect("reference,document", "retained_configurations",
           "W configuration, arrival-cfg configuration");
    expect("reference,document,configuration_ref", "retained_contexts", "ctx arrival arrival-cfg");
    expect("ltrim(hex(receipt_id),'0'),provider,source_account,identifier_namespace,opaque_id,"
           "configuration_ref,modifier_context_ref",
           "receipts", "1 seed account event id-seed-origin arrival-cfg ctx");
    expect("plan_ref,event_ref,root_event_ref,hex(receipt_id),hex(head_revision)", "plan_headers",
           "seed-plan seed-origin seed-origin 0000000000000001 0000000000000001");
    expect("plan_ref,hex(revision),parent_revision,policy_ref,valuation_format", "plan_revisions",
           "seed-plan 0000000000000001 seed-policy 0");
    expect("operation_scope,operation_ref,operation_kind,subject_kind,hex(receipt_id),plan_ref,"
           "head_token,before_token,after_token,choices_format_ref",
           "app_operations",
           "rules007-seed seed-origin-operation 0 1 0000000000000001 seed-plan seed-before "
           "seed-before seed-after seed-choices");
}
} // namespace rules_007
