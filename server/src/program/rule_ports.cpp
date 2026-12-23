// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"
#include <QTimer>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/rule_action_authority.hpp>

namespace subathon::server::program {
namespace rs = chain_state;
struct RulePorts::State : QObject {
    Program &program;
    SqliteWriter &writer;
    ServerFileResolution resolution;
    const ServerFileConfiguration &file;
    rs::RootCapture root;
    rule_intake::Arrivals arrivals;
    PermissionGraphRuleAuthority authority;
    detail::LiveRuleCreditClock clock;
    ServerFileRuleActions actions;
    ProgramMilestones milestones;
    rs::RuleChainHost host;

    State(Program &p, std::string installation, std::string author, ProgramMilestones m,
          rs::ChainStoreLimits limits)
        : program(p), writer(Intake::writer(p)), resolution(*p.configuration()),
          file(std::get<ServerFileConfiguration>(resolution)),
          root{file.rules, std::vector<std::string>(file.rules.data().rules.size(), author)},
          arrivals(installation, root, 1),
          authority(installation, combined_permission_graph_trust()), clock(Intake::clock(p)),
          actions(resolution, clock), milestones(std::move(m)),
          host(writer, installation, {arrivals, actions, milestones, &authority}, limits) {}

    std::optional<RuleCreditCut> cut(const SqliteWorkSession &s,
                                     const ApplicationStateSnapshot &head) {
        if (program.unavailable() || server_file_policy_check(file, head.configuration_ref))
            return {};
        SqliteRetainedContextStore store(s);
        auto r = store.find({RetainedKind::configuration, file.configuration_ref});
        auto r2 = store.find({RetainedKind::configuration, file.file_ref});
        if (!r || !r2 || r->document != file.rules_document || r2->document != file.file_document ||
            r->configuration || r2->configuration)
            return {};
        return clock.advance(s, head);
    }

    // Host methods use idle owner work themselves. Always return to the loop
    // before probing, including from the previous transaction's completion.
    using Ready = std::function<void(std::optional<RuleCreditCut>)>;
    void defer(Ready ready, int delay = 0) {
        QTimer::singleShot(delay, this, [this, ready = std::move(ready)] {
            if (program.unavailable() == detail::LiveUnavailable::entering)
                return defer(ready, 1);
            if (program.unavailable())
                return ready({});
            std::optional<RuleCreditCut> projected;
            auto result = writer.run_idle_owner_work([&](auto ctx) -> QVariant {
                auto session = ctx.begin();
                if (auto head = SqliteApplicationBundleStore(session).read_state())
                    projected = cut(session, *head);
                session.rollback();
                return {};
            });
            if (result.error == WorkError::busy)
                return defer(ready, 1);
            if (result.transaction != TransactionOutcome::rolled_back ||
                result.error != WorkError::not_committed)
                projected.reset();
            ready(std::move(projected));
        });
    }
};
RulePorts::RulePorts(Program &p, std::string i, std::string a, ProgramMilestones m,
                     rs::ChainStoreLimits limits)
    : state_(std::make_unique<State>(p, std::move(i), std::move(a), std::move(m), limits)) {}
RulePorts::~RulePorts() = default;
void RulePorts::start(std::function<void(RuleEntry)> done) {
    state_->defer([this, done = std::move(done)](auto cut) {
        auto result = cut ? state_->host.start() : rs::ChainRefusal::unavailable;
        done({result, std::move(cut), state_->file.file_ref});
    });
}
void RulePorts::drive_one(std::function<void(RuleTurn)> done) {
    state_->defer([this, done = std::move(done)](auto cut) {
        done(cut ? state_->host.step() : rs::Turn{rs::TurnOutcome::stopped, {}, {}});
    });
}
std::variant<Inert, RuleReview> RulePorts::review(std::optional<rs::chain::ChainKey> key) const {
    auto &host = state_->host;
    return RuleReview{host.review(), host.audits(), host.notices(),
                      key ? host.rows(*key) : std::nullopt};
}
Answer<RuleCreditCut> RulePorts::credit_cut(const SqliteWorkSession &s,
                                            const ApplicationStateSnapshot &head) {
    return state_->cut(s, head);
}
reviewed_credit::Preview RulePorts::preview_review(const reviewed_credit::Request &,
                                                   const SessionLookupRequest &,
                                                   reviewed_credit::Reviewer *) {
    return {};
}
} // namespace subathon::server::program
