// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) tests PR1: credential-removal-sql-v1.md r2 at 0e8ef2e9, correction 03 and
// [65]. One source, three executables (730.16; rows per build in main()): the production list,
// the #730 fixture list ending at 26 (fixture/successor_fixture_entries.inc) and the same list
// plus synthetic v27 (SESSION_016_FIXTURE_V27). A plain main() over the pinned storage_021 v22
// donor, as rates-015.controls: each row fails alone, nothing aborts. Expected values come from
// the contract and the author's probe, never from a run.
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
// CHECK and FK enforced, as upgrade_tests.cpp:527-590, plus the origin operation its first unit
// names (a cloned application state as its after token, the donor receipt and plan P rev 1).
// start() then returns unavailable (776.93) and no row count changes.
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
        for (const auto *t : {"rule_chain_roots", "rule_chain_events", "rule_chain_attempts",
                              "rule_chain_units", "restore_markers", "receipts", "app_operations"})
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
    require(started == rc::ChainRefusal::unavailable,
            QtStr("T730-3: start() returns unavailable with a chain present (776.93); returned "
                  "%1%2")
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
    run("V730P1-3 advance() below 23 delegates once and returns the port's refusal",
        delegation_below_23);
    run("V730P1-4 mis-sealed v26 list copy refuses invalid_manifest", missealed_copy);
#elif SESSION_016_FIXTURE_V27
    run("V730P1-2 v26 not last: start() refuses; witness false at 27", v27_last_entry);
#else
    run("R1 history row 27 past the list", past_list_27);
    run("V730R-11 reserved history target at 26", reserved_target);
    run("R2 clock initial staging at 26", clock_staging);
    run("D6 witness holds at fixture v26; fixture identity drift", witness_fixture_v26);
    run("T730-1 start() at head 26", t730_1);
    run("T730-3 start() with a chain at head 26", t730_3);
    run("T730-4d advance() at head 26", t730_4d);
#endif
    qInfo("%d row(s) failed", failed);
    return failed ? 1 : 0;
}
