// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "live_clock.hpp"
#include "setup_sections.hpp"
#include "store_lock.hpp"
#include <QStringList>
#include <subathon/server/server_file_configuration.hpp>
#include <subathon/server/sqlite_migrations.hpp>

namespace subathon::server::program {
class ProviderGate;
class TimerPorts;

// Internal launch contract (#1464). The argument list excludes argv[0] and requires one
// value each for --configuration, --database, --installation and --runtime-directory.
// A new start option (#1469), optional: --credential-key FILE, like --database.
// The deployment task #509 sets the path.
enum class Status {
    unavailable,
    invalid_arguments,
    invalid_file,
    store_refused,
    installation_missing,
    configuration_changed,
    clock_unavailable,
    stopped,    // Program stop during clock entry or before a successful activation reply.
    restricted, // #1877: a restored copy waits, and its restricted activation has succeeded.
    ready
};
struct Startup {
    Status status{Status::unavailable};
    std::optional<ServerFileRefusal> file_error;
    // With file_error: server_file_fault, safe to show. The application head check can also return
    // invalid_file after initialization. Its file_fault is a fixed message (#1781).
    std::string file_fault;
    // Admission refusals have no transaction. A refusal by the version check reports the rollback
    // of its own read. Preserve the actual outcome on completion.
    MigrationReason reason{MigrationReason::none};
    TransactionOutcome transaction{TransactionOutcome::not_started};
    std::optional<MigrationReport> report;
    std::string operator_reason, message_id;
};

// storage-008-upgrade-v1: a store that this program proves to be of another version. The start and
// make-backup ask before anything else opens the store. Without a result, also if nothing could be
// read, they go on with all their own checks.
struct OtherVersion {
    const char *line; // It names no path.
    MigrationReason reason;
};
[[nodiscard]] std::optional<OtherVersion> other_version(const QString &database);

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
    // acknowledged installation and clock entry (not_started is normal). review_pending is
    // served with the timer family unavailable (#1468, 1468.2 Q4). No identity repair.
    // The configuration's two optionals determine provider setup availability independently.
    void start(QStringList arguments, std::function<void(Startup)> done);

    // #1467 (EO A, 1306.4; Q4 = B, 1467.3): the production ready order. As start(), with the
    // writer opened with `writer_limits`. After the acknowledged installation bind and before
    // clock entry it calls `activate` once on the owner thread; no other work of this program
    // is enqueued until proceed runs. proceed(true): clock entry, then ready as start();
    // a stop before proceed(true) or during entry completes with `stopped`.
    // proceed(false) always gives `unavailable` without entry. Ready means verified head,
    // acknowledged installation, activated Host, clock entry. `writer` and `drain` (stop) are
    // lent at activation to api_host::ProductionStore and its exchange-rate runner through the
    // ordered drain; no getter exists. `configuration` is the validated server file, with each
    // saved section in place of its value (#1682, #1774; the owner grant reads it). #1468:
    // `program` (the timer family's ports run on it) and `database`, the store path a read-only
    // SqliteReader opens for the access step's session resolve (1468.2 Q2).
    struct Bound {
        std::string installation;
        QString runtime_directory;
        const ServerFileConfiguration &configuration;
        SqliteWriter &writer;
        std::function<void(std::function<void()> drained)> drain;
        Program &program;
        QString database;
    };
    using Activate = std::function<void(const Bound &, std::function<void(bool)> proceed)>;
    // #1877: what a restored copy that waits lends to `restricted`, after the same checks and one
    // sound read of its saved clock. The answer is then `restricted`: no clock, no wake, and the
    // provider gate stays closed. This program never becomes an ordinary one. Without `restricted`
    // such a copy refuses. A proved decision takes the ordinary path.
    struct Waiting {
        std::string installation;
        QByteArray restore_ref;
        const ServerFileConfiguration &configuration;
        SqliteWriter &writer;
        std::function<void(std::function<void()> drained)> drain;
        QString runtime_directory, database;
        // The same loans in the form of an ordinary activation of `program`.
        Bound bound(Program &program) const {
            return {installation, runtime_directory, configuration, writer,
                    drain,        program,           database};
        }
    };
    using Restricted = std::function<void(const Waiting &, std::function<void(bool)> proceed)>;
    void start(QStringList arguments, StorageLimits writer_limits, Activate activate,
               std::function<void(Startup)> done, Restricted restricted = {});
    // The settings in force now, on Qt. Ask at the moment of use and keep no reference beyond that
    // turn of the loop (#1716).
    const ServerFileConfiguration *configuration() const;
    // #1944, sqlite-setup-sections-v1.md §5: the rules in force since the newest save of a running
    // event. Null without one: then those of configuration(), which no such save changes. Ask as
    // there.
    const LiveRules *live_rules() const { return live_.get(); }
    // The settings whose rules are in force: those of the newest live save, otherwise
    // configuration(). Ask as there.
    const ServerFileConfiguration *rules() const { return live_ ? &live_->file : configuration(); }
    // The revision of rules(). nullopt: the store holds anything else. Read only.
    [[nodiscard]] std::optional<std::int64_t> rules_revision(const SqliteWorkSession &) const;
    // Every check of the state before one change during the event, for a trial and for a save
    // (http-api-setup-rules-v1.md §6.5). `staged`: the change may start from rules(), and `base`
    // gets their revision and the time of this sample. A trial expects no revision. Read only.
    struct RulesBase {
        std::int64_t revision{0}, utc_ms{0};
    };
    [[nodiscard]] RulesSave check_live_base(const SqliteWorkSession &, const std::string &reference,
                                            std::optional<std::int64_t> expected, RulesBase &base);
    // One save on the caller's unit, by an owner that the caller has checked. Its time is that of
    // the projected timer, so `change.utc_ms` is not read. `check` runs once, after every check of
    // the state and before any write. Only with `staged` it sets `next`; any other result wrote
    // nothing. Damaged stored data and a conflict behind the first write end the unit and throw.
    [[nodiscard]] RulesSave stage_live_rules(const SqliteWorkSession &, const RulesChange &change,
                                             const RulesCheck &check,
                                             std::unique_ptr<const LiveRules> &next);
    // The first step of its completion, as publish().
    void publish_live_rules(const SqliteWorkResult &work,
                            std::unique_ptr<const LiveRules> next) noexcept;
    // #1678, #1761, #1834: the first step of the completion of a unit that ran save_timer,
    // save_rules or save_milestones. Only its known commit puts `next` in force; an empty `next`
    // changes nothing.
    void publish(const SqliteWorkResult &work,
                 std::unique_ptr<const ServerFileConfiguration> next) noexcept;
    // #1959: the same for the settings of the automatic backups, from ready on. The reference stays
    // valid and shows every later save, so BackupSchedule keeps it.
    const BackupSettings &backup_settings() const { return backups_; }
    void publish_backups(const SqliteWorkResult &work,
                         const std::optional<BackupSettings> &next) noexcept;
    std::optional<detail::LiveUnavailable> unavailable() const;
    // Setup status only, on Qt. A fresh sample without a live clock journal entry.
    std::optional<std::int64_t> sample_utc_ms() const;
    std::variant<detail::LiveCut, detail::LiveUnavailable>
    project(const ApplicationStateSnapshot &);

    // Trusted work only. Stop closes admission immediately and retires scheduled wakes.
    // The Qt loop can exit only from the continuation after accepted completions and SQL removal.
    [[nodiscard]] StorageError enqueue(SqliteWriter::Work, SqliteWriter::WorkCompletion);
    void stop(std::function<void()> drained);

    // #1468 (EQ A): the provider connection gate of this program (timer_ports.hpp).
    ProviderGate &providers();

  private:
    friend class TimerPorts; // #1468: the timer family's ports run on this program
    friend class Intake;     // #1469: borrows this program's writer and live clock on Qt
    void open_store(bool verifying);
    void migrated(MigrationResult result, bool verifying);
    void bind(bool fresh);
    void enter(bool bound);
    void await_entry();
    void finish(Status status);
    // The clock's configuration port (D9): the file's LiveConfig for R once R and R2 are
    // retained (at startup, or after the program's Start committed them, #1468).
    std::optional<detail::LiveConfig> live_config(const std::string &ref) const;

    ReferenceClockSampler &sampler_;
    ReferenceEntropy &entropy_;
    detail::LiveScheduler &scheduler_;
    FreshStore fresh_store_;
    StoreLock store_lock_; // #1872: from before the first open until the writer has closed.
    SqliteWriter writer_;
    QString database_;
    std::string installation_;
    QString runtime_;
    StorageLimits limits_{}; // the production entry's writer limits; start() opens with {}
    Activate activate_;      // the production entry's activation, called once from bind()
    Restricted restricted_;  // #1877, instead of activate_ for a restored copy that waits
    std::optional<ServerFileConfiguration> file_; // from bind() on: the one of the start (#1682)
    // In force instead of file_ after a save of this run (#1678). file_ stays, because the
    // activation lent it (Bound).
    std::unique_ptr<const ServerFileConfiguration> saved_;
    std::unique_ptr<const LiveRules> live_; // #1944
    BackupSettings backups_;                // #1959
    std::unique_ptr<detail::LiveClock> clock_;
    std::function<void(Startup)> completion_;
    Startup startup_;
    bool started_{false};
    bool stopping_{false};
    bool bound_{false};                  // R and R2 retained (live_config)
    std::unique_ptr<ProviderGate> gate_; // #1468
};
} // namespace subathon::server::program
