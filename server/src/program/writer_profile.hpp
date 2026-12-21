// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "program.hpp"
#include <string_view>
#include <subathon/server/rule_chain_state.hpp>

namespace subathon::server::program {
struct WriterProfile {
    StorageLimits writer;
    std::string_view provenance;
};

// #889 tests-stage seams. No production admission until the profile is implemented.
inline std::optional<WriterProfile> production_writer_profile() { return std::nullopt; }

using ProductionActivation =
    std::function<void(const Program::Bound &, StorageLimits host, std::function<void(bool)>)>;

inline void start_production(Program &, QStringList, std::optional<WriterProfile>,
                             ProductionActivation, std::function<void(Startup)> done) {
    done({});
}

inline std::optional<rule_chain_state::ChainStoreLimits>
production_chain_limits(const SqliteWriter &) {
    return std::nullopt;
}
} // namespace subathon::server::program
