// SPDX-License-Identifier: GPL-3.0-or-later
// CONFIG (#1305) tests-commit stub: every entry point throws, so the rows fail by behaviour.
#include <subathon/server/server_file_configuration.hpp>

#include <stdexcept>

namespace subathon::server {
namespace {
[[noreturn]] void not_implemented() {
    throw std::logic_error("CONFIG server file is not implemented yet");
}
} // namespace

ServerFileResolution decode_server_file(QByteArrayView) { not_implemented(); }
ServerFileResolution read_server_file(const QString &) { not_implemented(); }
std::optional<ServerFileRefusal> retain_server_file(const SqliteWorkSession &,
                                                    const ServerFileConfiguration &) {
    not_implemented();
}
std::optional<ApplicationUnavailable> server_file_policy_check(const ServerFileConfiguration &,
                                                               std::string_view) {
    not_implemented();
}

ServerFileTimerStartSource::ServerFileTimerStartSource(const ServerFileResolution &resolution,
                                                       CurrentSessionClock &clock)
    : resolution_(resolution), clock_(clock) {}
std::optional<TimerStartFacts>
ServerFileTimerStartSource::facts(const ApplicationReferenceReadView &) {
    not_implemented();
}
std::optional<std::string> ServerFileTimerStartSource::issue_lineage() { not_implemented(); }

} // namespace subathon::server
