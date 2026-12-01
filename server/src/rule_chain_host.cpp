// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-007 (#776) part (a): the host's state, its successor advance (§3.4) and startup step 1
// (§6) within the 776.93 boundary. The unit protocol, selection and recovery are parts (b)
// RULES-008 and (c) RULES-009; until they land, start() refuses any store that holds chain
// state instead of ignoring it.
#include "sqlite_migration_inspection.hpp"
#include "sqlite_successor_catalog.hpp"

#include <subathon/server/rule_chain_state.hpp>

namespace subathon::server::rule_chain_state {
namespace {
namespace sd = detail;

// Every vN table whose rows are chain state, plus the restore owner's markers (§3). One row in
// any of them means startup recovery, which part (a) does not perform.
constexpr const char *chain_tables[]{
    "subathon_rule_chain_roots",         "subathon_rule_chain_events",
    "subathon_rule_chain_attempts",      "subathon_rule_chain_closures",
    "subathon_rule_chain_units",         "subathon_rule_chain_occurrences",
    "subathon_rule_chain_cutoffs",       "subathon_rule_chain_configurations",
    "subathon_rule_chain_captures",      "subathon_rule_chain_ends",
    "subathon_rule_chain_cancellations", "subathon_rule_chain_replays",
    "subathon_rule_chain_reearnings",    "subathon_restore_markers",
    "subathon_rule_chain_clearances"};

bool rules007_identity(const sd::SuccessorEntry &entry) {
    const auto matches = [&](const sd::SuccessorIdentity &identity) {
        return entry.version == identity.version && entry.id == identity.id &&
               entry.step_sha256_hex == identity.step_sha256_hex;
    };
    return matches(sd::rules007_v25_identity) || matches(sd::rules007_fixture_vn_identity);
}

// The compiled list's RULES-007 step (the production v25 entry, or fixture vN in a rules_007
// fixture build), and whether it is the list's last entry, so its head is current.
struct Rules007Step {
    const MigrationStep *step = nullptr;
    bool last = false;
};
Rules007Step rules007_step() {
    const auto *compiled =
        std::get_if<sd::CompiledSuccessorCatalog>(&sd::compiled_successor_catalog());
    if (!compiled)
        return {};
    const auto entries = sd::sqlite_successor_catalog().entries;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto index = static_cast<qsizetype>(entries[i].version) - 1;
        if (index >= 0 && index < compiled->manifest.steps.size() && rules007_identity(entries[i]))
            return {&compiled->manifest.steps[index], i + 1 == entries.size()};
    }
    return {};
}

// §6 step 1 and the 776.93 boundary, on a read-only session.
ChainRefusal startup_scope(const SqliteWorkSession &session, ArrivalPort &arrivals) {
    if (!sd::CatalogWriterAccess::verified_rules007(session) || !rules007_step().last)
        return ChainRefusal::unsupported_version;
    for (const auto *table : chain_tables)
        if (!session.execute({QStringLiteral("SELECT 1 FROM main.%1 LIMIT 1").arg(table), {}})
                 .isEmpty())
            return ChainRefusal::unavailable;
    return arrivals.pending(session).empty() ? ChainRefusal::none : ChainRefusal::unavailable;
}
} // namespace

struct RuleChainHost::State {
    SqliteWriter &writer;
    std::string installation;
    HostPorts ports;
    ChainStoreLimits limits;
};

RuleChainHost::RuleChainHost(SqliteWriter &writer, std::string installation_ref, HostPorts ports,
                             ChainStoreLimits limits)
    : state_(std::make_unique<State>(State{writer, std::move(installation_ref), ports, limits})) {}
RuleChainHost::~RuleChainHost() = default;

// §3.4: the RULES-007 step through the shared successor mechanism (#943). The port applies it;
// after an applied advance the writer's owner reopens the writer (#943 r5 §8 row 1, I776FR-5).
ChainRefusal RuleChainHost::advance(SuccessorCatalogPort &port) {
    const auto step = rules007_step();
    if (!step.step)
        return ChainRefusal::invalid_manifest;
    return port.advance(state_->writer, *step.step);
}

// §6 step 1 only (776.93): the writer's head must be the current RULES-007 head, or the host
// refuses (unsupported_version). Any chain row, restore marker, clearance or pending intake
// (an open first-unit attempt is an attempts row) gives a typed `unavailable` until parts (b)
// and (c) recover them. The session only reads and is rolled back.
ChainRefusal RuleChainHost::start() {
    auto refusal = ChainRefusal::unavailable;
    const auto result =
        state_->writer.run_idle_owner_work([&](const SqliteWorkContext &context) -> QVariant {
            const auto session = context.begin();
            try {
                refusal = startup_scope(session, state_->ports.arrivals);
            } catch (...) {
                refusal = ChainRefusal::unavailable;
            }
            session.rollback();
            return true;
        });
    const bool read_only_end = result.error == WorkError::not_committed &&
                               result.transaction == TransactionOutcome::rolled_back;
    return result.error == WorkError::none || read_only_end ? refusal : ChainRefusal::unavailable;
}

} // namespace subathon::server::rule_chain_state
