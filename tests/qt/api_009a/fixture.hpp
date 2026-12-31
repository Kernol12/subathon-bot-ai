// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../config_1305/fixture.hpp"
#include "../support/sqlite_account_sessions_fixture.hpp"
#include "clock_start_checkpoint.hpp"
#include "program/program.hpp"
#include "sqlite_successor_catalog.hpp"
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace api_009a {
using namespace config_1305;
using namespace subathon::server::program;
namespace sd = subathon::server::detail;
namespace sql = account_sessions_fixture;
using Tx = TransactionOutcome;
using Why = MigrationReason;
using Off = sd::LiveUnavailable;
#ifdef SUBATHON_SUCCESSOR_OLD_LIST
constexpr int head = 38; // The temporary old list (#738).
#elif defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
constexpr int head = 3; // Release 1 and the two steps of storage_035/format2/domain.hpp (#738).
#else
constexpr int head = 1; // Release 1 of catalog format 2 (#738).
#endif

struct Rig final : ReferenceClockSampler, ReferenceEntropy, sd::LiveScheduler {
    QTemporaryDir dir;
    QString db = dir.filePath("store"), file = dir.filePath("server.json");
    QByteArray bytes = edit(f(), R"("revision": 1)", R"("revision": 2)");
    bool qualified = true;
    int reads = 0;
    qint64 delay = -1;
    std::function<void()> wake;
    std::unique_ptr<Program> program;
    Rig() {
        require(dir.isValid(), "Disposable directory");
        write(file, bytes);
    }
    static void write(const QString &path, const QByteArray &data) {
        QFile out(path);
        require(out.open(QIODevice::WriteOnly) && out.write(data) == data.size(), "Fixture file");
    }
    ReferenceClockSampleResult sample() override {
        if (!qualified)
            return ReferenceUnavailable{};
        return ReferenceClockSample{0, 60000};
    }
    ReferenceEntropyRead read32() override {
        ReferenceEntropyRead r{{}, 32, ReferenceEntropyError::none};
        r.bytes.fill(static_cast<std::uint8_t>(++reads));
        return r;
    }
    void arm(std::int64_t ms, std::function<void()> fn) override {
        delay = ms;
        wake = std::move(fn);
    }
    void cancel() override { wake = {}; }

    Startup launch(Program::FreshStore entry = {}) {
        program = std::make_unique<Program>(*this, *this, *this, std::move(entry));
        auto result = std::make_shared<std::optional<Startup>>();
        program->start({"--configuration", file, "--database", db, "--installation", "I",
                        "--runtime-directory", dir.path()},
                       [result](Startup s) { *result = std::move(s); });
        require(QTest::qWaitFor([result] { return result->has_value(); }, 10000),
                "Startup completion");
        return std::move(**result);
    }
    void stop() {
        auto closed = std::make_shared<bool>();
        program->stop([closed] { *closed = true; });
        require(QTest::qWaitFor([closed] { return *closed; }, 10000), "Ordered shutdown");
    }

    void migrate() {
        SqliteWriter w;
        require(w.open(db) == StorageError::none, "Open blank store");
        auto result = std::make_shared<std::optional<MigrationResult>>();
        auto admission =
            sd::enqueue_fresh_store(w, {}, [result](auto r) { *result = std::move(r); });
        require(admission.error == StorageError::none &&
                    QTest::qWaitFor([result] { return result->has_value(); }, 10000) &&
                    (**result).work.transaction == Tx::committed && (**result).report &&
                    (**result).report->applied == head,
                "Fresh store committed");
    }

    // Independent W1 seed on the sealed store. Omitting R2 leaves R and the clock cut intact.
    // `ready` replaces the settings of `bytes`, for a file that the reader refuses (#1750).
    ApplicationStateSnapshot
    started(bool retain_file = true,
            const std::optional<ServerFileConfiguration> &ready = std::nullopt) {
        migrate();
        SqliteWriter w;
        require(w.open(db) == StorageError::none, "Reopen for W1");
        const auto settings = ready ? *ready : resolved(decode_server_file(bytes));
        sql::run(w, [&](SqliteWorkContext context) -> QVariant {
            auto s = context.begin();
            (void)s.execute(
                {"INSERT INTO subathon_account_installation VALUES(1,X'49',X'69',X'6a')", {}});
            const auto &r = settings.configuration_ref;
            core::TimerState timer{core::TimerLifecycle::Active, core::CountdownPhase::Main,
                                   3600000, 120000, false};
            sd::TimerStartStage stage{
                {"I", "main", "L", {"S", "J"}, r, timer, 0},
                {"prior", "old", 0},
                {{RetainedKind::configuration, r}, settings.rules_document, {}},
                "policy",
                {}};
            auto result = sd::stage_timer_start(s, stage);
            require(std::get<sd::TimerStartStageResult>(result) ==
                        sd::TimerStartStageResult::staged,
                    "W1 staged");
            if (retain_file)
                require(!retain_server_file(s, settings), "R and R2 retained");
            s.commit();
            return 1;
        });
        auto cut = std::make_shared<sd::LiveReadOutcome>();
        require(sd::LiveClockStore::read(w, [cut](auto r) { *cut = std::move(r); }) ==
                        StorageError::none &&
                    QTest::qWaitFor([cut] { return cut->cut.has_value(); }, 10000),
                "Committed W1 cut");
        return cut->cut->head;
    }
    SqlRows inspect(const QString &statement) {
        SqliteReader reader;
        require(reader.open(db) == StorageError::none, "Read stopped store");
        auto result = reader.read({statement, {}});
        require(result.error == StorageError::none, "Inspection");
        return result.rows;
    }
};
} // namespace api_009a
