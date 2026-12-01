// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) tests PR2c: R15 and R16 parity controls (credential-removal-sql-v1.md r2
// l.220-221; advisor 730.29, 730.30), fixture26 only. Neither reader has a version or marker check,
// so both pass before and after the implementation: PR2c has no intended red, and R18 is PR2d's.
// Each row brings the donor's v23 rebuild to 23, 24 or 25 on the #730 list, advances it to 26, and
// runs one fixed sequence there and on the v25 baseline (the list's v25, not advanced). The v25
// outcomes must be the ones written from the fixture literals, the outcomes at 26 must equal them,
// and every stored row (rowid first) must be equal. In its own translation unit so the
// RATES-012 fixture stays apart from the others.
// - R15: the connector family (load, stage_put, replace; it has no remove, V730-2's reading) and
//   the FX family (put, replace, erase), with fixed nonces through the --wrap seam
//   (tests/support/credential_native_controls.cpp). The two new relations stay empty.
// - R16: insert_installation (again, with intent and audit rows present at 26),
//   replace_installation_epoch, read_installation, the permission graph's load (V730-1, R730-5)
//   and connector intake's normal entry inspect (V730-1; local_installation as a sub-check). The
//   seeded intent and audit rows stay unchanged, column for column.
#include "../rates_012/fixture.hpp"
#include "fake_ops02_update_hold.hpp"
#include "sqlite_connector_intake_private.hpp"
#include "sqlite_v23_rebuild.hpp"
#include "v26_entry.hpp"

#include <subathon/server/sqlite_account_sessions.hpp>
#include <subathon/server/sqlite_permission_graph.hpp>

namespace {
using namespace rates_012_fixture;
namespace s3 = storage_003_fixture;
namespace s35 = storage_035_fixture;
using Row = std::pair<QString, std::function<void()>>;

// The donor through the real private v23 rebuild, brought to `head` with the list's own entries
// outside the writer, then (with `advance`) advanced to the list's last entry. Built once each.
const s3::DisposableFile &store(const QString &donor, int head, bool advance) {
    static std::map<std::pair<int, bool>, s3::DisposableFile> cache;
    const auto [it, fresh] = cache.try_emplace({head, advance});
    auto &file = it->second;
    if (fresh) {
        namespace sd = subathon::server::detail;
        require(QFile::copy(donor, file.path()), "Copy the stopped STORAGE-021 v22 donor");
        auto inspected = sd::inspect_v22_pre_open(file.path(), s3::setup_profile);
        require(std::holds_alternative<sd::V22PreOpenWitness>(inspected), "Authentic v22 donor");
        SqliteWriter writer;
        require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open donor");
        s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                               return sd::enqueue_v23_rebuild(
                                   std::get<sd::V22PreOpenWitness>(inspected),
                                   sd::testing::FakeOps02UpdateHoldIssuer::issue(),
                                   sd::V23RebuildAccess::acquire(writer), {}, {}, std::move(done));
                           }),
                           23, 1);
        s3::shutdown_writer(writer);
        const auto &list = s35::production();
        for (const auto &e : list.entries)
            if (e.version <= head)
                session_016_v26::apply_step(file, e.statements, e.version, e.id, e.step_sha256_hex);
        if (advance) {
            const auto top = list.entries.back().version;
            SqliteWriter to;
            require(to.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open to advance");
            s3::expect_current(s35::advance(to), top, top - head);
            s3::shutdown_writer(to);
        }
    }
    return file;
}

// Every row of `table` with its rowid, in rowid order (the stored-bytes oracle).
SqlRows stored(const s3::DisposableFile &file, const char *table) {
    return s3::read_stopped(file, QString("SELECT rowid,* FROM %1 ORDER BY rowid").arg(table), 64);
}
QString hex(std::span<const unsigned char> b) {
    return QString::fromLatin1(
        QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size())).toHex());
}

// R15's fixed sequence on `file`, as a trace of typed results and loaded or read-back values.
QStringList credentials(const s3::DisposableFile &file, const CredentialKey &key) {
    QStringList t;
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open R15 store");
    auto a = cv::exact, b = cv::exact;
    b.subject = AccountSubject{"B"};
    // Connector family: put and load A and B, then replace A and load both; one fixed nonce per
    // seal. After every write, before the next one, the stored rows enter the trace and are
    // compared with v25 (V730P2C-1, V730P2C-3), so no write can be masked by a later one.
    const auto rows = [&] {
        s35::in_session(writer, [&](const auto &s) {
            QStringList stored;
            for (const auto &row :
                 s.execute({"SELECT rowid,scope,record FROM main.subathon_provider_credentials "
                            "ORDER BY rowid",
                            {}}))
                stored << row[0].toString() + ":" + row[1].toByteArray().toHex() + ":" +
                              row[2].toByteArray().toHex();
            t << "rows " + stored.join(",");
        });
    };
    const auto put = [&](const CredentialScope &scope, std::string_view value, unsigned char n) {
        const std::array<native::Nonce, 1> nonce{filled(n)};
        s35::in_session(writer, [&](const auto &s) {
            require(native::prepare_sdk(), "Native SDK ready");
            const native::Controls fixed(native::Fault::none, 0, nonce);
            t << QString("put %1").arg(
                CredentialRepository(s, key).stage_put(scope, bytes(value)).index());
        });
        rows();
    };
    const auto load = [&](const CredentialScope &scope) {
        s35::in_session(writer, [&](const auto &s) {
            const auto r = CredentialRepository(s, key).load(scope);
            const auto *v = std::get_if<CredentialValue>(&r);
            t << QString("load %1 %2").arg(r.index()).arg(v ? hex(v->bytes()) : QString{});
        });
    };
    put(a, "s016-fake-a1", 0xb1);
    load(a);
    put(b, "s016-fake-b1", 0xb2);
    load(b);
    put(a, "s016-fake-a2", 0xb3);
    load(a);
    load(b); // V730P2C-4: B again after A's replacement
    // FX family: put fx and ox, replace fx, erase ox, each with its read-back (RATES-012 shape).
    CredentialOwner owner;
    const auto fx_change = [&](const RateCredentialChange &request, std::string_view value,
                               std::span<const Revision> draws) {
        auto input = value.empty() ? nullptr : guarded(value);
        const auto observed =
            input ? std::as_const(*input).bytes() : std::span<const unsigned char>{};
        t << QString("admit %1").arg(int(owner.admit_change(request, request, observed)));
        MutationResult out{Result::feature_not_implemented};
        const auto done = qt_test_support::run_work(
            writer,
            [&](auto context) -> QVariant {
                const auto s = context.begin();
                require(native::prepare_sdk(), "Native SDK ready");
                const native::Controls fixed(native::Fault::none, 0, draws);
                out = input ? owner.stage_rate_credential_put(s, &key, request, *input)
                            : owner.stage_rate_credential_erase(s, &key, request);
                s.commit();
                return 1;
            },
            10000);
        t << QString("stage %1 %2 finish %3")
                 .arg(int(out.status))
                 .arg(out.revision ? hex(*out.revision) : QString{})
                 .arg(int(owner.finish_change(request, done)));
        s35::in_session(writer, [&](const auto &s) {
            const auto inspect = change(Verb::inspect, {}, request.scope);
            const auto read = owner.inspect(s, &key, inspect, inspect);
            t << QString("read %1 %2")
                     .arg(int(read.status))
                     .arg(read.revision ? hex(*read.revision) : QString{});
        });
        rows();
    };
    fx_change(change(Verb::put, {}, fx), v, first_draws);
    fx_change(change(Verb::put, {}, ox), app, first_draws); // the OXR app-id shape
    fx_change(change(Verb::put, r1, fx), w, second_draws);
    // A stale-revision put: admission does not check revisions, so the store's own refusal
    // (rate_credentials.cpp:215-219) answers it; no draw is made.
    fx_change(change(Verb::put, r1, fx), v, {});
    fx_change(change(Verb::erase, r1, ox), {}, {});
    s3::shutdown_writer(writer);
    return t;
}

// R16's seeded intent and audit rows: fake bytes on the v26 DDL, and the full rows (rowid first)
// they must keep through the sequence (T730P2C-1).
QByteArray removal_ref(char tag) {
    return QByteArray(1, tag) + QByteArray(16, 'x') + QByteArray::fromHex("0000000000000001");
}
const QByteArray authority("\x01s016-fake-authority");
SqlRows seeded_intent() {
    return {{s3::integer(1), s3::blob("s016-I"), s3::blob(removal_ref('\x01')),
             s3::blob("s016-fake-principal"), s3::integer(1), s3::blob("s016-fake-scope"),
             s3::blob(removal_ref('\x02')), s3::blob(removal_ref('\x03'))}};
}
SqlRows seeded_audit() {
    return {{s3::integer(1), s3::blob("s016-I"), s3::blob(removal_ref('\x01')), s3::blob(authority),
             s3::integer(0), s3::integer(1)}};
}

// R16's fixed sequence on `file`; with `seed`, the intent and audit rows are inserted after the
// installation exists, before the second insert and the reads. The permission graph's load returns
// `missing` here as at v25 (no graph is seeded); R730-5's byte-oracle note covers the rest.
QStringList accounts(const s3::DisposableFile &file, bool seed) {
    QStringList t;
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open R16 store");
    const StoredInstallationFacts first{{"s016-I", "s016-epoch-1"}, "s016-rev-1"};
    const auto trust = reference_permission_graph_trust();
    const auto step = [&](auto body) {
        s35::in_session(writer, [&](const auto &s) {
            SqliteAccountSessionUnit unit(s, {});
            t << body(s, unit);
        });
    };
    // After every write, before the next one (V730P2C-3): the installation rows enter the trace and
    // are compared with v25, and at 26 the seeded intent and audit rows must still be the literal
    // rows, so no write can be masked by a later one.
    bool seeded = false, removal_kept = true;
    const auto snap = [&] {
        s35::in_session(writer, [&](const auto &s) {
            QStringList rows;
            for (const auto &row :
                 s.execute({"SELECT rowid,* FROM main.subathon_account_installation ORDER BY rowid",
                            {}})) {
                QStringList cells;
                for (const auto &cell : row)
                    cells << QString::fromLatin1(cell.toByteArray().toHex());
                rows << cells.join(":");
            }
            t << "rows " + rows.join(",");
            const auto at = [&](const char *table) {
                return s.execute(
                    {QString("SELECT rowid,* FROM main.%1 ORDER BY rowid").arg(table), {}});
            };
            if (seeded)
                removal_kept = removal_kept &&
                               at("subathon_credential_removal_intents") == seeded_intent() &&
                               at("subathon_credential_removal_audit") == seeded_audit();
        });
    };
    step([&](const auto &, auto &u) {
        return QString("insert %1").arg(int(u.insert_installation(first)));
    });
    snap();
    if (seed)
        s35::in_session(writer, [](const auto &s) {
            (void)s.execute(
                {"INSERT INTO subathon_credential_removal_intents VALUES(?,?,?,1,?,?,?)",
                 {QByteArray("s016-I"), removal_ref('\x01'), QByteArray("s016-fake-principal"),
                  QByteArray("s016-fake-scope"), removal_ref('\x02'), removal_ref('\x03')}});
            (void)s.execute({"INSERT INTO subathon_credential_removal_audit VALUES(?,?,?,0,1)",
                             {QByteArray("s016-I"), removal_ref('\x01'), authority}});
        });
    seeded = seed;
    step([&](const auto &, auto &u) {
        return QString("again %1").arg(int(u.insert_installation(first)));
    });
    snap();
    step([&](const auto &, auto &u) {
        return QString("replace %1")
            .arg(int(u.replace_installation_epoch(first, "s016-epoch-2", "s016-rev-2")));
    });
    snap();
    // C730P2C-1: the same expected facts are now stale; nothing changes.
    step([&](const auto &, auto &u) {
        return QString("stale %1")
            .arg(int(u.replace_installation_epoch(first, "s016-epoch-3", "s016-rev-3")));
    });
    snap();
    if (!removal_kept)
        t << "the intent or audit rows changed after a write";
    step([&](const auto &s, auto &u) {
        const auto r = u.read_installation("s016-I");
        const auto *f = std::get_if<StoredInstallationFacts>(&r);
        const auto graph = SqlitePermissionGraphUnit(s, "s016-I", trust).load();
        const auto *why = std::get_if<PermissionGraphFailure>(&graph);
        // V730-1: connector intake's normal entry (sqlite_connector_intake_read.cpp:110-113).
        const auto page = connector_intake::inspect(
            s, {{"s016-I", "s016-provider", "s016-account", "s016-stream"}, {}, false, false});
        // Every returned installation fact: ref, epoch and revision (V730P2C-2).
        return QString("read %1 %2 graph %3 %4 local %5 inspect %6 %7 %8")
            .arg(r.index())
            .arg(f ? QString::fromStdString(f->current.installation_ref + "/" +
                                            f->current.session_epoch_ref + "/" + f->revision_ref)
                   : QString{})
            .arg(graph.index())
            .arg(why ? int(*why) : -1)
            .arg(connector_intake::detail::local_installation(s, "s016-I"))
            .arg(int(page.status))
            .arg(page.entries.size())
            .arg(page.next_after.has_value());
    });
    s3::shutdown_writer(writer);
    return t;
}

// One row: the sequence on a fresh copy of the store advanced to 26 from `base` and on a fresh
// copy of the v25 baseline; the v25 trace equals the outcomes written from the fixture literals
// (T730P2C-3) and the trace at 26 equals it; equal stored rows; the new relations as required.
void parity(const QString &donor, int base,
            const std::function<QStringList(const s3::DisposableFile &, bool)> &run,
            const QStringList &expected, std::initializer_list<const char *> tables,
            bool removal_rows) {
    s3::DisposableFile at26, v25;
    store(donor, base, true).copy_to(at26);
    store(donor, 25, false).copy_to(v25);
    const auto traced = run(at26, true), baseline = run(v25, false);
    QStringList failures;
    // The stored-row snapshots are compared with v26 below (parity); the rest is pinned.
    auto pinned = baseline;
    pinned.removeIf([](const QString &e) { return e.startsWith("rows "); });
    if (pinned != expected)
        failures << "v25 outcomes are not the expected ones: " + baseline.join(", ");
    if (traced != baseline)
        failures << "typed results differ: " + traced.join(", ") + " vs " + baseline.join(", ");
    for (const auto *table : tables)
        if (stored(at26, table) != stored(v25, table))
            failures << QString("%1 rows differ from the v25 baseline").arg(table);
    const auto intents = stored(at26, "subathon_credential_removal_intents"),
               audit = stored(at26, "subathon_credential_removal_audit");
    if (removal_rows ? intents != seeded_intent() || audit != seeded_audit()
                     : !intents.isEmpty() || !audit.isEmpty())
        failures << QString("the new relations are not as required (%1 and %2 rows)")
                        .arg(intents.size())
                        .arg(audit.size());
    require(failures.isEmpty(), failures.join(" | "));
}

// The absolute outcomes (T730P2C-3), from the fixture literals: every connector put staged and
// each load returns the value just put (A's first value before its replacement); FX puts staged and
// committed at r1, r1 and r2, a stale-revision put refused `stale` with r2 kept, the erase staged
// and committed, then read missing; R16 staged, collision, staged, stale (C730P2C-1),
// s016-I/epoch-2/rev-2, the graph `missing`, local true, and intake's inspect `selected` with no
// entry. Enum values come from the headers' declarations, not from a run.
QStringList expected_credentials() {
    const auto loaded = [](const char *value) {
        return "load 0 " + QString::fromLatin1(QByteArray(value).toHex());
    };
    QStringList t{"put 0",
                  loaded("s016-fake-a1"),
                  "put 0",
                  loaded("s016-fake-b1"),
                  "put 0",
                  loaded("s016-fake-a2"),
                  loaded("s016-fake-b1")};
    const auto fx = [&](Result staged, const QString &revision, Result read, const QString &seen) {
        t << QString("admit %1").arg(int(Result::admitted))
          << QString("stage %1 %2 finish %3")
                 .arg(int(staged))
                 .arg(revision)
                 .arg(int(Result::committed_change))
          << QString("read %1 %2").arg(int(read)).arg(seen);
    };
    fx(Result::staged_put, hex(r1), Result::present, hex(r1));
    fx(Result::staged_put, hex(r1), Result::present, hex(r1));
    fx(Result::staged_put, hex(r2), Result::present, hex(r2));
    t << QString("admit %1").arg(int(Result::admitted))
      << QString("stage %1  finish %1").arg(int(Result::stale))
      << QString("read %1 %2").arg(int(Result::present)).arg(hex(r2));
    fx(Result::staged_erase, {}, Result::missing, {});
    return t;
}
QStringList expected_accounts() {
    return {QString("insert %1").arg(int(LifecycleWriteResult::staged)),
            QString("again %1").arg(int(LifecycleWriteResult::collision)),
            QString("replace %1").arg(int(LifecycleWriteResult::staged)),
            QString("stale %1").arg(int(LifecycleWriteResult::stale)),
            QString("read 0 s016-I/s016-epoch-2/s016-rev-2 graph 1 %1 local 1 inspect %2 0 0")
                .arg(int(PermissionGraphFailure::missing))
                .arg(int(connector_intake::SelectionStatus::selected))};
}
} // namespace

namespace session_016 {
// The PR2c rows (catalog_host_tests.cpp runs them in fixture26).
std::vector<Row> pr2c_rows(const QString &donor) {
    static QTemporaryDir keys(QDir::tempPath() + "/s016-key-XXXXXX");
    const auto key_path = QFile::encodeName(keys.filePath("synthetic-key"));
    std::vector<Row> rows;
    for (const int base : {23, 24, 25}) {
        rows.emplace_back(QString("R15 credentials from v%1 (parity control)").arg(base), [=] {
            if (!QFile::exists(QString::fromUtf8(key_path)))
                kf::KeyFixture::write(key_path);
            const auto key = key_at(key_path);
            parity(
                donor, base, [&](const auto &f, bool) { return credentials(f, key); },
                expected_credentials(), {"subathon_provider_credentials"}, false);
        });
        rows.emplace_back(
            QString("R16 installation and readers from v%1 (parity control)").arg(base), [=] {
                parity(donor, base, accounts, expected_accounts(),
                       {"subathon_account_installation"}, true);
            });
    }
    return rows;
}
} // namespace session_016
