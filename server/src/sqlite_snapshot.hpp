// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QSet>
#include <QSqlError>
#include <QString>
#include <atomic>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <variant>

namespace subathon::server::detail::snapshot {
enum class Error {
    cancelled,
    busy,
    unsafe,
    limit,
    disk_full,
    io_failure,
    invalid,
    feature_not_implemented
};

// Only the consumer owns this anonymous read-only file. No key or external configuration
// is part of the image. An absent reference means both head and states were empty.
struct Image {
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file;
    qint64 bytes;
    qint32 catalog;
    QByteArray installation;
    std::optional<QByteArray> configuration;
    QSet<QByteArray> key_ids;
};
using Result = std::variant<Error, Image>;

// Synchronous on a dedicated worker. Keep the WAL source path stable. Stop is cooperative
// at statement boundaries. Wait for return before destroying the flag or stopping Qt.
[[nodiscard]] Result capture(const QString &database, const QString &staging, qint64 maximum,
                             const std::atomic_bool &stop);

namespace testing {
// Per-call faults and barriers. No dispatch result means run the real export.
// Owned scratch is snapshot-XXXXXX/image.sqlite (six alphanumeric suffix characters).
struct Controls {
    std::function<std::optional<QSqlError>(const QString &)> dispatch;
    std::function<void(const QString &)> after_exec;
    bool fail_unlink = false;
};
[[nodiscard]] Result capture(const QString &database, const QString &staging, qint64 maximum,
                             const std::atomic_bool &stop, const Controls &controls);
} // namespace testing
} // namespace subathon::server::detail::snapshot
