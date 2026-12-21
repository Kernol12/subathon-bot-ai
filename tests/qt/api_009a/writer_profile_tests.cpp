// SPDX-License-Identifier: GPL-3.0-or-later
#include "credit_fixture.hpp"
#include "intake_recovery_writer_access.hpp"
#include "program/writer_profile.hpp"

using namespace api009a4;
namespace {
using WriterAccess889 = sd::IntakeRecoveryWriterAccess;
// #889, owner FJ = A. QP is code-derived, not measured.
constexpr WriterProfile qp{{136, 4096, 65536, 33554432, 8192, 33554432}, "code-derived, not measured"};
constexpr StorageLimits ordinary{64, 64, 65536, 1048576, 1024, 1048576};

bool same(const StorageLimits &a, const StorageLimits &b) {
    return a.pending_batches == b.pending_batches &&
           a.statements_per_batch == b.statements_per_batch &&
           a.statement_utf8_bytes == b.statement_utf8_bytes &&
           a.bound_value_bytes == b.bound_value_bytes && a.result_rows == b.result_rows &&
           a.result_value_bytes == b.result_value_bytes;
}

// Observe the first real migration entry and the writer lent after verification.
struct ProductionEntry {
    int migrations{}, activations{};
    SqliteWriter *first{};
    bool initial{}, verified{}, host{}, chain{};

    Startup run(StartRig &r, std::optional<WriterProfile> profile) {
        api_009a::Rig::write(r.file, r.bytes);
        r.program = std::make_unique<Program>(
            r, r, r, [this](SqliteWriter &writer, SqliteMigrationRunner::Completion done) {
                ++migrations;
                first = &writer;
                auto actual = WriterAccess889::limits(writer);
                initial = actual && same(*actual, qp.writer);
                return sd::enqueue_fresh_store(writer, {}, std::move(done));
            });
        return awaitResult<Startup>([&](auto done) {
            start_production(
                *r.program,
                {"--configuration", r.file, "--database", r.db, "--installation", "I",
                 "--runtime-directory", r.dir.path()},
                profile,
                [&](const Program::Bound &bound, StorageLimits reservation, auto proceed) {
                    ++activations;
                    auto actual = WriterAccess889::limits(bound.writer);
                    verified = first == &bound.writer && actual && same(*actual, qp.writer) &&
                               bound.installation == "I" && &bound.program == r.program.get();
                    auto expected = qp.writer;
                    expected.pending_batches = 128;
                    host = same(reservation, expected);
                    chain = production_chain_limits(bound.writer).has_value();
                    proceed(true);
                },
                done);
        });
    }
    bool admitted() const {
        return migrations == 1 && activations == 1 && initial && verified && host && chain;
    }
};

using Dimension = qsizetype StorageLimits::*;
constexpr Dimension fields[]{&StorageLimits::pending_batches, &StorageLimits::statements_per_batch,
                             &StorageLimits::statement_utf8_bytes, &StorageLimits::bound_value_bytes,
                             &StorageLimits::result_rows, &StorageLimits::result_value_bytes};
constexpr const char *names[]{"queue", "statements", "width", "bind-bytes", "rows", "result-bytes"};

// The broadcaster lookup is the first operation of scope selection for this file.
// Use the real Start gate but no authorization, sockets or external transport.
bool refusedBeforeSelection(StorageLimits writer, std::optional<rs::ChainStoreLimits> chain) {
    StartRig r;
    r.bytes = providerFile(true, false);
    r.prepare();
    require(r.launch(writer).status == Status::ready && !r.program->providers().is_open(),
            "usable writer before Start");
    int selections = 0, calls = 0;
    Recovery offline;
    ProviderIO io{[&](auto) {
                      ++calls;
                      return std::unique_ptr<websocket_client::Port>{};
                  },
                  offline, [] { return twitch_eventsub_session::Now{0, 1000}; }, [](auto, auto) {}};
    IntakePolicy policy{"I", [&] {
                            ++selections;
                            return std::optional<std::string>{};
                        }, nullptr, chain, {}, {}};
    Intake intake(*r.program, io, policy);
    intake.enroll();
    auto drive = [&] { return awaitResult<IntakeResult>([&](auto done) { intake.drive(done); }); };
    const auto waiting = drive();
    require(waiting.state == IntakeState::waiting && !selections && !calls, "closed gate");
    require(r.call(Route::start, start_01) == disposition("started") &&
                r.program->providers().is_open(),
            "committed Start");
    auto before = r.image();
    auto result = drive();
    awaitResult<bool>([&](auto done) { intake.stop([done] { done(true); }); });
    return result.state == IntakeState::refused && result.reason == IntakeReason::limits &&
           !result.lanes && !result.review && !result.intake && !selections && !calls &&
           !r.count("subathon_intake_sources") && r.image() == before;
}
} // namespace

class WriterProfileTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void D1_defaults() {
        row([] {
            QVERIFY(same(StorageLimits{}, ordinary));
            api_009a::Rig r;
            SqliteWriter standalone;
            QVERIFY(!production_chain_limits(standalone));
            QCOMPARE(standalone.open(r.dir.filePath("ordinary")), StorageError::none);
            auto opened = WriterAccess889::limits(standalone);
            QVERIFY(opened && same(*opened, ordinary) && !production_chain_limits(standalone));
            std::optional<StorageLimits> nonHost;
            auto result = r.launch([&](SqliteWriter &w, SqliteMigrationRunner::Completion done) {
                nonHost = WriterAccess889::limits(w);
                return sd::enqueue_fresh_store(w, {}, std::move(done));
            });
            QCOMPARE(result.status, Status::ready);
            QVERIFY(nonHost && same(*nonHost, ordinary));
            r.stop();
            auto selected = production_writer_profile();
            QVERIFY(selected && same(selected->writer, qp.writer));
        });
    }

    void P1_freshAndRestart() {
        row([] {
            StartRig r;
            auto selected = production_writer_profile();
            QVERIFY(selected && selected->provenance == qp.provenance &&
                    same(selected->writer, qp.writer));
            SqlRows identity;
            for (auto applied : {api_009a::head, 0}) {
                ProductionEntry entry;
                auto result = entry.run(r, selected);
                QCOMPARE(result.status, Status::ready);
                QVERIFY(entry.admitted() && result.report && result.report->applied == applied &&
                        result.transaction == Tx::committed &&
                        r.program->unavailable() == Off::not_started);
                r.stop();
                auto ids = r.inspect("SELECT * FROM subathon_account_installation");
                if (applied)
                    identity = ids;
                QVERIFY(ids.size() == 1 && ids == identity);
            }
        });
    }

    void P1_ownerStart() {
        row([] {
            StartRig r;
            r.prepare();
            ProductionEntry entry;
            auto result = entry.run(r, production_writer_profile());
            QCOMPARE(result.status, Status::ready);
            QVERIFY(entry.admitted() && !r.program->providers().is_open());
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QVERIFY(r.program->providers().is_open());
            QCOMPARE(r.call(Route::manual_pause, api009a3::pause(true)), disposition("applied"));
            QCOMPARE(r.call(Route::manual_pause, api009a3::pause(false, "03")), disposition("applied"));
            r.stop();
            const auto file = r.settings();
            QVERIFY(r.retained(file.configuration_ref, file.rules_document) &&
                    r.retained(file.file_ref, file.file_document));
        });
    }

    void P2_preflight_data() {
        QTest::addColumn<int>("dimension");
        QTest::newRow("equal") << -2;
        QTest::newRow("missing") << -1;
        for (int i = 0; i < 6; ++i)
            QTest::newRow(names[i]) << i;
    }
    void P2_preflight() {
        QFETCH(int, dimension);
        row([&] {
            StartRig r;
            r.prepare();
            if (dimension != -2) {
                std::optional<WriterProfile> candidate;
                if (dimension >= 0) {
                    candidate = qp;
                    --(candidate->writer.*fields[dimension]);
                }
                const auto before = r.image();
                ProductionEntry denied;
                const auto refusal = denied.run(r, candidate);
                QCOMPARE(refusal.status, Status::unavailable);
                QVERIFY(!denied.migrations && !denied.activations && !r.reads && !r.wake &&
                        !r.program->configuration() && !refusal.report && !refusal.file_error &&
                        refusal.operator_reason.empty() && refusal.message_id.empty() &&
                        refusal.transaction == Tx::not_started && r.image() == before);
            }
            // Same prepared store at equality. A blanket refusal cannot satisfy any row.
            ProductionEntry control;
            auto result = control.run(r, qp);
            QCOMPARE(result.status, Status::ready);
            QVERIFY(control.admitted());
            r.stop();
        });
    }

    void I1_limits_data() {
        QTest::addColumn<int>("dimension");
        QTest::newRow("absent-and-invalid-chain") << 0;
        for (int i = 1; i < 6; ++i)
            QTest::newRow(names[i]) << i;
    }
    void I1_limits() {
        QFETCH(int, dimension);
        row([&] {
            auto writer = qp.writer;
            rs::ChainStoreLimits chain;
            if (!dimension) {
                QVERIFY(refusedBeforeSelection(writer, std::nullopt));
                chain.profile.active_roots = 0; // core rule_chain.cpp:54, invalid profile
            } else {
                --(writer.*fields[dimension]);
            }
            QVERIFY(refusedBeforeSelection(writer, chain));
        });
    }
};
QTEST_GUILESS_MAIN(WriterProfileTests)
#include "writer_profile_tests.moc"
