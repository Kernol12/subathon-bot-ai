// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_schedule.hpp"

#include "backup_request.hpp"

#include <QDateTime>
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

// The three facts that end every readable output, with dates that exist.
std::optional<BackupStatus::Facts> read_facts(const QByteArray &out, const QByteArray &observed) {
    using enum BackupStatus::Failure::Reason;
    static const QRegularExpression lines(
        R"((?:\A|\n)backup\.last_complete=(?:none|(\d{8}T\d{6}Z))\n)"
        R"(backup\.last_failure=(?:none|(\d{8}T\d{6}Z) (failed|incomplete|pending))\n)"
        R"(backup\.next_due=(\d{8}T\d{6}Z)\n\z)");
    const auto match = lines.match(QString::fromLatin1(out));
    const auto text = [&](int at) { return match.captured(at).toLatin1(); };
    if (!match.hasMatch() || !std::ranges::all_of(std::array{1, 2, 4}, [&](int at) {
            return text(at).isEmpty() || is_utc(text(at));
        }))
        return std::nullopt;
    BackupStatus::Facts facts{observed, {}, {}, text(4)};
    if (match.hasCaptured(1))
        facts.last_complete = text(1);
    if (match.hasCaptured(2))
        facts.last_failure = {text(2), text(3) == "failed"       ? failed
                                       : text(3) == "incomplete" ? incomplete
                                                                 : pending};
    return facts;
}
} // namespace

BackupSchedule::BackupSchedule(detail::LiveScheduler &wake, const QString &program,
                               const QStringList &launch, const BackupSettings &settings)
    : wake_(wake), paths_("make-backup"), settings_(settings) {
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
            settle(End{"Backup could not be started.", BackupStatus::Result::start_failed});
    });
    connect(&process_, &QProcess::finished, this, [this](int, QProcess::ExitStatus status) {
        if (status == QProcess::NormalExit)
            return settle({});
        settle(ended_.value_or(End{"Backup crashed.", BackupStatus::Result::crashed}));
    });
    arm(first_wake_ms);
}
BackupSchedule::~BackupSchedule() {
    stopped_ = true; // The end of a present child follows in ~QProcess.
    wake_.cancel();
}

void BackupSchedule::arm(std::int64_t delay_ms) {
    if (stopped_)
        return;
    wake_.arm(delay_ms, [this] {
        arm(hour_ms);
        if (process_.state() != QProcess::NotRunning)
            return end({"Backup stopped after one hour.", BackupStatus::Result::timed_out});
        process_.setArguments(paths_ + QStringList{"--kind", "automatic", "--request",
                                                   QUuid::createUuid().toString(QUuid::Id128),
                                                   "--keep", QString::number(settings_.keep),
                                                   "--every",
                                                   QString::number(settings_.interval_hours)});
        status_.running = true; // First, because a failed start may settle at once.
        process_.start(QIODevice::ReadOnly);
    });
}

std::optional<ManualBackup> BackupSchedule::back_up(const QByteArray &id) {
    if (stopped_ || id == manual_id_)
        return manual_state(id);
    if (process_.state() != QProcess::NotRunning)
        return ManualBackup::busy;
    manual_id_ = id;
    manual_ = ManualBackup::running;
    arm(hour_ms); // First, like the state, because a failed start may settle at once.
    process_.setArguments(paths_ +
                          QStringList{"--kind", "manual", "--request", QString::fromLatin1(id)});
    process_.start(QIODevice::ReadOnly);
    return manual_;
}

std::optional<ManualBackup> BackupSchedule::manual_state(const QByteArray &id) const {
    if (stopped_)
        return {};
    return id == manual_id_ ? manual_ : ManualBackup::unknown;
}

// Kills the present child, if any. `settle` follows with its end. The first reason stays.
void BackupSchedule::end(End reason) {
    if (process_.state() == QProcess::NotRunning)
        return;
    if (!ended_)
        ended_ = reason;
    process_.kill();
}

// Once per child: its output goes to the log unless it only says that no backup is due. The status
// takes its result and, from accepted output only, its facts. A manual child gives only its state.
void BackupSchedule::settle(std::optional<End> problem) {
    using enum BackupStatus::Result;
    static const QRegularExpression lines(R"(\A(?:[ -~]{0,256}\n)*+\z)");
    keep(out_, process_.readAllStandardOutput());
    keep(err_, process_.readAllStandardError());
    const auto out = std::exchange(out_, {}), err = std::exchange(err_, {});
    const auto matches = [](const QRegularExpression &pattern, const QByteArray &text) {
        return pattern.match(QString::fromLatin1(text)).hasMatch();
    };
    const bool accepted =
        out.size() + err.size() <= output_limit && matches(lines, out) && matches(lines, err);
    const auto utc = QDateTime::currentDateTimeUtc().toString("yyyyMMdd'T'HHmmss'Z'").toLatin1();
    const auto facts = accepted ? read_facts(out, utc) : std::nullopt;
    const bool not_due = facts && out.count('\n') == 3;
    if (!accepted)
        qWarning("Backup output refused.");
    else if (!problem && out.count('\n') + err.count('\n') == out.size() + err.size())
        qWarning("Backup ended without a message (exit code %d).", process_.exitCode());
    else if (first_ || problem || process_.exitCode() != 0 || !err.isEmpty() || !not_due)
        for (const auto &line : (out + err).split('\n'))
            if (!line.isEmpty())
                qInfo("%s", line.constData());
    if (problem)
        qWarning("%s", problem->line);
    if (manual_ == ManualBackup::running) {
        manual_ = problem                    ? ManualBackup::failed
                  : process_.exitCode() == 0 ? ManualBackup::complete
                  : process_.exitCode() == 2 ? ManualBackup::incomplete
                                             : ManualBackup::failed;
        arm(first_wake_ms);
    } else {
        if (facts)
            status_.facts = facts;
        status_.running = false;
        status_.last_check = {utc, problem                             ? problem->result
                                   : process_.exitCode() == 0 && facts ? ok
                                   : process_.exitCode() == 2          ? incomplete
                                                                       : failed};
        first_ = false;
    }
    ended_.reset();
    // Queued, so that QProcess is done with this child first.
    if (drained_)
        QMetaObject::invokeMethod(this, std::exchange(drained_, {}), Qt::QueuedConnection);
}

void BackupSchedule::stop() {
    stopped_ = true;
    wake_.cancel();
    end({"Backup ended with the server.", BackupStatus::Result::failed});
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
