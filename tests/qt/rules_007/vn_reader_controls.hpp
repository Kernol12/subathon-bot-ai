// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-007 (#776) tests PR 2b (776.68): the #941 reader controls R3 and R7-R13 at fixture vN on
// STORAGE-036's populated stores (storage_036/reader_stores.hpp), in their own translation unit
// so those fixture headers stay apart from the RULES-007 fixture.
#include <cstddef>
#include <string>
#include <vector>

namespace rules_007 {
// "<#941 reader>: <STORAGE-036 entry or R3 read>", in row order.
std::vector<std::string> vn_reader_rows();
// Runs row `index` on a copy of its base's S23 store advanced to fixture vN (v23 + 1, L2)
// through the #943 admission. Throws std::exception at the first unmet expectation.
void run_vn_reader_row(std::size_t index);
} // namespace rules_007
