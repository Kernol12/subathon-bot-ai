// SPDX-License-Identifier: GPL-3.0-or-later
// Tests-stage stub (776.89), compiled only into the test targets that run the K19 witness
// controls. Part (a)'s implementation defines verified_rules007 in sqlite_writer.cpp and removes
// this file from every target.
#include "sqlite_migration_inspection.hpp"

namespace subathon::server::detail {
bool CatalogWriterAccess::verified_rules007(const SqliteWorkSession &) { return false; }
} // namespace subathon::server::detail
