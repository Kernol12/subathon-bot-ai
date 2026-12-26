// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// One encrypted backup by hand (#1831, OPS-01, contract revision 1, #322 decisions 322.10 and
// 322.11). Linux. The server may run or be stopped.
//
//   subathon-server make-backup --configuration FILE --database DB [--credential-key FILE]
//
// main.cpp calls it before Qt sees the arguments. It runs as the user of the service, never as
// root, in one thread. DB alone names the store. Its folder and every folder above must belong to
// root or to that user, and neither the group nor others may write to them. In that folder:
//
//   backups/                           0700, locked for the whole command
//   backups/stage/                     0700, the image before it is sealed (sqlite_snapshot.hpp)
//   backups/backup-<UTC>.sbke          0600, a complete backup, UTC as YYYYMMDDThhmmssZ
//   backups/backup-<UTC>-incomplete.sbke
//   backups/key-history                0600, one line per change of the public key: the UTC of the
//                                      first backup for it, a space, the SHA-256 over the 32 raw
//                                      bytes of the key as lowercase hex, and one LF.
//                                      Written before the backup gets its name: if that last step
//                                      fails, the line names a time without a backup
//   backups/.backup-<32 hex>.part      an unfinished file; the next command removes it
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
// Exit code 0: complete. 2: saved, but incomplete. Both print "Saved backups/<name>." and what is
// missing on standard output. 1: one fixed reason on standard error and no new backup. The only
// exception is a failed flush of the folder after the rename, which names the file that stays.
namespace subathon::server::program {
[[nodiscard]] int run_make_backup(int argc, char **argv);
} // namespace subathon::server::program
