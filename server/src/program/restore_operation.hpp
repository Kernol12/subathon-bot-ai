// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backup_read.hpp"
#include "restore.hpp"

#include <limits>

// Restores an encrypted backup into a new folder (#326 part A, storage-007-restore-v1 §§1-3,
// decisions 326.6 and 326.7). Linux.
//
// Console revision 1. Run subathon-server restore ARCHIVE --recovery-key FILE --into FOLDER. Stop
// the server and workers first. Use an existing absolute parent. Only a complete success reports
// the new folder name, installation and presence of a credential key on stdout and exits 0. Failure
// exits 1 with a reason on stderr when safe. Never write into either input. The operator selects
// the copy separately.
//
// The caller has a QCoreApplication, has stopped the server and its workers, has the parent for
// itself and trusts the origin of the backup. The operation cannot check any of this. `archive` and
// `recovery_key` are as in backup_read.hpp. `parent` is an existing folder of the caller, given as
// an absolute, clean path without links. Every folder above belongs to root or to the caller, and
// neither the group nor others may write to any of them.
//
// R is 32 fresh random bytes as 64 lowercase hex digits. In the parent it makes
//
//   restore-unfinished-<R>/     0700, and in it with 0600 each:
//       store.sqlite            the database, after its checks marked as a waiting restore
//       server.json             the configuration in effect in the backup, byte for byte
//       credential.key          only if the backup has it
//
// It checks the database before and after the mark, flushes every file and folder, renames the
// folder to restored-<R> and flushes the parent. Only then it returns `published`.
//
// It touches no older installation, asks nothing, starts no server, repeats nothing and logs
// nothing. No signal is handled. A stop before creation leaves nothing. A stop between creation and
// rename can leave an unfinished folder with readable data and the credential key. After rename the
// final folder may remain. Never use an interrupted copy. Every start of the server refuses the
// unfinished folder, and no later restore uses or removes it.
namespace subathon::server::program {
enum class RestoreEnd {
    published,
    archive,    // The reader refused a file. `read.status` says why.
    incomplete, // The backup names a missing part, see `read`.
    crypto,     // The encryption library or protected memory failed.
    version,    // The database is of another version of this program.
    contents,   // Something inside is wrong, or the copy is not what was written.
    no_owner,   // Nobody could end the review.
    unsafe,     // Run as root, or the parent or the new folder fails the rules above.
    occupied,   // One of the two names exists already.
    space,      // The disk is full or a quota is used up.
    io,         // Every other failure of a file or folder.
    mark,       // The restore was not recorded, or nobody knows whether it was.
};
// What this call may leave in the parent, whatever the end is.
enum class RestoreLeft {
    nothing,    // Or only the published folder.
    unfinished, // restore-unfinished-<R>, with all or some of its files. Keep it private.
    uncertain,  // A complete restored-<R> that may not survive a power failure. Do not use it.
};
struct RestoreOutcome {
    RestoreEnd end = RestoreEnd::io;
    RestoreLeft left = RestoreLeft::nothing;
    // `stopped` with inputs_known=false: the reader never ran or this operation stopped it, and
    // `end` has the reason.
    BackupRead read{BackupReadStatus::stopped};
    // Only with `published`: the path of the new folder, the installation, and whether
    // credential.key is there.
    QByteArray folder{}, installation{};
    bool credential_key = false;
};
[[nodiscard]] RestoreOutcome restore_backup(const char *archive, const char *recovery_key,
                                            const char *parent);
[[nodiscard]] int run_restore(int argc, char **argv);

// For tests only. Production uses an empty setup. No argument or environment value reaches it.
namespace testing {
enum class RestoreCall { step, write, sync, rename };
struct RestoreFault {
    int error = 0; // Not 0: the call is not made and fails with this errno.
    std::size_t at_most = std::numeric_limits<std::size_t>::max(); // `write` takes no more bytes.
};
struct RestoreSetup {
    // Before each of the steps 1 to 11 of the task, 12 when all is done, and before each call. The
    // name is a file, "folder" for the new folder, "parent", or empty.
    std::function<RestoreFault(int step, RestoreCall call, const char *name)> before{};
    std::function<void(SqliteWriter &)> marking{}; // Directly before the only mark_restored.
    std::optional<RestoreMark> values{};           // In place of the random values and the time.
};
[[nodiscard]] RestoreOutcome restore_backup(const char *archive, const char *recovery_key,
                                            const char *parent, const RestoreSetup &setup);

// The command with other users, outputs and another operation. Uses the QCoreApplication of the
// test if there is one.
struct RestoreCommandSetup {
    uid_t real, effective;
    int out, err; // Used in place of standard output and standard error. They stay open.
    std::function<RestoreOutcome(const char *, const char *, const char *)> restore;
};
[[nodiscard]] int run_restore(int argc, char **argv, const RestoreCommandSetup &setup);
} // namespace testing
} // namespace subathon::server::program
