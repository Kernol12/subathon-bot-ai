// SPDX-License-Identifier: GPL-3.0-or-later
#include "restore_operation.hpp"

#include <QCoreApplication>
#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <string_view>
#include <unistd.h>

namespace subathon::server::program {
namespace {
constexpr auto usage =
    "Run subathon-server restore ARCHIVE --recovery-key FILE --into FOLDER.\n"
    "Stop the server and workers first.\n"
    "Ctrl+C can leave an unfinished folder with readable data and the credential key.\n";
constexpr auto wrong_user = "Run restore as the user of the service, not as root.\n";
constexpr std::pair<RestoreEnd, const char *> reasons[]{
    // Only the output can still fail after `published`.
    {RestoreEnd::published, "Could not show the result. Do not use the new folder. Start again "
                            "from the backup.\n"},
    {RestoreEnd::incomplete, "This backup is incomplete.\n"},
    {RestoreEnd::version, "This program cannot check this database version. Keep the backup. Use "
                          "the program version that made it.\n"},
    {RestoreEnd::contents, "The database or its saved settings could not be verified.\n"},
    {RestoreEnd::no_owner, "This backup has no owner account. Nobody could finish the review.\n"},
    {RestoreEnd::unsafe, "Use the full path of a private folder you own. Check the folders above "
                         "it and avoid links.\n"},
    {RestoreEnd::occupied, "The folder already exists. Nothing was replaced.\n"},
    {RestoreEnd::space, "The disk is full or the storage limit was reached. Free some space and "
                        "try again.\n"},
    {RestoreEnd::io, "Could not finish the restore.\n"},
    {RestoreEnd::mark, "Could not confirm that the copy was saved for review.\n"}};

const char *reason(const RestoreOutcome &out) {
    if (out.end == RestoreEnd::crypto)
        return backup_refusal(BackupReadStatus::crypto_unavailable);
    const auto *found =
        std::ranges::find(reasons, out.end, &std::pair<RestoreEnd, const char *>::first);
    return found == std::end(reasons) ? backup_refusal(out.read.status) : found->second;
}
QByteArray success(const RestoreOutcome &out) {
    QString id;
    for (const char32_t point : QString::fromUtf8(out.installation).toUcs4()) {
        const auto kind = QChar::category(point);
        const bool safe = kind != QChar::Other_Control && kind != QChar::Other_Format &&
                          kind != QChar::Separator_Line && kind != QChar::Separator_Paragraph;
        id += QChar::fromUcs4(safe ? point : U'?');
    }
    return "Restored folder: " + out.folder.sliced(out.folder.lastIndexOf('/') + 1) +
           "\nInstallation: " + id.toUtf8() +
           "\nCredential key: " + (out.credential_key ? "yes" : "no") +
           "\nEverything after the backup is missing. Keep the old server stopped. Start the "
           "server with the new folder. Sign in as the owner and review the restored event.\n";
}
} // namespace

int run_restore(int argc, char **argv) {
    return testing::run_restore(argc, argv,
                                {getuid(), geteuid(), STDOUT_FILENO, STDERR_FILENO,
                                 [](auto... paths) { return restore_backup(paths...); }});
}

int testing::run_restore(int argc, char **argv, const RestoreCommandSetup &setup) {
    // A closed output or a file-size limit is an ordinary failure and does not end the process.
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGXFSZ, SIG_IGN);
    RestoreOutcome out;
    const auto refuse = [&](std::string_view text) { // Best effort, the exit code tells it too.
        (void)print_safely(setup.err, text, out.read);
        return EXIT_FAILURE;
    };
    const auto option = [&](int at, std::string_view name) {
        return argv[at] == name && *argv[at + 1] != '\0';
    };
    if (argc != 7 || *argv[2] == '\0' || !option(3, "--recovery-key") || !option(5, "--into"))
        return refuse(usage);
    if (setup.effective == 0 || setup.effective != setup.real)
        return refuse(wrong_user);
    // Qt loads the SQL driver through its application. Its own messages can hold a path.
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &) {});
    try {
        int count = 1;
        std::optional<QCoreApplication> app;
        if (!QCoreApplication::instance())
            app.emplace(count, argv);
        out = setup.restore(argv[2], argv[4], argv[6]);
        if (out.end == RestoreEnd::published && print_safely(setup.out, success(out), out.read))
            return EXIT_SUCCESS;
    } catch (...) { // Before a result `out` says io, and afterwards it is published.
    }
    refuse(reason(out));
    if (out.end == RestoreEnd::incomplete) {
        if (out.read.configuration_missing)
            refuse("The configuration file is missing or not valid.\n");
        if (out.read.unopened != 0) {
            refuse("Saved credentials that do not open: ");
            refuse(std::to_string(out.read.unopened) + ".\n"); // Too short to allocate.
        }
    }
    if (out.left == RestoreLeft::unfinished)
        refuse("An unfinished folder may remain. Keep it private. Start again from the backup.\n");
    if (out.left == RestoreLeft::uncertain)
        refuse("The restored folder may not survive a power failure. Do not use it. Start again "
               "from the backup.\n");
    return EXIT_FAILURE;
}
} // namespace subathon::server::program
