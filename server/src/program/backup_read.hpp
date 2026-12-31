// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <sys/stat.h>

// Opens an encrypted backup offline with the owner's recovery key and checks the database inside
// (#1850, #1871, CRYPTO-02, #326 decision 326.2, #1871 decision 1871.1). Contract revision 2 of the
// command, revision 1 of read_backup. Linux x86-64.
//
//   subathon-server check-backup ARCHIVE --recovery-key FILE
//
// main.cpp calls it before Qt sees the arguments. It needs no server, installation, network or
// standard input. It never changes the two files. The command creates the temporary copy below. Its
// only explicit environment input is TMPDIR. Qt may consult other variables. backup_envelope.hpp
// and backup_make.hpp define the archive, backup_key.hpp defines the key file.
//
// Each path may be relative or lead through a link. Only the opened file counts: it must be a
// regular file. The key file must also belong to the caller and give the group and others no
// rights.
//
// Nothing inside counts before the key has opened the whole archive. Until then the database goes
// unread into a private copy: a new folder subathon-check-<random>, 0700, with one file, 0600, in
// TMPDIR or else /tmp. Every folder above must belong to root or to the caller, must not be a link,
// and gives neither the group nor others the right to write, unless it is a sticky folder of root.
// The configuration stays in memory and the credential key in protected memory. If the archive
// names a missing part, the inside is not checked. Otherwise the command opens the copy, removes it
// with its folder at once, disables SQL writes, and only then checks through the open file: the
// exact catalog of this program, integrity and foreign keys, the installation, the configuration in
// effect with its saved sections, the state and the clock, and that the key in the backup opens
// every saved credential. It replays nothing.
//
// SIGINT, SIGTERM and SIGHUP end the command while the copy exists, but only after its removal. A
// signal that was ignored stays ignored. After the removal each has its earlier effect. A hard kill
// can leave the copy only before that. No later run touches it.
//
// Exit code 0: the key opens the archive, it names no missing part, and the database inside passed
// every check. 2: it opens, but it names a missing part. 1: one fixed line on standard error, also
// for a database that fails a check, of an older or newer version of this program, a temporary copy
// that cannot be made, and an interruption. If the copy cannot be removed, only that is said,
// whatever else happened. A failed output can leave a part of the result.
// Text goes into a regular file only if that file is known to be neither the archive nor the key
// file, so it does not after wrong arguments or a failed look at one of them. A path that does not
// exist names no file. Before read_backup returns opened, it rechecks the archive then the key for
// size, modification time and status change time. A change refuses that file. The command may still
// have to check the database before printing. No code tells anything about who made the archive.
namespace subathon::server::program {
[[nodiscard]] int run_check_backup(int argc, char **argv);

enum class BackupSection { configuration, credential_key, database };
// Gets each section of the archive in pieces of any size, in the order of the file. A section that
// is absent gives no call. A piece is borrowed for the call. All of it counts for nothing before
// read_backup returns `opened`: on every other result the receiver discards its provisional work.
// It protects and wipes every copy of the credential key that it makes. False or an exception ends
// the reading with `stopped`.
using BackupTake = std::function<bool(BackupSection, std::span<const unsigned char>)>;

enum class BackupReadStatus {
    opened,
    // The archive cannot be opened or read, is no regular file, or changed before the result.
    archive_file,
    // The same for the key file, or key_file_refused, or it holds no recovery key. If both files
    // are wrong at the same look, the result names the archive.
    key_file,
    crypto_unavailable,
    other_recipient, // Only a hint, as in backup_envelope.hpp.
    unsupported,
    limit,
    damaged, // Also a wrong secret key.
    stopped,
};
struct BackupRead {
    BackupReadStatus status;
    bool configuration_missing = false; // This and `unopened` count only with `opened`.
    std::uint64_t unopened = 0;         // Saved credentials that do not open.
    // The archive and the key file, so that the caller can keep its output away from them.
    std::array<struct stat, 2> inputs{};
    bool inputs_known = false; // Every path leads to the file in `inputs` or to no file.
};
// Whether the opened key file is no regular file, belongs to another user than `caller` or gives
// the group or others a right. read_backup asks it for the effective user.
[[nodiscard]] bool key_file_refused(const struct stat &key_info, uid_t caller);
// The recovery key is erased and both files are closed before this returns.
[[nodiscard]] BackupRead read_backup(const char *archive, const char *key, const BackupTake &take);

// For check-backup and restore. The line for a refusal of the reader.
[[nodiscard]] const char *backup_refusal(BackupReadStatus status);
// Writes all of `text` without a buffer, but nothing into one of the two files or into a regular
// file that could be one of them.
bool print_safely(int fd, std::string_view text, const BackupRead &read);

// Tests can observe the steps. Production calls this overload with an empty observer. Arguments and
// environment cannot install one.
namespace testing {
enum class BackupCheckStep {
    wrote,   // The first successful write into the copy of the database.
    open,    // Directly before the copy is opened for the check.
    inspect, // Directly before the first SQL statement on the image.
};
struct BackupCheckSetup {
    int out, err; // Used in place of standard output and standard error. They stay open.
    std::function<void(BackupCheckStep, const std::string &image)> at; // The path of the copy.
};
// Uses the QCoreApplication of the test if there is one.
[[nodiscard]] int run_check_backup(int argc, char **argv, const BackupCheckSetup &setup);
} // namespace testing
} // namespace subathon::server::program
