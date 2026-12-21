// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"

namespace subathon::server::program {
ProgramMilestones::ProgramMilestones() = default;
ProgramMilestones::ProgramMilestones(OperationReader) {}
// The existing virtual signatures have no tests-stage alternative.
Groups ProgramMilestones::stage(const SqliteWorkSession &,
                                const chain_state::chain::EventBinding &) {
    throw Inert{};
}
std::optional<chain_state::GroupState> ProgramMilestones::state(const SqliteWorkSession &,
                                                                const std::string &) {
    throw Inert{};
}
std::optional<Groups> ProgramMilestones::staged(const SqliteWorkSession &, const std::string &,
                                                const std::string &) {
    throw Inert{};
}
Answer<core::MilestoneProgressionData> ProgramMilestones::progress(const SqliteWorkSession &,
                                                                   const ServerFileConfiguration &,
                                                                   std::string_view) const {
    return Inert{};
}
} // namespace subathon::server::program
