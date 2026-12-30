// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <string>
#include <subathon/core/historical_display.hpp>
#include <subathon/server/sqlite_writer.hpp>
#include <variant>
#include <vector>

// #1574, sqlite-historical-display-v1.md §§3-4: the fetched rates of past days, one batch per key.
namespace subathon::server {
struct HistoryDayKey {
    QByteArray installation;
    std::string provider;
    std::string configuration; // One version of the currency list.
    core::DisplayDay requested_day;
};
struct HistoryDayGroup {
    core::DisplayDay returned_day;
    core::FetchedRateObservation observation;
};
// One whole successful reply. Owns its values, a HistoricalOffer borrows from it.
struct HistoryDayBatch {
    std::vector<std::string> quotes; // Every admitted code, sorted.
    std::vector<std::string> omitted;
    std::vector<HistoryDayGroup> groups; // Source order.
};

enum class HistoryDayRefusal {
    invalid,
    conflict, // The key already holds other bytes, which stay.
    corrupt,
    limit,
    unavailable, // Not the exact v33, v34, v35, v36, v37 or v38 head or not the bound installation.
    feature_not_implemented
};
struct HistoryDayMissing {};
using HistoryDayFound = std::variant<HistoryDayMissing, HistoryDayBatch, HistoryDayRefusal>;
enum class HistoryDayStored { staged, identical };
using HistoryDayStoreResult = std::variant<HistoryDayStored, HistoryDayRefusal>;

// Both run on the caller's active session and never commit. A SqliteWorkFailure passes through.
// Only the owner of the fetch stores a batch, after a successful historical reply.
[[nodiscard]] HistoryDayFound find_history_day(const SqliteWorkSession &, const HistoryDayKey &);
[[nodiscard]] HistoryDayStoreResult store_history_day(const SqliteWorkSession &,
                                                      const HistoryDayKey &, core::DisplayDay today,
                                                      const HistoryDayBatch &);
} // namespace subathon::server
