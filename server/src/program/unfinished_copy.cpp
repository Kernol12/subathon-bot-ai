// SPDX-License-Identifier: GPL-3.0-or-later
#include "unfinished_copy.hpp"

#include "backup_make.hpp"
#include "restore.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_successor_catalog.hpp"
#include "writer_profile.hpp"

#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace subathon::server::program {
namespace {
const detail::CompiledSuccessorCatalog *compiled() {
    return std::get_if<detail::CompiledSuccessorCatalog>(&detail::compiled_successor_catalog());
}

// The unfinished folder and the store in it, as the first look found them.
class CopyFiles final {
  public:
    explicit CopyFiles(const QString &database)
        : path_(QFile::encodeName(QFileInfo(database).path())),
          name_(QFile::encodeName(QFileInfo(database).fileName())) {
        if (database.startsWith('/') && QFileInfo(database).canonicalFilePath() == database &&
            restore_folder(database).kind == RestoreFolder::Kind::unfinished && safe_parents(path_))
            folder_ = ::open(path_.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        // If one of these fails, intact() finds nothing that is the same.
        (void)::fstat(folder_, &folder_info_);
        (void)look(name_, store_info_);
    }
    CopyFiles(const CopyFiles &) = delete;
    CopyFiles &operator=(const CopyFiles &) = delete;
    ~CopyFiles() {
        if (folder_ >= 0)
            ::close(folder_);
    }
    // Still the same private folder and store. Beside the store is nothing, or only its WAL.
    [[nodiscard]] bool intact(bool with_wal) const {
        struct stat folder{}, store{}, side{};
        const auto absent = [&](const char *end) { return look(name_ + end, side) == ENOENT; };
        return ::lstat(path_.constData(), &folder) == 0 && own(folder, S_IFDIR | 0700) &&
               same(folder, folder_info_) && private_file(name_, store) &&
               same(store, store_info_) && absent("-journal") && absent("-shm") &&
               (absent("-wal") || (with_wal && private_file(name_ + "-wal", side)));
    }
    // Only for a closed store: closing this file would take the locks from SQLite.
    [[nodiscard]] bool flushed() const {
        const int store = ::openat(folder_, name_.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        const bool synced = store >= 0 && ::fsync(store) == 0;
        const bool closed = store >= 0 && ::close(store) == 0;
        return synced && closed && ::fsync(folder_) == 0;
    }

  private:
    const QByteArray path_, name_;
    int folder_ = -1;
    struct stat folder_info_{}, store_info_{};

    static bool own(const struct stat &info, mode_t mode) {
        return info.st_uid == geteuid() && (info.st_mode & (S_IFMT | 07777)) == mode;
    }
    static bool same(const struct stat &a, const struct stat &b) {
        return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_uid == b.st_uid &&
               a.st_mode == b.st_mode;
    }
    // 0 or the errno. It follows no link.
    int look(const QByteArray &name, struct stat &info) const {
        return ::fstatat(folder_, name.constData(), &info, AT_SYMLINK_NOFOLLOW) == 0 ? 0 : errno;
    }
    bool private_file(const QByteArray &name, struct stat &info) const {
        return look(name, info) == 0 && own(info, S_IFREG | 0600) && info.st_nlink == 1;
    }
};

// A normal, acknowledged commit whose report and owned value both say exactly this.
bool exact(const MigrationResult &result, qint32 head, qsizetype applied) {
    const auto &[work, reason, report] = result;
    const QVariantList expected{static_cast<int>(CatalogState::current), head, head,
                                static_cast<qlonglong>(applied)};
    return work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
           reason == MigrationReason::none && report && report->state == CatalogState::current &&
           report->version == head && report->target_version == head &&
           report->applied == applied && work.value &&
           work.value->metaType() == QMetaType::fromType<QVariantList>() &&
           std::ranges::equal(work.value->toList(), expected, [](const auto &a, const auto &b) {
               return a.metaType() == b.metaType() && a == b;
           });
}
} // namespace

UnfinishedCopy::Outcome UnfinishedCopy::run(const QString &database, qint32 from,
                                            const Setup &setup) {
    Outcome out;
    const auto *catalog = compiled();
    const CopyFiles files(database);
    // Format 1 never advances a store below v23 (#738).
    if (!catalog || !setup.supported ||
        *setup.supported <
            (catalog->manifest.catalog_format == 1 ? detail::sqlite_v23_step_data().version : 1) ||
        from < *setup.supported || from >= catalog->manifest.steps.size() || !files.intact(true))
        return out;
    const auto head = static_cast<qint32>(catalog->manifest.steps.size());
    out.end = End::failed;
    bool closed = false;
    try {
        QEventLoop loop;
        bool entered = false; // The step after `from` has begun.
        SqliteWriter writer;
        // One open and one run. True only for the exact result.
        const auto ran = [&](const auto &enqueue, std::optional<MigrationResult> &result,
                             qsizetype applied) {
            if (!files.intact(true) ||
                writer.open(database, production_profile.writer) != StorageError::none)
                return false;
            if (setup.opened)
                setup.opened(writer);
            const MigrationAdmission admission = enqueue([&](MigrationResult actual) {
                result = std::move(actual);
                loop.quit();
            });
            if (admission.error != StorageError::none)
                return false; // No completion follows.
            out.end = End::unknown;
            loop.exec(); // It returns after the completion, when the fence is released.
            if (!result || result->work.transaction == TransactionOutcome::outcome_unknown ||
                result->reason == MigrationReason::uncertain_outcome)
                return false;
            out.end = End::failed;
            return exact(*result, head, applied);
        };
        const auto advance = [&](auto done) {
            // `from` is bound here: another first step cancels, and so does a run without one.
            const auto cancel = [&entered, first = from + 1](const MigrationProgress &progress) {
                if (progress.checkpoint == MigrationCheckpoint::before_commit)
                    return !entered;
                if (progress.checkpoint == MigrationCheckpoint::before_begin || entered)
                    return false;
                entered = progress.version == first;
                return !entered;
            };
            return detail::SuccessorAdvanceExecution::enqueue(writer, compiled, cancel,
                                                              std::move(done), {}, {});
        };
        const auto verify = [&](auto done) {
            // As at startup: it never creates a store.
            const auto cancel = [](const MigrationProgress &progress) {
                return progress.checkpoint == MigrationCheckpoint::before_statement;
            };
            return detail::enqueue_fresh_store(writer, cancel, std::move(done));
        };
        // The applied commit closes the connection, so the second run opens the store again.
        if (ran(advance, out.advance, head - from) && ran(verify, out.verification, 0)) {
            const auto drained = [&] {
                closed = true;
                loop.quit();
            };
            if (writer.shutdown(drained) == StorageError::none)
                loop.exec();
        }
    } catch (...) { // `end` already says how far it came, and `closed` stays false.
    }
    if (closed && files.intact(false) && files.flushed())
        out.end = End::verified;
    return out;
}
} // namespace subathon::server::program
