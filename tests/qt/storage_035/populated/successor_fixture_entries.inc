// SPDX-License-Identifier: GPL-3.0-or-later
// #738: the populated list of server_storage_035_fixture (K18 of sqlite-successor-catalog-v1.md).
// fixture_main.cpp prepares it, because reading the frozen objects can fail.
#include "list.hpp"

namespace subathon::server::detail {
namespace {
const SuccessorCatalog &fixture_successor_catalog() noexcept {
    static constexpr SuccessorCatalog unprepared{};
    return storage_035_populated::prepared ? *storage_035_populated::prepared : unprepared;
}
} // namespace
} // namespace subathon::server::detail
