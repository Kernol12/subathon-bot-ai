// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_key.hpp"
#include "backup_make.hpp"
#include "backup_public_key.hpp"
#include "backup_read.hpp"
#include "program.hpp"
#include "restore_operation.hpp"
#ifdef SUBATHON_SERVER_HOST
#include "backup_schedule.hpp"
#include "container_service.hpp"
#include "deployment.hpp"
#include "identity_console.hpp"
#include "overlay_console.hpp"
#include "rate_runner.hpp"
#include "writer_profile.hpp"
#include <QDir>
#include <QFile>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <linux/close_range.h>
#include <subathon/server/api_host_signal.hpp>
#include <unistd.h>
#endif

#ifdef SUBATHON_SERVER_PROVIDERS
#include "intake.hpp"
#include "public_reply.hpp"
#include <QDateTime>
#include <QElapsedTimer>
#include <algorithm>
#include <subathon/server/twitch_http_adapter.hpp>
#include <unistd.h>
#endif
#include <QCoreApplication>
#include <QTimer>
#include <cstdlib>
#include <string_view>

using namespace subathon::server;

#ifdef SUBATHON_SERVER_PROVIDERS
namespace {
program::ProviderIO provider_io(twitch::HttpPort &http) {
    QElapsedTimer elapsed;
    elapsed.start();
    return {websocket_client::make_qt_port, http,
            [elapsed] {
                return twitch_eventsub_session::Now{elapsed.elapsed(),
                                                    QDateTime::currentMSecsSinceEpoch()};
            },
            [elapsed](std::optional<std::int64_t> at, std::function<void()> wake) {
                // One session on each of the writer and authorization event loops.
                thread_local QTimer timer;
                timer.stop();
                timer.disconnect();
                if (!at)
                    return;
                timer.setSingleShot(true);
                timer.setTimerType(Qt::PreciseTimer);
                QObject::connect(&timer, &QTimer::timeout, &timer, std::move(wake));
                timer.start(std::chrono::milliseconds(
                    std::clamp<qint64>(*at - elapsed.elapsed(), 0, INT_MAX)));
            }};
}
} // namespace
#endif

#ifdef SUBATHON_SERVER_HOST
namespace {
// #1877: after Continue this image replaces itself once, in the same process, with the same
// arguments and environment. The writer of a lost commit cannot open its store again, and the new
// image proves the decision from that store. It returns only without a replacement.
int start_again(const std::vector<std::string> &original) {
    std::vector<char *> arguments;
    for (const auto &argument : original)
        arguments.push_back(const_cast<char *>(argument.c_str()));
    arguments.push_back(nullptr);
    const auto image = QFile::encodeName(QCoreApplication::applicationFilePath());
    // From here on a stop signal ends the process. One that came before ends it below.
    sigset_t stops;
    sigemptyset(&stops);
    for (const int number : {SIGINT, SIGTERM}) {
        sigaddset(&stops, number);
        if (std::signal(number, SIG_DFL) == SIG_ERR) {
            qCritical("restart.failed");
            return EXIT_FAILURE;
        }
    }
    if (api_host::StopSignalBridge::signalled())
        return EXIT_SUCCESS;
    if (::pthread_sigmask(SIG_UNBLOCK, &stops, nullptr) == 0 &&
        ::close_range(3, ~0U, CLOSE_RANGE_CLOEXEC) == 0)
        ::execv(image.constData(), arguments.data());
    qCritical("restart.failed");
    return EXIT_FAILURE;
}
} // namespace
#endif

int main(int argc, char **argv) {
    // Offline and before Qt, which would take its own options out of the arguments (#1609).
    if (argc > 1 && std::string_view(argv[1]) == "make-backup-key")
        return program::run_backup_key(argc);
    if (argc > 1 && std::string_view(argv[1]) == "set-backup-key")
        return program::run_set_backup_key(argc, argv);
    if (argc > 1 && std::string_view(argv[1]) == "make-backup")
        return program::run_make_backup(argc, argv);
    if (argc > 1 && std::string_view(argv[1]) == "check-backup")
        return program::run_check_backup(argc, argv);
    if (argc > 1 && std::string_view(argv[1]) == "restore")
        return program::run_restore(argc, argv);
#ifdef SUBATHON_SERVER_HOST
    const std::vector<std::string> original(argv, argv + argc); // before Qt takes its options out
    QStringList contained; // #1498: the ordinary start of container-service, checked before Qt.
    if (argc > 1 && original[1] == "container-service") {
        if (argc != 3 || original[2].empty() || original[2].starts_with("--")) {
            std::fprintf(stderr, "Expected container-service ID\n");
            return EXIT_FAILURE;
        }
        if (const auto category = program::container::refusal(); !category.empty()) {
            std::fprintf(stderr, "container.refused %s\n", category.c_str());
            return EXIT_FAILURE;
        }
        contained = program::container::arguments(QString::fromStdString(original[2]));
    }
#endif
    // The operator reads the startup lines (listening address, unavailable capabilities) on
    // stderr, also when it is a pipe; Qt would otherwise send them to the system journal.
    if (!qEnvironmentVariableIsSet("QT_FORCE_STDERR_LOGGING"))
        qputenv("QT_FORCE_STDERR_LOGGING", "1");
    QCoreApplication app(argc, argv);
#ifdef SUBATHON_SERVER_HOST
    const auto args = contained.isEmpty() ? app.arguments().mid(1) : contained;
    if (args.value(0) == "issue-overlay-link") {
        if (args.size() != 4 || (args[1] != "timer" && args[1] != "progress") ||
            args[2] != "--runtime-directory" || args[3].isEmpty() ||
            args[3].contains(QChar::Null)) {
            std::fprintf(stderr,
                         "Expected issue-overlay-link timer|progress --runtime-directory DIR\n");
            return EXIT_FAILURE;
        }
        const auto p =
            args[1] == "timer" ? overlay::Projection::timer : overlay::Projection::progress;
        return overlay::run_client(QDir(args[3]).filePath(overlay::socket_name), p);
    }
    if (args.value(0) == "issue-setup-code") {
        if (args.size() != 3 || args[1] != "--runtime-directory" || args[2].isEmpty() ||
            args[2].contains(QChar::Null)) {
            std::fprintf(stderr, "Expected issue-setup-code --runtime-directory DIR\n");
            return EXIT_FAILURE;
        }
        return identity::run_console_client(QDir(args[2]).filePath(program::console_socket_name),
                                            std::cout);
    }
#endif
#ifdef SUBATHON_SERVER_PROVIDERS
    if (auto rc =
            std::get<std::optional<int>>(program::provider_client(args, STDIN_FILENO, std::cout)))
        return *rc;
    std::unique_ptr<twitch::TwitchHttpAdapter> http;
    std::unique_ptr<program::ProviderConsoles> consoles;
#endif
#ifdef SUBATHON_SERVER_HOST
    // Only the Host accepts a protected deployment. Without it keep ephemeral loopback
    // listeners, the placeholder origin and no network AUTH.
    const auto parsed = program::split_launch(args);
    if (const auto error = std::get_if<const char *>(&parsed)) {
        std::fprintf(stderr, "%s\n", *error);
        return EXIT_FAILURE;
    }
    const auto &launch = std::get<program::Launch>(parsed);
#endif
    SystemReferenceClockSampler sampler;
    OsReferenceEntropy entropy;
    detail::QtLiveScheduler scheduler;
    program::Program server(sampler, entropy, scheduler);
    std::optional<std::string> callback; // the Twitch callback address of this launch (#1844)
#ifdef SUBATHON_SERVER_HOST
    std::unique_ptr<program::Serving> serving;
    detail::QtLiveScheduler backup_wake;
    std::unique_ptr<program::BackupSchedule> backups; // #1873, from ready on.
    detail::QtLiveScheduler rate_wake;
    std::unique_ptr<program::RateRunner> rates; // #1815, from the activation on.
    // Whether the listener serves as the deployment says. Otherwise its fixed line is out.
    const auto serves = [&](program::Serve s, const std::string &reason) {
        if (!reason.empty() && s != program::Serve::serving)
            qCritical("%s", reason.c_str());
        if (s == program::Serve::serving && !launch.matches(serving->endpoints())) {
            qCritical("host.refused");
            return false;
        }
        return s == program::Serve::serving;
    };
    // #1877: a restored copy that waits. Nothing but the restricted profile starts, and without a
    // checked deployment not even that.
    program::ProductionRestricted waits;
    if (launch.deployment.edge)
        waits = [&](const program::Program::Waiting &copy, StorageLimits host,
                    std::function<void(bool)> proceed) {
            auto deployment = program::bind_deployment(copy.bound(server), launch);
            if (!deployment) {
                qCritical("deployment.unavailable");
                return proceed(false);
            }
            deployment->host.writer_limits = host;
            serving = std::make_unique<program::Serving>(std::move(*deployment));
            serving->start(copy, server, [&, proceed](program::Serve s, std::string reason) {
                proceed(serves(s, reason));
            });
        };
#endif
    QTimer::singleShot(0, &app, [&] {
        auto done = [&](program::Startup result) {
            using program::Status;
            switch (result.status) {
            case Status::ready:
                qInfo("server.ready");
                if (!server.configuration()->twitch_installation_callback_url) {
                    if (!callback)
                        qWarning("Twitch setup unavailable (missing installation_callback_url)");
                    else if (!app.arguments().contains("--credential-key"))
                        qWarning("Twitch setup unavailable (missing credential key)");
                }
#ifdef SUBATHON_SERVER_HOST
#ifdef SUBATHON_SERVER_PROVIDERS
                if (consoles)
                    consoles->listen(launch.arguments, [](auto report) {
                        if (report.reason == program::IntakeReason::limits)
                            qWarning("providers.unavailable (resource limits unqualified)");
                        else if (report.state != program::IntakeState::admitted)
                            qWarning("providers.unavailable");
                    });
#endif
                if (const auto *host = serving->host();
                    host && host->inspect().state == api_host::State::serving) {
                    backups = std::make_unique<program::BackupSchedule>(
                        backup_wake, QCoreApplication::applicationFilePath(), launch.arguments,
                        server.backup_settings());
                    rates->ready();
                }
                [[fallthrough]];
            case Status::restricted:
                if (result.status == Status::restricted)
                    qInfo("server.restricted");
                // Serving until a stop signal: the Host stops, then the program's drain.
                {
                    auto *watch = new QTimer(&app);
                    QObject::connect(watch, &QTimer::timeout, &app, [&, watch] {
                        const auto *host = serving->host();
                        if (!host || host->inspect().state == api_host::State::serving)
                            return;
                        watch->stop();
                        if (backups)
                            backups->stop();
                        if (rates)
                            rates->stop();
                        serving->stop([&app] { app.exit(EXIT_SUCCESS); });
                    });
                    watch->start(10);
                }
                return;
#else
                // Serving requires the native Host and edge profile (#1467).
            case Status::restricted:
                qCritical("host.unavailable");
                break;
#endif
            case Status::invalid_arguments:
                qCritical("Expected --configuration FILE --database FILE --installation ID "
                          "--runtime-directory DIR [--credential-key FILE]"
#ifdef SUBATHON_SERVER_HOST
                          " [--deployment FILE]"
#endif
                );
                break;
            case Status::configuration_changed:
                qCritical("%s (%s)", result.operator_reason.c_str(), result.message_id.c_str());
                break;
            case Status::installation_missing:
                qCritical("installation.missing");
                break;
            case Status::invalid_file:
                qCritical("configuration.invalid (%s)", result.file_fault.c_str());
                break;
            case Status::store_refused:
                // The fixed line of a restored copy or of another version. With a message it is
                // another check's reason.
                if (!result.operator_reason.empty() && result.message_id.empty())
                    qCritical("%s", result.operator_reason.c_str());
                qCritical("store.refused");
                break;
            case Status::clock_unavailable:
                qCritical("clock.unavailable");
                break;
            case Status::stopped:
#ifdef SUBATHON_SERVER_HOST
                return serving->stop([&] {
                    if (serving->host()->inspect().state == api_host::State::stopped)
                        return app.exit(EXIT_SUCCESS);
                    qCritical("host.unavailable");
                    app.exit(EXIT_FAILURE);
                });
#else
                return app.exit(EXIT_FAILURE);
#endif
            case Status::unavailable:
                qCritical("startup.unavailable");
                break;
            }
#ifdef SUBATHON_SERVER_HOST
            if (serving)
                return serving->stop([&app] { app.exit(EXIT_FAILURE); });
#endif
            server.stop([&app] { app.exit(EXIT_FAILURE); });
        };
#ifdef SUBATHON_SERVER_HOST
        program::start_production(
            server, launch.arguments, program::production_writer_profile(),
            [&](const program::Program::Bound &bound, StorageLimits host,
                std::function<void(bool)> proceed) {
                auto deployment = program::bind_deployment(bound, launch);
                if (!deployment) {
                    qCritical("deployment.unavailable");
                    return proceed(false);
                }
                deployment->host.writer_limits = host;
                callback = deployment->twitch_callback;
                deployment->backups = {
                    [path =
                         launch.arguments.value(launch.arguments.indexOf("--configuration") + 1)] {
                        return program::read_backup_public_key(path).status;
                    },
                    [&backups] {
                        return backups ? std::optional(backups->status()) : std::nullopt;
                    },
                    [&backups](const QByteArray &id) {
                        return backups ? backups->back_up(id) : std::nullopt;
                    },
                    [&backups](const QByteArray &id) {
                        return backups ? backups->manual_state(id) : std::nullopt;
                    }};
                deployment->rates = [&rates] { return rates.get(); };
#ifdef SUBATHON_SERVER_PROVIDERS
                if (callback || bound.configuration.streamelements_channel_id)
                    deployment->providers = [&consoles] {
                        return consoles ? consoles->providers() : program::provider::Snapshot{};
                    };
                if (callback || bound.configuration.streamelements_channel_id)
                    deployment->review = [&consoles](const program::review::Call &call) {
                        return consoles ? consoles->review(call)
                                        : public_reply::failure(503, "unavailable");
                    };
                if (callback)
                    deployment->twitch = {
                        [&consoles](const auto &who) {
                            return consoles ? consoles->setup().read(who) : std::nullopt;
                        },
                        [&consoles](auto session, auto request)
                            -> std::variant<std::uint64_t, program::twitch_setup::Refused> {
                            if (!consoles)
                                return program::twitch_setup::Refused::unavailable;
                            return consoles->setup().enter(std::move(session), std::move(request));
                        }};
                // Also without a channel ID: the check asks StreamElements for it, and a save puts
                // it in force (#1817).
                deployment->check_io = program::streamelements_check::make_io(
                    websocket_client::make_qt_port, [&consoles] {
                        return consoles &&
                               consoles->status().state == program::IntakeState::admitted;
                    });
                if (callback || bound.configuration.streamelements_channel_id)
                    deployment->streamelements = {
                        [&consoles] {
                            return consoles ? consoles->token_setup().read() : std::nullopt;
                        },
                        [&consoles](const auto &session, const auto &request, const auto &account,
                                    auto utc_ms, auto &next) {
                            return consoles ? consoles->token_setup().stage(session, request,
                                                                            account, utc_ms, next)
                                            : program::streamelements_setup::Entry::unavailable;
                        },
                        [&consoles] {
                            if (consoles)
                                consoles->token_setup().stored();
                        }};
#endif
                qInfo("writer profile QP (%s)", program::production_profile.provenance.data());
                serving = std::make_unique<program::Serving>(std::move(*deployment));
                auto active = bound;
#ifdef SUBATHON_SERVER_PROVIDERS
                active.drain = [&, drain = bound.drain](auto drained) {
                    if (!consoles)
                        return drain(std::move(drained));
                    consoles->stop([drain, drained] { drain(drained); });
                };
#endif
                // The end of a backup child comes before all of that.
                active.drain = program::BackupSchedule::drain(backups, std::move(active.drain));
                // An open request for the exchange rates ends first, because its answer is saved.
                rates = std::make_unique<program::RateRunner>(
                    bound.installation, bound.writer, rate_wake,
                    program::production_rate_ports(server));
                active.drain = program::RateRunner::drain(rates, std::move(active.drain));
                serving->start(active, [&, bound, proceed](program::Serve s, std::string reason) {
                    if (!serves(s, reason))
                        return proceed(false);
#ifdef SUBATHON_SERVER_PROVIDERS
                    // Start the adapter only after Host signal handling is installed.
                    if (callback || bound.configuration.streamelements_channel_id) {
                        http = std::make_unique<twitch::TwitchHttpAdapter>();
                        consoles = std::make_unique<program::ProviderConsoles>(
                            bound, provider_io(*http),
                            program::production_chain_limits(bound.writer), callback);
                    }
#endif
                    proceed(true);
                });
            },
            done, std::move(waits));
#else
        server.start(app.arguments().mid(1), done);
#endif
    });
    const int code = app.exec();
#ifdef SUBATHON_SERVER_HOST
    if (serving && serving->replaces()) {
        serving.reset(); // the last threads; a stop signal is still noted
        return start_again(original);
    }
#endif
    return code;
}
