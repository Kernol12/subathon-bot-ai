// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <sys/stat.h>

// Opens an encrypted backup offline with the owner's recovery key (#1850, CRYPTO-02, contract
// revision 1, #326 decision 326.2). Linux x86-64.
//
//   subathon-server check-backup ARCHIVE --recovery-key FILE
//
// main.cpp calls it before Qt sees the arguments. It needs no server, installation, network,
// environment value or standard input, and it writes no file. backup_envelope.hpp and
// backup_make.hpp define the archive, backup_key.hpp defines the key file.
//
// Each path may be relative or lead through a link. Only the opened file counts: it must be a
// regular file. The key file must also belong to the caller and give the group and others no
// rights.
//
// Exit code 0: the key opens the whole archive and it names no missing part. 2: it opens, but it
// names one. 1: one fixed line on standard error. A failed output can leave a part of the result.
// Text goes into a regular file only if that file is known to be neither the archive nor the key
// file, so it does not after wrong arguments or a failed look at one of them. A path that does not
// exist names no file. Directly before a result both open files are looked at again: a changed size
// or time refuses the archive or the key file. No code tells anything about the database inside,
// except that it has the declared size, or about who made the archive.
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
} // namespace subathon::server::program
