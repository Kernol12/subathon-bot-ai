// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "live_clock.hpp"
#include <QStringList>
#include <subathon/server/server_file_configuration.hpp>
#include <subathon/server/sqlite_migrations.hpp>

namespace subathon::server::program {

// Internal launch contract (#1464). The argument list excludes argv[0] and requires one
// value each for --configuration, --database, --installation and --runtime-directory.
enum class Status {
    unavailable,
    invalid_arguments,
    invalid_file,
    store_refused,
    installation_missing,
    configuration_changed,
    clock_unavailable,
    ready
};
struct Startup {
    Status status{Status::unavailable};
    std::optional<ServerFileRefusal> file_error;
    // Admission refusals have no transaction. Preserve the actual outcome on completion.
    MigrationReason reason{MigrationReason::none};
    TransactionOutcome transaction{TransactionOutcome::not_started};
    std::optional<MigrationReport> report;
    std::string operator_reason, message_id;
};

// One lifetime on the Qt owner thread. The caller owns the ports through the exit callback.
// Production uses SystemReferenceClockSampler, OsReferenceEntropy and QtLiveScheduler.
// An empty migration entry selects enqueue_fresh_store. A supplied entry must delegate to
// the same sealed operation on this writer (e.g. with a cooperative cancellation probe).
class Program final {
  public:
    using FreshStore =
        std::function<MigrationAdmission(SqliteWriter &, SqliteMigrationRunner::Completion)>;
    Program(ReferenceClockSampler &, ReferenceEntropy &, detail::LiveScheduler &, FreshStore = {});
    ~Program();
    Program(const Program &) = delete;
    Program &operator=(const Program &) = delete;

    // Once only. Read the file once before opening SQL. Ready requires the verified head,
    // acknowledged installation and clock entry (not_started is normal). No identity repair.
    // The configuration's two optionals determine provider setup availability independently.
    void start(QStringList arguments, std::function<void(Startup)> done);
    const ServerFileConfiguration *configuration() const;
    std::optional<detail::LiveUnavailable> unavailable() const;
    std::variant<detail::LiveCut, detail::LiveUnavailable>
    project(const ApplicationStateSnapshot &);

    // Trusted work only. Stop closes admission immediately and retires scheduled wakes.
    // The Qt loop can exit only from the continuation after accepted completions and SQL removal.
    [[nodiscard]] StorageError enqueue(SqliteWriter::Work, SqliteWriter::WorkCompletion);
    void stop(std::function<void()> drained);

  private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace subathon::server::program
