// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_snapshot.hpp"

#include "sqlite_catalog_inspection.hpp"
#include "sqlite_connection.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_successor_catalog.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSqlRecord>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <limits>
#include <subathon/server/server_file_configuration.hpp>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace subathon::server::detail::snapshot {
namespace {
using testing::Controls;

[[noreturn]] void sql_failure(const QSqlError &error) {
    // Keep the primary code until the snapshot-specific failures have been classified.
    switch (error.nativeErrorCode().toInt() & 0xff) {
    case 5: // BUSY
    case 6: // LOCKED
        throw Error::busy;
    case 13: // FULL
        throw Error::disk_full;
    case 1:  // SQL error with the fixed statements, including malformed schema
    case 11: // CORRUPT
    case 17: // SCHEMA
    case 19: // CONSTRAINT
    case 26: // NOTADB
        throw Error::invalid;
    default:
        throw Error::io_failure;
    }
}

QSqlQuery execute(Connection &db, const QString &sql, const QVariantList &bindings = {}) {
    QSqlQuery query(db.database());
    query.setForwardOnly(true);
    if (!query.prepare(sql))
        sql_failure(query.lastError());
    for (const auto &value : bindings)
        query.addBindValue(value);
    if (!query.exec())
        sql_failure(query.lastError());
    return query;
}

SqlRows rows(Connection &db, const QString &sql, const QVariantList &bindings = {}) {
    auto query = execute(db, sql, bindings);
    SqlRows result;
    const int width = query.record().count();
    while (query.next()) {
        SqlRow row;
        for (int i = 0; i < width; ++i)
            row.append(query.value(i));
        result.append(std::move(row));
    }
    if (query.lastError().isValid())
        sql_failure(query.lastError());
    return result;
}

QVariant scalar(Connection &db, const QString &sql, const QVariantList &bindings = {}) {
    const auto data = rows(db, sql, bindings);
    if (data.size() != 1 || data.front().size() != 1 || data.front().front().isNull())
        throw Error::invalid;
    return data.front().front();
}

void check_stop(const std::atomic_bool &stop) {
    if (stop.load())
        throw Error::cancelled;
}

void export_image(const QString &database, const QString &path, qint64 maximum,
                  const std::atomic_bool &stop, const Controls &controls) {
    Connection db;
    if (!db.open(database, true))
        throw Error::io_failure;
    if (scalar(db, "PRAGMA journal_mode").toString() != "wal")
        throw Error::invalid;
    execute(db, "PRAGMA synchronous=FULL");
    if (scalar(db, "PRAGMA synchronous").toInt() != 2 ||
        scalar(db, "PRAGMA busy_timeout").toInt() != 0 ||
        scalar(db, "PRAGMA query_only").toInt() != 0)
        throw Error::io_failure;
    const auto extent =
        rows(db, "SELECT page_count,page_size FROM pragma_page_count(),pragma_page_size()");
    if (extent.size() != 1 || extent.front().size() != 2)
        throw Error::invalid;
    const auto pages = extent[0][0].toLongLong(), size = extent[0][1].toLongLong();
    if (pages <= 0 || size <= 0)
        throw Error::invalid;
    if (maximum < 0 || pages > maximum / size)
        throw Error::limit;

    // No active query or transaction spans the export. SQLite chooses the WAL cut here.
    QSqlQuery statement(db.database());
    if (!statement.prepare("VACUUM INTO ?"))
        sql_failure(statement.lastError());
    statement.addBindValue(path);
    check_stop(stop);
    const auto simulated = controls.dispatch ? controls.dispatch(path) : std::nullopt;
    if (!simulated)
        check_stop(stop);
    const bool ok = simulated ? !simulated->isValid() : statement.exec();
    if (controls.after_exec)
        controls.after_exec(path);
    if (!ok)
        sql_failure(simulated ? *simulated : statement.lastError());
    check_stop(stop);
}

QByteArray installation(Connection &db, qint64 maximum) {
    return scalar(
               db,
               "SELECT installation_ref FROM subathon_account_installation WHERE singleton=1 AND "
               "typeof(installation_ref)='blob' AND length(installation_ref) BETWEEN 1 AND ?",
               {maximum})
        .toByteArray();
}

// The retained configuration in effect. Absent: no head and no states.
std::optional<ServerFileConfiguration> configuration(Connection &db) {
    const RetainedLimits limits;
    const auto head =
        rows(db,
             "SELECT CASE WHEN typeof(s.configuration_ref)='blob' AND "
             "length(s.configuration_ref) BETWEEN 1 AND ? THEN s.configuration_ref END "
             "FROM subathon_app_head h LEFT JOIN subathon_app_states s ON s.token=h.token",
             {qint64(limits.reference_bytes)});
    if (head.isEmpty()) {
        if (scalar(db, "SELECT EXISTS(SELECT 1 FROM subathon_app_states)").toBool())
            throw Error::invalid;
        return std::nullopt;
    }
    if (head.size() != 1 || head[0][0].isNull())
        throw Error::invalid;
    const auto ref = head[0][0].toByteArray();
    const auto file_ref = ref + "/file";
    auto document = [&](const QByteArray &key) {
        if (key.size() > limits.reference_bytes)
            throw Error::invalid;
        return scalar(db,
                      "SELECT CASE WHEN typeof(document)='blob' AND length(document) "
                      "BETWEEN 1 AND ? THEN document END FROM subathon_retained_configurations "
                      "WHERE reference=?",
                      {qint64(limits.document_bytes), key})
            .toByteArray();
    };
    auto decoded = decode_server_file(document(file_ref));
    auto *file = std::get_if<ServerFileConfiguration>(&decoded);
    if (!file || file->configuration_ref != ref.toStdString() ||
        file->file_ref != file_ref.toStdString() || file->rules_document != document(ref))
        throw Error::invalid;
    return std::move(*file);
}

QSet<QByteArray> credential_ids(Connection &db) {
    // Project only the header of each admitted record. A refused row stays visible as NULL.
    auto query = execute(
        db, "SELECT CASE WHEN typeof(scope)='blob' AND length(scope) BETWEEN 11 AND 16394 "
            "AND typeof(record)='blob' AND length(record) BETWEEN 65 AND 65600 "
            "THEN substr(record,1,48) END,octet_length(record) FROM subathon_provider_credentials");
    QSet<QByteArray> ids;
    while (query.next()) {
        const auto header = query.value(0).toByteArray();
        if (header.size() != 48 || !header.startsWith("SCR1"))
            throw Error::invalid;
        const auto length = qFromBigEndian<quint32>(header.constData() + 44);
        if (length < 1 || length > 65536 || query.value(1).toLongLong() != 64 + length)
            throw Error::invalid;
        ids.insert(header.mid(4, 16));
    }
    if (query.lastError().isValid())
        sql_failure(query.lastError());
    return ids;
}

void visit_credentials(Connection &db, const CredentialVisitor &visit) {
    const QString good = "CASE WHEN typeof(scope)='blob' AND length(scope) BETWEEN 11 AND 16394 "
                         "AND typeof(record)='blob' AND length(record) BETWEEN 65 AND 65600 THEN ";
    auto query = execute(db, "SELECT " + good + "scope END," + good +
                                 "record END FROM subathon_provider_credentials");
    while (query.next())
        visit(query.value(0).toByteArray(), query.value(1).toByteArray());
    if (query.lastError().isValid())
        sql_failure(query.lastError());
}

void inspect(const QString &path, Image &image, const CredentialVisitor &visit) {
    Connection db;
    // Read-write, because SQLite checks the CHECK rules only on a writable connection (1871.4).
    // No SQL can write, as in CatalogWriterAccess::check_image.
    if (!db.open(path, false))
        throw Error::io_failure;
    for (const auto *setting : {"query_only=ON", "trusted_schema=OFF", "temp_store=MEMORY"})
        execute(db, QString("PRAGMA ") + setting);
    if (scalar(db, "PRAGMA query_only").toInt() != 1 ||
        scalar(db, "PRAGMA trusted_schema").toInt() != 0 ||
        scalar(db, "PRAGMA temp_store").toInt() != 2)
        throw Error::io_failure;
    const auto *catalog = std::get_if<CompiledSuccessorCatalog>(&compiled_successor_catalog());
    if (!catalog)
        throw Error::invalid;
    const auto read = [&](ClockProbeQuery, const QString &sql) { return rows(db, sql); };
    image.catalog = inspect_store(catalog->manifest, catalog->hashes, read);
    if (image.catalog != catalog->manifest.steps.size())
        throw Error::invalid;
    image.installation = installation(db, std::numeric_limits<qint64>::max());
    if (const auto file = configuration(db))
        image.configuration = QByteArray::fromStdString(file->configuration_ref);
    if (visit)
        visit_credentials(db, visit);
    else
        image.key_ids = credential_ids(db);
}

[[noreturn]] void system_failure() {
    switch (errno) {
    case ENOSPC:
        throw Error::disk_full;
    case EACCES:
    case EPERM:
    case ENOTDIR:
    case ELOOP:
        throw Error::unsafe;
    default:
        throw Error::io_failure;
    }
}

struct Fd {
    int value;
    explicit Fd(int fd) : value(fd) {
        if (fd < 0)
            system_failure();
    }
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    ~Fd() {
        if (value >= 0)
            ::close(value);
    }
};

constexpr int directory_flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
constexpr char filename[] = "image.sqlite";
constexpr const char *members[]{filename, "image.sqlite-journal", "image.sqlite-wal",
                                "image.sqlite-shm"};
using Status = struct stat;

Status status(int fd) {
    Status info{};
    if (fstat(fd, &info) < 0)
        system_failure();
    return info;
}
bool same(const Status &a, const Status &b) { return a.st_dev == b.st_dev && a.st_ino == b.st_ino; }
bool owned(const Status &s, mode_t mode) {
    return s.st_uid == geteuid() && (s.st_mode & (S_IFMT | 07777)) == mode;
}
bool private_file(const Status &s) { return owned(s, S_IFREG | 0600) && s.st_nlink == 1; }
std::optional<Status> lookup(int dir, const char *name) {
    Status s{};
    if (fstatat(dir, name, &s, AT_SYMLINK_NOFOLLOW) == 0)
        return s;
    if (errno == ENOENT)
        return std::nullopt;
    system_failure();
}

template <class Visit> void entries(int dir, Visit visit) {
    Fd scan(openat(dir, ".", directory_flags));
    DIR *stream = fdopendir(scan.value);
    if (!stream)
        system_failure();
    scan.value = -1;
    auto close_stream = qScopeGuard([&] { closedir(stream); });
    for (;;) {
        errno = 0;
        auto *entry = readdir(stream);
        if (!entry) {
            if (errno)
                system_failure();
            return;
        }
        const QByteArray name(entry->d_name);
        if (name != "." && name != "..")
            visit(name);
    }
}

bool attempt_name(const QByteArray &name) {
    if (!name.startsWith("snapshot-") || name.size() != 15)
        return false;
    for (char c : QByteArrayView(name).sliced(9))
        if (!(c >= '0' && c <= '9') && !(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z'))
            return false;
    return true;
}

// The same reserved layout is used for crash recovery and normal teardown. Never
// recurse, follow links, or partially reap a directory containing unrelated names.
bool remove_attempt(int root, const char *name, const Status &expected, const Status &live,
                    const Status *image, bool fail_unlink) {
    Fd dir(openat(root, name, directory_flags));
    if (!same(status(dir.value), expected))
        throw Error::unsafe;
    bool recognized = true;
    entries(dir.value, [&](const QByteArray &entry) {
        if (std::ranges::none_of(members, [&](const char *member) { return entry == member; }))
            recognized = false;
    });
    if (!recognized)
        return false;
    std::optional<Status> files[std::size(members)];
    for (size_t i = 0; i < std::size(members); ++i) {
        auto &s = files[i];
        s = lookup(dir.value, members[i]);
        if (s && (!private_file(*s) || same(*s, live)))
            return false;
    }
    if (image && (!files[0] || !same(*files[0], *image)))
        return false;
    for (size_t i = 0; i < std::size(members); ++i) {
        if (!files[i])
            continue;
        const auto current = lookup(dir.value, members[i]);
        if (!current || !same(*current, *files[i]) || !private_file(*current))
            throw Error::unsafe;
        if (fail_unlink || unlinkat(dir.value, members[i], 0) < 0)
            throw Error::io_failure;
    }
    const auto current = lookup(root, name);
    if (!current || !same(*current, expected))
        throw Error::unsafe;
    if (unlinkat(root, name, AT_REMOVEDIR) < 0)
        throw Error::io_failure;
    return true;
}

void reap(int root, const Status &live, bool fail_unlink) {
    entries(root, [&](const QByteArray &name) {
        if (!attempt_name(name))
            return;
        const auto dir = lookup(root, name.constData());
        if (dir && owned(*dir, S_IFDIR | 0700))
            remove_attempt(root, name.constData(), *dir, live, nullptr, fail_unlink);
    });
}

QString absolute(const QString &path) {
    if (path.isEmpty() || path.contains(QChar::Null) || !path.isValidUtf16())
        throw Error::unsafe;
    QString result = QDir::isAbsolutePath(path) ? path : QDir::currentPath() + "/" + path;
    while (result.size() > 1 && result.endsWith('/'))
        result.chop(1);
    return result;
}

Status check_image(const QString &path, int fd) {
    const auto info = status(fd);
    const auto named = lookup(AT_FDCWD, QFile::encodeName(path).constData());
    if (!private_file(info) || !named || !same(*named, info))
        throw Error::unsafe;
    return info;
}

Image produce(const QString &database, const QString &path, int dir, qint64 maximum,
              const std::atomic_bool &stop, const Controls &controls,
              const CredentialVisitor &visit, std::optional<Status> &created) {
    Fd fd(openat(dir, filename, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0600));
    created = status(fd.value);
    if ((created->st_mode & 0777) != 0600 && fchmod(fd.value, 0600) < 0)
        system_failure();
    if (check_image(path, fd.value).st_size != 0)
        throw Error::unsafe;
    export_image(database, path, maximum, stop, controls);
    const auto bytes = check_image(path, fd.value).st_size;
    if (bytes > maximum)
        throw Error::limit;
    if (bytes <= 0)
        throw Error::invalid;
    for (size_t i = 1; i < std::size(members); ++i)
        if (lookup(dir, members[i]))
            throw Error::invalid;

    Image image{{}, bytes, 0, {}, {}, {}};
    image.file.reset(fdopen(fd.value, "rb"));
    if (!image.file)
        system_failure();
    fd.value = -1;
    inspect(path, image, visit);
    if (check_image(path, fileno(image.file.get())).st_size != bytes)
        throw Error::unsafe;
    check_stop(stop);
    return image;
}

Image run(const QString &database, const QString &staging, qint64 maximum,
          const std::atomic_bool &stop, const Controls &controls, const CredentialVisitor &visit) {
    const auto directory = absolute(staging);
    const auto encoded = QFile::encodeName(directory);
    Fd root(open(encoded.constData(), directory_flags));
    const auto owner = status(root.value);
    if (!owned(owner, S_IFDIR | 0700))
        throw Error::unsafe;
    if (flock(root.value, LOCK_EX | LOCK_NB) < 0) {
        if (errno == EWOULDBLOCK)
            throw Error::busy;
        system_failure();
    }
    // SQLite needs a pathname. Bind its absolute spelling to the directory we locked.
    const auto base = QFileInfo(directory).canonicalFilePath();
    const auto named = lookup(AT_FDCWD, QFile::encodeName(base).constData());
    if (!named || !same(*named, owner))
        throw Error::unsafe;
    Status live{};
    if (::stat(QFile::encodeName(database).constData(), &live) < 0)
        system_failure();
    if (!S_ISREG(live.st_mode))
        throw Error::unsafe;
    reap(root.value, live, controls.fail_unlink);
    check_stop(stop);
    const auto name = "snapshot-" + QUuid::createUuid().toByteArray(QUuid::Id128).left(6);
    const auto path = base + "/" + QString::fromLatin1(name) + "/" + filename;
    if (mkdirat(root.value, name.constData(), 0700) < 0)
        system_failure();

    std::optional<Status> created;
    const auto attempt = lookup(root.value, name.constData());
    if (!attempt)
        throw Error::unsafe;
    if (!owned(*attempt, S_IFDIR | 0700)) {
        // A restrictive umask can withhold owner access even to the new empty directory.
        if (S_ISDIR(attempt->st_mode) && attempt->st_uid == geteuid())
            unlinkat(root.value, name.constData(), AT_REMOVEDIR);
        throw Error::unsafe;
    }
    const auto cleanup = [&] {
        if (!remove_attempt(root.value, name.constData(), *attempt, live,
                            created ? &*created : nullptr, controls.fail_unlink))
            throw Error::unsafe;
    };
    auto on_error = qScopeGuard([&] {
        try {
            if (!created) {
                const auto current = lookup(root.value, name.constData());
                if (current && same(*current, *attempt))
                    unlinkat(root.value, name.constData(), AT_REMOVEDIR);
                return;
            }
            cleanup();
        } catch (...) {
            // Preserve the first failure. The next locked call reaps scratch.
        }
    });
    Fd dir(openat(root.value, name.constData(), directory_flags));
    if (!same(status(dir.value), *attempt))
        throw Error::unsafe;
    auto image = produce(database, path, dir.value, maximum, stop, controls, visit, created);
    on_error.dismiss();
    cleanup();
    if (status(fileno(image.file.get())).st_nlink != 0)
        throw Error::unsafe;
    return image;
}
} // namespace

Result capture(const QString &database, const QString &staging, qint64 maximum,
               const std::atomic_bool &stop, const CredentialVisitor &visit) {
    return testing::capture(database, staging, maximum, stop, {}, visit);
}

MigrationReason check(const QString &image, qint64 bytes, const StorageLimits &limits,
                      const std::function<bool()> &opened, const ImageCheck &check,
                      const CredentialVisitor &visit) {
    return CatalogWriterAccess::check_image(
        image, bytes, limits, opened, [&](Connection &db, const SqliteWorkSession &session) {
            const auto id = installation(db, qint64(RetainedLimits{}.reference_bytes));
            const auto bound = configuration(db);
            if (!check(session, id, bound ? &*bound : nullptr))
                return false;
            visit_credentials(db, visit);
            return true;
        });
}

Result testing::capture(const QString &database, const QString &staging, qint64 maximum,
                        const std::atomic_bool &stop, const Controls &controls,
                        const CredentialVisitor &visit) {
    try {
        check_stop(stop);
        return run(absolute(database), staging, maximum, stop, controls, visit);
    } catch (Error error) {
        return error;
    } catch (const MigrationFailure &) {
        return Error::invalid;
    }
}
} // namespace subathon::server::detail::snapshot
