// SPDX-License-Identifier: GPL-3.0-or-later
#include "restore.hpp"

namespace subathon::server::program {
RestoreFolder restore_folder(const QString &) { return {}; }
std::optional<RestoreRow> newest_restore(const SqliteWorkSession &) { return {}; }
std::optional<RestoreFacts> restore_facts(const SqliteWorkSession &, const std::string &) {
    return {};
}
bool mark_restored(SqliteWriter &, const RestoreFacts &, const RestoreMark &) { return false; }
} // namespace subathon::server::program
