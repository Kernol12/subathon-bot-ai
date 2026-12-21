// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1469, revision 1. Private to the server program. Synthetic controls replace
// external ports only. Inert distinguishes a tests-stage stub from an owner refusal.
#include "program.hpp"
#include <subathon/server/rule_intake_handover.hpp>
#include <subathon/server/twitch_eventsub_session.hpp>
#include <subathon/server/websocket_client.hpp>

namespace subathon::server::program {
namespace chain_state = rule_chain_state;
struct Inert {};
template <class T> using Answer = std::variant<Inert, std::optional<T>>;
using Groups = std::vector<chain_state::StagedGroup>;
using OperationReader = std::function<std::optional<Groups>(
    const SqliteWorkSession &, const std::string &, const std::string &)>;

// S7. No group creation or dispatch. Read all groups of this exact operation
// in queue order, including decided ones. A missing reader holds the chain.
class ProgramMilestones final : public chain_state::MilestonePort {
  public:
    ProgramMilestones();
    explicit ProgramMilestones(OperationReader);
    Groups stage(const SqliteWorkSession &, const chain_state::chain::EventBinding &) override;
    std::optional<chain_state::GroupState> state(const SqliteWorkSession &,
                                                 const std::string &) override;
    std::optional<Groups> staged(const SqliteWorkSession &, const std::string &,
                                 const std::string &) override;
    // Internal G2 projection only. Verify the immutable Start R and targets,
    // one score, <=64 targets and no lowering path in the same read.
    Answer<core::MilestoneProgressionData>
    progress(const SqliteWorkSession &, const ServerFileConfiguration &,
             std::string_view started_configuration_ref) const;

  private:
    OperationReader read_;
};

struct RuleEntry {
    chain_state::ChainRefusal status;
    // Present only after checking both retained documents and projecting this head.
    std::optional<RuleCreditCut> cut;
    std::string file_ref;
};
struct RuleReview {
    std::optional<std::vector<chain_state::HeldItem>> held;
    std::optional<std::vector<chain_state::Audit>> audits;
    std::optional<std::vector<chain_state::Notice>> notices;
    std::optional<chain_state::ChainRows> rows;
};
using RuleTurn = std::variant<Inert, chain_state::Turn>;
// Qt owner thread. Borrow the program until drained. Defer start through
// clock entry and wait for writer idle before each host call. One turn per
// wake, no retries beyond the host's own policy. Review only between turns.
class RulePorts final {
  public:
    RulePorts(Program &, std::string installation, std::string author, ProgramMilestones = {},
              chain_state::ChainStoreLimits = {});
    ~RulePorts();
    void start(std::function<void(RuleEntry)>);
    void drive_one(std::function<void(RuleTurn)>);
    std::variant<Inert, RuleReview> review(std::optional<chain_state::chain::ChainKey> = {}) const;
    Answer<RuleCreditCut> credit_cut(const SqliteWorkSession &, const ApplicationStateSnapshot &);

  private:
    struct State;
    std::unique_ptr<State> state_;
};

// All calls, including the socket sink and grant callbacks, run on the
// authorization thread. Hand off only owned deliveries to the writer.
struct TwitchLease {
    twitch::TokenLease token;
    std::string client_id;
};
struct BroadcasterGrant {
    std::function<void(twitch::ScopeSet)> register_scopes;
    std::function<twitch::Outcome<TwitchLease>(const twitch::ScopeSet &)> acquire;
    std::function<bool(std::uint64_t)> current;
    std::function<void(std::uint64_t)> reject;
    std::function<void(std::function<void(std::uint64_t)>)> observe_end;
    std::function<ConnectorReport()> report;
};
struct ProviderIO {
    std::function<std::unique_ptr<websocket_client::Port>(
        std::function<void(websocket_client::Event)>)>
        socket;
    twitch::HttpPort &http;
    std::function<twitch_eventsub_session::Now()> now;
    // One absolute elapsed deadline, replacing any prior wake. Empty cancels.
    std::function<void(std::optional<std::int64_t>, std::function<void()>)> schedule;
};
struct TwitchBinding {
    connector_intake::Selection active;
    bool resumed;
    std::string configuration, modifier_context;
};
struct TwitchReport {
    ConnectorReport connector;
    std::vector<twitch_eventsub_session::GapRecord> gaps;
    std::uint64_t dropped;
    std::optional<std::uint64_t> generation;
    std::optional<bool> stream_online;
};
class TwitchDriver final {
  public:
    using Delivery = std::function<void(connector_intake::Selection, connector_intake::Item,
                                        core::ReceiptArrival)>;
    TwitchDriver(ProviderIO, BroadcasterGrant, TwitchBinding, Delivery);
    ~TwitchDriver();
    void start();
    void on_event(websocket_client::Event);
    void tick();
    void stop();
    std::variant<Inert, TwitchReport> report() const;

  private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace subathon::server::program
