// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sqlite_migration_inspection.hpp"

namespace subathon::server::detail {

// True when this session's writer verified a sealed successor head whose
// reader-visible schema is the v21 schema plus additive objects. The readers
// that know only steps up to 21 (STORAGE-036, #867) then take their v21 branch
// and skip only their head-dependent history reads; every probe and schema
// check of that branch still runs. A step appends only its own exact head
// here, in its own change. Never a range. It costs no SQL.
[[nodiscard]] inline bool routed_successor(const SqliteWorkSession &session) {
    return CatalogWriterAccess::verified_release(session) ||
           CatalogWriterAccess::verified_v22(session) ||
           CatalogWriterAccess::verified_v23(session) ||
           CatalogWriterAccess::verified_v24(session) ||
           CatalogWriterAccess::verified_rules007(session) ||
           CatalogWriterAccess::verified_v26(session) ||
           CatalogWriterAccess::verified_v27(session) ||
           CatalogWriterAccess::verified_v28(session) ||
           CatalogWriterAccess::verified_v29(session) ||
           CatalogWriterAccess::verified_v30(session) ||
           CatalogWriterAccess::verified_v31(session) ||
           CatalogWriterAccess::verified_v32(session) ||
           CatalogWriterAccess::verified_v33(session) ||
           CatalogWriterAccess::verified_v34(session) ||
           CatalogWriterAccess::verified_v35(session) ||
           CatalogWriterAccess::verified_v36(session) ||
           CatalogWriterAccess::verified_v37(session) || CatalogWriterAccess::verified_v38(session);
}

// RATES-016 (rate-sync-codecs-v1.md §4): true exactly when this session's writer verified a
// sealed head that holds subathon_rate_sync_publication_occurrences: the v24 entry that adds it
// and the RULES-007 (v25) and ACCT-012 (v26) entries, which keep it (I016A-1). Below them the
// sync format IDs stay unknown. A later step that keeps the relation appends its own exact head
// here in its own change. The v27, v28, v29, v30, v31, v32, v33, v34, v35, v36, v37 and v38 entries
// retain it. Never a range. It costs no SQL.
[[nodiscard]] inline bool rate_sync_relation(const SqliteWorkSession &session) {
    return CatalogWriterAccess::verified_release(session) ||
           CatalogWriterAccess::verified_v24(session) ||
           CatalogWriterAccess::verified_rules007(session) ||
           CatalogWriterAccess::verified_v26(session) ||
           CatalogWriterAccess::verified_v27(session) ||
           CatalogWriterAccess::verified_v28(session) ||
           CatalogWriterAccess::verified_v29(session) ||
           CatalogWriterAccess::verified_v30(session) ||
           CatalogWriterAccess::verified_v31(session) ||
           CatalogWriterAccess::verified_v32(session) ||
           CatalogWriterAccess::verified_v33(session) ||
           CatalogWriterAccess::verified_v34(session) ||
           CatalogWriterAccess::verified_v35(session) ||
           CatalogWriterAccess::verified_v36(session) ||
           CatalogWriterAccess::verified_v37(session) || CatalogWriterAccess::verified_v38(session);
}

} // namespace subathon::server::detail
