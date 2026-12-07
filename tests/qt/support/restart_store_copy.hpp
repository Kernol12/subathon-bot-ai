// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sqlite_test_support.hpp"

#include <QFile>
#include <QFileInfo>
#include <QString>
#include <array>

// STORAGE-048 (#1173): the restart that follows an uncertain write outcome
// (a lost COMMIT or ROLLBACK acknowledgement), as a complete copy of the
// stopped store at a new path.
//
// These tests used a same-path reopen in the same process to stand for "the
// program restarts". #1170 will make the writer refuse that reopen once an
// outcome on the path is uncertain, so the restarted program opens a copy instead.
//
// Callers copy only after the retired writer and every reader or observer they
// hold on the store have closed. The retired writer has closed its connection
// (through its fail-close step, or `retire` and `close()` on the v23 rebuild
// path), so its transaction has ended and none of its state stays in memory:
// the files on disk are then exactly what a restarted program finds. The copy
// takes every file that can carry the store: the main database, its WAL (-wal),
// the WAL index (-shm) and a rollback journal (-journal). A copied WAL recovers
// the same committed frames as the original, and SQLite rebuilds the WAL index
// when the copy is first opened.
//
// The copy is refused when a destination file already exists, a file fails to
// copy or differs from its source, or a side file appears or disappears while
// copying: each would drop or invent store content.
namespace restart_store {

inline QByteArray file_bytes(const QString &path) {
    QFile file(path);
    qt_test_support::require(file.open(QIODevice::ReadOnly), "Restart copy reads " + path);
    return file.readAll();
}

// Copies the stopped store at `from` to `from + ".restart"` and returns the new path.
inline QString copy(const QString &from) {
    using qt_test_support::require;
    const QString to = from + ".restart";
    constexpr std::array<const char *, 4> files{"", "-wal", "-shm", "-journal"};
    std::array<bool, 4> present{};
    for (std::size_t i = 0; i < files.size(); ++i) {
        require(!QFileInfo::exists(to + files[i]), "Restart copy target is fresh: " + to);
        present[i] = QFileInfo::exists(from + files[i]);
    }
    require(present[0], "Restart copy source database exists: " + from);
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (!present[i])
            continue;
        const auto source = from + files[i];
        require(QFile::copy(source, to + files[i]) &&
                    file_bytes(to + files[i]) == file_bytes(source),
                "Restart copy matches its source byte for byte: " + source);
    }
    for (std::size_t i = 0; i < files.size(); ++i)
        require(QFileInfo::exists(from + files[i]) == present[i],
                "No store file appears or disappears during the restart copy: " + from + files[i]);
    return to;
}

} // namespace restart_store
