// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_request.hpp"

#include <QCryptographicHash>
#include <QDate>
#include <QFile>
#include <QRegularExpression>
#include <QtEndian>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <sys/stat.h>
#include <unistd.h>

namespace subathon::server::program {
namespace {
constexpr qint64 record_limit = 1024;

QByteArray sha256(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}
bool matches(const char *pattern, const QByteArray &text) {
    return QRegularExpression(pattern).match(QString::fromLatin1(text)).hasMatch();
}
bool is_hash(const QByteArray &text) { return matches(R"(\A[0-9a-f]{64}\z)", text); }
bool is_failure(const QByteArray &line) {
    return std::ranges::any_of(failure::all,
                               [&](const char *known) { return line + '\n' == known; });
}

bool private_file(const struct stat &info) {
    return info.st_uid == geteuid() && (info.st_mode & (S_IFMT | 07777)) == (S_IFREG | 0600) &&
           info.st_nlink == 1;
}
// Opens a private file directly in the folder. The file closes itself.
bool open_private(QFile &file, int folder, const QByteArray &name, struct stat &info) {
    const int fd =
        ::openat(folder, name.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    return fd >= 0 && file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle) &&
           ::fstat(fd, &info) == 0 && private_file(info);
}
} // namespace

bool is_utc(const QByteArray &text) {
    return matches(R"(\A[0-9]{8}T(?:[01][0-9]|2[0-3])[0-5][0-9][0-5][0-9]Z\z)", text) &&
           QDate::fromString(QString::fromLatin1(text.first(8)), "yyyyMMdd").isValid();
}
QByteArray BackupRecord::name() const {
    return "backup-" + utc + '-' + id + (result == "incomplete" ? "-incomplete.sbke" : ".sbke");
}
QByteArray BackupRecord::text() const {
    QByteArrayList lines{"1", id, QByteArray::number(number), kind, request, utc, result};
    const bool complete = result == "complete";
    if (result == "failed")
        lines << failure;
    if (complete || result == "incomplete")
        lines << name() << QByteArray::number(bytes) << archive << store;
    if (complete && kind == "pre-upgrade")
        lines << database << wal;
    const auto before = lines.join('\n') + '\n';
    return before + sha256(before) + '\n';
}

QByteArray hash_values(const QByteArrayList &values) {
    QByteArray framed;
    for (const auto &value : values) {
        const auto size = qToBigEndian(quint32(value.size()));
        framed.append(reinterpret_cast<const char *>(&size), sizeof size).append(value);
    }
    return sha256(framed);
}

std::optional<FileHash> hash_file(int fd) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(1 << 20, Qt::Uninitialized);
    FileHash result;
    for (;;) {
        const auto count = ::read(fd, buffer.data(), std::size_t(buffer.size()));
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0)
            return {};
        if (count == 0)
            break;
        hash.addData(QByteArrayView(buffer.constData(), count));
        result.bytes += quint64(count);
    }
    result.sha256 = hash.result().toHex();
    return result;
}

RecordRead read_record(int requests, const QByteArray &id, BackupRecord &into) {
    struct stat info{};
    if (::fstatat(requests, id.constData(), &info, AT_SYMLINK_NOFOLLOW) != 0 && errno == ENOENT)
        return RecordRead::missing;
    QFile file;
    if (!open_private(file, requests, id, info) || info.st_size > record_limit)
        return RecordRead::damaged;
    const auto text = file.read(record_limit + 1);
    const auto line = text.split('\n');
    BackupRecord record;
    record.id = id;
    record.number = line.value(2).toULongLong();
    record.kind = line.value(3);
    record.request = line.value(4);
    record.utc = line.value(5);
    record.result = line.value(6);
    const bool complete = record.result == "complete";
    bool sound = record.number > 0 && is_hash(record.request) && is_utc(record.utc) &&
                 matches(R"(\A(?:manual|automatic|pre-upgrade)\z)", record.kind);
    if (record.result == "failed") {
        record.failure = line.value(7);
        sound = sound && is_failure(record.failure);
    } else if (complete || record.result == "incomplete") {
        record.bytes = line.value(8).toULongLong();
        record.archive = line.value(9);
        record.store = line.value(10);
        sound = sound && is_hash(record.archive) && is_hash(record.store);
        if (complete && record.kind == "pre-upgrade") {
            record.database = line.value(11);
            record.wal = line.value(12);
            sound = sound && is_hash(record.database) && (record.wal == "-" || is_hash(record.wal));
        }
    } else {
        sound = sound && record.result == "pending";
    }
    // The way back covers the version, the ID, the name, the form of each number, the number of
    // lines and the last hash.
    if (!sound || record.text() != text)
        return RecordRead::damaged;
    into = std::move(record);
    return RecordRead::sound;
}

std::vector<BackupRecord> read_records(int requests, const QString &path) {
    std::vector<BackupRecord> records;
    for (const auto &entry :
         std::filesystem::directory_iterator(QFile::encodeName(path).toStdString())) {
        const auto id = QByteArray::fromStdString(entry.path().filename().string());
        BackupRecord record;
        if (matches(R"(\A[0-9a-f]{32}\z)", id) &&
            read_record(requests, id, record) == RecordRead::sound)
            records.push_back(std::move(record));
    }
    std::ranges::sort(records, std::ranges::greater{}, &BackupRecord::number);
    return records;
}

bool proven(int backups, const BackupRecord &record) {
    const auto same = [](const timespec &a, const timespec &b) {
        return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec;
    };
    QFile file;
    struct stat info{}, now{};
    const auto name = record.name();
    if (!open_private(file, backups, name, info) || quint64(info.st_size) != record.bytes)
        return false;
    const auto hash = hash_file(file.handle());
    // The name must still lead to the file that was read, and nobody wrote to it since.
    return hash && hash->bytes == record.bytes && hash->sha256 == record.archive &&
           ::fstatat(backups, name.constData(), &now, AT_SYMLINK_NOFOLLOW) == 0 &&
           private_file(now) && now.st_dev == info.st_dev && now.st_ino == info.st_ino &&
           now.st_size == info.st_size && same(now.st_mtim, info.st_mtim) &&
           same(now.st_ctim, info.st_ctim);
}

bool remove_surplus(int backups, const std::vector<BackupRecord> &newest_first,
                    const QByteArray &store, int keep) noexcept {
    try {
        const auto counts = [&](const BackupRecord &record) {
            return record.kind == "automatic" && record.result == "complete" &&
                   record.store == store;
        };
        if (std::ranges::count_if(newest_first, counts) <= keep)
            return true;
        bool removed = true;
        for (const auto &record : newest_first) {
            if (!counts(record) || !proven(backups, record))
                continue;
            if (keep > 0)
                --keep;
            else if (::unlinkat(backups, record.name().constData(), 0) != 0)
                removed = false;
        }
        return ::fsync(backups) == 0 && removed;
    } catch (const std::exception &) {
        return false;
    }
}

bool remove_unfinished(int backups, const QString &path) noexcept {
    try {
        bool removed = true;
        for (const auto &entry :
             std::filesystem::directory_iterator(QFile::encodeName(path).toStdString())) {
            const auto name = QByteArray::fromStdString(entry.path().filename().string());
            struct stat info{};
            if (matches(R"(\A\.backup-[0-9a-f]{32}\.part\z)", name) &&
                (::fstatat(backups, name.constData(), &info, AT_SYMLINK_NOFOLLOW) != 0 ||
                 (S_ISREG(info.st_mode) && info.st_uid == geteuid() &&
                  ::unlinkat(backups, name.constData(), 0) != 0)))
                removed = false;
        }
        return removed;
    } catch (const std::exception &) {
        return false;
    }
}
} // namespace subathon::server::program
