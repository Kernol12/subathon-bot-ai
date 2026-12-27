// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_read.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <string>
#include <string_view>
#include <unistd.h>

namespace subathon::server::program {
namespace {
constexpr auto usage = "Run subathon-server check-backup ARCHIVE --recovery-key FILE.\n";
constexpr auto not_shown = "Could not show the result.\n";

const char *refusal(BackupReadStatus status) {
    switch (status) {
    case BackupReadStatus::archive_file:
        return "Check the backup file and its permissions.\n";
    case BackupReadStatus::key_file:
        return "Check the recovery key file. Only your account may have access to it "
               "(chmod 600).\n";
    case BackupReadStatus::crypto_unavailable:
        return "Could not use the encryption library or protected memory.\n";
    case BackupReadStatus::other_recipient:
        return "This backup may need another recovery key.\n";
    case BackupReadStatus::unsupported:
        return "Unsupported backup version.\n";
    case BackupReadStatus::limit:
        return "The backup is too large.\n";
    default: // `damaged`. This command never stops the reading.
        return "The backup is damaged or the key is wrong.\n";
    }
}

// Writes all of `text` without a buffer, but nothing into one of the two files or into a regular
// file that could be one of them.
bool print(int fd, std::string_view text, const BackupRead &read) {
    struct stat out{};
    if (fstat(fd, &out) != 0 || (S_ISREG(out.st_mode) && !read.inputs_known))
        return false;
    if (std::ranges::any_of(read.inputs, [&](const struct stat &input) {
            return input.st_dev == out.st_dev && input.st_ino == out.st_ino;
        }))
        return false;
    while (!text.empty()) {
        const auto count = ::write(fd, text.data(), text.size());
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            return false;
        text.remove_prefix(static_cast<std::size_t>(count));
    }
    return true;
}
} // namespace

int run_check_backup(int argc, char **argv) {
    return testing::run_check_backup(argc, argv, {STDOUT_FILENO, STDERR_FILENO, {}});
}

int testing::run_check_backup(int argc, char **argv, const BackupCheckSetup &setup) {
    // A closed output or a file-size limit is an ordinary failure and does not end the process.
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGXFSZ, SIG_IGN);
    BackupRead read{BackupReadStatus::stopped};
    const auto refuse = [&](std::string_view line) {
        print(setup.err, line, read); // Best effort. The exit code tells of the failure too.
        return EXIT_FAILURE;
    };
    if (argc != 5 || *argv[2] == '\0' || std::string_view(argv[3]) != "--recovery-key" ||
        *argv[4] == '\0')
        return refuse(usage);
    // The content is only checked. Nothing keeps it.
    read = read_backup(argv[2], argv[4], [](auto, auto) { return true; });
    if (read.status != BackupReadStatus::opened)
        return refuse(refusal(read.status));

    std::string text =
        "Your recovery key opens this backup file. The database inside was not checked.\n";
    const bool complete = !read.configuration_missing && read.unopened == 0;
    if (!complete)
        text += "This backup is incomplete.\n";
    if (read.configuration_missing)
        text += "The configuration file is missing or not valid.\n";
    if (read.unopened != 0)
        text += "Saved credentials that do not open: " + std::to_string(read.unopened) + ".\n";
    if (!print(setup.out, text, read))
        return refuse(not_shown);
    return complete ? EXIT_SUCCESS : 2;
}
} // namespace subathon::server::program
