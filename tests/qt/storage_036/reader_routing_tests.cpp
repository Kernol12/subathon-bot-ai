// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-036 (#867), contract r4 (PR #948 body). Each reader family that knows
// only steps up to 21 runs its normal entry on populated v21 stores (P), their W1
// v22 and private v23 successors (S22, S23), forged heads opened at head 0 (Fa,
// Fb, Fc, H21) and refused heads (D, U, I). P, S22 and S23 share one v21 literal.
//
// Intended red (C867-1): S22 and S23 of every entry except E1 contradictory, and
// E1 dense on Fc22, Fc23 and H21, where main reads the empty X1 marker as legacy
// (867.4). All else passes on main. E1 dense is a non-reversal original, so it
// never reaches X8 (grouped_time). No cell expects a second-header refusal (C867-2).
//
// Correction 867.5: §4 (PR #948 body l.191) 'its lifecycle is ready' reads as
// 'its lifecycle is admitted by W1 (Ready or Finished)'; populated P stores
// reach that state through the shipped owner (867.5).
// E7 (rate overrides) is tests PR 2 (867.10), with V867T-4.
//
// #738: the same source is two programs. storage-036-readers has the plain list, P, the forged
// heads and H21. Its S22 and S23 are P with one and two more history rows, not stores of those
// versions, only copied for the forgeries, never opened. storage-036-readers-domain has the domain
// list and the other tags with their old names, S22 now on version 1, S23 on 2, S24 on 3, D and I
// on 1 and U on 3 (domain_stores.hpp).
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
#include "domain_stores.hpp"
#else
#include "../storage_035/v38_entry.hpp"
#include "reader_stores.hpp"
#endif

namespace {
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
constexpr int routed_stores[]{st::S22, st::S23, st::S24, st::D, st::U, st::I};

// The writer opens the store and names `reason`, without SQL, when it refuses an advance of it.
void expect_refused_open(const s3::DisposableFile &file, MigrationReason reason) {
    const auto copy = copy_of(file);
    SqliteWriter writer;
    require(writer.open(copy->path(), s3::setup_profile) == StorageError::none,
            "Open the refused store");
    storage_035_fixture::refuse(
        copy->path(), {StorageError::invalid_options, reason},
        [&](auto done) { return storage_035_fixture::Fixture::enqueue(writer, {}, done); });
    s3::shutdown_writer(writer);
}

#else
constexpr int routed_stores[]{st::P,    st::Fa22, st::Fa23, st::Fb22,
                              st::Fb23, st::Fc22, st::Fc23, st::H21};

// Each row of a stopped store as quote() spells it, by table, without the header and the history.
std::map<QString, SqlRows> business(const s3::DisposableFile &file) {
    std::map<QString, SqlRows> out;
    const auto read = [&file](const QString &sql) { return s3::read_stopped(file, sql, 2048); };
    for (const auto &table : read("SELECT name FROM sqlite_schema WHERE type='table' AND name NOT "
                                  "IN ('subathon_catalog','subathon_migration_history')")) {
        const auto name = table[0].toString();
        QStringList cells{"rowid"};
        for (const auto &column : read("SELECT name FROM pragma_table_info('" + name + "')"))
            cells << "quote(" + column[0].toString() + ')';
        out[name] = read("SELECT " + cells.join(',') + " FROM " + name + " ORDER BY rowid");
    }
    return out;
}

// The stores of one family from the stopped P: S22 and S23 by the frozen history rows alone.
Stores derive_artificial(Owned p) {
    Stores out;
    const auto history = scene_publications_v38::history38();
    for (const auto &[top, last] : {std::pair{st::S22, 22}, {st::S23, 23}}) {
        out[top] = copy_of(*p);
        detached(out[top]->path(), [&](QSqlQuery &q) {
            for (int i = 21; i < last; ++i) {
                require(q.prepare("INSERT INTO subathon_migration_history VALUES(?,?,?)"),
                        "Prepare one frozen history row");
                for (const auto &cell : history[i])
                    q.addBindValue(cell);
                require(q.exec() && q.numRowsAffected() == 1, "Append one frozen history row");
            }
        });
    }
    forge(out, std::move(p));
    return out;
}

// Each artificial store is P with the history of its version, and each forged store differs from it
// in exactly the named rows.
void expect_forged(const Stores &made) {
    const auto &p = *made.at(st::P);
    const auto rows_of_p = business(p);
    require(rows_of_p.size() > 50, "P has the tables of the application");
    const auto header = [](const s3::DisposableFile &file) {
        return s3::read_stopped(file, "SELECT * FROM subathon_catalog", 2);
    };
    const auto objects = [](const s3::DisposableFile &file) {
        return s3::read_stopped(file, "SELECT * FROM sqlite_schema ORDER BY type,name", 500);
    };
    const SqlRows own{{1, 1, "subathon.sqlite-store"}}, foreign{{1, 1, "foreign.store"}};
    // The rows that the real advances stored, spelled out here: history38(), which wrote them
    // above, shares its constants with expected_history(22) and history23().
    const SqlRows tail{
        {s3::integer(22), "clock-checkpoints-v1",
         QByteArray::fromHex("2c8b634d2ed28a81f949e8a31e7d9de991bf513f4f5000194b1eaafb725d27bf")},
        {s3::integer(23), "exact-valuation-plan-revisions-rebuild-and-snapshots-v1",
         QByteArray::fromHex("236e900671482ea7b73162b45c78b9bd576f46cdf20191414748bc7e4632de28")}};
    for (const int top : {st::S22, st::S23}) {
        const auto &intact = *made.at(top);
        const auto history = s3::expected_history(21) + tail.first(top == st::S22 ? 1 : 2);
        s3::expect_rows(s3::read_stopped(intact, s3::select_history, 24), history,
                        "Intact history");
        require(header(intact) == own && objects(intact) == objects(p) &&
                    business(intact) == rows_of_p,
                "The header, and every object and row of P");
        const int fa = top == st::S22 ? st::Fa22 : st::Fa23;
        auto rows = history; // The high tail stays above 21 rows.
        rows.remove(1, history.size() - 21);
        auto digest = history;
        digest[0][2] = QByteArray(32, '\0');
        for (const auto &[store, expected, name] :
             {std::tuple{fa, rows, own}, {fa + 2, digest, own}, {fa + 4, digest, foreign}}) {
            const auto &file = *made.at(store);
            s3::expect_rows(s3::read_stopped(file, s3::select_history, 24), expected,
                            QString("History of ") + store_names[store]);
            require(header(file) == name && objects(file) == objects(intact) &&
                        business(file) == rows_of_p,
                    QString("Header, schema and rows of ") + store_names[store]);
        }
    }
    require(header(*made.at(st::H21)) == foreign, "Header of H21");
    s3::expect_rows(s3::read_stopped(*made.at(st::H21), s3::select_history, 22),
                    s3::expected_history(21), "History of H21");
}
#endif
} // namespace

class Storage036ReaderRoutingTests final : public QObject, ReaderStores {
    Q_OBJECT

  private slots:
    void initTestCase() {
        try {
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
            derived = derive_domain;
#else
            derived = derive_artificial;
#endif
            build_a();
            build_g();
            build_e();
            build_financial(false);
            build_financial(true);
            for (const auto &made : stores)
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
                for (const auto [store, reason] :
                     {std::pair{st::D, MigrationReason::catalog_mismatch},
                      {st::U, MigrationReason::unsupported_version},
                      { st::I,
                        MigrationReason::schema_mismatch }})
                    expect_refused_open(*made.at(store), reason);
#else
                expect_forged(made);
#endif
        } catch (const std::exception &failure) {
            QFAIL(failure.what());
        }
    }

    void init() { qt_test_support::fail_on_sql_warnings(); }

#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    // Base G before routing (867.9): one unreleased application group that a
    // Stop fences and no decision holds or skips; edit B is released.
    void interruptedBaseIsUnheldAndStopped() {
        try {
            require(s3::read_stopped(
                        *stores[base_g].at(st::P),
                        "SELECT (SELECT group_concat(released) FROM subathon_milestone_groups),"
                        "(SELECT group_concat(origin_kind) FROM subathon_milestone_stop_fences),"
                        "(SELECT count(*) FROM subathon_milestone_acceptance_decisions WHERE "
                        "choice<>0)+(SELECT count(*) FROM subathon_milestone_refund_decisions "
                        "WHERE policy<>0),(SELECT group_concat(released) FROM "
                        "subathon_milestone_edit_occurrences)",
                        1) == SqlRows{{"0", "1", 0, "1"}},
                    "G has one unheld stopped application group and a released edit");
        } catch (const std::exception &failure) {
            QFAIL(failure.what());
        }
    }

    // AC1 (867.4): every shipped-runner store from blank to v21 has a qualifying
    // header and history, so X1 never sees an empty marker; blank v0 has neither.
    void supportedStoresHaveAnX1Marker() {
        using tp::Catalog;
        try {
            for (qint32 version = 0; version <= 21; ++version) {
                s3::DisposableFile file;
                file.create_blank();
                SqliteWriter writer;
                require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                        "Open a blank store");
                if (version > 0) {
                    auto manifest = milestone_slot_interruption_repository_manifest();
                    manifest.steps.resize(version);
                    manifest.supported_starting_versions.resize(version + 1);
                    s3::expect_current(
                        s3::migrate(writer, s3::request(MigrationMode::advance, manifest)), version,
                        version);
                }
                in_unit(writer, [version](const auto &s) {
                    if (version == 0) {
                        require(s.execute({"SELECT count(*) FROM sqlite_schema WHERE name IN "
                                           "('subathon_catalog','subathon_migration_history')",
                                           {}}) == SqlRows{{0}},
                                "A blank store has no catalog tables");
                        return;
                    }
                    require(s.execute({"SELECT (SELECT count(*) FROM subathon_catalog WHERE "
                                       "singleton=1 AND catalog_format=1 AND "
                                       "store_identity='subathon.sqlite-store'),"
                                       "(SELECT count(*) FROM subathon_migration_history)",
                                       {}}) ==
                                SqlRows{
                                    { 1,
                                      version }},
                            "One qualifying header row and the full history");
                    const auto expected = version < 19    ? Catalog::legacy
                                          : version == 19 ? Catalog::review
                                          : version == 20 ? Catalog::connector_intake
                                                          : Catalog::interruption;
                    require(tp::catalog(s) == expected, "X1 class at this head");
                });
                s3::shutdown_writer(writer);
            }
        } catch (const std::exception &failure) {
            QFAIL(failure.what());
        }
    }

#endif

    // E1-E8 and E1b: one row per normal entry and store.
    void routing_data() {
        QTest::addColumn<int>("entry");
        QTest::addColumn<int>("store");
        for (std::size_t i = 0; i < entries.size(); ++i)
            for (const int s : routed_stores)
                if (s != st::H21 || entries[i].name.startsWith("E1"))
                    QTest::newRow((entries[i].name + " / " + store_names[s]).constData())
                        << int(i) << s;
    }

    void routing() {
        QFETCH(int, entry);
        QFETCH(int, store);
        try {
            const auto &e = entries[std::size_t(entry)];
            const auto file = copy_of(*stores[e.base].at(store));
            const auto before = file->seal();
            SqliteWriter writer;
            require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
                    "The ordinary writer opens every store");
            std::exception_ptr failure;
            try {
                if (store <= st::routed)
                    e.value(writer);
                else if (store <= st::H21 || e.review)
                    e.refused(writer);
                else
                    require(writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                                StorageError::invalid_work,
                            "The writer refuses ordinary work before any family runs");
            } catch (...) {
                failure = std::current_exception();
            }
            s3::shutdown_writer(writer);
            if (failure)
                std::rethrow_exception(failure);
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
            if (store == st::S24)
                s3::expect_rows(s3::read_stopped(*file, s3::select_history, 4), domain::history(3),
                                "S24 holds the history of version 3");
#endif
            require((store <= st::routed && e.writes) ||
                        (file->seal() == before && !QFileInfo::exists(file->path() + "-journal")),
                    "The stopped file is unchanged");
        } catch (const std::exception &failure) {
            QFAIL(failure.what());
        }
    }
};

QTEST_GUILESS_MAIN(Storage036ReaderRoutingTests)
#include "reader_routing_tests.moc"
