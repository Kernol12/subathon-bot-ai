// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1700: starts the built program, which must refuse its server file, and checks what the
// operator sees. A failure gives a fixed text, so it never prints the output.
#include "../support/sqlite_test_support.hpp"

#include <QProcess>

namespace api_009a {
// `dir` is the runtime folder. `line` is the one expected line with "configuration.". No text of
// `hidden`, nor any of the three paths, may stand in the output.
inline void refused_start(const QString &file, const QString &db, const QString &dir,
                          const QByteArray &line, const QByteArrayList &hidden) {
    using qt_test_support::require;
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("LC_ALL", "C.UTF-8");
    environment.remove("QT_MESSAGE_PATTERN");
    process.setProcessEnvironment(environment);
    process.start(SUBATHON_SERVER_PROGRAM,
                  {"--configuration", file, "--database", db, "--installation", "I",
                   "--runtime-directory", dir},
                  QIODevice::ReadOnly);
    require(process.waitForFinished(20000), "The program ends in time");
    require(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 1,
            "The program refuses the start with code 1");
    require(process.readAllStandardOutput().isEmpty(), "Nothing on stdout");
    const auto err = process.readAllStandardError();
    QByteArrayList named;
    for (const auto &one : err.split('\n'))
        if (one.contains("configuration."))
            named << one;
    require(named == QByteArrayList{line}, "One line names the fault: " + line.toStdString());
    for (const auto &text : hidden + QByteArrayList{QFile::encodeName(file), QFile::encodeName(db),
                                                    QFile::encodeName(dir)})
        require(!err.contains(text), "No value of the file and no path is shown");
}
} // namespace api_009a
