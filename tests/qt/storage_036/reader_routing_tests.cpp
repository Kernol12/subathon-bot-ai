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
#include "reader_stores.hpp"

class Storage036ReaderRoutingTests final : public QObject, ReaderStores {
    Q_OBJECT

  private slots:
    void initTestCase() {
        try {
            build_a();
            build_g();
            build_e();
            build_financial(false);
            build_financial(true);
        } catch (const std::exception &failure) {
            QFAIL(failure.what());
        }
    }

    void init() { qt_test_support::fail_on_sql_warnings(); }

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
                                       {}}) == SqlRows{{1, version}},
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

    // E1-E8 and E1b: one row per normal entry and store.
    void routing_data() {
        QTest::addColumn<int>("entry");
        QTest::addColumn<int>("store");
        for (std::size_t i = 0; i < entries.size(); ++i)
            for (int s = 0; s < st::count; ++s)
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
#ifdef SUBATHON_RATES_015_V24
            if (store == st::S24)
                s3::expect_rows(s3::read_stopped(*file, s3::select_history, 25),
                                rates_015::history24(), "S24 holds the v24 history row");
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
