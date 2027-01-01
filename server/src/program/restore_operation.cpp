// SPDX-License-Identifier: GPL-3.0-or-later
#include "restore_operation.hpp"

#include "backup_inside.hpp"
#include "backup_make.hpp"
#include "credential_repository_internal.hpp"
#include "writer_profile.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <algorithm>
#include <cerrno>
#include <exception>
#include <fcntl.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace subathon::server::program {
namespace {
using credential_detail::GuardedBytes;
using testing::RestoreCall;
using Bytes = std::span<const unsigned char>;
using End = RestoreEnd;

// The end is thrown, so that the writer closes and the outer function cleans up.
void need(bool passed, End otherwise) {
    if (!passed)
        throw otherwise;
}
// The result of a system call that sets errno. `exists` is the end for EEXIST.
int done(int result, End exists = End::io) {
    need(result >= 0 || (errno != ENOSPC && errno != EDQUOT), End::space);
    need(result >= 0, errno == EEXIST ? exists : End::io);
    return result;
}

// An open file or folder. It keeps its identity after it is closed.
struct Entry {
    const char *name; // For the hook of the tests, and of a file in the new folder.
    int fd = -1;
    struct stat info{};
    std::size_t bytes = 0; // Written so far.

    ~Entry() { (void)close(); }
    int close() { return fd < 0 ? 0 : ::close(std::exchange(fd, -1)); }
    void open(int in, const char *path, int flags) {
        fd = done(::openat(in, path, flags | O_NOFOLLOW | O_CLOEXEC, 0600));
        done(::fstat(fd, &info));
    }
    [[nodiscard]] bool own(mode_t mode) const {
        return info.st_uid == geteuid() && (info.st_mode & (S_IFMT | 07777)) == mode;
    }
    // Its present state under `path`, absent if that is another entry or has other rights.
    [[nodiscard]] std::optional<struct stat> now(int in, const char *path) const noexcept {
        struct stat found{};
        if (::fstatat(in, path, &found, AT_SYMLINK_NOFOLLOW) == 0 && found.st_dev == info.st_dev &&
            found.st_ino == info.st_ino && found.st_uid == info.st_uid &&
            found.st_mode == info.st_mode)
            return found;
        return {};
    }
};
QByteArray random_bytes() {
    QByteArray bytes(32, Qt::Uninitialized);
    randombytes_buf(bytes.data(), std::size_t(bytes.size()));
    return bytes;
}

// One restore. Until the mark it removes what it made, after that nothing.
class Restore {
  public:
    Restore(const testing::RestoreSetup &setup, RestoreOutcome &out) : setup_(setup), out_(out) {}

    void run(const char *archive, const char *recovery_key, const char *parent) {
        step(1);
        need(geteuid() != 0 && geteuid() == getuid(), End::unsafe);
        need(credential_detail::sodium_ready(), End::crypto);
        mark_ = setup_.values.value_or(RestoreMark{random_bytes(), {}, {}, {}});
        unfinished_ = "restore-unfinished-" + mark_.restore_ref.toHex();
        restored_ = "restored-" + mark_.restore_ref.toHex();
        step(2);
        files_.reserve(3); // A file that exists always gets its entry for clean().
        make_folder(parent);
        step(3);
        receive(archive, recovery_key);
        step(4);
        need(!out_.read.configuration_missing && out_.read.unopened == 0, End::incomplete);
        finish(store_);
        need(size(store_) == store_.bytes, End::contents);
        sync(folder_);
        step(5);
        QFile image(path(store_.name));
        // Both version bytes of the header: only the rollback mode needs no file beside the image.
        need(image.open(QIODevice::ReadOnly) && image.read(20).endsWith("\1\1"), End::contents);
        image.close(); // A later close would take the locks from SQLite.
        const auto before = inspect();
        need(before.owner, End::no_owner);
        step(6);
        save(configuration_, credential_detail::byte_view(before.configuration));
        if (key_) {
            save(key_file_, key_->bytes());
            const auto opened = provision({path(key_file_.name).toStdString()});
            const auto *error = std::get_if<CredentialError>(&opened);
            need(!error || *error != CredentialError::crypto_unavailable, End::crypto);
            need(!error, End::contents);
        }
        sync(folder_);
        step(7);
        mark(before.facts);
        step(8);
        check_folder();
        verify(before);
        step(9);
        need(safe_parents(parent_path_) && parent_.now(AT_FDCWD, parent_path_.constData()),
             End::unsafe);
        check_folder();
        const auto &id = before.facts.installation.current.installation_ref;
        RestoreOutcome published(End::published, RestoreLeft::nothing, out_.read,
                                 parent_path_ + '/' + restored_, QByteArray::fromStdString(id),
                                 key_.has_value());
        for (const auto *file : files_) {
            Entry again{file->name};
            again.open(folder_.fd, file->name, O_RDONLY);
            finish(again);
        }
        sync(folder_);
        step(10);
        (void)ask(RestoreCall::rename, "");
        done(::renameat2(parent_.fd, unfinished_.constData(), parent_.fd, restored_.constData(),
                         RENAME_NOREPLACE),
             End::occupied);
        out_.left = RestoreLeft::uncertain;
        step(11);
        sync(parent_);
        step(12);
        out_ = std::move(published);
    }

    // After a refusal. Before the mark it removes only the files and the empty folder of this call,
    // and never what somebody else has put under their names.
    void clean() noexcept {
        if (!made_ || out_.left != RestoreLeft::nothing)
            return;
        for (const auto *file : files_)
            if (file->now(folder_.fd, file->name))
                (void)::unlinkat(folder_.fd, file->name, 0);
        if (!folder_.now(parent_.fd, unfinished_.constData()) ||
            ::unlinkat(parent_.fd, unfinished_.constData(), AT_REMOVEDIR) != 0)
            out_.left = RestoreLeft::unfinished;
    }

  private:
    const testing::RestoreSetup &setup_;
    RestoreOutcome &out_;
    int step_ = 0;
    RestoreMark mark_;
    QByteArray parent_path_, unfinished_, restored_;
    Entry parent_{"parent"}, folder_{"folder"};
    bool made_ = false; // The folder exists.
    Entry store_{"store.sqlite"}, configuration_{"server.json"}, key_file_{"credential.key"};
    std::vector<const Entry *> files_; // What it has made of them.
    QByteArray included_;              // The configuration file of the archive, or empty.
    std::optional<GuardedBytes> key_;
    std::size_t key_size_ = 0;

    [[nodiscard]] QString path(const char *name) const {
        return QFile::decodeName(parent_path_ + '/' + unfinished_ + '/' + name);
    }

    // Every step and every call that a test can stop goes through here.
    std::size_t ask(RestoreCall call, const char *name) {
        const auto fault =
            setup_.before ? setup_.before(step_, call, name) : testing::RestoreFault{};
        errno = fault.error;
        done(fault.error == 0 ? 0 : -1);
        return fault.at_most;
    }
    void step(int number) {
        step_ = number;
        (void)ask(RestoreCall::step, "");
    }
    void sync(const Entry &entry) {
        (void)ask(RestoreCall::sync, entry.name);
        done(::fsync(entry.fd));
    }
    void finish(Entry &file) {
        sync(file);
        done(file.close());
    }

    void make_folder(const char *parent) {
        parent_path_ = parent;
        // Qt gets the path too, so it must be able to give back the same bytes.
        const auto text = QFile::decodeName(parent_path_);
        need(parent_path_.startsWith('/') && QDir::cleanPath(text) == text &&
                 QFile::encodeName(text) == parent_path_ && safe_parents(parent_path_),
             End::unsafe);
        parent_.open(AT_FDCWD, parent, O_RDONLY | O_DIRECTORY);
        need(parent_.info.st_uid == geteuid() && (parent_.info.st_mode & 0022) == 0, End::unsafe);
        const auto *name = unfinished_.constData();
        struct stat taken{};
        need(::fstatat(parent_.fd, restored_.constData(), &taken, AT_SYMLINK_NOFOLLOW) != 0,
             End::occupied);
        done(errno == ENOENT ? 0 : -1); // Any other failure does not say that the name is free.
        done(::mkdirat(parent_.fd, name, 0700), End::occupied);
        made_ = true;
        folder_.open(parent_.fd, name, O_RDONLY | O_DIRECTORY);
        need(folder_.own(S_IFDIR | 0700), End::unsafe);
        sync(parent_);
    }

    void receive(const char *archive, const char *recovery_key) {
        create(store_);
        std::exception_ptr cause; // Why this side stopped the reader.
        out_.read = read_backup(archive, recovery_key, [&](BackupSection section, Bytes part) {
            try {
                take(section, part);
            } catch (...) {
                cause = std::current_exception();
            }
            return !cause;
        });
        if (cause)
            std::rethrow_exception(cause);
        need(out_.read.status != BackupReadStatus::crypto_unavailable, End::crypto);
        need(out_.read.status == BackupReadStatus::opened, End::archive);
    }
    void take(BackupSection section, Bytes part) {
        if (section == BackupSection::database)
            return write(store_, part);
        if (section == BackupSection::configuration) {
            included_ += credential_detail::blob(part);
            return;
        }
        if (!key_)
            key_.emplace(credential_detail::RepositoryAccess::file_size);
        // Without locked memory there are no bytes.
        need(key_->bytes().size() - key_size_ >= part.size(), End::crypto);
        std::ranges::copy(part, key_->bytes().subspan(key_size_).begin());
        key_size_ += part.size();
    }

    void create(Entry &file) {
        file.open(folder_.fd, file.name, O_WRONLY | O_CREAT | O_EXCL);
        files_.push_back(&file);
        need(file.own(S_IFREG | 0600) && file.info.st_nlink == 1, End::unsafe);
    }
    void write(Entry &file, Bytes part) {
        while (!part.empty()) {
            const auto most = ask(RestoreCall::write, file.name);
            const auto count = ::write(file.fd, part.data(), std::min(part.size(), most));
            if (count < 0 && errno == EINTR)
                continue;
            done(count > 0 ? 0 : -1); // `ask` has reset errno.
            file.bytes += std::size_t(count);
            part = part.subspan(std::size_t(count));
        }
    }
    // The present size. Under its name must be the private file that this call made.
    [[nodiscard]] std::size_t size(const Entry &file) const {
        const auto now = file.now(folder_.fd, file.name);
        need(now && now->st_nlink == 1, End::contents);
        return std::size_t(now->st_size);
    }
    // Writes a whole file and compares what it reads back. Only locked memory gets it.
    void save(Entry &file, Bytes bytes) {
        create(file);
        write(file, bytes);
        finish(file);
        GuardedBytes buffer(4096);
        need(!buffer.bytes().empty(), End::crypto);
        QFile saved(path(file.name));
        need(size(file) == bytes.size() && saved.open(QIODevice::ReadOnly | QIODevice::Unbuffered),
             End::contents);
        while (!bytes.empty()) {
            const auto part = buffer.bytes().first(std::min(bytes.size(), buffer.bytes().size()));
            const auto count = qint64(part.size());
            need(saved.read(reinterpret_cast<char *>(part.data()), count) == count &&
                     std::ranges::equal(part, bytes.first(part.size())),
                 End::contents);
            bytes = bytes.subspan(part.size());
        }
    }
    // The folder has exactly the files of this call and nothing beside them.
    void check_folder() const {
        need(folder_.now(parent_.fd, unfinished_.constData()).has_value(), End::contents);
        for (const auto *file : files_)
            (void)size(*file);
        const auto every = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
        need(QDir(path("")).entryList(every).size() == std::ssize(files_), End::contents);
    }

    // Everything that check-backup checks, and what the mark needs.
    [[nodiscard]] RestoreInside inspect() const {
        const auto key = key_ ? key_->bytes() : Bytes();
        auto result = check_inside(
            {path(store_.name), qint64(size(store_)), included_, key, [] { return true; }, true});
        need(result.reason != MigrationReason::unsupported_version, End::version);
        need(!result.no_crypto, End::crypto);
        need(result.restore.has_value(), End::contents);
        return *std::move(result.restore);
    }
    void mark(const RestoreFacts &facts) {
        if (!setup_.values)
            mark_ = {mark_.restore_ref, random_bytes().toStdString(), random_bytes().toStdString(),
                     QDateTime::currentMSecsSinceEpoch()};
        need(mark_.utc_ms.value_or(0) > 0, End::mark);
        SqliteWriter writer;
        need(writer.open(path(store_.name), production_profile.writer) == StorageError::none,
             End::io);
        if (setup_.marking)
            setup_.marking(writer);
        out_.left = RestoreLeft::unfinished; // From here on nothing is removed.
        out_.end = End::mark;                // Also if the next call throws.
        need(mark_restored(writer, facts, mark_), End::mark);
        out_.end = End::io;
    }
    // The closed copy differs from the checked one only by the mark.
    void verify(const RestoreInside &before) const {
        const auto after = inspect();
        const auto &was = before.facts, &now = after.facts;
        const RestoreRow row(was.newest ? was.newest->ordinal + 1 : 1, mark_.restore_ref,
                             *mark_.utc_ms, was.highest_receipt, was.highest_group, false, true);
        const auto &[id, epoch] = now.installation.current;
        need(after.owner && after.configuration == before.configuration && now.newest == row &&
                 now.highest_receipt == row.highest_receipt &&
                 now.highest_group == row.highest_group &&
                 id == was.installation.current.installation_ref && epoch == mark_.epoch &&
                 now.installation.revision_ref == mark_.revision,
             End::contents);
    }
};
} // namespace

RestoreOutcome restore_backup(const char *archive, const char *recovery_key, const char *parent) {
    return testing::restore_backup(archive, recovery_key, parent, {});
}

RestoreOutcome testing::restore_backup(const char *archive, const char *recovery_key,
                                       const char *parent, const RestoreSetup &setup) {
    RestoreOutcome out; // `io` unless something says otherwise.
    Restore restore(setup, out);
    try {
        restore.run(archive, recovery_key, parent);
    } catch (End end) {
        out.end = end;
    } catch (...) {
    }
    if (out.end != End::published)
        restore.clean();
    return out;
}
} // namespace subathon::server::program
