// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArrayList>
#include <QString>
#include <array>
#include <optional>
#include <string>
#include <sys/types.h>

// The public half of the owner's backup key on the server (#1646, CRYPTO-02, contract revision 2,
// #1646 comment 8035408708). Linux. backup_key.hpp makes the pair. Its public text is
// SBK1-<public key, 64 lowercase hex digits>-<check, the first 8 of its SHA-256>.
//
//   subathon-server set-backup-key --configuration FILE SBK1-... [--replace SBK1-...]
//
// main.cpp calls the command before Qt sees the arguments. It starts no service and may run while
// the server runs. It saves the text and one line feed as "backup-public.key" beside FILE, mode
// 0644. It never changes FILE. `--replace` takes the public text that is saved now.
//
// "Beside FILE" means the folder of the path as it is given, for the command and for the reader.
// FILE is a regular file or a link to one, because the server follows a link too. A link is only
// followed to check the kind, owner and mode of the file it leads to. backup-public.key itself must
// never be a link.
//
// One exclusive lock on the folder lasts from the first look to the read-back. A save writes a new
// file, flushes it and renames it. It counts only when the reader then returns exactly the new key.
//
// Success is exit code 0 with one of these on standard output. The second one writes nothing and
// holds with any --replace:
//
//   Saved backup-public.key. Later backups are for this public key:
//   <the public text>
//
//   This public key is already saved. Nothing was changed.
//
// A refusal is exit code 1 with one line on standard error. The first cause in this order decides.
// KEY is checked before --replace, and both before any file or folder is opened.
//
//   Run subathon-server set-backup-key --configuration FILE SBK1-... [--replace SBK1-...]
//   Enter the public text that starts with SBK1-. Never give the server the file
//     backup-recovery.key.
//   The check digits do not match. Copy the whole public text again.
//   Could not open the configuration file.
//     The path is not valid UTF-8, so the server could not open it either.
//     The folder cannot be opened. A missing FILE is found after the folder is checked.
//   Another command is changing the public key. Try again.
//   The folder of the configuration file is not safe. You must own it, and neither the group nor
//     others may write to it.
//   The configuration file is not safe. It must be a regular file that you own, and neither the
//     group nor others may write to it.
//     FILE is a regular file or a link to one. The file that a link leads to counts.
//   backup-public.key <reason>. Nothing was changed. Inspect the file and remove it by hand.
//     <reason> is the text beside the status below. --replace does not help.
//   No public key is saved yet. Leave out --replace.
//   Another public key is already saved. Nothing was changed. Older backups still need their older
//     private key. To replace the saved key, repeat the command and add:
//     --replace <the saved public text>
//       This part has its own line.
//   The text after --replace is not the saved public key. Nothing was changed.
//   Could not save the public key. Nothing was changed. Check the free space and that you may write
//     to the folder.
//   Could not confirm the save. Inspect backup-public.key before you use it.
//     The new file may have replaced the old one.
//
// The check digits find copying errors. They do not say whose key it is. Nothing here tests whether
// a backup can be sealed to the key; sealing refuses an unusable one.
namespace subathon::server::program {
enum class BackupPublicKeyStatus {
    usable,
    none, // Only when the folder has no entry of that name. The server works without a key.
    // Every other status means unusable.
    not_regular,             // "is not a regular file"; also any symbolic link.
    several_links,           // "has more than one hard link"
    wrong_owner,             // "belongs to another user"; root and the reader's user are right.
    writable_by_others,      // "can be changed by its group or by others"
    damaged,                 // "does not hold exactly one valid public text"
    unreadable,              // "cannot be read"; also a folder that cannot be opened.
    feature_not_implemented, // Only the inert stub returns this.
};
struct BackupPublicKey {
    BackupPublicKeyStatus status;
    std::array<unsigned char, 32> bytes{}; // The raw key. Zero unless usable.
};
// For whoever makes a backup: reads backup-public.key beside the configuration file.
[[nodiscard]] BackupPublicKey read_backup_public_key(const QString &configuration_file);

[[nodiscard]] int run_set_backup_key(int argc, const char *const *argv);

// For tests only: other owners than the real ones. No product code uses it.
namespace testing {
struct SimulatedOwners {
    std::optional<uid_t> folder, configuration, key;
};
struct SetBackupKeyResult {
    int code;
    std::string text; // For standard output if the code is 0, otherwise for standard error.
};
[[nodiscard]] BackupPublicKey read_backup_public_key(const QString &configuration_file,
                                                     const SimulatedOwners &owners);
// `arguments` are the ones after the command.
[[nodiscard]] SetBackupKeyResult set_backup_key(const QByteArrayList &arguments,
                                                const SimulatedOwners &owners);
} // namespace testing
} // namespace subathon::server::program
