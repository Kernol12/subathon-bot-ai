// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_history_day.hpp"

// Inert until the implementation commit of #1574.
namespace subathon::server {
HistoryDayFound find_history_day(const SqliteWorkSession &, const HistoryDayKey &) {
    return HistoryDayRefusal::feature_not_implemented;
}
HistoryDayStoreResult store_history_day(const SqliteWorkSession &, const HistoryDayKey &,
                                        core::DisplayDay, const HistoryDayBatch &) {
    return HistoryDayRefusal::feature_not_implemented;
}
} // namespace subathon::server
