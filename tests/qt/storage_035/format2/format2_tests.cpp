// SPDX-License-Identifier: GPL-3.0-or-later
// #738 rows G01-G08 and N01-N03: the compiler, the recognition, the guarded advance and the fresh
// store on a synthetic catalog of format 2 with three steps (server_storage_035_format_2). H1, H2
// and H3 are stores after 1, 2 and 3 steps, written by raw SQL. The meter figures are those of
// sqlite-successor-catalog-v1.md §5: one inspection costs 9, 11 or 14 rows and 2,174, 2,673 or
// 3,594 bytes, against the allowance {17, 196, 28, 7,188}.
// G09-G11 run the program's private step on an unfinished copy, where the program is built. G12
// has three forged histories. K17, X08 and X09 are the rows of these names for a list with lower
// heads: two ways to version 3, and the fresh entry on an older store of this list.
#include "format2_support.hpp"

namespace {
using namespace storage_035_format2;
using Reading = std::array<qsizetype, 5>; // statements, bindings, rows, bytes left; width

constexpr Reading left_at_1{0, 0, 5, 1'420, 196}, left_at_2{2, 0, 3, 921, 196},
    left_at_3{5, 0, 0, 0, 196}, left_after_fresh{0, 0, 0, 0, 196};
constexpr auto refused = StorageError::invalid_options;
const QList<Probe> step_2{{At::before_statement, 2, 1}, {At::before_history, 2, 1}};
const QList<Probe> step_3{
    {At::before_statement, 3, 1}, {At::before_statement, 3, 2}, {At::before_history, 3, 2}};
const QList<Probe> commit{{At::before_commit, 3, 0}};
const QByteArray wrong_digest(32, '\0'), other_digest(32, '\x26');

auto metered(std::optional<Reading> &into) {
    return [&into](sd::SuccessorMeterReading r) {
        into = {r.statements, r.bindings, r.rows, r.values, r.statement_utf8_bytes};
    };
}

// The real guarded advance with its probe log. Its admission is the first assertion.
MigrationResult guarded(SqliteWriter &writer, const Log &log, std::optional<Reading> &reading,
                        std::optional<At> veto = {}) {
    int calls = 0;
    auto result = advance(writer, metered(reading),
                          {recording(log, veto), [&calls](const auto &) { ++calls; }});
    QCoreApplication::processEvents();
    require(calls == 1, "Exactly one completion");
    return result;
}

// The literal history rows of the first `head` steps.
SqlRows history_rows(int head) {
    SqlRows rows;
    for (int i = 0; i < head; ++i)
        rows.append({s3::integer(i + 1), text(steps[i].id),
                     s3::blob(QByteArray::fromHex(literal(steps[i].step_sha256_hex)))});
    return rows;
}

// The writer is open, was authenticated at `head` and therefore refuses DDL before any SQL.
void require_governing(SqliteWriter &writer, int head) {
    in_session(writer, [head](const auto &session) {
        require(sd::CatalogWriterAccess::governing(session), "The session is governing");
        require(!sd::CatalogWriterAccess::verified_release(session),
                "Another list of format 2 is not release 1, also at head 1");
        s3::expect_rows(session.execute({s3::select_history, {}}), history_rows(head),
                        "The exact history");
    });
    require(writer.enqueue({{"CREATE TABLE fixture_governing_probe(v INTEGER)", {}}},
                           [](auto) {}) == StorageError::invalid_batch,
            "A governing writer refuses DDL before any SQL");
}

// An admission refusal of the advance: no SQL, no probe, no completion, no change.
void require_refused(Store &s, MigrationReason reason) {
    const auto log = std::make_shared<QList<Probe>>();
    refuse(s.path(), {refused, reason},
           [&](auto done) { return Fixture::enqueue(s.writer, recording(log), done); });
    require(log->isEmpty(), "No probe ran");
}

// A forged history: recognition refuses the store, and ordinary work with it, which never runs.
void require_forged(Store &s, MigrationReason reason = MigrationReason::catalog_mismatch) {
    require_refused(s, reason);
    int calls = 0;
    require(s.writer.enqueue_work([&](auto) { return QVariant(++calls); },
                                  [&](auto) { ++calls; }) == StorageError::invalid_work,
            "Ordinary work is refused");
    QCoreApplication::processEvents();
    require(calls == 0, "Its body and completion never run");
}

#ifdef SUBATHON_COPY_CASES
// The private copy of a stopped store after `head` steps, in an unfinished folder below a safe one.
struct Copy {
    using Step = subathon::server::program::testing::UnfinishedCopyFixture;
    QTemporaryDir outer{(qEnvironmentVariableIsEmpty("TMPDIR")
                             ? credential_test_support::protected_home()
                             : QDir::tempPath()) +
                        "/.format-2-XXXXXX"};
    QString db = outer.filePath("restore-unfinished-" + QString(64, 'a')) + "/store";
    Step::Setup setup;
    int opens = 0;
    bool lose_answer = false;
    StorageError armed = StorageError::not_open;
    explicit Copy(int head) {
        Store donor;
        donor.seed(head);
        QFile file(donor.path());
        require(outer.isValid() && file.open(QIODevice::ReadOnly) &&
                    QDir().mkdir(QFileInfo(db).path(),
                                 QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner),
                "A private unfinished folder");
        credential_test_support::KeyFixture::write(QFile::encodeName(db), file.readAll());
        setup.opened = [this](SqliteWriter &writer) {
            using namespace subathon::server::testing;
            if (++opens == 1 && lose_answer)
                armed = SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    writer, WorkControlFault::lose_next_commit_ack);
        };
    }
};
#endif

// A change beside the open writer: the first inspection finds it, nothing runs, and the writer
// closes without stopping, so that the reopen authenticates the file again.
void require_drift(Store &s) {
    const auto before = image(s.path());
    const auto log = std::make_shared<QList<Probe>>();
    std::optional<Reading> reading;
    s3::expect_migration_rollback(guarded(s.writer, log, reading),
                                  MigrationReason::catalog_mismatch);
    require(*log == only_begin && !reading, "Only before_begin ran");
    require(image(s.path()) == before, "The store equals its image after the drift");
    require_closed_unstopped(s.writer);
    s.open();
}

class Format2Tests final : public QObject {
    Q_OBJECT

  private slots:
    void g01_list_compiles() {
        row([] {
            const auto &list = sd::sqlite_successor_catalog();
            require(list.catalog_format == 2 && list.entries.size() == 3,
                    "The executable selected its format-2 list");
            require_literal_digests(list);
            for (int i = 0; i < 3; ++i) {
                const auto &entry = list.entries[std::size_t(i)];
                require(
                    entry.version == i + 1 && entry.id == steps[i].id &&
                        entry.step_sha256_hex == steps[i].step_sha256_hex &&
                        std::ranges::is_sorted(entry.projection, canonical_less),
                    QString("Entry %1 has its ordinal, identity and canonical order").arg(i + 1));
            }
            require(sd::check_successor_literals(list), "The literals of the list are accepted");

            const auto outcome = sd::compile_successor_catalog(list);
            const auto *compiled = std::get_if<sd::CompiledSuccessorCatalog>(&outcome);
            require(compiled && sd::compiled_successor_catalog().index() == 0,
                    "The list compiles, also as the cached list of the program");
            const auto &manifest = compiled->manifest;
            require(manifest.catalog_format == 2 &&
                        manifest.store_identity == "subathon.sqlite-store" &&
                        manifest.supported_starting_versions == QList<qint32>{0, 1, 2, 3} &&
                        manifest.steps.size() == 3 && compiled->hashes.size() == 3,
                    "Format 2, the store identity, starts 0 to 3 and three steps");
            for (int i = 0; i < 3; ++i) {
                const auto expected = to_step(steps[i]);
                const auto &step = manifest.steps[i];
                require(step.version == i + 1 && step.id == expected.id &&
                            step.sql == expected.sql &&
                            step.expected_schema == expected.expected_schema &&
                            compiled->hashes[i].toHex() == literal(steps[i].step_sha256_hex),
                        QString("Step %1 is exactly its literals").arg(i + 1));
            }
            require(same(compiled->limits, {3, 32, 8, 2'945}) &&
                        same(compiled->allowance, {17, 196, 28, 7'188}) && compiled->fresh &&
                        same(*compiled->fresh, {21, 196, 16, 3'617}),
                    "The limits and both allowances equal the derived values");

            // One bit of the last digest; then each seal one short, alone.
            auto entries = std::vector(list.entries.begin(), list.entries.end());
            auto digest = std::string(entries[2].step_sha256_hex);
            digest.back() = 'c'; // 0xd ^ 1
            entries[2].step_sha256_hex = digest;
            auto changed = list;
            changed.entries = entries;
            require(!sd::check_successor_literals(changed), "The changed digest breaks its prefix");
            const auto refuses = [](const sd::SuccessorCatalog &altered) {
                const auto result = sd::compile_successor_catalog(altered);
                const auto *reason = std::get_if<MigrationReason>(&result);
                return reason && *reason == MigrationReason::invalid_manifest;
            };
            require(refuses(changed), "The changed digest does not compile");
            auto limits = list, allowance = list, fresh_allowance = list;
            --limits.sealed.migration.manifest_utf8_bytes;
            --allowance.sealed.allowance.result_value_bytes;
            --fresh_allowance.fresh->result_value_bytes;
            for (const auto *altered : {&limits, &allowance, &fresh_allowance})
                require(sd::check_successor_literals(*altered) && refuses(*altered),
                        "A seal one short refuses at its own comparison");
        });
    }

    void g02_advance_from_2() {
        row([] {
            Store s;
            s.seed(2, {"1,'kept'"});
            s.open();
            const auto log = std::make_shared<QList<Probe>>();
            std::optional<Reading> reading;
            s3::expect_current(guarded(s.writer, log, reading), 3, 1);
            require(*log == only_begin + step_3 + commit, "Two statements and one append");
            require(reading == left_at_2, "The meter at the commit from H2");
            require_closed_unstopped(s.writer);
            require_image(s.path(), 3, {"1,'kept'"});
            s.open();
            require_governing(s.writer, 3);
        });
    }

    void g03_cancelled_then_retried() {
        row([] {
            Store s;
            s.seed(1);
            const auto before = image(s.path());
            s.open();
            const auto log = std::make_shared<QList<Probe>>();
            std::optional<Reading> reading;
            s3::expect_migration_rollback(guarded(s.writer, log, reading, At::before_commit),
                                          MigrationReason::cancelled);
            require(*log == only_begin + step_2 + step_3 + commit && !reading,
                    "Cancelled at the commit, after both history rows");
            require(image(s.path()) == before, "Rows, settings, cookie, schema and history stay");
            require_governing(s.writer, 1);
            log->clear();
            s3::expect_current(guarded(s.writer, log, reading), 3, 2);
            require(*log == only_begin + step_2 + step_3 + commit && reading == left_at_1,
                    "The retry on the same writer runs both steps, with the meter from H1");
            require_closed_unstopped(s.writer);
            require_image(s.path(), 3);
        });
    }

    void g04_applied_beside_the_writer() {
        row([] {
            Store s;
            s.seed(1);
            s.open();
            Raw(s.path()).apply(2);
            require_drift(s);
            require_image(s.path(), 2);
            require_governing(s.writer, 2);
        });
    }

    void g05_forged_beside_the_writer() {
        row([] {
            Store s;
            s.seed(1);
            s.open();
            Raw(s.path()).append(2, text(steps[1].id), wrong_digest);
            require_drift(s);
            require_forged(s);
        });
    }

    void g06_forged_before_open() {
        row([] {
            Store s;
            s.seed(1);
            Raw(s.path()).append(2, text(steps[1].id), wrong_digest);
            s.open();
            require_forged(s);
        });
    }

    void g07_version_after_the_list() {
        row([] {
            Store s;
            s.seed(3);
            Raw(s.path()).append(4, "fixture-successor-c-v1", other_digest);
            s.open();
            require_refused(s, MigrationReason::unsupported_version);
        });
    }

    void g08_advance_then_verify() {
        row([] {
            Store s;
            s.seed(1);
            s.open();
            const auto log = std::make_shared<QList<Probe>>();
            std::optional<Reading> reading;
            s3::expect_current(guarded(s.writer, log, reading), 3, 2);
            require_closed_unstopped(s.writer);
            s.open();
            const auto files = file_state(s.path());
            const auto before = image(s.path());
            log->clear();
            s3::expect_current(guarded(s.writer, log, reading), 3, 0);
            require(*log == only_begin + commit && reading == left_at_3,
                    "The replay inspects twice and runs nothing");
            require(file_state(s.path()) == files && image(s.path()) == before,
                    "The replay changes neither the files nor their contents");
            require_governing(s.writer, 3);
        });
    }

#ifdef SUBATHON_COPY_CASES
    // A production floor that is absent, and one above the copy, change nothing and open nothing.
    void g09_floor_refuses() {
        row([] {
            for (const auto floor : {std::optional<qint32>{}, std::optional<qint32>{2}}) {
                Copy c(1);
                c.setup.supported = floor;
                const auto before = file_state(c.db);
                const auto out = Copy::Step::run(c.db, 1, c.setup);
                require(out.end == Copy::Step::End::refused && !out.advance && !out.verification &&
                            c.opens == 0 && file_state(c.db) == before,
                        "Refused before the store is opened");
            }
        });
    }

    void g10_copy_advances() {
        row([] {
            Copy c(1);
            c.setup.supported = 1;
            const auto out = Copy::Step::run(c.db, 1, c.setup);
            require(out.end == Copy::Step::End::verified && c.opens == 2,
                    "Verified by a second open, closed and flushed");
            s3::expect_current(out.advance.value(), 3, 2);
            s3::expect_current(out.verification.value(), 3, 0);
            require(QDir(QFileInfo(c.db).path()).entryList(QDir::Files | QDir::Hidden) ==
                        QStringList{"store"},
                    "One file remains");
            require_image(c.db, 3);
        });
    }

    void g11_lost_answer() {
        row([] {
            Copy c(1);
            c.setup.supported = 1;
            c.lose_answer = true;
            const auto out = Copy::Step::run(c.db, 1, c.setup); // Nothing opens this path again.
            require(out.end == Copy::Step::End::unknown && out.advance &&
                        out.advance->work.transaction == TransactionOutcome::outcome_unknown &&
                        out.advance->reason == MigrationReason::uncertain_outcome &&
                        !out.advance->report,
                    "Nobody knows whether the commit landed");
            require(c.armed == StorageError::none && !out.verification && c.opens == 1,
                    "The answer got lost, and nothing is retried or verified");
        });
    }
#endif

    // A history that is not this list's: a version before the head is missing, the first digest is
    // wrong, or the header names another store besides.
    void g12_forged_history_data() {
        QTest::addColumn<QStringList>("changes");
        QTest::addColumn<MigrationReason>("reason");
        const QString digest = "UPDATE subathon_migration_history SET content_sha256=zeroblob(32) "
                               "WHERE version=1";
        QTest::newRow("missing") << QStringList{"DELETE FROM subathon_migration_history WHERE "
                                                "version=2"}
                                 << MigrationReason::catalog_mismatch;
        QTest::newRow("digest") << QStringList{digest} << MigrationReason::catalog_mismatch;
        QTest::newRow("identity") << QStringList{digest, "UPDATE subathon_catalog SET "
                                                         "store_identity='synthetic.other-store'"}
                                  << MigrationReason::foreign_store;
    }
    void g12_forged_history() {
        QFETCH(QStringList, changes);
        QFETCH(MigrationReason, reason);
        row([&] {
            Store s;
            s.seed(3);
            for (const auto &sql : changes)
                Raw(s.path()).run(sql);
            const auto before = s.file.seal();
            s.open();
            require_forged(s, reason);
            s3::shutdown_writer(s.writer);
            require(s.file.seal() == before, "The store keeps its bytes");
        });
    }

    void n01_fresh_store() {
        row([] {
            Store s, twin;
            s.open();
            const auto log = std::make_shared<QList<Probe>>();
            s3::expect_current(fresh(s.writer, log), 3, 3);
            require(*log == only_begin +
                                QList<Probe>{{At::before_statement, 1, 1},
                                             {At::before_statement, 1, 2},
                                             {At::before_statement, 2, 1},
                                             {At::before_statement, 3, 1},
                                             {At::before_statement, 3, 2},
                                             {At::before_history, 1, 2},
                                             {At::before_history, 2, 1},
                                             {At::before_history, 3, 2}} +
                                commit,
                    "Five statements, then three appends in order");
            require_closed_unstopped(s.writer);
            auto actual = image(s.path());
            actual.erase("cookie");
            auto expected = expected_image(3, actual);
            expected["table fixture_clock"] = expected["table fixture_evidence"] = QStringList{};
            require(actual == expected, "Header format 2, the exact schema, no application row");
            s.open();
            const auto files = file_state(s.path());
            log->clear();
            s3::expect_current(fresh(s.writer, log), 3, 0);
            require(*log == only_begin + commit && file_state(s.path()) == files,
                    "The repeat verifies and writes nothing");
            require_governing(s.writer, 3);

            // The header row binds 8 + 8 + (8 + 21) = 45 bytes, the whole binding budget.
            twin.open();
            std::optional<Reading> reading;
            s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                                   return Fixture::enqueue_fresh(twin.writer, {}, std::move(done),
                                                                 metered(reading));
                               }),
                               3, 3);
            require(reading == left_after_fresh, "The fresh allowance is used up exactly");
        });
    }

    void n02_format_1_header() {
        row([] {
            for (const bool later : {false, true}) {
                Store s;
                s.seed(3);
                Raw(s.path()).run("UPDATE subathon_catalog SET catalog_format=1");
                if (later)
                    Raw(s.path()).append(4, "fixture-successor-c-v1", other_digest);
                s.open();
                require_refused(s, MigrationReason::unsupported_catalog_format);
            }
        });
    }

    // K17: the advance from H1 and the one from H2 end in the same history and the same catalog.
    void k17_direct_and_staged() {
        row([] {
            const auto catalog = [](SqliteWriter &writer) {
                SqlRows rows;
                in_session(writer, [&rows](const auto &session) {
                    rows = session.execute({"SELECT type,name,tbl_name,sql FROM "
                                            "main.sqlite_schema ORDER BY type,name",
                                            {}});
                });
                return rows;
            };
            Store direct, upgraded;
            for (const int from : {1, 2}) {
                auto &s = from == 1 ? direct : upgraded;
                s.seed(from);
                s.open();
                require_governing(s.writer, from);
                std::optional<Reading> reading;
                s3::expect_current(guarded(s.writer, std::make_shared<QList<Probe>>(), reading), 3,
                                   3 - from);
                require_closed_unstopped(s.writer);
                require_image(s.path(), 3);
                s.open();
                require_governing(s.writer, 3);
            }
            s3::expect_rows(history(upgraded.writer), history_rows(3), "Upgraded history");
            s3::expect_rows(history(direct.writer), history_rows(3), "Direct history");
            s3::expect_rows(catalog(upgraded.writer), catalog(direct.writer),
                            "The upgraded catalog equals the direct catalog");
        });
    }

    void x08_populated_heads_refuse() {
        row([] {
            for (const int at : {1, 2}) {
                Store s;
                s.seed(at, at == 2 ? QStringList{"1,'kept'"} : QStringList{});
                s.open();
                require_governing(s.writer, at);
                const auto before = image(s.path());
                const auto log = std::make_shared<QList<Probe>>();
                refuse(s.path(), {refused, MigrationReason::feature_not_implemented},
                       [&](auto done) {
                           return sd::enqueue_fresh_store(s.writer, recording(log), done);
                       });
                require(log->isEmpty() && image(s.path()) == before,
                        "No probe ran and the store keeps its image");
            }
        });
    }

    // X09: the older store appears after the open at head 0, so only the transaction finds it.
    void x09_known_store_after_open() {
        row([] {
            Store s;
            s.file.create_blank();
            s.open();
            require(head(s.writer) == 0, "The blank store is recognized at head 0");
            {
                Raw raw(s.path());
                raw.run("BEGIN IMMEDIATE");
                raw.run(text(header_ddl));
                raw.run(text(history_ddl));
                raw.run("INSERT INTO subathon_catalog VALUES (1,2,'subathon.sqlite-store')");
                raw.apply(1);
                raw.run("INSERT INTO fixture_clock VALUES (1,3600000,120000)");
                raw.run("INSERT INTO fixture_evidence VALUES (1,X'410042')");
                raw.run("COMMIT");
            }
            require_image(s.path(), 1);
            const auto before = image(s.path());
            const auto log = std::make_shared<QList<Probe>>();
            s3::expect_migration_rollback(fresh(s.writer, log),
                                          MigrationReason::feature_not_implemented);
            require(*log == only_begin, "Probe log {before_begin}");
            require(image(s.path()) == before, "The file is unchanged");
            require_closed_unstopped(s.writer);
            s.open();
            require_governing(s.writer, 1);
        });
    }

    // The public runner keeps to format 1. The same manifest under format 1 shows that nothing
    // else refuses it.
    void n03_public_runner() {
        row([] {
            MigrationManifest manifest;
            manifest.catalog_format = 2;
            manifest.supported_starting_versions = {0, 1, 2, 3};
            for (const auto &step : steps)
                manifest.steps.append(to_step(step));
            Store s;
            s.file.create_blank();
            s.open();
            refuse(s.path(), {refused, MigrationReason::invalid_manifest}, [&](auto done) {
                return SqliteMigrationRunner::enqueue(
                    s.writer, s3::request(MigrationMode::advance, manifest), done);
            });
            manifest.catalog_format = 1;
            s3::expect_current(s3::migrate(s.writer, s3::request(MigrationMode::advance, manifest)),
                               3, 3);
        });
    }
};
} // namespace

QTEST_GUILESS_MAIN(Format2Tests)
#include "format2_tests.moc"
