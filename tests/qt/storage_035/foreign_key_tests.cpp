// SPDX-License-Identifier: GPL-3.0-or-later
// #738 (738.45): the last inspection of an advance finds a broken reference that the last step
// made. Version 2 of foreign_key/successor_fixture_entries.inc adds one row that refers to clock 2
// and to history row 2. The literals below are independent of that list.
#include "format2/domain_advance.hpp"
#include "format2/format2_support.hpp"

using namespace storage_035_format2;

namespace {
using Rows = QList<QStringList>;
const QString child = "fixture_foreign_child", child_id = "fixture-foreign-key-v1",
              child_ddl =
                  "CREATE TABLE fixture_foreign_child(id INTEGER PRIMARY KEY, clock_id INTEGER NOT "
                  "NULL REFERENCES fixture_clock(id) DEFERRABLE INITIALLY DEFERRED, version "
                  "INTEGER NOT NULL REFERENCES subathon_migration_history(version) DEFERRABLE "
                  "INITIALLY DEFERRED)",
              child_row = "INSERT INTO fixture_foreign_child VALUES (1, 2, 2)",
              child_digest = "a9141f6c144bf74a8c0ced0b656ebe145e608dfdd4b3d347c93a4a3c668a822a";
const QList<Probe> appended{{At::before_begin, 0, 0},
                            {At::before_statement, 2, 1},
                            {At::before_statement, 2, 2},
                            {At::before_history, 2, 2}},
    committed = appended + QList<Probe>{{At::before_commit, 2, 0}};

void expect_list() {
    const auto &list = sd::sqlite_successor_catalog();
    require(list.catalog_format == 2 && list.entries.size() == 2, "The list of two steps");
    const auto &entry = list.entries[1];
    const auto step = to_step(entry);
    QStringList objects;
    for (const auto &o : step.expected_schema)
        objects << o.type + ' ' + o.name + ' ' + o.table_name + (o.sql ? "" : " NULL");
    require(objects.join(", ") ==
                    "index sqlite_autoindex_subathon_migration_history_1 "
                    "subathon_migration_history NULL, table fixture_clock fixture_clock, table "
                    "fixture_evidence fixture_evidence, table fixture_foreign_child "
                    "fixture_foreign_child, table subathon_catalog subathon_catalog, table "
                    "subathon_migration_history subathon_migration_history" &&
                step.expected_schema[3].sql == child_ddl,
            "The sorted projection: " + objects.join(", "));
    require(entry.version == 2 && step.id == child_id &&
                step.sql == QStringList{child_ddl, child_row} &&
                text(entry.step_sha256_hex) == child_digest &&
                entry.prefix_sha256_hex ==
                    "9b77b50cc11589ccc51936046c396780f2e9f0a28cea41b06c1c9343a30274c0",
            "The second step: its statements, identity and prefix");
    require_literal_digests(list);
    storage_035_domain::require_seals({{2, 22, 6, 2'107}, {15, 247, 22, 6'042}},
                                      {19, 247, 13, 3'044});
}

// The main file, the WAL (a missing one has no bytes), a journal, and every row, the schema, the
// header, the history, the settings and the schema cookie.
using Picture = std::tuple<QByteArray, QByteArray, bool, Image>;
Picture picture(const QString &path) {
    const auto read = [](const QString &name) {
        QFile file(name);
        require(!file.exists() || file.open(QIODevice::ReadOnly), "Read a file of the store");
        return file.isOpen() ? file.readAll() : QByteArray{};
    };
    const auto main = read(path), wal = read(path + "-wal");
    return {main, wal, QFileInfo::exists(path + "-journal"), image(path)};
}

// The step and its append in one transaction on a copy: the append repairs the reference to the
// history, and without clock 2 exactly the other one stays broken.
void rehearse(const s3::DisposableFile &stopped, bool parent) {
    const s3::DisposableFile twin;
    stopped.copy_to(twin);
    Raw raw(twin.path());
    const auto before = image(twin.path());
    const Rows clock = parent ? Rows{} : Rows{{child, "1", "fixture_clock", "1"}};
    const auto broken = [&raw] {
        return raw.run("SELECT \"table\",rowid,parent,fkid FROM pragma_foreign_key_check() ORDER "
                       "BY parent");
    };
    for (const QString &sql :
         {QString("PRAGMA foreign_keys=ON"), QString("BEGIN"), child_ddl, child_row})
        raw.run(sql);
    require(broken() == clock + Rows{{child, "1", "subathon_migration_history", "0"}},
            "Before the append the history row is missing");
    raw.append(2, child_id, QByteArray::fromHex(child_digest.toLatin1()));
    require(broken() == clock, "After the append only a missing clock");
    raw.run("ROLLBACK");
    require(image(twin.path()) == before, "The rehearsal leaves nothing");
}

// A stopped store of version 1 with clock 1 and its evidence, and with clock 2 if `parent`.
void seed(Store &s, bool parent) {
    s.seed(1);
    if (parent)
        Raw(s.path()).run("INSERT INTO fixture_clock VALUES (2,1800000,60000)");
}

void last_step(bool parent) {
    expect_list();
    Store s;
    seed(s, parent);
    const auto seal = s.file.seal();
    const auto stopped = picture(s.path());
    auto expected = expected_image(1, std::get<Image>(stopped));
    if (parent)
        expected["table fixture_clock"] << "2,1800000,60000";
    expected["cookie"] = std::get<Image>(stopped).at("cookie");
    require(std::get<Image>(stopped) == expected, "Exactly version 1 with its clock rows");
    rehearse(s.file, parent);
    s.open();
    require(picture(s.path()) == stopped && head(s.writer) == 1, "Open at version 1, unchanged");
    s3::expect_rows(s3::owner_pragmas(s.writer, probe_batch)[0], {{s3::integer(1)}},
                    "The writer enforces foreign keys");
    require(Raw(s.path()).run("SELECT * FROM pragma_integrity_check()") == Rows{{"ok"}} &&
                Raw(s.path()).run("SELECT * FROM pragma_foreign_key_check()").isEmpty(),
            "A sound store without a broken reference");

    const auto log = std::make_shared<QList<Probe>>();
    std::optional<sd::SuccessorMeterReading> left;
    int readings = 0, deliveries = 0, commits = 0; // A reading comes right before the commit.
    const auto result =
        advance(s.writer,
                [&](auto reading) {
                    left = reading;
                    ++readings;
                },
                {recording(log), [&](const auto &) { ++deliveries; }, [&] { ++commits; }});
    QCoreApplication::processEvents();
    require(*log == (parent ? committed : appended) && deliveries == 1 && commits == parent &&
                left.has_value() == parent,
            QString("Both statements and the append, and the commit only without a broken "
                    "reference: %1 probes, reason %2")
                .arg(log->size())
                .arg(int(result.reason)));
    SqliteWriter other; // After a commit the same writer opens again, after a rollback a new one.
    if (parent) {
        s3::expect_current(result, 2, 1);
        // 22 - 9 - 11 rows and 6,042 - 2,174 - 3,021 bytes: room for the one row of 66 bytes that
        // the check returns in the other case.
        require(std::tuple(left->statements, left->bindings, left->rows, left->values,
                           left->statement_utf8_bytes) == std::tuple(0, 0, 2, 847, 247),
                "What the allowance has left at the commit");
        require_closed_unstopped(s.writer);
        expected["table fixture_foreign_child"] = {"1,2,2"};
        expected["schema"].insert(3, QString("'table','%1','%1','%2'").arg(child, child_ddl));
        expected["table subathon_migration_history"]
            << QString("2,'%1',X'%2'").arg(child_id, child_digest.toUpper());
        expected["cookie"] = image(s.path()).at("cookie"); // Each statement of a step moves it.
        require(image(s.path()) == expected, "Version 1 with the child, its row and the history");
    } else {
        s3::expect_migration_rollback(result, MigrationReason::integrity_failed);
        require(result.work.error == WorkError::work_exception, "The failure of the inspection");
        require(picture(s.path()) == stopped && head(s.writer) == 1,
                "The whole store is unchanged and the writer stays open at version 1");
        s3::shutdown_writer(s.writer);
        require(s.file.seal() == seal && picture(s.path()) == stopped, "The stopped store too");
    }
    auto &reopened = parent ? s.writer : other;
    require(reopened.open(s.path(), s3::setup_profile) == StorageError::none &&
                head(reopened) == (parent ? 2 : 1),
            "The store reopens at its version");
    s3::shutdown_writer(reopened);
    require(image(s.path()) == expected &&
                (parent || (s.file.seal() == seal && picture(s.path()) == stopped)),
            "The reopen changes nothing");
    QCoreApplication::processEvents();
    require(*log == (parent ? committed : appended) && deliveries == 1 && commits == parent &&
                readings == parent,
            QString("After the shutdowns still 1 delivery, %1 commits and as many readings, not "
                    "%2, %3 and %4")
                .arg(int(parent))
                .arg(deliveries)
                .arg(commits)
                .arg(readings));
}
} // namespace

class Storage035ForeignKeyTests final : public QObject {
    Q_OBJECT

  private slots:
    void ff_parent() {
        row([] { last_step(true); });
    }
    void ff_orphan() {
        row([] { last_step(false); });
    }
    // Below version 1 there is only an empty store. The admission refuses it before any probe, and
    // the same admission accepts the store of the positive row.
    void ff_floor() {
        row([] {
            Store blank, s;
            blank.open(); // makes the empty file a WAL store
            s3::shutdown_writer(blank.writer);
            const auto seal = blank.file.seal();
            SqliteWriter writer;
            require(writer.open(blank.path(), s3::setup_profile) == StorageError::none &&
                        head(writer) == 0,
                    "An empty store has version 0");
            const auto log = std::make_shared<QList<Probe>>();
            int hooks = 0;
            const auto hook = [&hooks](auto...) { ++hooks; };
            const auto calls = refuse(
                blank.path(), {StorageError::invalid_options, MigrationReason::unsupported_version},
                [&](auto done) {
                    return Fixture::enqueue(writer, recording(log), done, hook, hook);
                });
            s3::shutdown_writer(writer);
            QCoreApplication::processEvents();
            require(log->isEmpty() && hooks == 0 && *calls == 0 && blank.file.seal() == seal,
                    "No probe, no hook, no completion and the same stopped file");
            seed(s, true);
            s.open();
            int deliveries = 0;
            const auto count = [&deliveries](const auto &) { ++deliveries; };
            s3::expect_current(advance(s.writer, hook, {recording(log), count, hook}), 2, 1);
            require(*log == committed && hooks == 2, "The same admission runs the step");
            require(s.writer.open(s.path(), s3::setup_profile) == StorageError::none &&
                        head(s.writer) == 2,
                    "The advanced store reopens");
            s3::shutdown_writer(s.writer);
            QCoreApplication::processEvents();
            require(*log == committed && hooks == 2 && deliveries == 1,
                    "One delivery and no later hook through the shutdown");
        });
    }
};

QTEST_GUILESS_MAIN(Storage035ForeignKeyTests)
#include "foreign_key_tests.moc"
