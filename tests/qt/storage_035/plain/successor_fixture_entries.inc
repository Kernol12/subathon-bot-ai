// SPDX-License-Identifier: GPL-3.0-or-later
// #738: the plain list, catalog format 1 without entries, for the suites on stores of versions 1 to
// 23 and of the generic migration runner. sqlite_successor_entries.cpp includes it in place of
// the shipped literals (K18 of sqlite-successor-catalog-v1.md); the program never sees it. The
// limits are the empty list's values of §§4 and 5.
namespace subathon::server::detail {
namespace {
const SuccessorCatalog &fixture_successor_catalog() noexcept {
    static constexpr SuccessorCatalog catalog{{},
                                              {{23, 55, 294, 2'073'591}, {12, 187, 640, 700'312}}};
    return catalog;
}
} // namespace
} // namespace subathon::server::detail
