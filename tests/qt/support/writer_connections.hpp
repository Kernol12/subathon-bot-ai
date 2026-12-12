// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STORAGE-047 (#1170): the writer's own connections open in this process. Connection names each
// one "subathon-<uuid>" (server/src/sqlite_connection.hpp). A latching fail-close closes the
// owner's connection (writer-transactions-v1 l.186; sqlite-writer-v1-corrections C3, C6, C8),
// so the count drops by exactly one across it.
#include <QLatin1StringView>
#include <QSqlDatabase>
#include <QString>
#include <algorithm>

namespace qt_test_support {
inline qsizetype writer_connections() {
    return std::ranges::count_if(QSqlDatabase::connectionNames(), [](const QString &name) {
        return name.startsWith(QLatin1StringView("subathon-"));
    });
}
} // namespace qt_test_support
