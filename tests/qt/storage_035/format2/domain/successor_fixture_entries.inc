// SPDX-License-Identifier: GPL-3.0-or-later
// #738: the domain list of server_api_009a_restore_domain and server_api_009a_domain_program.
// sqlite_successor_entries.cpp includes it only with SUBATHON_SUCCESSOR_DOMAIN_LIST and gives it
// its own first entry (K23 of sqlite-successor-catalog-v1.md).
#include "../domain.hpp"

namespace subathon::server::detail {
namespace {
// The heads that verified_release accepts here, each pinned apart from the entries.
constexpr SuccessorIdentity domain_releases[]{
    release_v1_identity,
    {2, "fixture-domain-two", "143a2e9348b39c6b5e9ec1934bac734b64d148ad4922dcf63cdab857e42380d7"},
    {3, "fixture-domain-three",
     "c2e453f790d0a6954ca53f75c0723e942e404c62a4a7ab541926a7e2caff3a74"}};

const SuccessorCatalog &domain_catalog(const SuccessorEntry &release) {
    static const storage_035_domain::Domain domain(release);
    static const SuccessorCatalog catalog = [] {
        auto list = domain.list();
        list.releases = domain_releases;
        return list;
    }();
    return catalog;
}
} // namespace
} // namespace subathon::server::detail
