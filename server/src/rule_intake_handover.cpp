// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/rule_intake_handover.hpp>

#include <QTimer>

namespace subathon::server::rule_intake {
namespace {
StorageError unavailable(intake::IntakeCompletion done) {
    QTimer::singleShot(0, [done = std::move(done)] {
        done({StorageError::none, {}, intake::IntakeResult{intake::IntakeStatus::unavailable}});
    });
    return StorageError::none;
}
} // namespace

StorageError receive(intake::IntakeOwner &, intake::Selection, intake::Item, Capture,
                     intake::IntakeCompletion done) {
    return unavailable(std::move(done));
}
StorageError advance(intake::IntakeOwner &, intake::IntakeCompletion done) {
    return unavailable(std::move(done));
}
Arrivals::Arrivals(std::string, const rules::RootCapture &, std::size_t) {}
std::vector<rules::Arrival> Arrivals::pending(const SqliteWorkSession &) { return {}; }
std::vector<rules::Arrival> Arrivals::page_after(const SqliteWorkSession &, core::ReceiptId) {
    return {};
}
rules::Resolved Arrivals::resolve(const SqliteWorkSession &, core::ReceiptId) {
    return {rules::Resolution::not_implemented, {}};
}
std::optional<rules::RootCapture> Arrivals::in_force(const SqliteWorkSession &) { return {}; }
} // namespace subathon::server::rule_intake
