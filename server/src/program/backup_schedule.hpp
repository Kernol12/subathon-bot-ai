// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "live_clock.hpp"
#include "setup_sections.hpp"
#include <QProcess>
#include <optional>

namespace subathon::server::program {
// What the hourly checks of this server run brought (#1874, http-api-backups-v1.md §2). Every time
// is a QByteArray YYYYMMDDThhmmssZ.
struct BackupStatus {
    struct Failure {
        enum class Reason { failed, incomplete, pending };
        QByteArray utc;
        Reason reason;
        bool operator==(const Failure &) const = default;
    };
    // The three lines of the newest check that gave them, and the end of that check.
    struct Facts {
        QByteArray observed_at;
        std::optional<QByteArray> last_complete;
        std::optional<Failure> last_failure;
        QByteArray next_due;
        bool operator==(const Facts &) const = default;
    };
    enum class Result { ok, incomplete, failed, start_failed, crashed, timed_out };
    struct Check {
        QByteArray utc;
        Result result;
        bool operator==(const Check &) const = default;
    };
    std::optional<Facts> facts;
    bool running = false;
    std::optional<Check> last_check;
    bool operator==(const BackupStatus &) const = default;
};

// The state of a manual backup (#1960, http-api-backups-v1.md §5). `busy`: another child runs.
enum class ManualBackup { running, complete, incomplete, failed, unknown, busy };

// The daily automatic backup (#1873, OPS-01). The server starts itself as `make-backup --every N`,
// five minutes after it is ready and then every hour. The command decides whether a backup is due
// (backup_make.hpp). Never two at a time: the next wake ends a child that still runs. All of it
// happens on the Qt thread, without a wait, a file or SQL. The log gets the first result, every
// backup and every failure. The owner's manual backup (#1960) uses the same child and the same
// wake: one hour for the backup, and five minutes after its end the next check.
class BackupSchedule final : public QObject {
  public:
    using Drain = std::function<void(std::function<void()>)>;
    // Arms the first wake. `launch` holds the option pairs of the running server. Each new child
    // gets the lent `settings` of that moment and keeps them (#1959).
    BackupSchedule(detail::LiveScheduler &wake, const QString &program, const QStringList &launch,
                   const BackupSettings &settings = default_backup_settings);
    ~BackupSchedule() override;
    // The first sign of a stop: no further child, and the present one is killed. It may repeat.
    void stop();
    // `next`, but only after the end of the child. Without a schedule or a child at once.
    static Drain drain(const std::unique_ptr<BackupSchedule> &schedule, Drain next);
    // Kept in memory only, so a restart begins without facts. Only the automatic checks count.
    [[nodiscard]] const BackupStatus &status() const { return status_; }
    // Starts the manual backup `id`, unless it is the last one, and gives its state. Nothing after
    // `stop`. Only this ID reaches the child: the command makes no second copy for it.
    std::optional<ManualBackup> back_up(const QByteArray &id);
    // The state of the last manual backup, `unknown` for any other ID. Nothing after `stop`.
    [[nodiscard]] std::optional<ManualBackup> manual_state(const QByteArray &id) const;

  private:
    // An end that the exit code does not tell: its line for the log and its result.
    struct End {
        const char *line;
        BackupStatus::Result result;
    };
    void arm(std::int64_t delay_ms);
    void end(End reason);
    void settle(std::optional<End> problem);

    detail::LiveScheduler &wake_;
    QStringList paths_;
    const BackupSettings &settings_;
    BackupStatus status_;
    QByteArray manual_id_; // The last one.
    ManualBackup manual_ = ManualBackup::unknown;
    QByteArray out_, err_;
    std::optional<End> ended_; // For a child that this class killed.
    bool first_ = true, stopped_ = false, draining_ = false;
    std::function<void()> drained_; // Waits for the end of the child.
    QProcess process_{this};        // The last member, because its end still uses the others.
};
} // namespace subathon::server::program
