// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"

namespace subathon::server::program {
struct RulePorts::State {};
RulePorts::RulePorts(Program &, std::string, std::string, ProgramMilestones,
                     chain_state::ChainStoreLimits) {}
RulePorts::~RulePorts() = default;
void RulePorts::start(std::function<void(RuleEntry)> done) {
    done({chain_state::ChainRefusal::not_implemented, {}, {}});
}
void RulePorts::drive_one(std::function<void(RuleTurn)> done) { done(Inert{}); }
std::variant<Inert, RuleReview>
RulePorts::review(std::optional<chain_state::chain::ChainKey>) const {
    return Inert{};
}
Answer<RuleCreditCut> RulePorts::credit_cut(const SqliteWorkSession &,
                                            const ApplicationStateSnapshot &) {
    return Inert{};
}
} // namespace subathon::server::program
