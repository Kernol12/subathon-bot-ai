// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-008 (#1026): the rule-chain host's private state, shared by rule_chain_host.cpp and
// the acceptance-only seam (rule_chain_store_access.cpp). Not a public interface.
#include "contribution_review_wire.hpp"
#include "rule_chain_codec.hpp"
#include "rule_chain_keys.hpp"
#include "rule_chain_store.hpp"

#include <map>
#include <memory>
#include <set>
#include <subathon/server/rule_chain_state.hpp>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace subathon::server::rule_chain_state::host {

// Child refs are derived from the child's claim, so a re-run of the same unit proposes the
// same binding and a suppressed release keeps a rebuildable binding (§3: refs are per chain).
inline std::string child_event_ref(std::string_view parent, const core::RuleActionKey &key) {
    review_detail::Encode out;
    out.b(std::string_view("rule-chain.named-child"));
    out.b(parent);
    out.b(key.rule_ref);
    out.b(key.rule_version);
    out.b(key.action_ref);
    out.b(key.action_version);
    out.u32(key.position);
    return "E:" + keys::digest(out);
}
inline std::string release_event_ref(std::string_view source_unit, std::string_view occurrence) {
    review_detail::Encode out;
    out.b(std::string_view("rule-chain.release-child"));
    out.b(source_unit);
    out.b(occurrence);
    return "X:" + keys::digest(out);
}
inline std::string capture_ref(std::string_view event) { return "C:" + std::string(event); }
inline constexpr std::string_view root_capture_ref = "C:root";

// The decoded backing of one capture. The core's CaptureView borrows from it for the life
// of the chain (OwnerView), so captures are held by shared_ptr and never moved.
struct LoadedCapture {
    std::shared_ptr<const core::RuleConfiguration> configuration;
    std::string configuration_ref;
    codec::CaptureDocument document;
    bool stored = false; // Its _captures row exists.
    // #1967: the one conversion of a root valued by hand, from the plan of its first credit.
    std::optional<core::RuleExplicitValuation> by_hand = {};
};
using Captures = std::map<std::string, std::shared_ptr<LoadedCapture>>;

// One chain open in the core, with the captures its view borrows.
struct OpenChain {
    chain::ChainKey key;
    chain::RootBinding root;
    std::shared_ptr<Captures> captures;
    std::optional<chain::Chain> core;
    std::uint32_t pending = 0; // Admitted events without a pass, for other chains' usage.
    // Automatic attempts stop until a restart or an operator's resume (§5 step 2, C17; [75]).
    bool conflict = false;
    bool capacity = false; // A 153B capacity rollback waits for capacity_reported (C18).
    // The core could not begin pending work, or the group owner could not answer inside a release
    // unit: held until a restart or an operator's resume ([75], [80]).
    bool unavailable = false;
    std::string writer_rollback; // The anchor of the last writer-reported rollback, if any.
    // [75]: what Recovery review names a stopped chain by (conflict or unavailable): the unit of
    // the attempt that stopped it, or its anchor event when no attempt was written.
    std::string stopped_attempt;
    std::optional<StopCause> stop_cause; // [80]: why automatic attempts stopped, if they did.
    bool paused = false;                 // #1783: a pause caused the last closed rollback.
};

// The host's state. RuleChainHost::State derives from it, so free functions and the seam can
// name it.
struct HostState {
    HostState(SqliteWriter &w, std::string i, HostPorts p, ChainStoreLimits l)
        : writer(w), installation(std::move(i)), ports(p), limits(l) {}
    SqliteWriter &writer;
    std::string installation;
    HostPorts ports;
    ChainStoreLimits limits;
    std::map<std::string, host::OpenChain> chains; // Open chains, by root ref.
    bool stopped = false;                          // outcome_unknown: no turn until restart.
    bool marker_hold = false;                      // §6 step 2: an uncleared restore marker.
    std::set<std::uint64_t> held_receipts;         // First units waiting for capacity (C18).
    // First units whose automatic attempts stopped, with the cause ([80]).
    std::map<std::uint64_t, StopCause> conflicted_receipts;
    std::set<std::uint64_t> writer_rolled_receipts; // First units the writer rolled back once.
    std::vector<Audit> audits;                      // I1026-AUD: conflict audits, memory only.
    std::vector<Notice> notices;                    // I1026-AUD: ceiling notices, memory only.
    // #1783: of conflicted_receipts, the intake first units that a pause stopped.
    std::set<std::uint64_t> paused_receipts;
    // Acceptance-only seam (ChainStoreAccess): faults for the next §5 unit transaction.
    std::optional<server::testing::WorkControlFault> unit_fault;
    bool fail_unit = false;
    bool started = false; // A completed start(); a second one is refused (R1026b1-8).
    // [78] (1026.14): the owner's queued jobs are still to be read and dispatched once, at
    // startup and after a clearance, while no uncleared marker holds them.
    bool redispatch = true;
};

} // namespace subathon::server::rule_chain_state::host

namespace subathon::server::rule_chain_state {
struct RuleChainHost::State : host::HostState {
    using HostState::HostState;
};
} // namespace subathon::server::rule_chain_state
