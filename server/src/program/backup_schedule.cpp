// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_schedule.hpp"

namespace subathon::server::program {
BackupSchedule::BackupSchedule(detail::LiveScheduler &wake, const QString &, const QStringList &)
    : wake_(wake) {}
BackupSchedule::~BackupSchedule() = default;
void BackupSchedule::stop() {}
BackupSchedule::Drain BackupSchedule::drain(const std::unique_ptr<BackupSchedule> &, Drain next) {
    return next;
}
} // namespace subathon::server::program
