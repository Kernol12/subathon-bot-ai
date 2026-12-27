// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_schedule.hpp"

#include "backup_request.hpp"

#include <QRegularExpression>
#include <QUuid>
#include <algorithm>
#include <array>
#include <utility>

namespace subathon::server::program {
namespace {
constexpr std::int64_t first_wake_ms = 300'000, hour_ms = 3'600'000;
constexpr qsizetype output_limit = 4096; // Both channels together.

// Keeps at most one byte more than the limit, which is enough to refuse the output.
void keep(QByteArray &kept, const QByteArray &more) {
    kept += more.left(output_limit + 1 - kept.size());
}

// Only the three facts of a backup that is not due, with dates that exist.
bool not_due(const QByteArray &out) {
    static const QRegularExpression facts(
        R"(\Abackup\.last_complete=(?:none|(\d{8}T\d{6}Z))\n)"
        R"(backup\.last_failure=(?:none|(\d{8}T\d{6}Z) (?:failed|incomplete|pending))\n)"
        R"(backup\.next_due=(\d{8}T\d{6}Z)\n\z)");
    const auto match = facts.match(QString::fromLatin1(out));
    return match.hasMatch() && std::ranges::all_of(std::array{1, 2, 3}, [&](int at) {
               const auto utc = match.captured(at).toLatin1();
               return utc.isEmpty() || is_utc(utc);
           });
}
} // namespace

BackupSchedule::BackupSchedule(detail::LiveScheduler &wake, const QString &program,
                               const QStringList &launch)
    : wake_(wake), paths_("make-backup") {
    for (const auto *name : {"--configuration", "--database", "--credential-key"})
        if (const auto at = launch.indexOf(QLatin1StringView(name)); at >= 0)
            paths_ << launch[at] << launch.value(at + 1);
    QProcessEnvironment environment;
    environment.insert("LC_ALL", "C.UTF-8");
    for (const auto *name : {"LD_LIBRARY_PATH", "QT_PLUGIN_PATH"})
        if (qEnvironmentVariableIsSet(name))
            environment.insert(name, qEnvironmentVariable(name));
    process_.setProgram(program);
    process_.setProcessEnvironment(environment);
    process_.setStandardInputFile(QProcess::nullDevice());
    QProcess::UnixProcessParameters inherited;
    inherited.flags = QProcess::UnixProcessFlag::CloseFileDescriptors;
    inherited.lowestFileDescriptorToClose = 3;
    process_.setUnixProcessParameters(inherited);
    connect(&process_, &QProcess::readyReadStandardOutput, this,
            [this] { keep(out_, process_.readAllStandardOutput()); });
    connect(&process_, &QProcess::readyReadStandardError, this,
            [this] { keep(err_, process_.readAllStandardError()); });
    connect(&process_, &QProcess::started, this, [this] {
        if (ended_) // Killed while it started.
            process_.kill();
    });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) // The only end without `finished`.
            settle("Backup could not be started.");
    });
    connect(&process_, &QProcess::finished, this, [this](int, QProcess::ExitStatus status) {
        settle(status == QProcess::NormalExit ? nullptr : ended_ ? ended_ : "Backup crashed.");
    });
    arm(first_wake_ms);
}
BackupSchedule::~BackupSchedule() { wake_.cancel(); }

void BackupSchedule::arm(std::int64_t delay_ms) {
    wake_.arm(delay_ms, [this] {
        arm(hour_ms);
        if (process_.state() != QProcess::NotRunning)
            return end("Backup stopped after one hour.");
        process_.setArguments(paths_ + QStringList{"--kind", "automatic", "--request",
                                                   QUuid::createUuid().toString(QUuid::Id128),
                                                   "--keep", "14", "--every", "24"});
        process_.start(QIODevice::ReadOnly);
    });
}

// Kills the present child, if any. `settle` follows with its end. The first reason stays.
void BackupSchedule::end(const char *reason) {
    if (process_.state() == QProcess::NotRunning)
        return;
    if (!ended_)
        ended_ = reason;
    process_.kill();
}

// Once per child: its output goes to the log unless it only says that no backup is due.
void BackupSchedule::settle(const char *problem) {
    static const QRegularExpression lines(R"(\A(?:[ -~]{0,256}\n)*+\z)");
    keep(out_, process_.readAllStandardOutput());
    keep(err_, process_.readAllStandardError());
    const auto out = std::exchange(out_, {}), err = std::exchange(err_, {});
    const auto matches = [](const QRegularExpression &pattern, const QByteArray &text) {
        return pattern.match(QString::fromLatin1(text)).hasMatch();
    };
    if (out.size() + err.size() > output_limit || !matches(lines, out) || !matches(lines, err))
        qWarning("Backup output refused.");
    else if (!problem && out.count('\n') + err.count('\n') == out.size() + err.size())
        qWarning("Backup ended without a message (exit code %d).", process_.exitCode());
    else if (first_ || problem || process_.exitCode() != 0 || !err.isEmpty() || !not_due(out))
        for (const auto &line : (out + err).split('\n'))
            if (!line.isEmpty())
                qInfo("%s", line.constData());
    if (problem)
        qWarning("%s", problem);
    first_ = false;
    ended_ = nullptr;
    // Queued, so that QProcess is done with this child first.
    if (drained_)
        QMetaObject::invokeMethod(this, std::exchange(drained_, {}), Qt::QueuedConnection);
}

void BackupSchedule::stop() {
    wake_.cancel();
    end("Backup ended with the server.");
}

BackupSchedule::Drain BackupSchedule::drain(const std::unique_ptr<BackupSchedule> &schedule,
                                            Drain next) {
    return [&schedule, next = std::move(next)](std::function<void()> drained) {
        if (!schedule)
            return next(std::move(drained));
        schedule->stop();
        if (std::exchange(schedule->draining_, true))
            return; // The first request goes on, once.
        auto proceed = [next, drained = std::move(drained)] { next(drained); };
        if (schedule->process_.state() == QProcess::NotRunning)
            return proceed();
        schedule->drained_ = std::move(proceed);
    };
}
} // namespace subathon::server::program
