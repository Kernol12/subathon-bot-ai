// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) tests PR1, contract credential-removal-sql-v1.md r2 at 0e8ef2e9 (D1-D20,
// fix rounds F1-F19) and rule-chain-state-v1-corrections.md [65]. The catalog rows R1, R2, R4,
// R5/R6 and R14 at N = 26 from a populated v23 store, a built v24 and a built v25 (D9, 776.95),
// V730R-11, the v26 list and seal (D3-D5), and the RULES-007 host rows T730-1 to T730-3 and
// T730-4a to T730-4d on the production list. A plain main() over the pinned storage_021 v22
// donor, as storage-021.controls and rates-015.controls run: each row fails alone, nothing
// aborts. Expected values come from the contract and the author's probe, never from a run.
#include "owning_port_fixture.hpp"
#include "v26_entry.hpp"

#include <subathon/server/rule_chain_state.hpp>
#include <subathon/server/sqlite_reference_authority.hpp>

namespace {
namespace v26 = session_016_v26;
namespace s35 = storage_035_fixture;
namespace rc = subathon::server::rule_chain_state;
using QtStr = QString;

// The populated base (D9): the pinned donor, W1's clock checkpoint, plans, capture rows and holds
// through the shipped v22 owners (seed_owning_ports), the real private v23 rebuild, then the
// sealed v24 and v25 heads outside the writer (776.95). f's writer is left closed.
void build_base(Fixture &f, int base) {
    seed_owning_ports(f);
    commit_v23(f);
    shutdown_writer(f.writer);
    if (base >= 24)
        rates_015::build_v24(f.file);
    if (base >= 25)
        v26::build_v25(f.file);
    if (base >= 26)
        v26::build_v26(f.file);
}

// Opens a writer on f's store and requires the recognized head; open() succeeds even when
// recognition refuses, so the head is required (N776C-1).
// A refused head probe (the writer is open but not governing) becomes this row's message.
int recognized_head(SqliteWriter &writer) {
    try {
        return s35::head(writer);
    } catch (const std::exception &) {
        return -1; // recognition refused: the writer admits no governed work
    }
}
void require_head(SqliteWriter &writer, int head) {
    const auto seen = recognized_head(writer);
    require(seen == head, seen < 0 ? QtStr("head %1 not recognized (recognition refused)").arg(head)
                                   : QtStr("head %1 not recognized (head %2)").arg(head).arg(seen));
}
void open_at(Fixture &f, SqliteWriter &writer, int head) {
    f.open(writer);
    require_head(writer, head);
}

// Every table's rows by exact typed cell bytes, sorted; plus the schema rows.
std::map<QString, QList<QByteArray>> dump(const DisposableFile &file) {
    std::map<QString, QList<QByteArray>> out;
    for (const auto &table :
         read_stopped(file, "SELECT name FROM sqlite_schema WHERE type='table'", 512)) {
        QList<QByteArray> keys;
        for (const auto &row :
             read_stopped(file, "SELECT * FROM \"" + table[0].toString() + "\"", 4096)) {
            QByteArray key;
            for (const auto &cell : row)
                key += QByteArray(cell.isNull() ? "NULL" : cell.typeName()) + ':' +
                       cell.toByteArray().toHex() + ';';
            keys.append(key);
        }
        std::ranges::sort(keys);
        out[table[0].toString()] = keys;
    }
    return out;
}

SqlRows schema_rows(const DisposableFile &file) {
    return read_stopped(file, "SELECT type,name,tbl_name,sql FROM sqlite_schema ORDER BY type,name",
                        512);
}

void require_history26(const DisposableFile &file) {
    expect_rows(read_stopped(file, select_history, 27), v26::history26(),
                "History is exactly v1-v25 plus (26, provider-credential-removal-v1, digest)");
}

// R1 and D9: the populated base advances through the production list to 26, applying one entry
// per version above it; the owner reopens (#943 §8 row 1). Every earlier table keeps every row
// byte for byte, every earlier schema object stays, and v26 adds exactly its two empty tables and
// their two autoindexes with NULL SQL.
void populated_advance(Fixture &f, int base) {
    build_base(f, base);
    const auto before = dump(f.file);
    const auto schema_before = schema_rows(f.file);
    SqliteWriter writer;
    open_at(f, writer, base);
    const auto advanced = s35::advance(writer);
    expect_current(advanced, 26, 26 - base);
    require(writer.open(f.file.path(), setup_profile) == StorageError::none,
            "The owner reopens the store after the applied advance");
    require_head(writer, 26);
    shutdown_writer(writer);
    require_history26(f.file);
    const auto after = dump(f.file);
    for (const auto &[table, rows] : before)
        if (table != "subathon_migration_history")
            require(after.at(table) == rows, table + " keeps every row byte for byte");
    require(after.at(rates_015::qtext(v26::intents)).isEmpty() &&
                after.at(rates_015::qtext(v26::audit)).isEmpty(),
            "Both new relations are empty");
    const auto schema = schema_rows(f.file);
    for (const auto &row : schema_before)
        require(schema.contains(row), "Every earlier schema object is unchanged");
    // (type, name, table, sql); an empty sql view stands for SQL NULL.
    const auto has = [&](const char *type, std::string_view name, std::string_view table,
                         std::string_view sql) {
        return std::ranges::any_of(schema, [&](const SqlRow &row) {
            return row[0].toString() == QtStr(type) &&
                   row[1].toString() == rates_015::qtext(name) &&
                   row[2].toString() == rates_015::qtext(table) &&
                   (sql.empty() ? row[3].isNull() : row[3].toString() == rates_015::qtext(sql));
        });
    };
    // Objects added per applied entry: v24 3 (rates_015), v25 41 (rules_007_v25), v26 4 (D3).
    const auto growth = (base < 24 ? 3 : 0) + (base < 25 ? rules_007_v25::objects : 0) + 4;
    require(schema.size() == schema_before.size() + growth,
            QtStr("The advance from v%1 adds exactly %2 schema objects").arg(base).arg(growth));
    require(
        has("table", v26::intents, v26::intents, v26::statements[0]) &&
            has("table", v26::audit, v26::audit, v26::statements[1]) &&
            has("index", "sqlite_autoindex_subathon_credential_removal_intents_1", v26::intents,
                {}) &&
            has("index", "sqlite_autoindex_subathon_credential_removal_audit_1", v26::audit, {}),
        "v26 adds its two tables with the statement SQL and two NULL-SQL autoindexes");
}

// R1 (L6, D5): a normal open of the built v26 store recognizes head 26 as governing and charges
// the derived recognition {10, 1,009, 375, 4,301, 401,875}, within the unchanged caps.
void recognition(Fixture &f) {
    build_base(f, 26);
    SqliteWriter writer;
    open_at(f, writer, 26);
    const auto charge = s35::Fixture::recognition_charge(writer);
    shutdown_writer(writer);
    require(charge == v26::recognition, "R1: the v26 recognition charge");
}

// R1 (02.2): a history row 26 with the v26 ID and a wrong digest is a forged known head.
void forged_26(Fixture &f) {
    build_base(f, 25);
    auto digest = v26::raw(v26::digest);
    digest[0] = char(static_cast<unsigned char>(digest.at(0)) ^ 1);
    v26::apply_step(f.file, v26::statements, 26, v26::id, digest.toHex().toStdString());
    refuse_v23_reopen(f.file, MigrationReason::catalog_mismatch);
}

// R1: one row past the highest entry (27, on the authentic built v26) is unsupported_version.
void past_list_27(Fixture &f) {
    build_base(f, 26);
    {
        SqliteWriter writer;
        open_at(f, writer, 26);
        shutdown_writer(writer);
    }
    v26::apply_step(f.file, std::array<std::string_view, 0>{}, 27, "session-016-past-list",
                    "00000000000000000000000000000000000000000000000000000000000000ff");
    refuse_v23_reopen(f.file, MigrationReason::unsupported_version);
}

// V730R-11 (R1, writer :336-344): at 26 the catalog tables stay reserved to the private owners,
// so an ordinary batch that appends history is refused before any SQL. The verify-only settlement
// (:1359-1368) is T730-4d's.
void reserved_target(Fixture &f) {
    build_base(f, 26);
    const auto before = f.file_state();
    SqliteWriter writer;
    open_at(f, writer, 26);
    const WriteBatch append{{"INSERT INTO main.subathon_migration_history(version,migration_id,"
                             "content_sha256) VALUES (27,'x',zeroblob(32))",
                             {}}};
    const auto batch = writer.enqueue(append, [](auto) {});
    shutdown_writer(writer);
    require(batch == StorageError::invalid_batch, "An ordinary history append is invalid_batch");
    f.require_unchanged(before);
}

// R2: W1's clock initial staging needs verified_v22 exactly, so at 26 it is invalid_statement
// and writes nothing.
void clock_staging(Fixture &f) {
    build_base(f, 26);
    SqliteWriter writer;
    open_at(f, writer, 26);
    const auto before = f.file_state();
    const auto staged = attempt_w1(writer);
    shutdown_writer(writer);
    f.require_unchanged(before);
    require(std::get_if<WorkError>(&staged) &&
                std::get<WorkError>(staged) == WorkError::invalid_statement,
            "R2: clock initial staging returns invalid_statement at 26");
}

// R4 and R14: a caller manifest through the list head is invalid_manifest before SQL; the
// canonical v22 inspect and advance and the API host's v10 inspection are not current; the
// production successor entry keeps its resource_limit gate (#943 §8). Nothing is written.
void runner_entries(Fixture &f) {
    build_base(f, 26);
    const auto before = f.file_state();
    SqliteWriter writer;
    open_at(f, writer, 26);
    const auto *list = std::get_if<CompiledSuccessorCatalog>(&compiled_successor_catalog());
    require(list != nullptr, "The production list compiles");
    for (const auto mode : {MigrationMode::inspect, MigrationMode::advance})
        expect_admission(
            SqliteMigrationRunner::enqueue(writer, request(mode, list->manifest), [](auto) {}),
            invalid);
    const auto inspected = migrate(writer, request(MigrationMode::inspect, compiled_successor()));
    const auto advanced = migrate(writer, request(MigrationMode::advance, compiled_successor()));
    const auto at_host = migrate(
        writer, {MigrationMode::inspect, reference_authority_repository_manifest(), {}, {}});
    const auto calls = std::make_shared<int>(0);
    const auto gate = enqueue_successor_advance(writer, {}, [calls](auto) { ++*calls; });
    QCoreApplication::processEvents();
    require_head(writer, 26);
    shutdown_writer(writer);
    require(inspected.reason == MigrationReason::unsupported_version &&
                advanced.reason == MigrationReason::unsupported_version,
            "R4: canonical v22 inspect and advance complete with unsupported_version");
    require(at_host.reason == MigrationReason::unsupported_version &&
                !(at_host.report && at_host.report->state == CatalogState::current),
            "R14: the API host's v10 inspection is not current");
    expect_admission(gate, {StorageError::invalid_options, MigrationReason::resource_limit});
    require(*calls == 0, "No successor completion");
    f.require_unchanged(before);
}

// R5/R6 and V730R-11 (clock :347, runner :412): on the stopped v26 store the clock pre-open
// probe and the guarded clock advance refuse unsupported_version, the private v22 inspection
// refuses unsupported_version, production v23 pre-open keeps resource_limit. No mutation.
void clock_and_private(Fixture &f) {
    build_base(f, 26);
    {
        SqliteWriter writer;
        open_at(f, writer, 26);
        shutdown_writer(writer);
    }
    const auto before = f.file.seal();
    const auto probe = probe_stopped(f.file, setup_profile);
    SqliteWriter writer;
    f.open(writer);
    const auto guarded = advance(writer, request(MigrationMode::advance, compiled_successor()),
                                 {clock_predecessor_version, ClockPredecessor::ready, "A", "K"});
    shutdown_writer(writer);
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
}

// D3-D6: the production list is exactly the sealed v24, v25 and v26 entries; the L7 shipped-list
// gate holds with the derived N = 26 seal; the production v26 identity is the sealed literal.
// All three checks run and each reports its own failure.
void production_list(Fixture &) {
    QStringList failures;
    const auto &entries = s35::production().entries;
    if (!(entries.size() == 3 && entries[2].version == 26 && entries[2].id == v26::id &&
          entries[2].step_sha256_hex == v26::digest && entries[2].prefix_sha256_hex == v26::prefix))
        failures << QtStr("list: the production list does not end with the sealed v26 entry "
                          "(%1 entries)")
                        .arg(entries.size());
    try {
        s35::shipped_list_gate(s35::production(), v26::seal);
    } catch (const std::exception &e) {
        failures << QtStr("gate: %1").arg(QString::fromUtf8(e.what()));
    }
    const auto &identity = credential_removal_v26_identity;
    if (!(identity.version == 26 && identity.id == v26::id &&
          identity.step_sha256_hex == v26::digest))
        failures << "identity: credential_removal_v26_identity is not the sealed v26 literal";
    require(failures.isEmpty(), failures.join(" | "));
}

// D6 (T730P1-1): the witness is exact. False on the built v24 and v25 heads, true on built v26;
// each half is evaluated in an owner-thread session and reported.
void witness_exact(Fixture &f) {
    build_base(f, 24);
    QStringList failures;
    for (int head : {24, 25, 26}) {
        if (head == 25)
            v26::build_v25(f.file);
        if (head == 26)
            v26::build_v26(f.file);
        SqliteWriter writer;
        f.open(writer);
        const auto seen = recognized_head(writer);
        bool witness = false;
        if (seen == head)
            s35::in_session(writer, [&witness](const auto &s) {
                witness = CatalogWriterAccess::verified_v26(s);
            });
        shutdown_writer(writer);
        if (seen != head)
            failures << QtStr("head %1 not recognized").arg(head);
        else if (witness != (head == 26))
            failures << QtStr("verified_v26 is %1 at head %2").arg(witness).arg(head);
    }
    require(failures.isEmpty(), failures.join(" | "));
}

// ---- RULES-007 host on the production list ([65], 730.6, 730.9) ----

class NoArrivals final : public rc::ArrivalPort {
  public:
    std::vector<rc::Arrival> pending(const SqliteWorkSession &) override { return {}; }
    rc::Resolved resolve(const SqliteWorkSession &, subathon::core::ReceiptId) override {
        return {};
    }
    std::optional<rc::RootCapture> in_force(const SqliteWorkSession &) override { return {}; }
};
class NoActions final : public rc::ActionOwner {
  public:
    subathon::core::RuleOwnerResult apply(const SqliteWorkSession &,
                                          const rc::ActionRequest &) override {
        return {};
    }
    std::vector<std::string> modifiers(const SqliteWorkSession &) override { return {}; }
    void dispatch(const std::string &) override {}
};
class NoMilestones final : public rc::MilestonePort {
  public:
    std::vector<rc::StagedGroup> stage(const SqliteWorkSession &,
                                       const rc::chain::EventBinding &) override {
        return {};
    }
    std::optional<rc::GroupState> state(const SqliteWorkSession &, const std::string &) override {
        return {};
    }
};
// The shared guarded advance through the testing friend; after an applied advance the writer's
// owner reopens it (#943 §8 row 1). The step argument is not read: the mechanism decides (A3).
class TestingFriendPort final : public rc::SuccessorCatalogPort {
  public:
    explicit TestingFriendPort(QString path) : path_(std::move(path)) {}
    rc::ChainRefusal advance(SqliteWriter &writer, const MigrationStep &) override {
        last = s35::advance(writer);
        if (last->reason == MigrationReason::none && last->report && last->report->applied > 0)
            require(writer.open(path_, setup_profile) == StorageError::none,
                    "The owner reopens after the applied advance");
        return last->reason == MigrationReason::none && last->report ? rc::ChainRefusal::none
                                                                     : rc::ChainRefusal::conflict;
    }
    std::optional<MigrationResult> last;

  private:
    QString path_;
};
struct Host {
    NoArrivals arrivals;
    NoActions actions;
    NoMilestones milestones;
    rc::RuleChainHost host;
    explicit Host(SqliteWriter &writer) : host(writer, "I", {arrivals, actions, milestones}) {}
};

// [65] T730-1: head 26 with empty chain state, advanced from v23 and reopened: start() returns
// none and writes nothing.
void t730_1(Fixture &f) {
    build_base(f, 23);
    SqliteWriter writer;
    open_at(f, writer, 23);
    expect_current(s35::advance(writer), 26, 3);
    require(writer.open(f.file.path(), setup_profile) == StorageError::none,
            "The owner reopens the store after the applied advance");
    require_head(writer, 26);
    const auto before = f.file_state();
    Host h(writer);
    const auto started = h.host.start();
    shutdown_writer(writer);
    f.require_unchanged(before);
    require(started == rc::ChainRefusal::none, "T730-1: start() returns none at head 26");
}

// [65] T730-2: a built v25 store under the v26 list is in the set but not the list head:
// start() returns unsupported_version and writes nothing.
void t730_2(Fixture &f) {
    build_base(f, 25);
    SqliteWriter writer;
    open_at(f, writer, 25);
    const auto before = f.file_state();
    Host h(writer);
    const auto started = h.host.start();
    shutdown_writer(writer);
    f.require_unchanged(before);
    require(started == rc::ChainRefusal::unsupported_version,
            "T730-2: start() returns unsupported_version at head 25 under the v26 list");
}

// [65] T730-3 (V730R-2, V730R-7): head 26 shown by verified_v26 in an owner-thread session on the
// writer bound to the host; one complete chain is seeded through that writer with every NOT NULL,
// CHECK and FK enforced, as upgrade_tests.cpp:527-590, plus the origin operation its first unit
// names (a cloned application state as its after token, the donor receipt and plan P rev 1).
// start() then returns unavailable (776.93) and no row count changes.
void t730_3(Fixture &f) {
    build_base(f, 26);
    SqliteWriter writer;
    open_at(f, writer, 26);
    bool witness = false;
    s35::in_session(writer,
                    [&witness](const auto &s) { witness = CatalogWriterAccess::verified_v26(s); });
    require(witness, "T730-3: verified_v26 holds on the writer bound to the host");
    s35::in_session(writer, [](const auto &s) {
        const auto b = [](const char *t) { return QByteArray(t); };
        const auto receipt =
            s.execute({"SELECT receipt_id FROM main.subathon_receipts LIMIT 1", {}});
        require(receipt.size() == 1, "The donor holds a receipt");
        QStringList columns;
        for (const auto &c : s.execute({"SELECT name FROM pragma_table_info('subathon_app_states')"
                                        " ORDER BY cid",
                                        {}}))
            columns.append(c[0].toString());
        (void)s.execute({"INSERT INTO main.subathon_app_states(" + columns.join(',') +
                             ") SELECT ?," + columns.mid(1).join(',') +
                             " FROM main.subathon_app_states WHERE token=?",
                         {b("s016-after"), b("A")}});
        const QVariant none(QMetaType::fromType<QByteArray>());
        (void)s.execute({"INSERT INTO main.subathon_app_operations(operation_scope,operation_ref,"
                         "operation_kind,subject_kind,receipt_id,contribution_id,plan_ref,"
                         "plan_revision,head_token,before_token,after_token,advance_explanation,"
                         "choices_format_ref,choices_document,reversal_ref) "
                         "VALUES(?,?,0,1,?,?,?,?,?,?,?,?,?,?,?)",
                         {b("s016-scope"), b("s016-op"), receipt[0][0], none, b("P"),
                          encode_plan_revision_uint64(1), b("A"), b("A"), b("s016-after"), b(""),
                          b("s016-choices"), b(""), none}});
        const auto I = b("I"), R = b("R0"), U = b("U0");
        for (const auto &insert : std::vector<SqlStatement>{
                 {"INSERT INTO subathon_rule_chain_configurations VALUES(?,?,?)",
                  {I, b("cfg-seed"), b("C")}},
                 {"INSERT INTO subathon_rule_chain_captures VALUES(?,?,?,?,?)",
                  {I, R, b("cap-0"), b("cfg-seed"), b("P")}},
                 {"INSERT INTO subathon_rule_chain_attempts(installation_ref,root_ref,unit_ref,"
                  "purpose,anchor_ref,receipt_id,normalized_occurrence_ref) VALUES(?,?,?,0,?,?,?)",
                  {I, R, U, R, receipt[0][0], b("norm-R0")}},
                 {"INSERT INTO subathon_rule_chain_units(installation_ref,root_ref,unit_ref,"
                  "sequence,purpose,anchor_ref,receipt_id,operation_scope,operation_ref,"
                  "pass_format,pass_document) VALUES(?,?,?,0,0,?,?,?,?,0,?)",
                  {I, R, U, R, receipt[0][0], b("s016-scope"), b("s016-op"), b("D")}},
                 {"INSERT INTO subathon_rule_chain_events(installation_ref,root_ref,event_ref,"
                  "ordinal,depth,capture_ref,unit_ref,receipt_id) VALUES(?,?,?,0,0,?,?,?)",
                  {I, R, R, b("cap-0"), U, receipt[0][0]}},
                 {"INSERT INTO subathon_rule_chain_roots VALUES(?,?,?,?,32,256,1,1,1,?)",
                  {I, R, b("norm-R0"), b("adm-R0"), U}}})
            (void)s.execute(insert);
    });
    const auto counts = [&f] {
        QList<qint64> out;
        for (const auto *t : {"rule_chain_roots", "rule_chain_events", "rule_chain_attempts",
                              "rule_chain_units", "restore_markers", "receipts", "app_operations"})
            out.append(read_stopped(f.file, QtStr("SELECT count(*) FROM subathon_%1").arg(t), 1)
                           .front()
                           .front()
                           .toLongLong());
        return out;
    };
    const auto before = counts();
    require(before.front() == 1, "The seeded chain committed");
    Host h(writer);
    const auto started = h.host.start();
    shutdown_writer(writer);
    require(started == rc::ChainRefusal::unavailable,
            "T730-3: start() returns unavailable with a chain present (776.93)");
    require(counts() == before, "start() writes nothing");
}

// [65] T730-4a-c (730.9): advance() is a pure delegate. From 23, 24 and 25 the guarded mechanism
// applies every entry above the head through 26 (A3, A4); the head is 26 and start() holds.
void t730_4(Fixture &f, int base) {
    build_base(f, base);
    SqliteWriter writer;
    open_at(f, writer, base);
    TestingFriendPort port(f.file.path());
    Host h(writer);
    const auto advanced = h.host.advance(port);
    const auto head = recognized_head(writer);
    const auto started = h.host.start();
    shutdown_writer(writer);
    require(advanced == rc::ChainRefusal::none && port.last.has_value(),
            "advance() reaches the shared mechanism and returns none");
    expect_current(*port.last, 26, 26 - base);
    require(head == 26 && started == rc::ChainRefusal::none, "Head 26; start() returns none");
    require_history26(f.file);
}

// [65] T730-4d: at head 26 the delegate is verify-only: applied 0, no history row, the writer
// stays open and nothing is written; start() returns none.
void t730_4d(Fixture &f) {
    build_base(f, 26);
    SqliteWriter writer;
    open_at(f, writer, 26);
    const auto before = f.file_state();
    TestingFriendPort port(f.file.path());
    Host h(writer);
    const auto advanced = h.host.advance(port);
    const auto head = recognized_head(writer);
    const auto started = h.host.start();
    shutdown_writer(writer);
    require(advanced == rc::ChainRefusal::none && port.last.has_value(),
            "advance() reaches the shared mechanism and returns none");
    expect_current(*port.last, 26, 0);
    require(head == 26 && started == rc::ChainRefusal::none,
            "The writer stays open at 26; start() returns none");
    f.require_unchanged(before);
    require_history26(f.file);
}
} // namespace

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    const auto args = application.arguments();
    if (args.size() != 2) {
        qCritical("Usage: server_session_016_catalog_host pinned-v22-1024.sqlite");
        return 1;
    }
    int failed = 0;
    const auto run = [&](const QString &name, auto check) {
        try {
            Fixture fixture(args[1]);
            check(fixture);
            qInfo().noquote() << "PASS" << name;
        } catch (const std::exception &failure) {
            qCritical().noquote() << "FAIL" << name << failure.what();
            ++failed;
        }
    };
    for (int base : {23, 24, 25})
        run(QtStr("R1/D9 populated advance from v%1").arg(base),
            [base](Fixture &f) { populated_advance(f, base); });
    run("R1 recognition charge at 26", recognition);
    run("R1 forged history row 26", forged_26);
    run("R1 history row 27 past the list", past_list_27);
    run("V730R-11 reserved history target at 26", reserved_target);
    run("R2 clock initial staging at 26", clock_staging);
    run("R4/R14 runner entries at 26", runner_entries);
    run("R5/R6 and V730R-11 clock and private inspections at 26", clock_and_private);
    run("D3-D6 production list, seal and identity", production_list);
    run("D6 witness exact", witness_exact);
    run("T730-1 start() at head 26", t730_1);
    run("T730-2 start() at head 25 under the v26 list", t730_2);
    run("T730-3 start() with a chain at head 26", t730_3);
    for (int base : {23, 24, 25})
        run(QtStr("T730-4%1 advance() from v%2").arg(QChar('a' + base - 23)).arg(base),
            [base](Fixture &f) { t730_4(f, base); });
    run("T730-4d advance() at head 26", t730_4d);
    qInfo("%d row(s) failed", failed);
    return failed ? 1 : 0;
}
