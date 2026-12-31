// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>
#include <optional>
#include <string>
#include <subathon/server/sqlite_account_sessions.hpp>

// A restored copy starts in Recovery review (docs/contracts/storage-007-restore-v1.md). The restore
// command (#326) runs the transaction. The server and check-backup recognise the waiting copy.
namespace subathon::server::program {
// The fixed lines. None of them names a path.
inline constexpr auto restore_unfinished = "Restored copy unfinished.";
inline constexpr auto restore_wrong_folder = "Restored copy in wrong folder.";
inline constexpr auto restore_waiting = "Restored copy requires Recovery review.";

// What the name of the real folder of `database` says. The file and its folder may be missing.
struct RestoreFolder {
    enum class Kind { ordinary, unfinished, restored } kind = Kind::ordinary;
    QByteArray restore_ref; // The 32 bytes in the name of a `restored` folder.
};
[[nodiscard]] RestoreFolder restore_folder(const QString &database);

// The newest row of subathon_restores.
struct RestoreRow {
    qint64 ordinal;
    QByteArray restore_ref;
    qint64 restored_utc_ms;
    QByteArray highest_receipt; // Eight bytes, big endian. Empty: the copy has no receipts.
    qint64 highest_group;       // 0: the copy has no milestone groups.
    bool decided;
    bool open; // Its marker exists and nothing has cleared it.
    // Only a decision clears the marker. A newest row like this is damaged.
    [[nodiscard]] bool contradicts_itself() const { return !decided && !open; }
    bool operator==(const RestoreRow &) const = default;
};
// Absent without a row. It throws if the store is not release 1, v36, v37 or v38 or the row cannot
// be read.
[[nodiscard]] std::optional<RestoreRow> newest_restore(const SqliteWorkSession &session);

// #1877, §8. Whether the newest row holds the decision for `restore_ref` in its exact form, its
// marker the same clearance, and no marker is open. An older row may be undecided.
[[nodiscard]] bool restore_decided(const SqliteWorkSession &session, const QByteArray &restore_ref);
// Writes the decision of `account` for the 32 bytes of `revision` into the newest row, which the
// caller has found waiting, and clears every open marker with it. It returns the decision, or
// throws if restore_decided does not prove it.
[[nodiscard]] QByteArray decide_restore(const SqliteWorkSession &session,
                                        const QByteArray &restore_ref, const QByteArray &revision,
                                        const std::string &account, qint64 utc_ms);

// What the caller has checked in the copy. The transaction compares all of it.
struct RestoreFacts {
    StoredInstallationFacts installation;
    std::optional<RestoreRow> newest;
    QByteArray highest_receipt; // As in RestoreRow.
    qint64 highest_group;
};
// Absent if the copy does not hold exactly this installation. It throws on damaged data.
[[nodiscard]] std::optional<RestoreFacts> restore_facts(const SqliteWorkSession &session,
                                                        const std::string &installation);

struct RestoreMark {
    QByteArray restore_ref; // The 32 bytes of R. All three are fresh random values.
    std::string epoch, revision;
    std::optional<qint64> utc_ms; // Now. Without a time nothing is restored.
};
// One transaction on an idle writer that has the unfinished copy for itself: a new sign-in epoch,
// the open marker and the waiting row. It refuses a newest row that contradicts itself. True only
// after its normal, acknowledged commit. Only then may the caller publish the copy. After false it
// leaves the folder unfinished and starts again from the archive.
[[nodiscard]] bool mark_restored(SqliteWriter &writer, const RestoreFacts &expected,
                                 const RestoreMark &mark);
} // namespace subathon::server::program
