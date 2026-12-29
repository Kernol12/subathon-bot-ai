// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "intake_recovery_writer_access.hpp"
#include "program.hpp"
#include <string_view>
#include <subathon/server/rule_chain_state.hpp>
#include <utility>

namespace subathon::server::program {
struct WriterProfile {
    StorageLimits writer;
    std::string_view provenance;
};

// #889 QP. Bind bytes are charged separately from the number of bindings.
inline constexpr qsizetype host_pending = 128;
inline constexpr qsizetype background_pending = 8; // program, clock and grant work
inline constexpr WriterProfile production_profile{
    {host_pending + background_pending, 4096, 65536, 33554432, 8192, 33554432},
    "code-derived, not measured"};

inline std::optional<WriterProfile> production_writer_profile() { return production_profile; }

inline bool covers_work(const StorageLimits &actual, const StorageLimits &required) {
    return actual.statements_per_batch >= required.statements_per_batch &&
           actual.statement_utf8_bytes >= required.statement_utf8_bytes &&
           actual.bound_value_bytes >= required.bound_value_bytes &&
           actual.result_rows >= required.result_rows &&
           actual.result_value_bytes >= required.result_value_bytes;
}

inline bool covers_writer(const StorageLimits &actual, const StorageLimits &required) {
    return actual.pending_batches >= required.pending_batches && covers_work(actual, required);
}

using ProductionActivation =
    std::function<void(const Program::Bound &, StorageLimits host, std::function<void(bool)>)>;
// #1877: the same for a restored copy that waits. Without it such a copy refuses to start.
using ProductionRestricted =
    std::function<void(const Program::Waiting &, StorageLimits host, std::function<void(bool)>)>;

inline void start_production(Program &server, QStringList arguments,
                             std::optional<WriterProfile> profile, ProductionActivation activate,
                             std::function<void(Startup)> done,
                             ProductionRestricted restricted = {}) {
    // Reject before opening or migrating a store. Verify the writer lent after the final open.
    if (!profile || !covers_writer(profile->writer, production_profile.writer))
        return done({});
    const auto checked = [expected = profile->writer](auto activation) {
        return [expected, activate = std::move(activation)](const auto &lent,
                                                            std::function<void(bool)> proceed) {
            auto opened = detail::IntakeRecoveryWriterAccess::limits(lent.writer);
            if (!opened || !covers_writer(*opened, expected))
                return proceed(false);
            auto host = expected;
            host.pending_batches = host_pending;
            activate(lent, host, std::move(proceed));
        };
    };
    Program::Restricted waits;
    if (restricted)
        waits = checked(std::move(restricted));
    server.start(std::move(arguments), profile->writer, checked(std::move(activate)),
                 std::move(done), std::move(waits));
}

inline std::optional<rule_chain_state::ChainStoreLimits>
production_chain_limits(const SqliteWriter &writer) {
    auto opened = detail::IntakeRecoveryWriterAccess::limits(writer);
    if (!opened || !covers_writer(*opened, production_profile.writer))
        return std::nullopt;
    return rule_chain_state::ChainStoreLimits{};
}

// Local lanes also run without a Host reservation. Only the compiled chain envelope
// is qualified here. Notice thresholds do not enforce a capacity.
inline bool
provider_limits_qualified(const SqliteWriter &writer,
                          const std::optional<rule_chain_state::ChainStoreLimits> &chain) {
    auto opened = detail::IntakeRecoveryWriterAccess::limits(writer);
    if (!opened || !chain || !covers_work(*opened, production_profile.writer))
        return false;
    const rule_chain_state::ChainStoreLimits approved{};
    const auto &a = chain->profile;
    const auto &b = approved.profile;
    return a.maximum.maximum_depth == b.maximum.maximum_depth &&
           a.maximum.maximum_generated_events == b.maximum.maximum_generated_events &&
           a.active_roots == b.active_roots && a.pending_events == b.pending_events &&
           a.owned_bytes == b.owned_bytes &&
           chain->configuration_bytes == approved.configuration_bytes &&
           chain->capture_bytes == approved.capture_bytes &&
           chain->pass_bytes == approved.pass_bytes;
}
} // namespace subathon::server::program
