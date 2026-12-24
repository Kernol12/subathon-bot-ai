// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_key.hpp"
#include "credential_internal.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace subathon::server::program {
namespace {
using credential_detail::GuardedBytes;
using testing::BackupKeyFault;
using testing::BackupKeySetup;
using Step = testing::BackupKeyStep;
using View = std::span<const unsigned char>;

constexpr auto key_name = "backup-recovery.key";
constexpr std::array<unsigned char, 5> mark{'S', 'B', 'K', 'R', 1};
constexpr std::size_t key_size = 32;
constexpr std::size_t secret_offset = mark.size() + key_size;
constexpr std::size_t file_size = secret_offset + key_size;
constexpr std::size_t check_size = 4;
static_assert(crypto_box_PUBLICKEYBYTES == key_size && crypto_box_SECRETKEYBYTES == key_size &&
              file_size == 69);

// The lines of the contract. A null pointer in place of one means success.
constexpr auto usage = "Run subathon-server make-backup-key with no other arguments.\n";
constexpr auto wrong_place = "Use a folder of your own that nobody else can write to, on a Linux "
                             "file system, and do not run as root.\n";
constexpr auto exists = "backup-recovery.key already exists. Nothing was replaced.\n";
constexpr auto no_key = "Could not create a secure backup key.\n";
constexpr auto disk_full = "The disk is full. No key was saved.\n";
constexpr auto not_saved = "Could not save the backup key.\n";
constexpr auto leftover = "A temporary key file may remain. Keep this folder private.\n";
constexpr auto uncertain =
    "Could not confirm the save. Keep backup-recovery.key and check it before use.\n";
constexpr auto not_shown = "The key was saved. Could not show its public key.\n";

// The line for a failed create, write, file sync, close or rename.
const char *save_error() { return errno == ENOSPC || errno == EDQUOT ? disk_full : not_saved; }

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

// Lets a write to a closed pipe or beyond the file-size limit fail in place of ending the process.
class IgnoredSignals {
  public:
    IgnoredSignals() {
        struct sigaction ignore{};
        ignore.sa_handler = SIG_IGN;
        for (auto &entry : entries_)
            entry.ignored = sigaction(entry.number, &ignore, &entry.previous) == 0;
    }
    IgnoredSignals(const IgnoredSignals &) = delete;
    IgnoredSignals &operator=(const IgnoredSignals &) = delete;
    ~IgnoredSignals() {
        for (const auto &entry : entries_)
            if (entry.ignored)
                sigaction(entry.number, &entry.previous, nullptr);
    }
    [[nodiscard]] bool ready() const { return entries_[0].ignored && entries_[1].ignored; }

  private:
    struct Entry {
        int number;
        bool ignored = false;
        struct sigaction previous{};
    };
    std::array<Entry, 2> entries_{Entry{SIGPIPE}, Entry{SIGXFSZ}};
};

bool same_file(const struct stat &a, const struct stat &b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

std::string hex(View bytes) {
    std::string text(bytes.size() * 2 + 1, '\0');
    sodium_bin2hex(text.data(), text.size(), bytes.data(), bytes.size());
    text.pop_back();
    return text;
}

// Writes all of `text` without a buffer.
bool print(int fd, std::string_view text) {
    while (!text.empty()) {
        const auto count = ::write(fd, text.data(), text.size());
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            break;
        text.remove_prefix(static_cast<std::size_t>(count));
    }
    return text.empty();
}

class Command {
  public:
    explicit Command(const BackupKeySetup &setup) : setup_(setup) {}

    int run(int argc) {
        const IgnoredSignals signals; // Until the command ends.
        // save() has erased the pair and closed its descriptors before anything is printed.
        const char *problem = !signals.ready() ? not_saved : argc == 2 ? save() : usage;
        if (!problem &&
            !print(setup_.out, "Saved backup-recovery.key. Keep it private and save a copy "
                               "offline.\nPublic key for the server: SBK1-" +
                                   hex(public_key_) + '-' + hex(View(digest_).first(check_size)) +
                                   '\n'))
            problem = not_shown;
        if (!problem)
            return EXIT_SUCCESS;
        if (!error_output_is_key())
            print(setup_.err, problem); // Best effort. The exit code tells of the failure too.
        return EXIT_FAILURE;
    }

  private:
    BackupKeyFault before(Step step) const {
        return setup_.before ? setup_.before(step, scratch_) : BackupKeyFault{};
    }
    // Makes one call of the kind that returns -1 and sets errno, unless a test lets it fail.
    template <class Call> int attempt(Step step, Call call) const {
        if (const auto fault = before(step); fault.error) {
            errno = fault.error;
            return -1;
        }
        return call();
    }

    // The caller can have the existing key open as standard error, also through a link.
    bool error_output_is_key() const {
        struct stat error{}, key{};
        return fstat(setup_.err, &error) == 0 && ::stat(key_name, &key) == 0 &&
               same_file(error, key);
    }

    const char *save() {
        if (setup_.real_user != setup_.effective_user || setup_.effective_user == 0)
            return wrong_place;
        const Fd folder(attempt(Step::open_folder,
                                [] { return ::open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC); }));
        struct stat info{};
        if (folder.value < 0 ||
            attempt(Step::inspect_folder, [&] { return fstat(folder.value, &info); }) != 0)
            return not_saved;
        if (info.st_uid != setup_.effective_user || (info.st_mode & 0022) != 0)
            return wrong_place;
        if (attempt(Step::inspect_target, [&] {
                return fstatat(folder.value, key_name, &info, AT_SYMLINK_NOFOLLOW);
            }) == 0)
            return exists;
        if (errno != ENOENT)
            return not_saved;

        if (!credential_detail::sodium_ready())
            return no_key;
        std::array<unsigned char, 16> random;
        randombytes_buf(random.data(), random.size());
        // Made before the pair exists, so that nothing can throw while it does.
        auto name = ".backup-key-" + hex(random);
        GuardedBytes record(file_size);
        const auto bytes = record.bytes();
        if (bytes.empty())
            return no_key;
        std::ranges::copy(mark, bytes.begin());
        const auto open_key = bytes.subspan(mark.size(), key_size);
        if (attempt(Step::generate,
                    [&] { return crypto_box_keypair(open_key.data(), &bytes[secret_offset]); }) !=
                0 ||
            attempt(Step::hash, [&] {
                return crypto_hash_sha256(digest_.data(), open_key.data(), open_key.size());
            }) != 0)
            return no_key;
        std::ranges::copy(open_key, public_key_.begin());

        scratch_ = std::move(name);
        Fd file(attempt(Step::create, [&] {
            return openat(folder.value, scratch_.c_str(),
                          O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        }));
        if (file.value < 0)
            return save_error();
        struct stat own{};
        const bool known = fstat(file.value, &own) == 0;
        if (const auto *problem = publish(folder.value, file, bytes))
            return known && remove(folder.value, own) ? problem : leftover;
        // The name is final from here on. Nothing removes the file or tries again.
        return attempt(Step::sync_folder, [&] { return fsync(folder.value); }) == 0 ? nullptr
                                                                                    : uncertain;
    }

    // Fills the new, empty file and gives it its final name.
    const char *publish(int folder, Fd &file, View bytes) const {
        struct stat info{};
        // A file system without Linux modes refuses the change or shows another mode after it.
        if (attempt(Step::secure, [&] { return fchmod(file.value, 0600); }) != 0)
            return errno == EPERM ? wrong_place : not_saved;
        if (attempt(Step::inspect_scratch, [&] { return fstat(file.value, &info); }) != 0 ||
            !S_ISREG(info.st_mode) || info.st_nlink != 1 || info.st_uid != setup_.effective_user)
            return not_saved;
        if ((info.st_mode & 07777) != 0600)
            return wrong_place;

        while (!bytes.empty()) {
            const auto fault = before(Step::write);
            errno = fault.error;
            const auto count = fault.error ? -1
                                           : ::write(file.value, bytes.data(),
                                                     std::min(bytes.size(), fault.at_most));
            if (count < 0 && errno == EINTR)
                continue;
            if (count <= 0)
                return count < 0 ? save_error() : not_saved;
            bytes = bytes.subspan(static_cast<std::size_t>(count));
        }
        if (attempt(Step::sync_file, [&] { return fsync(file.value); }) != 0)
            return save_error();
        // Closed exactly once, also when a test lets the close fail.
        const auto fault = before(Step::close);
        const int closed = ::close(std::exchange(file.value, -1));
        if (fault.error)
            errno = fault.error;
        if (closed != 0 || fault.error)
            return save_error();
        if (attempt(Step::rename, [&] {
                return renameat2(folder, scratch_.c_str(), folder, key_name, RENAME_NOREPLACE);
            }) != 0)
            return errno == EEXIST ? exists : save_error();
        return nullptr;
    }

    // Removes the new file only while its name still means that file.
    bool remove(int folder, const struct stat &own) const {
        struct stat now{};
        return fstatat(folder, scratch_.c_str(), &now, AT_SYMLINK_NOFOLLOW) == 0 &&
               same_file(now, own) && attempt(Step::remove_scratch, [&] {
                                          return unlinkat(folder, scratch_.c_str(), 0);
                                      }) == 0;
    }

    const BackupKeySetup &setup_;
    std::string scratch_;
    std::array<unsigned char, key_size> public_key_{};
    std::array<unsigned char, crypto_hash_sha256_BYTES> digest_{};
};
} // namespace

int run_backup_key(int argc) {
    const BackupKeySetup setup{getuid(), geteuid(), STDOUT_FILENO, STDERR_FILENO, {}};
    return Command(setup).run(argc);
}

int testing::run_backup_key(int argc, const BackupKeySetup &setup) {
    return Command(setup).run(argc);
}
} // namespace subathon::server::program
