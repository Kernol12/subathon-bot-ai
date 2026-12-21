// SPDX-License-Identifier: GPL-3.0-or-later
#include "program.hpp"
#ifdef SUBATHON_SERVER_HOST
#include "host.hpp"
#include <QDir>
#endif

#ifdef SUBATHON_SERVER_PROVIDERS
#include "intake.hpp"
#include <QDateTime>
#include <QElapsedTimer>
#include <algorithm>
#include <iostream>
#include <subathon/server/twitch_http_adapter.hpp>
#include <unistd.h>
#endif
#include <QCoreApplication>
#include <QTimer>
#include <cstdlib>

using namespace subathon::server;

#ifdef SUBATHON_SERVER_HOST
namespace {
// Q6 = B (1467.3): fixed loopback listeners on ephemeral ports (api_host_drogon.hpp defaults),
// no edge facts (network AUTH off, Q2 = A). The canonical origin is a loopback placeholder
// until #509 brings deployment arguments.
program::Deployment deployment(const QString &runtime) {
    program::Deployment d;
    d.listeners.scratch_parent = QDir(runtime).canonicalPath().toStdString();
    d.origin = "https://localhost";
    d.stop_on_signal = true;
    return d;
}
#ifdef SUBATHON_SERVER_PROVIDERS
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
#endif
} // namespace
#endif

int main(int argc, char **argv) {
    // The operator reads the startup lines (listening address, unavailable capabilities) on
    // stderr, also when it is a pipe; Qt would otherwise send them to the system journal.
    if (!qEnvironmentVariableIsSet("QT_FORCE_STDERR_LOGGING"))
        qputenv("QT_FORCE_STDERR_LOGGING", "1");
    QCoreApplication app(argc, argv);
#ifdef SUBATHON_SERVER_PROVIDERS
    const auto args = app.arguments().mid(1);
    if (auto rc =
            std::get<std::optional<int>>(program::provider_client(args, STDIN_FILENO, std::cout)))
        return *rc;
    std::unique_ptr<twitch::TwitchHttpAdapter> http;
    std::unique_ptr<program::ProviderConsoles> consoles;
#endif
    SystemReferenceClockSampler sampler;
    OsReferenceEntropy entropy;
    detail::QtLiveScheduler scheduler;
    program::Program server(sampler, entropy, scheduler);
#ifdef SUBATHON_SERVER_HOST
    std::unique_ptr<program::Serving> serving;
#endif
    QTimer::singleShot(0, &app, [&] {
        auto done = [&](program::Startup result) {
            using program::Status;
            switch (result.status) {
            case Status::ready:
                if (!server.configuration()->streamelements_channel_id)
                    qWarning("StreamElements setup unavailable (missing channel_id)");
                if (!server.configuration()->twitch_installation_callback_url)
                    qWarning("Twitch setup unavailable (missing installation_callback_url)");
#ifdef SUBATHON_SERVER_HOST
#ifdef SUBATHON_SERVER_PROVIDERS
                if (consoles)
                    consoles->listen(args, [](auto report) {
                        if (report.reason == program::IntakeReason::limits)
                            qWarning("providers.unavailable (resource limits unqualified)");
                        else if (report.state != program::IntakeState::admitted)
                            qWarning("providers.unavailable");
                    });
#endif
                // Serving until a stop signal: the Host stops, then the program's drain.
                {
                    auto *watch = new QTimer(&app);
                    QObject::connect(watch, &QTimer::timeout, &app, [&, watch] {
                        const auto *host = serving->host();
                        if (!host || host->inspect().state == api_host::State::serving)
                            return;
                        watch->stop();
                        serving->stop([&app] { app.exit(EXIT_SUCCESS); });
                    });
                    watch->start(10);
                }
                return;
#else
                // Serving requires the native Host and edge profile (#1467).
                qCritical("host.unavailable");
                break;
#endif
            case Status::invalid_arguments:
                qCritical("Expected --configuration FILE --database FILE --installation ID "
                          "--runtime-directory DIR [--credential-key FILE]");
                break;
            case Status::configuration_changed:
                qCritical("%s (%s)", result.operator_reason.c_str(), result.message_id.c_str());
                break;
            case Status::installation_missing:
                qCritical("installation.missing");
                break;
            case Status::invalid_file:
                qCritical("configuration.invalid");
                break;
            case Status::store_refused:
                qCritical("store.refused");
                break;
            case Status::clock_unavailable:
                qCritical("clock.unavailable");
                break;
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
        auto limits = api_host::Options{}.writer_limits;
        limits.pending_batches += 8; // background reserve: program, clock and grant works
        server.start(
            app.arguments().mid(1), limits,
            [&](const program::Program::Bound &bound, std::function<void(bool)> proceed) {
                // The runtime directory exists once the program is bound.
                serving = std::make_unique<program::Serving>(deployment(bound.runtime_directory));
                auto active = bound;
#ifdef SUBATHON_SERVER_PROVIDERS
                active.drain = [&, drain = bound.drain](auto drained) {
                    if (!consoles)
                        return drain(std::move(drained));
                    consoles->stop([drain, drained] { drain(drained); });
                };
#endif
                serving->start(active, [&, bound, proceed](program::Serve s, std::string reason) {
                    if (!reason.empty() && s != program::Serve::serving)
                        qCritical("%s", reason.c_str());
#ifdef SUBATHON_SERVER_PROVIDERS
                    // Start the adapter only after Host signal handling is installed.
                    if (s == program::Serve::serving &&
                        (bound.configuration.twitch_installation_callback_url ||
                         bound.configuration.streamelements_channel_id)) {
                        http = std::make_unique<twitch::TwitchHttpAdapter>();
                        // #889 supplies production resource admission.
                        consoles = std::make_unique<program::ProviderConsoles>(
                            bound, provider_io(*http), std::nullopt);
                    }
#endif
                    proceed(s == program::Serve::serving);
                });
            },
            done);
#else
        server.start(app.arguments().mid(1), done);
#endif
    });
    return app.exec();
}
