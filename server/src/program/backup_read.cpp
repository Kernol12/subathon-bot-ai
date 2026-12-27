// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_read.hpp"

#include "backup_envelope.hpp"
#include "backup_key.hpp"
#include "credential_repository_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

namespace subathon::server::program {
namespace {
namespace backup = detail::backup;
using credential_detail::GuardedBytes;
using credential_detail::RepositoryAccess;
using Status = BackupReadStatus;
using View = std::span<const unsigned char>;

// SBKP version 1, see backup_make.hpp.
constexpr std::array<unsigned char, 4> content_magic{'S', 'B', 'K', 'P'};
constexpr unsigned char content_version = 1;
constexpr std::size_t prefix_size = 30;
constexpr std::uint64_t max_configuration_size = 262144;
constexpr unsigned char configuration_included = 1, configuration_unavailable = 2;

struct Fd {
    int value;
    explicit Fd(int fd) : value(fd) {}
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    ~Fd() {
        if (value >= 0)
            ::close(value);
    }
};

// Opens a file only for reading and does not wait for the writer of a pipe. `info` describes the
// opened file. If it cannot be opened, `info` only serves to keep the output away from it. `known`
// becomes false if a file may be there that nobody could look at.
int open_file(const char *path, struct stat &info, bool &known) {
    const int fd = ::open(path, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    if ((fd < 0 ? ::stat(path, &info) : ::fstat(fd, &info)) != 0) {
        known = known && fd < 0 && (errno == ENOENT || errno == ENOTDIR);
        info = {};
    }
    return fd;
}

// Whether an open file has the size and the times of the first look. Reading does not change them.
bool unchanged(int fd, const struct stat &first) {
    const auto same = [](const timespec &a, const timespec &b) {
        return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec;
    };
    struct stat now{};
    return ::fstat(fd, &now) == 0 && now.st_size == first.st_size &&
           same(now.st_mtim, first.st_mtim) && same(now.st_ctim, first.st_ctim);
}

// One read, repeated after a signal. 0 is the end and -1 a failure.
ssize_t read_some(int fd, std::span<unsigned char> into) noexcept {
    for (;;) {
        const auto count = ::read(fd, into.data(), into.size());
        if (count >= 0 || errno != EINTR)
            return count;
    }
}

// Reads the key file once into the caller's locked memory, which has one byte more than the file.
bool read_key(int fd, std::span<unsigned char> into) {
    std::size_t size = 0;
    while (size < into.size()) {
        const auto count = read_some(fd, into.subspan(size));
        if (count < 0)
            return false;
        if (count == 0)
            break;
        size += static_cast<std::size_t>(count);
    }
    return size == recovery_file::file_size &&
           std::ranges::equal(into.first<recovery_file::mark.size()>(), recovery_file::mark);
}

struct Archive final : backup::Source {
    int fd;
    explicit Archive(int file) : fd(file) {}
    backup::ReadResult read(std::span<unsigned char> into) noexcept override {
        const auto count = read_some(fd, into);
        if (count > 0)
            return {backup::ReadStatus::data, static_cast<std::size_t>(count)};
        return {count == 0 ? backup::ReadStatus::end : backup::ReadStatus::failure};
    }
};

std::uint64_t number(View big_endian) {
    std::uint64_t value = 0;
    for (const auto byte : big_endian)
        value = (value << 8) | byte;
    return value;
}

// Takes the authenticated content apart while it arrives, and refuses it at the first wrong field.
struct Content final : backup::Sink {
    const BackupTake &take;
    Status problem = Status::opened; // `opened` as long as nothing is wrong.
    bool begun = false, configuration_missing = false;
    std::uint64_t unopened = 0;
    struct Section {
        BackupSection name;
        std::uint64_t left = 0; // Declared bytes that have not arrived yet.
    };
    std::array<Section, 3> sections{Section{BackupSection::configuration},
                                    Section{BackupSection::credential_key},
                                    Section{BackupSection::database}};

    explicit Content(const BackupTake &function) : take(function) {}
    backup::WriteResult write(View bytes) noexcept override {
        try {
            problem = consume(bytes);
        } catch (...) {
            problem = Status::stopped; // From the caller's function.
        }
        return problem == Status::opened ? backup::WriteResult::ok
                                         : backup::WriteResult::io_failure;
    }
    // After the end of the archive: every declared byte has arrived.
    [[nodiscard]] bool complete() const {
        return begun && std::ranges::all_of(sections, [](const auto &s) { return s.left == 0; });
    }

    Status consume(View bytes) {
        if (!begun) {
            // The first frame holds the whole prefix, or the content is shorter than that.
            if (const auto wrong = read_prefix(bytes); wrong != Status::opened)
                return wrong;
            begun = true;
            bytes = bytes.subspan(prefix_size);
        }
        for (auto &[name, left] : sections) {
            const auto part =
                bytes.first(static_cast<std::size_t>(std::min<std::uint64_t>(left, bytes.size())));
            if (part.empty())
                continue;
            if (name == BackupSection::credential_key && !key_magic_fits(part, left))
                return Status::damaged;
            if (!take(name, part))
                return Status::stopped;
            left -= part.size();
            bytes = bytes.subspan(part.size());
        }
        return bytes.empty() ? Status::opened : Status::damaged; // A byte after the database.
    }

    Status read_prefix(View bytes) {
        if (bytes.size() < prefix_size ||
            !std::ranges::equal(bytes.first<content_magic.size()>(), content_magic))
            return Status::damaged;
        if (bytes[4] != content_version)
            return Status::unsupported;
        const auto mode = bytes[5];
        const auto configuration = number(bytes.subspan<6, 4>());
        const auto keys = number(bytes.subspan<10, 4>());
        const auto database = number(bytes.subspan<22, 8>());
        if (mode > configuration_unavailable ||                                 // Unknown mode.
            (mode == configuration_included) != (configuration != 0) ||         // Mode without F.
            configuration > max_configuration_size ||                           // Too large.
            keys > 1 ||                                                         // Too many.
            database == 0 ||                                                    // No database.
            database > backup::max_content_size - prefix_size - configuration - // Cannot wrap.
                           keys * RepositoryAccess::file_size)
            return Status::damaged;
        configuration_missing = mode == configuration_unavailable;
        unopened = number(bytes.subspan<14, 8>());
        sections[0].left = configuration;
        sections[1].left = keys * RepositoryAccess::file_size;
        sections[2].left = database;
        return Status::opened;
    }

    // The magic can lie in two frames.
    static bool key_magic_fits(View part, std::uint64_t left) {
        const auto &magic = RepositoryAccess::file_magic;
        const auto at = std::min(magic.size(), std::size_t(RepositoryAccess::file_size - left));
        const auto count = std::min(part.size(), magic.size() - at);
        return std::ranges::equal(part.first(count), std::span(magic).subspan(at, count));
    }
};

Status status_of(backup::Result result, const Content &content) {
    switch (result) {
    case backup::Result::ok:
        return content.complete() ? Status::opened : Status::damaged;
    case backup::Result::io_failure: // From the content or from reading the archive.
        return content.problem == Status::opened ? Status::archive_file : content.problem;
    case backup::Result::unsupported:
        return Status::unsupported;
    case backup::Result::limit:
        return Status::limit;
    case backup::Result::other_recipient:
        return Status::other_recipient;
    case backup::Result::crypto_unavailable:
        return Status::crypto_unavailable;
    default: // `invalid`. No other result can happen here.
        return Status::damaged;
    }
}
} // namespace

bool key_file_refused(const struct stat &key_info, uid_t caller) {
    return !S_ISREG(key_info.st_mode) || key_info.st_uid != caller ||
           (key_info.st_mode & 0077) != 0;
}

BackupRead read_backup(const char *archive, const char *key, const BackupTake &take) {
    BackupRead read{Status::archive_file};
    auto &[archive_info, key_info] = read.inputs;
    read.inputs_known = true;
    const Fd archive_file(open_file(archive, archive_info, read.inputs_known));
    const Fd key_file(open_file(key, key_info, read.inputs_known));
    if (archive_file.value < 0 || !S_ISREG(archive_info.st_mode))
        return read;
    read.status = Status::key_file;
    if (key_file.value < 0 || key_file_refused(key_info, geteuid()))
        return read;

    read.status = Status::crypto_unavailable;
    if (!credential_detail::sodium_ready())
        return read;
    GuardedBytes record(recovery_file::file_size + 1);
    if (record.bytes().empty())
        return read;
    read.status = Status::key_file;
    if (!read_key(key_file.value, record.bytes()))
        return read;

    const View pair = record.bytes();
    Archive source(archive_file.value);
    Content content(take);
    const std::atomic_bool stop{false};
    const auto result =
        backup::open(source,
                     {pair.subspan<recovery_file::mark.size(), recovery_file::key_size>(),
                      pair.subspan<recovery_file::secret_offset, recovery_file::key_size>()},
                     content, backup::max_content_size, stop);
    read.status = status_of(result, content);
    if (read.status != Status::opened)
        return read;
    if (!unchanged(archive_file.value, archive_info)) {
        read.status = Status::archive_file;
    } else if (!unchanged(key_file.value, key_info)) {
        read.status = Status::key_file;
    } else {
        read.configuration_missing = content.configuration_missing;
        read.unopened = content.unopened;
    }
    return read;
}
} // namespace subathon::server::program
