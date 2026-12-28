// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) tests PR1, PR2a and PR2b: credential-removal-sql-v1.md r2 at 0e8ef2e9,
// correction 03 and [65]. One source, four executables (730.16, 730.19; rows per build in main()):
// the production list, the #730 fixture list ending at 26 (fixture/successor_fixture_entries.inc),
// the same list plus synthetic v27 (SESSION_016_FIXTURE_V27) and the list with another fixture
// identity at 26 (SESSION_016_FIXTURE_OTHER_V26). A plain main() over the pinned storage_021 v22
// donor, as rates-015.controls: each row fails alone, nothing aborts. Expected values come from
// the contract and the author's probe, never from a run.
#include "../../fixtures/credential_vectors.hpp"
#include "credential_record.hpp"
#include "owning_port_fixture.hpp"
#include "v26_entry.hpp"

#include <subathon/server/rule_chain_state.hpp>
#include <subathon/server/sqlite_reference_authority.hpp>

#include <QSqlError>
#include <map>

#if defined(SUBATHON_SUCCESSOR_FIXTURE_CATALOG) && !defined(SESSION_016_API_HOST)
namespace session_016 { // tests PR2b: reader_rows.cpp and sync_read.cpp
using Rows = std::vector<std::pair<QString, std::function<void()>>>;
Rows reader_rows();
Rows sync_rows(const QString &donor);
void release_reader_stores();
Rows pr2c_rows(const QString &donor); // tests PR2c: pr2c_rows.cpp, fixture26 only
Rows pr2d_rows(); // tests PR2d: pr2d_rows.cpp
} // namespace session_016
#endif
#ifdef SESSION_016_API_HOST
namespace session_016 { // api_host_start.cpp
void require_api_host_refuses(const QString &path, const subathon::server::StorageLimits &limits);
}
#endif

namespace {
namespace v26 = session_016_v26;
namespace s35 = storage_035_fixture;
namespace rc = subathon::server::rule_chain_state;
using QtStr = QString;

// The populated base (D9): the pinned donor, W1's clock checkpoint, plans, capture rows and holds
// through the shipped v22 owners (seed_owning_ports), the real private v23 rebuild, then each
// sealed head up to `base` outside the writer (776.95): the sealed v24/v25/v26 literals on the
// production list, the fixture list's own entries in a fixture build. f's writer is left closed.
void build_base(Fixture &f, int base) {
    seed_owning_ports(f);
    commit_v23(f);
    shutdown_writer(f.writer);
#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
    for (const auto &e : s35::production().entries) // the #730 fixture list in this build
        if (e.version <= base)
            v26::apply_step(f.file, e.statements, e.version, e.id, e.step_sha256_hex);
#else
    if (base >= 24)
        rates_015::build_v24(f.file);
    if (base >= 25)
        v26::build_v25(f.file);
    if (base >= 26)
        v26::build_v26(f.file);
#endif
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

// R1 (L6, D5): a normal open of the built v26 store recognizes head 26 as governing and charges
// the derived recognition {10, 1,009, 375, 4,301, 401,875}, within the unchanged caps.
[[maybe_unused]] void recognition(Fixture &f) {
    build_base(f, 26);
    SqliteWriter writer;
    open_at(f, writer, 26);
    const auto charge = s35::Fixture::recognition_charge(writer);
    shutdown_writer(writer);
    require(charge == v26::recognition, "R1: the v26 recognition charge");
}

// R1 (02.2): a history row 26 with the v26 ID and a wrong digest is a forged known head.
[[maybe_unused]] void forged_26(Fixture &f) {
    build_base(f, 25);
    auto digest = v26::raw(v26::digest);
    digest[0] = char(static_cast<unsigned char>(digest.at(0)) ^ 1);
    v26::apply_step(f.file, v26::statements, 26, v26::id, digest.toHex().toStdString());
    refuse_v23_reopen(f.file, MigrationReason::catalog_mismatch);
}

// R1: one row past the highest entry (27, on the authentic built v26) is unsupported_version.
[[maybe_unused]] void past_list_27(Fixture &f) {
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
[[maybe_unused]] void reserved_target(Fixture &f) {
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
[[maybe_unused]] void clock_staging(Fixture &f) {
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

// D3-D6: the production list is exactly the sealed v24, v25 and v26 entries; the L7 shipped-list
// gate holds with the derived N = 26 seal; the production v26 identity is the sealed literal.
// All three checks run and each reports its own failure.
QString witness_at(Fixture &f, int head, bool expected); // defined with the host rows below

[[maybe_unused]] void production_list(Fixture &f) {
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
    // V730P1-6: verified_v26 holds on the recognized production v26 store (the production
    // identity, not only the fixture one). Its runtime half is reached once recognition lands.
    build_base(f, 26);
    if (const auto witness = witness_at(f, 26, true); !witness.isEmpty())
        failures << "witness: " + witness;
    require(failures.isEmpty(), failures.join(" | "));
}

// ---- RULES-007 host ports ([65], 730.6, 730.9) ----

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

// The verified_v26 witness in an owner-thread session on a writer opened at `head`; a head that is
// not recognized is reported instead.
QString witness_at(Fixture &f, int head, bool expected) {
    SqliteWriter writer;
    f.open(writer);
    const auto seen = recognized_head(writer);
    bool witness = !expected;
    if (seen == head)
        s35::in_session(
            writer, [&witness](const auto &s) { witness = CatalogWriterAccess::verified_v26(s); });
    shutdown_writer(writer);
    if (seen != head)
        return QtStr("head %1 not recognized").arg(head);
    return witness == expected ? QString{}
                               : QtStr("verified_v26 is %1 at head %2").arg(witness).arg(head);
}

// D6 negatives (T730P1-1, correction 03): on the production list verified_v26 is false on the
// governing built v24 and v25 heads. Each half is reported.
[[maybe_unused]] void witness_negatives(Fixture &f) {
    build_base(f, 24);
    QStringList failures{witness_at(f, 24, false)};
    v26::build_v25(f.file);
    failures << witness_at(f, 25, false);
    failures.removeAll(QString{});
    require(failures.isEmpty(), failures.join(" | "));
}

// D6 positive (correction 03): on the #730 fixture list verified_v26 holds at fixture v26, through
// credential_removal_fixture_v26_identity; the drift check keeps that literal equal to the fixture
// entry the list derives in code (776.87). Each check is reported.
[[maybe_unused]] void witness_fixture_v26(Fixture &f) {
    build_base(f, 26);
    QStringList failures{witness_at(f, 26, true)};
    const auto &entry = s35::production().entries[2];
    const auto &identity = credential_removal_fixture_v26_identity;
    if (!(identity.version == 26 && identity.id == entry.id &&
          identity.step_sha256_hex == entry.step_sha256_hex))
        failures << QtStr("credential_removal_fixture_v26_identity is not the fixture v26 entry "
                          "(derived digest %1)")
                        .arg(QString::fromUtf8(entry.step_sha256_hex.data(),
                                               qsizetype(entry.step_sha256_hex.size())));
    failures.removeAll(QString{});
    require(failures.isEmpty(), failures.join(" | "));
}

// V730P1-2 on the list ending at 27: at head 26 the witness holds but v26 is not the last entry,
// so start() refuses; at head 27 the witness is false (a `head >= 26` witness fails here).
[[maybe_unused]] void v27_last_entry(Fixture &f) {
    build_base(f, 26);
    QStringList failures{witness_at(f, 26, true)};
    {
        SqliteWriter writer;
        f.open(writer);
        Host h(writer);
        if (const auto started = h.host.start(); started != rc::ChainRefusal::unsupported_version)
            failures << QtStr("start() at head 26 under the v27 list returned %1")
                            .arg(static_cast<int>(started));
        shutdown_writer(writer);
    }
    const auto &v27 = s35::production().entries[3];
    v26::apply_step(f.file, v27.statements, v27.version, v27.id, v27.step_sha256_hex);
    failures << witness_at(f, 27, false);
    failures.removeAll(QString{});
    require(failures.isEmpty(), failures.join(" | "));
}

// C730P1-1 (730.19, the 776.89 shape of storage_035/fixture_lifecycle_tests.cpp:294-329): with a
// different `fixture-` identity at 26 the head is governing but verified_v26 is false, so a
// version-only (`head == 26`) witness fails this row. It passes against the stub.
[[maybe_unused]] void other_identity_at_26(Fixture &f) {
    build_base(f, 26);
    const auto witness = witness_at(f, 26, false);
    require(witness.isEmpty(), witness);
}

// V730P1-4: a local copy of the v26 production list with one sealed field changed refuses
// invalid_manifest, beside the authentic list that compiles. Each check is reported.
[[maybe_unused]] void missealed_copy(Fixture &) {
    QStringList failures;
    const auto &list = s35::production();
    if (list.entries.size() != 3)
        failures << QtStr("the production list is not the v26 list (%1 entries)")
                        .arg(list.entries.size());
    if (!std::holds_alternative<CompiledSuccessorCatalog>(compile_successor_catalog(list)))
        failures << "the authentic list does not compile";
    const std::vector<SuccessorEntry> entries(list.entries.begin(), list.entries.end());
    auto sealed = list.sealed;
    ++sealed.migration.manifest_utf8_bytes;
    const auto changed = compile_successor_catalog({entries, sealed});
    const auto *reason = std::get_if<MigrationReason>(&changed);
    if (!reason || *reason != MigrationReason::invalid_manifest)
        failures << "the mis-sealed copy is not refused invalid_manifest";
    require(failures.isEmpty(), failures.join(" | "));
}

// [65] T730-1: head 26 with empty chain state, advanced from v23 and reopened: start() returns
// none and writes nothing.
[[maybe_unused]] void t730_1(Fixture &f) {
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
[[maybe_unused]] void t730_2(Fixture &f) {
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
// CHECK and FK enforced, as part (a)'s a776 seed (now the chain cases' a776 row), plus the origin
// operation its first unit names (a cloned application state as its after token, the donor
// receipt and plan P rev 1). F20 and [67] (I1026-PINS): the chain is terminal under §6 step 3
// from its rows alone, so start() returns none ([66]) and no row count changes.
[[maybe_unused]] void t730_3(Fixture &f) {
    build_base(f, 26);
    SqliteWriter writer;
    open_at(f, writer, 26);
    // V730P1-7: the witness and seed checks are collected, so the row reaches its own start()
    // assertion; they are reported after it.
    QStringList notes;
    bool witness = false;
    s35::in_session(writer,
                    [&witness](const auto &s) { witness = CatalogWriterAccess::verified_v26(s); });
    if (!witness)
        notes << "verified_v26 does not hold on the writer bound to the host";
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
        for (const auto *t :
             {"rule_chain_roots", "rule_chain_events", "rule_chain_attempts", "rule_chain_units",
              "restore_markers", "rule_chain_clearances", "receipts", "app_operations"})
            out.append(read_stopped(f.file, QtStr("SELECT count(*) FROM subathon_%1").arg(t), 1)
                           .front()
                           .front()
                           .toLongLong());
        return out;
    };
    const auto before = counts();
    if (before.front() != 1)
        notes << "the seeded chain did not commit";
    Host h(writer);
    const auto started = h.host.start();
    shutdown_writer(writer);
    require(started == rc::ChainRefusal::none,
            QtStr("T730-3: start() returns none for the terminal seeded chain ([66], F20); "
                  "returned %1%2")
                .arg(static_cast<int>(started))
                .arg(notes.isEmpty() ? QString{} : " | " + notes.join(" | ")));
    require(notes.isEmpty(), notes.join(" | "));
    require(counts() == before, "start() writes nothing");
}

// [65] T730-4d: at head 26 the delegate is verify-only: applied 0, no history row, the writer
// stays open and nothing is written; start() returns none.
[[maybe_unused]] void t730_4d(Fixture &f) {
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
}

// ---- Tests PR2a (730.22): the populated upgrade path, the runner and host entries, R3 ----

// Every table's rows as typed cell bytes, sorted, and the schema rows. A table with a rowid leads
// each row with it (V730P2A-1), so preservation is by key and rowid.
[[maybe_unused]] std::map<QString, QList<QByteArray>> dump(const DisposableFile &file) {
    std::map<QString, QList<QByteArray>> out;
    for (const auto &table :
         read_stopped(file,
                      "SELECT name,instr(upper(sql),'WITHOUT ROWID')=0 FROM sqlite_schema "
                      "WHERE type='table'",
                      512)) {
        QList<QByteArray> keys;
        const auto columns = table[1].toBool() ? "rowid,*" : "*";
        for (const auto &row : read_stopped(
                 file, QtStr("SELECT %1 FROM \"%2\"").arg(columns, table[0].toString()), 4096)) {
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
[[maybe_unused]] SqlRows schema_rows(const DisposableFile &file) {
    return read_stopped(file, "SELECT type,name,tbl_name,sql FROM sqlite_schema ORDER BY type,name",
                        512);
}

// A4: history above `base` is exactly one row per entry through 26, in version order: the list's
// sealed v24/v25 and the D3 literal at 26 (production), or the fixture list's own entries.
[[maybe_unused]] void require_appended(const DisposableFile &file, int base) {
    SqlRows expected;
    for (int version = base + 1; version <= 26; ++version) {
#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
        if (version == 26) {
            expected.append({integer(26), rates_015::qtext(v26::id), blob(v26::raw(v26::digest))});
            continue;
        }
#endif
        const auto &e = s35::production().entries[std::size_t(version - 24)];
        expected.append(
            {integer(version), rates_015::qtext(e.id), blob(v26::raw(e.step_sha256_hex))});
    }
    expect_rows(read_stopped(file,
                             QtStr("SELECT version,migration_id,content_sha256 FROM "
                                   "subathon_migration_history WHERE version>%1 ORDER BY version")
                                 .arg(base),
                             8),
                expected, "History gains exactly one row per applied entry through 26 (A4)");
}

// T730P2A-2: the contract's "Independent populated cases" row 1 data on top of the populated base,
// as raw SQL outside the writer, with foreign keys on and checked: one installation, provider
// credential rows, an account, and one application operation with its audit row (V730P2A-2):
// - A: the public synthetic sealed record of tests/fixtures/credential_vectors.hpp under its scope;
// - B: sealed by the shipped seal_record over a second scope (account "B") with the same fake key;
// - C: sealed the same way over a third scope (account "C"), then only its magic changed to "SCR9",
//   so its framing is valid.
// Before seeding, A and B open and C is refused invalid_record by the magic check
// (credential_record.cpp:194-195). Every other byte is a fake pattern; nothing is real.
void seed_populated_case(const DisposableFile &file) {
    namespace cv = credential_vectors;
    using namespace subathon::server::credential_detail;
    const auto bytes = [](std::span<const unsigned char> b) {
        return QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size()));
    };
    // A scope for `account` and a record sealed over it with the public synthetic key.
    const auto sealed = [](const char *account) {
        auto exact = cv::exact;
        exact.subject = subathon::server::AccountSubject{account};
        const auto scope = std::get<RecordBytes>(encode_scope(exact));
        const std::string_view secret = "s016-fake-secret";
        const RecordBytes plaintext(secret.begin(), secret.end());
        return std::pair{scope,
                         std::get<RecordBytes>(seal_record(scope, plaintext, cv::id, cv::key))};
    };
    const auto [scope_b, record_b] = sealed("B");
    const auto [scope_c, sealed_c] = sealed("C");
    auto record_c = sealed_c;
    record_c[3] = '9';
    const auto opens = [&](std::span<const unsigned char> scope, const RecordBytes &record) {
        const auto opened = open_record(scope, record, cv::id, cv::key);
        return std::holds_alternative<subathon::server::CredentialValue>(opened)
                   ? std::optional<subathon::server::CredentialError>{}
                   : std::optional{std::get<subathon::server::CredentialError>(opened)};
    };
    require(!opens(cv::scope, RecordBytes(cv::record.begin(), cv::record.end())) &&
                !opens(scope_b, record_b) && !opens(scope_c, sealed_c) &&
                opens(scope_c, record_c) == subathon::server::CredentialError::invalid_record,
            "A and B open; C opens with SCR1 and is refused invalid_record with SCR9");
    const auto name = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto db = QSqlDatabase::addDatabase("QSQLITE", name);
    const auto remove = qScopeGuard([&] {
        db = {};
        QSqlDatabase::removeDatabase(name);
    });
    db.setDatabaseName(file.path());
    require(db.open(), "Open the stopped store for the populated case");
    QSqlQuery q(db);
    const auto exec = [&q](const QString &sql) {
        require(q.exec(sql), "Populated case: " + sql + ": " + q.lastError().text());
    };
    exec("PRAGMA foreign_keys=ON");
    require(db.transaction(), "Populated case transaction");
    QStringList columns;
    exec("SELECT name FROM pragma_table_info('subathon_app_states') ORDER BY cid");
    while (q.next())
        columns << q.value(0).toString();
    // A BLOB literal; `||` would yield TEXT, which the typeof() CHECKs refuse.
    const auto hex = [](const QByteArray &b) {
        return "X'" + QString::fromLatin1(b.toHex()) + "'";
    };
    const auto fake = [&hex](const char *text) { return hex(text); };
    const auto inst = fake("s016-fake-installation");
    for (const auto &sql : QStringList{
             "INSERT INTO subathon_account_installation VALUES(1," + inst + "," +
                 fake("s016-fake-epoch") + "," + fake("s016-fake-revision") + ")",
             "INSERT INTO subathon_accounts VALUES(" + inst + "," + fake("s016-fake-account") +
                 ",1," + fake("s016-fake-epoch") + "," + fake("s016-fake-revision") + ")",
             "INSERT INTO subathon_provider_credentials VALUES(" + hex(bytes(cv::scope)) + "," +
                 hex(bytes(cv::record)) + ")",
             "INSERT INTO subathon_provider_credentials VALUES(" + hex(bytes(scope_b)) + "," +
                 hex(bytes(record_b)) + ")",
             "INSERT INTO subathon_provider_credentials VALUES(" + hex(bytes(scope_c)) + "," +
                 hex(bytes(record_c)) + ")",
             "INSERT INTO subathon_app_states(" + columns.join(',') + ") SELECT " +
                 fake("s016-fake-after") + "," + columns.mid(1).join(',') +
                 " FROM subathon_app_states WHERE token=X'41'",
             "INSERT INTO subathon_app_operations(operation_scope,operation_ref,operation_kind,"
             "subject_kind,receipt_id,plan_ref,plan_revision,head_token,before_token,after_token,"
             "advance_explanation,choices_format_ref,choices_document) SELECT " +
                 fake("s016-fake-scope") + "," + fake("s016-fake-operation") +
                 ",0,1,(SELECT receipt_id FROM subathon_receipts LIMIT 1),X'50',revision,X'41',"
                 "X'41'," +
                 fake("s016-fake-after") + ",X''," + fake("s016-fake-choices") +
                 ",X'' FROM subathon_plan_revisions WHERE plan_ref=X'50' ORDER BY revision LIMIT 1",
             "INSERT INTO subathon_app_audit VALUES(" + fake("s016-fake-scope") + "," +
                 fake("s016-fake-operation") + "," + fake("s016-fake-actor") + ",NULL,NULL," +
                 fake("s016-fake-format") + "," + fake("s016-fake-document") + ")"})
        exec(sql);
    exec("SELECT count(*) FROM pragma_foreign_key_check");
    require(q.next() && q.value(0).toInt() == 0, "Populated case keeps every foreign key");
    require(db.commit(), "Populated case commits");
}

// R1 and D9: the populated base at `base` advances to 26, applying every entry above it, and the
// owner reopens at 26 (#943 §8 row 1). Every earlier table keeps every row byte for byte (with the
// populated case's seeded rows), history at or below `base` is unchanged, every
// earlier schema object stays, and the advance adds exactly the applied entries' objects: v24 3,
// v25 41 (rules_007_v25::objects; the fixture vN adds its 4 synthetic tables, which have no
// autoindexes: rule_chain_vn_ddl.hpp:158), v26 its two tables and two NULL-SQL autoindexes (D3).
[[maybe_unused]] void populated_advance(Fixture &f, int base) {
    build_base(f, base);
    seed_populated_case(f.file);
    const auto before = dump(f.file);
    for (const auto *table : {"subathon_account_installation", "subathon_accounts",
                              "subathon_provider_credentials", "subathon_app_audit"})
        require(!before.at(table).isEmpty(), QtStr("%1 holds the seeded rows").arg(table));
    const auto history_select =
        QtStr("SELECT * FROM subathon_migration_history WHERE version<=%1 ORDER BY version")
            .arg(base);
    const auto history_before = read_stopped(f.file, history_select, 32);
    const auto schema_before = schema_rows(f.file);
    SqliteWriter writer;
    open_at(f, writer, base);
    const auto advanced = s35::advance(writer);
    require(advanced.report && advanced.report->version == 26,
            QtStr("The advance from v%1 reaches 26 (reported head %2)")
                .arg(base)
                .arg(advanced.report ? advanced.report->version : -1));
    expect_current(advanced, 26, 26 - base);
    require(writer.open(f.file.path(), setup_profile) == StorageError::none,
            "The owner reopens the store after the applied advance");
    require_head(writer, 26);
    shutdown_writer(writer);
    require_appended(f.file, base);
    require(read_stopped(f.file, history_select, 32) == history_before,
            QtStr("History rows at or below v%1 are unchanged").arg(base));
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
#ifdef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
    constexpr auto v25_objects = rules_007_v25::objects + 4;
#else
    constexpr auto v25_objects = rules_007_v25::objects;
#endif
    const auto growth = (base < 24 ? 3 : 0) + (base < 25 ? v25_objects : 0) + 4;
    require(schema.size() == schema_before.size() + growth,
            QtStr("The advance from v%1 adds exactly %2 schema objects (added %3)")
                .arg(base)
                .arg(growth)
                .arg(schema.size() - schema_before.size()));
    require(
        has("table", v26::intents, v26::intents, v26::statements[0]) &&
            has("table", v26::audit, v26::audit, v26::statements[1]) &&
            has("index", "sqlite_autoindex_subathon_credential_removal_intents_1", v26::intents,
                {}) &&
            has("index", "sqlite_autoindex_subathon_credential_removal_audit_1", v26::audit, {}),
        "v26 adds its two tables with the statement SQL and two NULL-SQL autoindexes");
}

// [65] T730-4a-c (730.9): advance() is a pure delegate. From 23, 24 and 25 the guarded mechanism
// applies every entry above the head through 26 (A3, A4); the head is 26 and start() holds.
[[maybe_unused]] void t730_4(Fixture &f, int base) {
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
    require_appended(f.file, base);
    require(head == 26 && started == rc::ChainRefusal::none,
            QtStr("Head 26; start() returns none (head %1, start() %2)")
                .arg(head)
                .arg(static_cast<int>(started)));
}

// R4 and R14 at 26: a caller manifest through the list head is invalid_manifest before SQL; the
// canonical v22 inspect and advance and the v10 inspect (API host) complete with
// unsupported_version; the production successor gate keeps resource_limit (#943 §8). R730-5: as R4
// coverage of dev main's manifest, its generic v10 advance (server/dev/main.cpp:133-134, issued
// only for a new file) is refused invalid_manifest at admission on a governed head (#943 E26;
// sqlite_migrations.cpp:240-242); dev main's existing-store path is R1's open. Nothing is written.
[[maybe_unused]] void runner_entries(Fixture &f) {
    build_base(f, 26);
    const auto before = f.file_state();
    SqliteWriter writer;
    open_at(f, writer, 26);
    const auto *list = std::get_if<CompiledSuccessorCatalog>(&compiled_successor_catalog());
    require(list != nullptr, "The list compiles");
    for (const auto mode : {MigrationMode::inspect, MigrationMode::advance})
        expect_admission(
            SqliteMigrationRunner::enqueue(writer, request(mode, list->manifest), [](auto) {}),
            invalid);
    const auto inspected = migrate(writer, request(MigrationMode::inspect, compiled_successor()));
    const auto advanced = migrate(writer, request(MigrationMode::advance, compiled_successor()));
    const auto v10 = reference_authority_repository_manifest();
    const auto at_host = migrate(writer, {MigrationMode::inspect, v10, {}, {}});
    const auto at_dev =
        SqliteMigrationRunner::enqueue(writer, {MigrationMode::advance, v10, {}, {}}, [](auto) {});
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
    expect_admission(at_dev, invalid); // R730-5: R4 coverage of dev main's v10 manifest
    expect_admission(gate, {StorageError::invalid_options, MigrationReason::resource_limit});
    require(*calls == 0, "No successor completion");
    f.require_unchanged(before);
}

#ifdef SESSION_016_API_HOST
// R14 and V730P1-5: API Host::start() on the built v26 store (the fixture list, 730.22) refuses
// activation: its v10 inspection completes with unavailable, then operation_refused/unavailable,
// with no activation (api_host.cpp:1053-1070). The store is unchanged.
[[maybe_unused]] void api_host_start(Fixture &f) {
    build_base(f, 26);
    {
        SqliteWriter writer;
        open_at(f, writer, 26);
        shutdown_writer(writer);
    }
    const auto before = f.file_state();
    session_016::require_api_host_refuses(f.file.path(), setup_profile);
    f.require_unchanged(before);
}
#endif

// R5/R6 and V730R-11 (clock :347, runner :412): on the stopped v26 store the clock pre-open
// probe and the guarded clock advance refuse unsupported_version, the private v22 inspection and
// v23 donor inspection refuse unsupported_version, production v23 pre-open keeps resource_limit.
// Nothing is written.
[[maybe_unused]] void clock_and_private(Fixture &f) {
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

// V730P1-3: below 23 (the v22 donor head) the host still only delegates. The port is called
// exactly once, sees the mechanism's admission refusal (§7 item 7), and the host returns the
// port's own result unchanged.
class CountingPort final : public rc::SuccessorCatalogPort {
  public:
    rc::ChainRefusal advance(SqliteWriter &writer, const MigrationStep &) override {
        ++calls;
        admission = s35::Fixture::enqueue(writer, {}, [](auto) {});
        return rc::ChainRefusal::conflict; // a value the host has no reason to produce itself
    }
    int calls = 0;
    MigrationAdmission admission{};
};
[[maybe_unused]] void delegation_below_23(Fixture &f) {
    const auto before = f.file_state();
    CountingPort port;
    Host h(f.writer);
    const auto advanced = h.host.advance(port);
    require(port.calls == 1, QtStr("advance() delegates exactly once (%1 calls)").arg(port.calls));
    expect_admission(port.admission,
                     {StorageError::invalid_options, MigrationReason::unsupported_version});
    require(advanced == rc::ChainRefusal::conflict,
            "advance() returns the port's refusal unchanged");
    f.require_unchanged(before);
}

// R3 (D7): RULES-007's vn_owning_ports.cpp sequence (776.72) at fixture v26. Each read of
// owning_port_controls (storage_021/control_tests.cpp) expects its reviewed v23 outcome on the
// same seeded store and exact revisions ("010", "011", "100"), advanced to 26 from each D9 head;
// each successful read's complete value equals the same read on the v25 baseline (V730P2A-3).
// R3 hold came back in tests PR2b (730.16 move), with its hold view compared field by field.
enum R3Store { legacy, e010, e011, e100, r3_store_count };
struct R3Step {
    const char *stage;
    R3Store store;
    std::function<void(SqliteWriter &, SqliteWriter &)> body; // (store at 26, v25 baseline)
    std::function<void(const DisposableFile &)> on_file = {}; // opens its own writers
};
// T730P2A-7: an owning port's typed refusal names its reason in the read's failure.
template <class Failure> [[noreturn]] void typed(const Failure &e, const char *port) {
    throw std::runtime_error(QtStr("%1 (%2 reason %3)")
                                 .arg(QString::fromUtf8(e.what()), QString::fromUtf8(port))
                                 .arg(static_cast<int>(e.reason()))
                                 .toStdString());
}
template <class Work> void typed_work(SqliteWriter &w, Work work) {
    try {
        committed_work(w, work);
    } catch (const SqlitePlanStorageFailure &e) {
        typed(e, "plan");
    } catch (const SqliteBundleStorageFailure &e) {
        typed(e, "bundle");
    } catch (const ReferenceCaptureStorageFailure &e) {
        typed(e, "reference capture");
    } catch (const SqliteHoldStorageFailure &e) {
        typed(e, "hold");
    }
}
// The complete successful values (V730P2A-3): the plan snapshot by its own ==, the bundle inputs
// and the reference capture field by field.
auto plan_value(const SqliteWorkSession &s, std::uint64_t rev) {
    return SqliteApplicationPlanStore(s).find_revision("P", rev);
}
auto bundle_value(const SqliteWorkSession &s, std::uint64_t rev) {
    return SqliteApplicationBundleStore(s).read_inputs({"P", rev},
                                                       ApplicationSubjectKind::contribution);
}
auto capture_value(const SqliteWorkSession &s, std::uint64_t) {
    return SqliteReferenceCaptureStore(s).find(capture.key);
}
bool same(const std::optional<SqlitePlanRevisionSnapshot> &a,
          const std::optional<SqlitePlanRevisionSnapshot> &b) {
    return a == b;
}
bool same(const ApplicationPlanKey &a, const ApplicationPlanKey &b) {
    return std::tie(a.plan_ref, a.revision) == std::tie(b.plan_ref, b.revision);
}
bool same(const ApplicationBundleInputResult &a, const ApplicationBundleInputResult &b) {
    if (a.disposition != b.disposition || a.inputs.has_value() != b.inputs.has_value())
        return false;
    if (!a.inputs)
        return true;
    const auto &x = *a.inputs, &y = *b.inputs;
    const auto &s = x.current_state, &t = y.current_state;
    const auto timer = [](const subathon::core::TimerState &v) {
        return std::tie(v.lifecycle, v.phase, v.main_remaining_ms, v.grace_remaining_ms,
                        v.awaiting_confirmation);
    };
    const auto balance = [](const ApplicationBalance &p, const ApplicationBalance &q) {
        return std::tie(p.kind, p.target_ref, p.units) == std::tie(q.kind, q.target_ref, q.units);
    };
    const auto &c = x.current_contribution, &d = y.current_contribution;
    return x.subject_kind == y.subject_kind && same(x.plan, y.plan) &&
           x.actual_plan_head == y.actual_plan_head && x.selected_plan == y.selected_plan &&
           s.token == t.token && s.envelope.format_ref == t.envelope.format_ref &&
           s.envelope.document == t.envelope.document &&
           s.configuration_ref == t.configuration_ref && timer(s.timer) == timer(t.timer) &&
           s.time_debt_ms == t.time_debt_ms &&
           std::ranges::equal(s.balances, t.balances, balance) && c.has_value() == d.has_value() &&
           (!c || (c->contribution == d->contribution && c->support_anchor == d->support_anchor));
}
bool same(const std::optional<ReferenceInitialCapture> &a,
          const std::optional<ReferenceInitialCapture> &b) {
    const auto fields = [](const ReferenceInitialCapture &v) {
        return std::tie(v.key.installation_ref, v.key.source, v.receipt_id, v.contribution_id,
                        v.configuration_ref, v.arrival_context_ref, v.event_ref, v.plan.plan_ref,
                        v.plan.revision, v.execution_context_ref);
    };
    return a.has_value() == b.has_value() && (!a || fields(*a) == fields(*b));
}
// R3 hold (V730P2A-3): every field of the hold view. Each `fields` ties one struct's members;
// `same` compares them recursively, through optionals, vectors and variants.
auto hold_value(const SqliteWorkSession &s, std::uint64_t rev) {
    return SqliteApplicationHoldStore(s).find("hold-" + std::to_string(rev));
}
auto fields(const ApplicationEnvelope &v) { return std::tie(v.format_ref, v.document); }
auto fields(const ApplicationOperationKey &v) {
    return std::tie(v.operation_scope, v.operation_ref);
}
auto fields(const ApplicationPlanKey &v) { return std::tie(v.plan_ref, v.revision); }
auto fields(const ApplicationHoldSubject &v) { return std::tie(v.id); }
auto fields(const ApplicationHoldSource &v) {
    return std::tie(v.subject, v.receipt_id, v.event_ref, v.parent_event_ref, v.root_event_ref,
                    v.configuration_ref, v.arrival_context_ref);
}
auto fields(const ApplicationHoldCommand &v) { return std::tie(v.operation, v.intent); }
auto fields(const ApplicationHoldObservation &v) {
    return std::tie(v.persisted_state_token, v.annotation, v.policy_revision_ref,
                    v.permission_revision_ref, v.actor_ref, v.decision_ref, v.observed_utc_ms,
                    v.elapsed_ms);
}
auto fields(const ApplicationHoldProposedOccurrence &v) {
    return std::tie(v.ordinal, v.action_ref, v.action_version_ref, v.rule_ref, v.target_ref, v.unit,
                    v.attempted_units, v.finalized_units, v.explanation);
}
auto fields(const ApplicationHoldPlanEvidence &v) {
    return std::tie(v.kind, v.plan, v.extent, v.stopped_for, v.failed_capture, v.occurrences);
}
auto fields(const ApplicationHoldFailureEvidence &v) {
    return std::tie(v.stage, v.failing_ordinal, v.failing_target_ref, v.attempted_units,
                    v.annotation);
}
auto fields(const ApplicationHoldAssociatedApplication &v) {
    return std::tie(v.operation, v.request_ordinal);
}
auto fields(const ApplicationHoldTimerEvidence &v) {
    return std::tie(v.request_ordinal, v.component_kind, v.request_units, v.deficit_policy,
                    v.deficit_disposition, v.unapplied_units, v.composition, v.composition_decision,
                    v.associated);
}
auto fields(const ApplicationHoldCause &v) {
    return std::tie(v.hold_ref, v.source, v.command, v.first_observation, v.plan_evidence, v.kind,
                    v.failure, v.timer, v.missing_policy_reason, v.supersedes_hold_ref);
}
auto fields(const ApplicationHoldDetectionData &v) {
    return std::tie(v.mutation_ref, v.expected_version_ref, v.proposed_version_ref, v.observation,
                    v.audit);
}
auto fields(const ApplicationHoldDetection &v) { return std::tie(v.cause, v.request); }
auto fields(const ApplicationHoldVersionLocator &v) { return std::tie(v.hold_ref, v.version_ref); }
auto fields(const ApplicationHoldReplacementLocator &v) {
    return std::tie(v.hold_ref, v.detection_ref);
}
auto fields(const ApplicationHoldVersion &v) {
    return std::tie(v.locator, v.position, v.parent_version_ref, v.state, v.producer_mutation_ref,
                    v.replacement);
}
auto fields(const ApplicationHoldHeldOrigin &v) {
    return std::tie(v.version, v.request_ordinal, v.component_kind, v.remaining_units);
}
auto fields(const ApplicationHoldApplicationLink &v) {
    return std::tie(v.kind, v.operation, v.receipt_id, v.plan, v.held_origin);
}
auto fields(const ApplicationHoldResolutionEntry &v) {
    return std::tie(v.hold_ref, v.expected_version_ref, v.proposed_version_ref, v.decision,
                    v.replacement);
}
auto fields(const ApplicationHoldResolutionBatch &v) {
    return std::tie(v.mutation_ref, v.subject, v.expected_active, v.entries, v.actor_ref,
                    v.decision_ref, v.reason, v.options, v.application);
}
auto fields(const ApplicationHoldRecordedResolution &v) {
    return std::tie(v.request, v.produced_versions);
}
auto fields(const ApplicationHoldView &v) {
    return std::tie(v.cause, v.first_detection, v.first_version, v.current_version,
                    v.current_event);
}
template <class T> bool deep(const T &a, const T &b);
template <class... T> bool deep(const std::tuple<T...> &a, const std::tuple<T...> &b) {
    return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return (deep(std::get<I>(a), std::get<I>(b)) && ...);
    }(std::index_sequence_for<T...>{});
}
template <class T> bool deep(const T &a, const T &b) {
    if constexpr (requires { fields(a); })
        return deep(fields(a), fields(b));
    else if constexpr (requires {
                           a.has_value();
                           *a;
                       })
        return a.has_value() == b.has_value() && (!a || deep(*a, *b));
    else if constexpr (requires { a.index(); })
        return a.index() == b.index() &&
               std::visit(
                   [&](const auto &x) { return deep(x, std::get<std::decay_t<decltype(x)>>(b)); },
                   a);
    else if constexpr (requires { a.begin(); } && !std::is_same_v<T, std::string> &&
                       !std::is_same_v<T, QByteArray>)
        return std::ranges::equal(a, b, [](const auto &x, const auto &y) { return deep(x, y); });
    else
        return a == b;
}
bool same(const std::optional<ApplicationHoldView> &a,
          const std::optional<ApplicationHoldView> &b) {
    return deep(a, b);
}
// A successful read: the port's reviewed outcome at 26, and its complete value equal to the same
// read on the v25 baseline store.
template <class Read, class Value> auto reads(Read read, Value value, std::uint64_t rev) {
    return [read, value, rev](SqliteWriter &w, SqliteWriter &v25) {
        std::optional<decltype(value(std::declval<const SqliteWorkSession &>(), rev))> at26, at25;
        typed_work(w, [&](auto s) {
            read(s, rev, false);
            at26 = value(s, rev);
        });
        typed_work(v25, [&](auto s) { at25 = value(s, rev); });
        require(same(*at26, *at25), "The complete value equals the read on the v25 baseline");
    };
}
auto refuses(std::size_t port, Port read, std::uint64_t rev, bool chain = false) {
    return [port, read, rev, chain](SqliteWriter &w, SqliteWriter &) {
        owning_ports[port].refuse(w, read, rev, chain);
    };
}
using R3Row = std::pair<const char *, std::vector<R3Step>>;
[[maybe_unused]] const R3Row r3_rows[] = {
    {"R3 plan",
     {{"legacy", legacy, reads(plan_port, plan_value, 3)},
      // The plan gate at sqlite_application_plans.cpp:446-449 through V872T-1's budget (7,444).
      {"full-find budget", legacy, {}, [](const DisposableFile &f) { full_find_at(f, "v26"); }},
      {"mixed", e010, reads(plan_port, plan_value, 3)},
      {"exact-dependent complete history", e010, [](auto &w, auto &) { check_exact_history(w); }},
      {"legacy with exact anchor", e100, reads(plan_port, plan_value, 2)}}},
    {"R3 bundle",
     {{"legacy", legacy, reads(bundle_port, bundle_value, 3)},
      {"mixed", e010, reads(bundle_port, bundle_value, 3)},
      {"exact-dependent current revision", e011,
       [](auto &w, auto &) { check_exact_inputs(w); }}}},
    {"R3 hold",
     {{"legacy", legacy, reads(hold_port, hold_value, 3)},
      {"legacy before exact", e010, reads(hold_port, hold_value, 1)},
      {"mixed", e010, reads(hold_port, hold_value, 3)},
      {"exact-dependent captured revision", e010,
       [](auto &w, auto &) { check_exact_hold(w); }}}},
    {"R3 reference capture",
     {{"legacy", legacy, reads(capture_port, capture_value, 3)},
      {"exact-dependent initial revision", e100, refuses(3, capture_port, 1)}}},
};
// T730P2A-1 over-acceptance controls (L5, D7): where v26 must not route (head 27, or another
// fixture identity at 26) the plan `targeted` gate (sqlite_application_plans.cpp:477) and the
// bundle `audit` gate (sqlite_application_bundle_access.cpp:196) are off, so each reads the
// v22-schema columns. An exact revision then decodes as a legacy row with valuation_state 2
// (resolved) and a NULL historical_resolution_ref (install_exact, verify_exact), which the
// decoder refuses: string() on a non-blob (sqlite_row_values_p.hpp:73-79) from scalar()
// (sqlite_plan_reader_p.hpp:271-274), so invalid_stored_data. A range or version-only gate takes
// the v23 path, reads the exact revision as an anchor or as chain metadata, and these rows go red.
[[maybe_unused]] const R3Row r3_gate_off_rows[] = {
    {"R3 plan targeted gate off",
     {{"legacy with exact anchor refuses invalid_stored_data", e100, refuses(0, plan_port, 2)}}},
    {"R3 bundle audit gate off",
     {{"mixed refuses invalid_stored_data", e010, refuses(1, bundle_port, 3)}}},
};
// The seeded v23 store and its exact variants, as owning_port_controls builds them, brought to
// `base` with the list's own entries outside the writer (776.95), then advanced to the list's last
// entry through the guarded mechanism over the #730 fixture list (T730P2A-3). With `advance`
// false the stores stay at `base`: at 25 they are the v25 baseline of V730P2A-3.
const std::array<DisposableFile, r3_store_count> &r3_seeded(const QString &donor, int base,
                                                            bool advance = true) {
    static std::map<std::pair<int, bool>, std::array<DisposableFile, r3_store_count>> cache;
    const auto [it, fresh] = cache.try_emplace({base, advance});
    auto &files = it->second;
    if (fresh) {
        Fixture f(donor);
        seed_owning_ports(f);
        commit_v23(f);
        shutdown_writer(f.writer);
        f.file.copy_to(files[legacy]);
        f.file.copy_to(files[e100]);
        install_exact(files[e100], 1, true);
        verify_exact(files[e100], "100");
        f.file.copy_to(files[e010]);
        install_exact(files[e010], 2, true);
        verify_exact(files[e010], "010");
        files[e010].copy_to(files[e011]);
        install_exact(files[e011], 3, false);
        verify_exact(files[e011], "011");
        const auto top = s35::production().entries.back().version;
        for (const auto &file : files) {
            for (const auto &e : s35::production().entries)
                if (e.version <= base)
                    v26::apply_step(file, e.statements, e.version, e.id, e.step_sha256_hex);
            if (!advance)
                continue;
            SqliteWriter writer;
            require(writer.open(file.path(), setup_profile) == StorageError::none,
                    "Open the seeded store");
            expect_current(s35::advance(writer), top, top - base);
            shutdown_writer(writer);
        }
    }
    return files;
}
// Every read of the row runs on a fresh copy; each failing read is reported.
[[maybe_unused]] void r3_row(const R3Row &row, const QString &donor, int base) {
    QStringList failures;
    for (const auto &step : row.second) {
        DisposableFile file, baseline;
        r3_seeded(donor, base)[step.store].copy_to(file);
        r3_seeded(donor, 25, false)[step.store].copy_to(baseline);
        const FileState before{main_digest(file.path()), wal_bytes(file.path())};
        try {
            if (step.on_file) {
                step.on_file(file);
            } else {
                SqliteWriter writer, v25;
                require(writer.open(file.path(), setup_profile) == StorageError::none &&
                            v25.open(baseline.path(), setup_profile) == StorageError::none,
                        "Normal reopen at the list head and of the v25 baseline");
                require_head(v25, 25);
                std::optional<std::string> failure;
                try {
                    step.body(writer, v25);
                } catch (const std::exception &e) {
                    failure = e.what();
                }
                shutdown_writer(writer);
                shutdown_writer(v25);
                require(!failure, QString::fromStdString(failure.value_or("")));
                require(FileState{main_digest(file.path()), wal_bytes(file.path())} == before,
                        "Main and WAL bytes are unchanged");
            }
        } catch (const std::exception &e) {
            failures << QtStr("%1: %2").arg(step.stage, e.what());
        }
    }
    require(failures.isEmpty(), failures.join(" | "));
}

// R3 over-acceptance control (L5, D7): where v26 must not route (head 27 past v26, or another
// fixture identity at 26) the plan gate is off, so the full find of plan P reads its three legacy
// revisions within 7,443 bytes, one below the gated 7,444 (V872T-1: 7,351 ungated). A range or
// version-only plan gate turns this row red.
[[maybe_unused]] void r3_unrouted(Fixture &f) {
#ifdef SESSION_016_FIXTURE_V27
    constexpr int top = 27;
#else
    constexpr int top = 26;
#endif
    build_base(f, top);
    auto limits = setup_profile;
    limits.result_value_bytes = full_find_bytes - 1;
    SqliteWriter writer;
    require(writer.open(f.file.path(), limits) == StorageError::none, "Open with the budget");
    require_head(writer, top);
    std::optional<qsizetype> revisions;
    (void)writer.run_idle_owner_work([&](auto context) {
        const auto session = context.begin();
        try {
            const auto plan = SqliteApplicationPlanStore(session).find("P");
            revisions = plan ? plan->revisions.size() : 0;
        } catch (const SqlitePlanStorageFailure &) {
        }
        return QVariant(1);
    });
    shutdown_writer(writer);
    require(revisions == 3, QtStr("The ungated full find at head %1 reads all three revisions "
                                  "within 7,443 bytes")
                                .arg(top));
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
#ifndef SUBATHON_SUCCESSOR_FIXTURE_CATALOG
    run("R1 recognition charge at 26", recognition);
    run("R1 forged history row 26", forged_26);
    run("D3-D6 production list, seal and identity", production_list);
    run("D6 witness false at built v24 and v25", witness_negatives);
    run("T730-2 start() at head 25 under the v26 list", t730_2);
    run("V730P1-4 mis-sealed v26 list copy refuses invalid_manifest", missealed_copy);
    for (const int base : {23, 24, 25})
        run(QtStr("R1/D9 populated advance from v%1 to 26").arg(base),
            [base](Fixture &f) { populated_advance(f, base); });
    run("V730P1-3 advance() below 23 delegates once and returns the port's refusal",
        delegation_below_23);
#elif SESSION_016_FIXTURE_OTHER_V26
    run("C730P1-1 another fixture identity at 26: governing, verified_v26 false",
        other_identity_at_26);
    run("R3 plan gate off under another identity at 26", r3_unrouted);
    for (const auto &row : r3_gate_off_rows)
        run(QtStr("%1 under another identity at 26").arg(row.first),
            [&args, &row](Fixture &) { r3_row(row, args[1], 23); });
#elif SESSION_016_FIXTURE_V27
    run("V730P1-2 v26 not last: start() refuses; witness false at 27", v27_last_entry);
    run("R3 plan gate off at head 27", r3_unrouted);
    for (const auto &row : r3_gate_off_rows)
        run(QtStr("%1 at head 27").arg(row.first),
            [&args, &row](Fixture &) { r3_row(row, args[1], 23); });
#elif SESSION_016_API_HOST
    run("R14/V730P1-5 API Host::start() at 26", api_host_start);
#else
    for (const int base : {23, 24, 25}) {
        run(QtStr("R1/D9 oracle on the fixture list from v%1").arg(base),
            [base](Fixture &f) { populated_advance(f, base); });
        run(QtStr("T730-4%1 advance() from v%2").arg(QLatin1Char(char('a' + base - 23))).arg(base),
            [base](Fixture &f) { t730_4(f, base); });
    }
    run("R4/R14 runner entries at 26 (R730-5: dev main's manifest)", runner_entries);
    run("R5/R6 clock and private inspections at 26", clock_and_private);
    for (const int base : {23, 24, 25})
        for (const auto &row : r3_rows)
            run(QtStr("%1 from v%2").arg(row.first).arg(base),
                [&args, &row, base](Fixture &) { r3_row(row, args[1], base); });
    run("R1 history row 27 past the list", past_list_27);
    run("V730R-11 reserved history target at 26", reserved_target);
    run("R2 clock initial staging at 26", clock_staging);
    run("D6 witness holds at fixture v26; fixture identity drift", witness_fixture_v26);
    run("T730-1 start() at head 26", t730_1);
    run("T730-3 start() with a chain at head 26", t730_3);
    run("T730-4d advance() at head 26", t730_4d);
#endif
#if defined(SUBATHON_SUCCESSOR_FIXTURE_CATALOG) && !defined(SESSION_016_API_HOST)
    for (const auto &rows : {session_016::reader_rows(), session_016::sync_rows(args[1])})
        for (const auto &[name, check] : rows)
            run(name, [&check](Fixture &) { check(); });
    session_016::release_reader_stores();
    for (const auto &[name, check] : session_016::pr2d_rows())
        run(name, [&check](Fixture &) { check(); });
#endif
#if SESSION_016_PR2C
    for (const auto &[name, check] : session_016::pr2c_rows(args[1]))
        run(name, [&check](Fixture &) { check(); });
#endif
    qInfo("%d row(s) failed", failed);
    return failed ? 1 : 0;
}
