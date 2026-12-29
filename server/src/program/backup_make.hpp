// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QSet>
#include <vector>

class QDateTime;

// One encrypted backup (#1831, #1872, OPS-01, contract revision 3, decisions 322.10, 322.11,
// 1872.1, 1873.1 and 1959.1). Linux. The server may run or be stopped.
//
//   subathon-server make-backup --configuration FILE --database DB [--credential-key FILE]
//       [--kind manual|automatic|pre-upgrade --request ID [--keep K] [--every HOURS]]
//
// Without --kind it is a backup by hand without a record. ID is 32 lowercase hex digits. K is 1 to
// 365, by default 14, and only for automatic. The same request again gives the stored answer and
// changes nothing. If its archive is missing or was changed, it is refused. An ID with another
// request is refused. After a complete automatic copy the older ones beyond the newest K go
// (remove_surplus in backup_request.hpp). No other copy ever goes.
//
// --every HOURS, 1 to 8760 and only for automatic, lets a new request save only when a backup is
// due (backup_due below). Otherwise it ends with 0 and changes nothing. HOURS is no part of the
// request. Three lines then follow every output on standard output, also of a repeat and a failure:
//
//   backup.last_complete=<UTC>, or none
//   backup.last_failure=<UTC> failed, incomplete or pending, or none
//   backup.next_due=<UTC>
//
// All come from the records at the end of the call, in the order of their numbers. A fact is
// unknown if the lock or the list fails. They do not say that a file is still there or readable.
// Every call reads the UTC once, directly after it has the lock and before the capture. Decision,
// names, records and facts all use it.
//
// Revision 3 (#1959): for timing and all three facts, count automatic records for the same database
// file name and configuration and credential paths across every valid keep count. The exact request
// comparison for an ID still includes the count. A smaller limit removes nothing until a new
// complete automatic backup is safely recorded under that limit. Here K is the keep count at
// launch. Keep the newest K proven complete automatic archives of this store by record number.
// Leave all other kinds and every record.
//
// main.cpp calls it before Qt sees the arguments. It runs as the user of the service, never as
// root, in one thread. DB alone names the store. Its folder and every folder above must belong to
// root or to that user, and neither the group nor others may write to them. In that folder:
//
//   backups/                           0700, locked for the whole command
//   backups/stage/                     0700, the image before it is sealed (sqlite_snapshot.hpp)
//   backups/backup-<UTC>.sbke          0600, a complete backup, UTC as YYYYMMDDThhmmssZ
//   backups/backup-<UTC>-incomplete.sbke
//   backups/backup-<UTC>-<ID>[-incomplete].sbke   the same with --request
//   backups/requests/<ID>              0600, its record (backup_request.hpp), pending on the disk
//                                      before the capture, with the result before the output
//   backups/key-history                0600, one line per change of the public key: the UTC of the
//                                      first backup for it, a space, the SHA-256 over the 32 raw
//                                      bytes of the key as lowercase hex, and one LF.
//                                      Written before the backup gets its name: if that last step
//                                      fails, the line names a time without a backup
//   backups/.backup-<32 hex>.part      an unfinished file; the next call that is neither
//                                      a repeat nor skipped by --every removes it, or says that
//                                      it could not (#1842, decision 1842.1)
//
// Beside the file that DB leads to lies <DB>.lock, 0600, never removed or replaced. If this
// user can read and write it, owns it, and it is a regular file with one link, other rights are set
// back to 0600. Anything else there is refused (store_lock.hpp). A server holds it alone from
// before it opens the store until its writer has closed. A new pre-upgrade request takes it before
// its record and keeps it until the result is on the disk, so the fingerprint of a complete copy is
// that of a stopped store. Other backups do not touch it.
//
// A .sbke file is an SBKE version 1 envelope (backup_envelope.hpp). Its content is SBKP version 1.
// All numbers are unsigned and big-endian. Only a new version changes this layout.
//
//   Offset  Size  Field
//        0     4  ASCII "SBKP"
//        4     1  version, 1
//        5     1  configuration: 0 bound in the database, 1 included here, 2 unavailable
//        6     4  F, the size of the configuration file, 0 unless included, at most 262144
//       10     4  K, the number of credential keys, 0 or 1
//       14     8  saved credentials that do not open with the key
//       22     8  B, the size of the database
//       30     F  the exact configuration file, then K times 52 bytes SKP1, then B bytes SQLite
//
// The content is N = 30 + F + 52 * K + B bytes, at most 2^40 (max_content_size). It ends exactly
// after the database. A reader refuses a missing or a further byte.
//
// A backup is incomplete if a credential does not open or the configuration is unavailable.
//
// Exit code 0: complete, or skipped by --every with only the three lines above. 2: saved, but
// incomplete. Each saved backup prints "Saved backups/<name>." on standard output. A new incomplete
// backup names what is missing. A repeated incomplete request gives only the saved name and
// incomplete status before any --every lines. 1: one fixed reason on standard error and no new
// backup. The only exceptions are a failed flush of the folder after the rename and a failed save
// of the result in the record. Both name the file that stays, and nothing is removed. After a
// failed save a repeat follows the record that it finds, pending or with the result. A failed
// removal of older copies, or with code 0 or 2 of unfinished files, adds one line each on standard
// error and changes no exit code.
namespace subathon::server::program {
[[nodiscard]] int run_make_backup(int argc, char **argv);

// A folder on a path without links. Only root and this user can change where the path leads.
[[nodiscard]] bool safe_parents(QByteArray path);

// The decision of --every on the records of backups/requests, the largest number first. Only
// automatic ones with one of the request hashes count, in make-backup those of every keep count.
// The newest complete or incomplete one is due again after `hours`, and five minutes early is due
// too. Without one, or if it lies after `now`, a backup is due now.
struct BackupRecord;
struct BackupDue {
    bool due = false;
    QByteArray lines; // The three facts.
};
[[nodiscard]] BackupDue backup_due(const std::vector<BackupRecord> &newest_first,
                                   const QSet<QByteArray> &requests, int hours,
                                   const QDateTime &now);
// The same with one request hash.
[[nodiscard]] BackupDue backup_due(const std::vector<BackupRecord> &newest_first,
                                   const QByteArray &request, int hours, const QDateTime &now);
} // namespace subathon::server::program
