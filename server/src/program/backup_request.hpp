// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArrayList>
#include <QString>
#include <optional>
#include <vector>

// The record of one identified request of make-backup (#1872, OPS-01, decision 1872.1), format 1.
// It lies in backups/requests/<ID>, a file 0600 in a folder 0700, and is read and written only
// under the lock of backups. Files with any other name are left by a stop during a save. They are
// ignored and stay. A record is at most 1024 bytes of ASCII. Each line ends with one LF:
//
//   1, the ID, the number, the kind, the request hash, the UTC as YYYYMMDDThhmmssZ, the result
//   failed: the line that was printed, without its LF
//   complete and incomplete: the name of the archive, its size, its SHA-256, the store hash
//   a complete pre-upgrade copy also: the SHA-256 of the database file, then of its -wal file or
//   "-" if that is missing or empty, both read after the capture has closed the database
//   last: the SHA-256 of all bytes before this line
//
// The result is pending, failed, complete or incomplete. Pending adds nothing. Hashes are 64
// lowercase hex digits. Numbers are decimal without a leading zero. The number is one more than the
// largest one of all readable records, from 1. It gives the order, not the clock.
//
// Each hash of values is the SHA-256 over all of them, each as its size in 4 bytes, big-endian, and
// its exact bytes. The request hash covers the kind, K (empty unless automatic), the file name of
// the database, and the paths of the configuration and of the credential key as given (empty if
// left out). The store hash covers the installation and the file name of the database.
namespace subathon::server::program {
// Every reason for a request to fail after its record is pending.
namespace failure {
constexpr auto unsafe_backups = "The folder backups beside the database is not safe. It and its "
                                "folder stage must belong to you with mode 0700.\n";
constexpr auto too_large = "The database is too large for one backup.\n";
constexpr auto no_crypto = "Could not use the encryption library or protected memory.\n";
constexpr auto not_saved = "Could not save the backup. Check the free space.\n";
constexpr auto busy = "The database is busy. Try again.\n";
constexpr auto bad_database = "The database cannot be backed up. It is damaged or belongs to "
                              "another version of the server.\n";
constexpr auto bad_recipient =
    "No backup can be made for the saved public key. Make a new backup key.\n";
constexpr auto unknown = "Could not make the backup.\n";
constexpr const char *all[]{unsafe_backups, too_large,    no_crypto,     not_saved,
                            busy,           bad_database, bad_recipient, unknown};
} // namespace failure

struct BackupRecord {
    QByteArray id;
    quint64 number = 0;
    QByteArray kind, request, utc, result;
    QByteArray failure;        // failed, without its LF
    quint64 bytes = 0;         // From here on: complete and incomplete.
    QByteArray archive, store; // Hashes, as the two below.
    QByteArray database, wal;  // A complete pre-upgrade copy.

    [[nodiscard]] QByteArray name() const; // backup-<UTC>-<ID>[-incomplete].sbke
    [[nodiscard]] QByteArray text() const; // The whole file.
};
// YYYYMMDDThhmmssZ with a date and a time that exist.
[[nodiscard]] bool is_utc(const QByteArray &text);
[[nodiscard]] QByteArray hash_values(const QByteArrayList &values);
// The rest of an open file and the number of its bytes, or nothing after a failed read.
struct FileHash {
    QByteArray sha256;
    quint64 bytes = 0;
};
[[nodiscard]] std::optional<FileHash> hash_file(int fd);

enum class RecordRead { missing, damaged, sound };
[[nodiscard]] RecordRead read_record(int requests, const QByteArray &id, BackupRecord &into);
// Every sound record, the largest number first. Throws if the folder cannot be listed.
[[nodiscard]] std::vector<BackupRecord> read_records(int requests, const QString &path);

// The archive of a complete or incomplete record is a regular file of this user directly in
// backups, 0600, with one link, and has the size and the bytes of the record. Follows no link.
[[nodiscard]] bool proven(int backups, const BackupRecord &record);
// Keeps the newest `keep` proven archives of complete automatic copies of this store and removes
// every further proven one. All others neither count nor go, and every record stays. It reads no
// archive if there are at most `keep` such records. False: a removal failed or may not last.
[[nodiscard]] bool remove_surplus(int backups, const std::vector<BackupRecord> &newest_first,
                                  const QByteArray &store, int keep) noexcept;
// Removes the unfinished files .backup-<32 hex>.part of this user directly in backups, under its
// lock. They hold only encrypted bytes. False: the folder could not be listed to its end, or such
// a name could not be looked up or removed. The others are still tried.
[[nodiscard]] bool remove_unfinished(int backups, const QString &path) noexcept;
} // namespace subathon::server::program
