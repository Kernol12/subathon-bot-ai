// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sqlite_migration_inspection.hpp"

namespace subathon::server::detail {

// True when this session's writer verified a sealed head, a release or one of the predecessors 22
// and 23 of format 1, whose reader-visible schema is the v21 schema plus additive objects. The
// readers that know only steps up to 21 (STORAGE-036, #867) then take their v21 branch and skip
// only their head-dependent history reads; every probe and schema check of that branch still runs.
// A step appends only its own exact head here, in its own change. Never a range. It costs no SQL.
[[nodiscard]] inline bool routed_successor(const SqliteWorkSession &session) {
    return CatalogWriterAccess::verified_release(session) ||
           CatalogWriterAccess::verified_v22(session) || CatalogWriterAccess::verified_v23(session);
}

// RATES-016 (rate-sync-codecs-v1.md §4): true exactly when this session's writer verified a
// release, which holds subathon_rate_sync_publication_occurrences. Below it the sync format IDs
// stay unknown. Never a range. It costs no SQL.
[[nodiscard]] inline bool rate_sync_relation(const SqliteWorkSession &session) {
    return CatalogWriterAccess::verified_release(session);
}

} // namespace subathon::server::detail
