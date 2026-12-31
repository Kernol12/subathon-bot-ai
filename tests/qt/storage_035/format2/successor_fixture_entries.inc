// SPDX-License-Identifier: GPL-3.0-or-later
// #738: the fixture list of server_storage_035_format_2, a catalog of format 2 whose first step is
// its own first entry. sqlite_successor_entries.cpp includes it in place of its production
// literals (K18 of sqlite-successor-catalog-v1.md).
#include "format2_literals.hpp"

namespace subathon::server::detail {
namespace {
const SuccessorCatalog &fixture_successor_catalog() noexcept {
    static constexpr SuccessorCatalog catalog{storage_035_format2::steps,
                                              {{3, 32, 8, 2'945}, {17, 196, 28, 7'188}},
                                              SuccessorAllowance{21, 196, 16, 3'617},
                                              2};
    return catalog;
}
} // namespace
} // namespace subathon::server::detail
