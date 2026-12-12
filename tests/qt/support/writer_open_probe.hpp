// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// A writer open() of one path in a child process. The path lease and its latch are
// process-local and only a process restart clears the latch (sqlite-writer-v1 l.29;
// sqlite-writer-v1-corrections C2 l.74-75, l.78), so a writer in another process opens a path
// that the parent's own open() still finds latched. The child re-runs the test executable:
// its main() calls child_main() first, and a test calls open_in_child().
#include <QCoreApplication>
#include <QProcess>
#include <QString>
#include <optional>
#include <subathon/server/sqlite_writer.hpp>

namespace writer_open_probe {

inline constexpr char flag[] = "--writer-open-probe";

// In the child (arguments: flag, path): opens the path with default limits and returns the
// StorageError value as the exit code. In any other process it returns nullopt.
inline std::optional<int> child_main(int argc, char **argv) {
    if (argc != 3 || qstrcmp(argv[1], flag) != 0)
        return std::nullopt;
    QCoreApplication app(argc, argv);
    subathon::server::SqliteWriter writer;
    return static_cast<int>(writer.open(QString::fromLocal8Bit(argv[2])));
}

// In the parent: the child's StorageError value, or -1 when the child does not start or does
// not exit normally within 10 s.
inline int open_in_child(const QString &path) {
    QProcess child;
    child.setProcessChannelMode(QProcess::ForwardedChannels);
    child.start(QCoreApplication::applicationFilePath(), {QString::fromLatin1(flag), path});
    if (!child.waitForFinished(10000) || child.exitStatus() != QProcess::NormalExit)
        return -1;
    return child.exitCode();
}

} // namespace writer_open_probe
