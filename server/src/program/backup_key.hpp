// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <limits>
#include <string>
#include <sys/types.h>

// `subathon-server make-backup-key`: the owner's backup recovery file (#1609, CRYPTO-02, contract
// revision 1, #322 comment 8014677550). Linux x86-64. main.cpp calls it before Qt sees the
// arguments. It needs no server, installation, network, environment value or standard input.
//
// It makes a new Curve25519 pair and saves it as "backup-recovery.key" in the current folder. The
// file has exactly 69 bytes and must stay readable from the first merge on:
//
//   Offset  Size  Field
//        0     4  ASCII "SBKR"
//        4     1  version, 1
//        5    32  raw public key
//       37    32  raw secret key
//
// The file has no passphrase. Whoever has it can open the backups made for it, and without it
// nobody can. It is no account recovery code and no credential key.
//
// Success is exit code 0, an empty standard error and two lines on standard output. <check> is the
// start of the SHA-256 of the raw public key, which is also the start of the key's identifier in
// the encrypted backup file (backup_envelope.hpp).
//
//   Saved backup-recovery.key. Keep it private and save a copy offline.
//   Public key for the server: SBK1-<public key, 64 lowercase hex digits>-<check, 8 digits>
//
// Every failure is exit code 1 with one line on standard error and nothing on standard output,
// except that M can leave a part of the success text there. The first cause decides the line, and
// K replaces the line of any cause before the rename. If standard error is the file that
// backup-recovery.key leads to, the line is left out, because it would overwrite the key.
//
//   C  Run subathon-server make-backup-key with no other arguments.
//        There is any argument after the command.
//   D  Use a folder of your own that nobody else can write to, on a Linux file system, and do not
//      run as root.
//        The caller is root or its real and effective user differ, it does not own the folder, or
//        the group or others may write to the folder. Or the new file does not keep mode 0600,
//        which includes EPERM when the mode is set.
//   E  backup-recovery.key already exists. Nothing was replaced.
//        Any entry has the name, a dangling link too, at the check or at the rename.
//   G  Could not create a secure backup key.
//        libsodium, guarded memory, the key pair or the hash is not available.
//   I  The disk is full. No key was saved.
//        ENOSPC or EDQUOT from create, write, sync_file, close or rename.
//   J  Could not save the backup key.
//        Any other failure up to and including the rename.
//   K  A temporary key file may remain. Keep this folder private.
//        The new file could not be removed after a failure, or its name now means another file,
//        which stays.
//   L  Could not confirm the save. Keep backup-recovery.key and check it before use.
//        The folder sync after the rename failed. The complete file stays.
//   M  The key was saved. Could not show its public key.
//        Standard output failed or is closed. The complete file stays.
//
// The pair exists only in one 69-byte credential_detail::GuardedBytes, which is locked before use
// and erased and freed on every exit, and in the file. The new file gets the name ".backup-key-"
// with an unpredictable part and is created with mode 0600 at most. It stays empty until its kind,
// link count, owner and mode are checked. A crash can leave it behind. No later run touches it.
namespace subathon::server::program {
[[nodiscard]] int run_backup_key(int argc);

// The layout of the file above. backup_read.cpp reads it.
namespace recovery_file {
inline constexpr std::array<unsigned char, 5> mark{'S', 'B', 'K', 'R', 1};
inline constexpr std::size_t key_size = 32;
inline constexpr std::size_t secret_offset = mark.size() + key_size;
inline constexpr std::size_t file_size = secret_offset + key_size;
} // namespace recovery_file

// For tests only: makes a chosen call fail and shows when it happens. No product code uses it, and
// no argument or environment value reaches it.
namespace testing {
// The calls of a successful run in this order. `write` repeats until every byte is taken.
enum class BackupKeyStep {
    open_folder,
    inspect_folder,
    inspect_target,
    generate,
    hash,
    create,
    secure,          // Sets mode 0600.
    inspect_scratch, // Reads the kind, link count, owner and mode of the new file.
    write,
    sync_file,
    close,
    rename,
    sync_folder,
    // Not part of a successful run: removes the new file after a failure before the rename.
    remove_scratch,
};
struct BackupKeyFault {
    int error = 0; // Not 0: the call is not made and fails with this errno. `close` still closes.
    std::size_t at_most = std::numeric_limits<std::size_t>::max(); // `write` takes no more bytes.
};
struct BackupKeySetup {
    uid_t real_user, effective_user;
    int out, err; // Used in place of standard output and standard error. They stay open.
    // Called before each step. `scratch` is the name of the new file, empty before `create`.
    std::function<BackupKeyFault(BackupKeyStep, const std::string &scratch)> before;
};
[[nodiscard]] int run_backup_key(int argc, const BackupKeySetup &setup);
} // namespace testing
} // namespace subathon::server::program
