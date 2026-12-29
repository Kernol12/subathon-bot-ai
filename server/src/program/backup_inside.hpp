// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "restore.hpp"

#include <QByteArray>
#include <QString>
#include <functional>
#include <span>
#include <subathon/server/sqlite_migrations.hpp>

// The check of the database inside an encrypted backup (#1871, contract in backup_read.hpp).
namespace subathon::server::program {
struct BackupInside {
    QString image; // A private file that nobody else changes, with exactly `bytes` bytes.
    qint64 bytes;
    QByteArray configuration;           // The included file, or empty.
    std::span<const unsigned char> key; // The SKP1 file in protected memory, or empty.
    // Runs once after a successful open and before image SQL. SQLite may already have read the
    // header. It may remove the file. False ends the check.
    std::function<bool()> opened;
    bool restore = false; // For the restore only (restore_operation.hpp): asks for RestoreInside.
};
// What a restore needs from the checked database.
struct RestoreInside {
    RestoreFacts facts;
    QByteArray configuration; // The exact file in effect.
    bool owner;               // Somebody can end the review.
};
// Needs a QCoreApplication. `none`: every check passed. `unsupported_version`: the database is of
// another version of this program. Everything else: something inside is wrong or cannot be read.
// The caller has authenticated all of it. `no_crypto` then says that a credential did not open only
// because the encryption library or protected memory failed.
struct BackupInsideResult {
    MigrationReason reason;
    bool no_crypto = false;
    // With `none`: the newest restore of the database is still undecided (restore.hpp).
    bool waits_for_review = false;
    std::optional<RestoreInside> restore{}; // With `none`, if it was asked for.
};
[[nodiscard]] BackupInsideResult check_inside(const BackupInside &backup);
} // namespace subathon::server::program
