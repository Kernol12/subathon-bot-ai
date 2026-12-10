// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STORAGE-047 (#1170) tests stage: the attempts of case table v6 on one store path. A2 is a new
// writer on the same path string, A3 (i) a symbolic link next to the store, A3 (ii) a relative
// path with `..`, A4 a different file. Used by the storage_047, storage_021 and storage_035 rows.
#include "../support/sqlite_test_support.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QTest>
#include <memory>
#include <subathon/server/sqlite_writer.hpp>
#include <vector>

namespace storage_047_forms {
using qt_test_support::require;
using subathon::server::SqliteWriter;
using subathon::server::StorageError;
using subathon::server::StorageLimits;

struct Form {
    const char *name;
    QString path;
};

// A3 (i): a symbolic link in the store's directory (QFile::link).
inline QString symlink_to(const QString &store) {
    const QFileInfo file(store);
    const QString link = file.dir().filePath(file.fileName() + ".link");
    require(QFile::link(file.absoluteFilePath(), link), "Create a symbolic link to the store");
    return link;
}

// A3 (ii): relative to the working directory, through a sibling directory and `..`.
inline QString relative_to(const QString &store) {
    const QFileInfo file(store);
    require(file.dir().mkpath("via"), "Create the sibling directory of the relative path");
    const QString path =
        QDir::current().relativeFilePath(file.dir().filePath("via")) + "/../" + file.fileName();
    require(QFileInfo(path).isRelative() && path.contains(".."), "The path is relative with ..");
    return path;
}

// The A3 forms of one store, made once per row.
inline std::vector<Form> aliases(const QString &store) {
    return {{"A3 (i) symbolic link", symlink_to(store)}, {"A3 (ii) relative", relative_to(store)}};
}

// A2 and both A3 forms: every way back to the same canonical file.
inline std::vector<Form> same_file(const QString &store) {
    auto forms = aliases(store);
    forms.insert(forms.begin(), Form{"A2 same path", store});
    return forms;
}

inline void stop(SqliteWriter &writer) {
    const auto stopped = std::make_shared<bool>(false);
    require(writer.shutdown([stopped] { *stopped = true; }) == StorageError::none &&
                QTest::qWaitFor([stopped] { return *stopped; }, 10000),
            "The writer shuts down");
}

// One attempt by a new writer object; an opened writer shuts down at once, so the next
// attempt meets the lease as the row left it.
inline StorageError attempt(const QString &path, StorageLimits limits = {}) {
    SqliteWriter writer;
    const auto result = writer.open(path, limits);
    if (result == StorageError::none)
        stop(writer);
    return result;
}

// Every form gives `expected`, compared as a whole token.
inline void expect_each(const std::vector<Form> &forms, StorageError expected,
                        StorageLimits limits = {}) {
    for (const auto &form : forms) {
        const auto got = attempt(form.path, limits);
        require(got == expected, QString("%1: StorageError %2, expected %3")
                                     .arg(QString::fromLatin1(form.name))
                                     .arg(static_cast<int>(got))
                                     .arg(static_cast<int>(expected)));
    }
}

} // namespace storage_047_forms
