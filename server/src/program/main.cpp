// SPDX-License-Identifier: GPL-3.0-or-later
#include "program.hpp"

#include <QCoreApplication>
#include <QTimer>
#include <cstdlib>

using namespace subathon::server;

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    SystemReferenceClockSampler sampler;
    OsReferenceEntropy entropy;
    detail::QtLiveScheduler scheduler;
    program::Program server(sampler, entropy, scheduler);
    QTimer::singleShot(0, &app, [&] {
        server.start(app.arguments().mid(1), [&](program::Startup result) {
            using program::Status;
            switch (result.status) {
            case Status::ready:
                if (!server.configuration()->streamelements_channel_id)
                    qWarning("StreamElements setup unavailable (missing channel_id)");
                if (!server.configuration()->twitch_installation_callback_url)
                    qWarning("Twitch setup unavailable (missing installation_callback_url)");
                // Serving requires the native Host and edge profile (#1467).
                qCritical("host.unavailable");
                break;
            case Status::invalid_arguments:
                qCritical("Expected --configuration FILE --database FILE --installation ID "
                          "--runtime-directory DIR");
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
            server.stop([&app] { app.exit(EXIT_FAILURE); });
        });
    });
    return app.exec();
}
