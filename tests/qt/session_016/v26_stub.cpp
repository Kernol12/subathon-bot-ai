// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) tests PR1: test-only placeholders for the v26 seam, compiled only into the
// SESSION-016 test target (the RULES-007 stub pattern). They answer failing values: no head is
// the v26 head, and the identity carries no digest. The implementation defines both in
// server/src (sqlite_writer.cpp, sqlite_successor_catalog.hpp) and removes this file.
#include "sqlite_migration_inspection.hpp"
#include "sqlite_successor_catalog.hpp"

namespace subathon::server::detail {
const SuccessorIdentity credential_removal_v26_identity{26, "provider-credential-removal-v1", ""};

bool CatalogWriterAccess::verified_v26(const SqliteWorkSession &) { return false; }
} // namespace subathon::server::detail
