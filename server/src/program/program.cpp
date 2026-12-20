// SPDX-License-Identifier: GPL-3.0-or-later
#include "program.hpp"

namespace subathon::server::program {
struct Program::State {};
Program::Program(ReferenceClockSampler &, ReferenceEntropy &, detail::LiveScheduler &, FreshStore) {
}
Program::~Program() = default;
void Program::start(QStringList, std::function<void(Startup)> done) { done({}); }
const ServerFileConfiguration *Program::configuration() const { return nullptr; }
std::optional<detail::LiveUnavailable> Program::unavailable() const {
    return detail::LiveUnavailable::stopped;
}
std::variant<detail::LiveCut, detail::LiveUnavailable>
Program::project(const ApplicationStateSnapshot &) {
    return detail::LiveUnavailable::stopped;
}
StorageError Program::enqueue(SqliteWriter::Work, SqliteWriter::WorkCompletion) {
    return StorageError::not_open;
}
void Program::stop(std::function<void()> drained) { drained(); }
} // namespace subathon::server::program
