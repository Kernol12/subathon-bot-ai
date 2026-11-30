// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-007 (#776) tests PR 2b, #941 R3 (776.72 (a)): the STORAGE-021 v23 owning-port sequence
// replayed at fixture vN, in its own translation unit so storage_021/owning_port_fixture.hpp
// stays apart from the RULES-007 fixture. The v22 donor comes from STORAGE_021_DONOR.
#include <cstddef>
#include <string>
#include <vector>

namespace rules_007 {
// "R3 <owning port>", in row order.
std::vector<std::string> vn_owning_port_rows();
// Runs row `index`'s reads, each on a fresh copy of its seeded store advanced to fixture vN.
// Throws std::exception at the first unmet expectation, naming the read.
void run_vn_owning_port_row(std::size_t index);
} // namespace rules_007
