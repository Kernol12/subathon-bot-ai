// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "live_clock.hpp"
#include <QProcess>

namespace subathon::server::program {
// The daily automatic backup (#1873, OPS-01). The server starts itself as `make-backup --every 24`,
// five minutes after it is ready and then every hour. The command decides whether a backup is due
// (backup_make.hpp). Never two at a time: the next wake ends a child that still runs. All of it
// happens on the Qt thread, without a wait, a file or SQL. The log gets the first result, every
// backup and every failure.
class BackupSchedule final : public QObject {
  public:
    using Drain = std::function<void(std::function<void()>)>;
    // Arms the first wake. `launch` holds the option pairs of the running server.
    BackupSchedule(detail::LiveScheduler &wake, const QString &program, const QStringList &launch);
    ~BackupSchedule() override;
    // The first sign of a stop: no further child, and the present one is killed. It may repeat.
    void stop();
    // `next`, but only after the end of the child. Without a schedule or a child at once.
    static Drain drain(const std::unique_ptr<BackupSchedule> &schedule, Drain next);

  private:
    void arm(std::int64_t delay_ms);
    void end(const char *reason);
    void settle(const char *problem);

    detail::LiveScheduler &wake_;
    QStringList paths_;
    QByteArray out_, err_;
    const char *ended_ = nullptr; // The line for a child that this class killed.
    bool first_ = true, stopping_ = false, draining_ = false;
    std::function<void()> drained_; // Waits for the end of the child.
    QProcess process_{this};        // The last member, because its end still uses the others.
};
} // namespace subathon::server::program
