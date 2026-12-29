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

namespace subathon::server {
class SqliteWorkSession;
struct ServerFileConfiguration;
struct StorageLimits;
enum class MigrationReason;
} // namespace subathon::server

namespace subathon::server::detail::snapshot {
enum class Error {
    cancelled,
    busy,
    unsafe,
    limit,
    disk_full,
    io_failure,
    invalid,
    feature_not_implemented // Never returned. Only the stub of the tests stage gave it.
};

struct FileClose {
    void operator()(std::FILE *file) const noexcept { std::fclose(file); }
};

// Only the consumer owns this anonymous read-only file. No key or external configuration
// is part of the image. An absent reference means both head and states were empty.
struct Image {
    std::unique_ptr<std::FILE, FileClose> file;
    qint64 bytes;
    qint32 catalog;
    QByteArray installation;
    std::optional<QByteArray> configuration;
    QSet<QByteArray> key_ids;
};
using Result = std::variant<Error, Image>;

// For a backup (#1831): gets every credential row of the checked image once, as its exact scope and
// record, or as two empty values if their types or lengths are not those of a record. What it
// throws passes through after the cleanup.
using CredentialVisitor = std::function<void(const QByteArray &scope, const QByteArray &record)>;

// Synchronous on a dedicated worker or a command's only thread. Keep the WAL source path stable.
// Stop is cooperative at statement boundaries. Wait for return before destroying the flag or
// stopping Qt. Without `visit` a malformed credential refuses the image. With it `key_ids` stays
// empty.
[[nodiscard]] Result capture(const QString &database, const QString &staging, qint64 maximum,
                             const std::atomic_bool &stop, const CredentialVisitor &visit = {});

// For check-backup (#1871): checks the image of a backup that holds exactly `bytes` bytes. The
// catalog comes first, as in CatalogWriterAccess::check_image. Then `check` gets the installation
// and the retained configuration in effect, or null if the store has not started, and `visit` every
// credential row as above. The result is `none` if `check` returned true and nothing was thrown.
using ImageCheck = std::function<bool(const SqliteWorkSession &, const QByteArray &installation,
                                      const ServerFileConfiguration *bound)>;
[[nodiscard]] MigrationReason check(const QString &image, qint64 bytes, const StorageLimits &limits,
                                    const std::function<bool()> &opened, const ImageCheck &check,
                                    const CredentialVisitor &visit);

namespace testing {
// Per-call faults and barriers. No dispatch result means run the real export.
// Owned scratch is snapshot-XXXXXX/image.sqlite (six alphanumeric suffix characters).
struct Controls {
    std::function<std::optional<QSqlError>(const QString &)> dispatch;
    std::function<void(const QString &)> after_exec;
    bool fail_unlink = false;
};
[[nodiscard]] Result capture(const QString &database, const QString &staging, qint64 maximum,
                             const std::atomic_bool &stop, const Controls &controls,
                             const CredentialVisitor &visit = {});
} // namespace testing
} // namespace subathon::server::detail::snapshot
