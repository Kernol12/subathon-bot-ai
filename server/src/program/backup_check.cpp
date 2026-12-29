// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_inside.hpp"
#include "backup_read.hpp"
#include "credential_repository_internal.hpp"
#include "restore.hpp"

#include <QCoreApplication>
#include <QFile>
#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace subathon::server::program {
namespace {
using credential_detail::GuardedBytes;
using credential_detail::RepositoryAccess;
using testing::BackupCheckSetup;
using testing::BackupCheckStep;
constexpr auto usage = "Run subathon-server check-backup ARCHIVE --recovery-key FILE.\n";
constexpr auto not_shown = "Could not show the result.\n";
constexpr auto no_crypto = "Could not use the encryption library or protected memory.\n";
constexpr auto no_copy = "Could not make the temporary copy of the database. It needs a private "
                         "folder with enough free space. TMPDIR chooses the folder.\n";
constexpr auto copy_remains =
    "A temporary database may remain. Keep the temporary folder private.\n";
constexpr auto was_interrupted = "The backup check was interrupted.\n";
constexpr auto bad_contents = "The database or its saved settings could not be verified.\n";
constexpr auto other_version = "This program cannot check this database version.\n";

const char *refusal(BackupReadStatus status) {
    switch (status) {
    case BackupReadStatus::archive_file:
        return "Check the backup file and its permissions.\n";
    case BackupReadStatus::key_file:
        return "Check the recovery key file. Only your account may have access to it "
               "(chmod 600).\n";
    case BackupReadStatus::crypto_unavailable:
        return no_crypto;
    case BackupReadStatus::other_recipient:
        return "This backup may need another recovery key.\n";
    case BackupReadStatus::unsupported:
        return "Unsupported backup version.\n";
    case BackupReadStatus::limit:
        return "The backup is too large.\n";
    default: // `damaged`. The caller knows why it stopped the reading.
        return "The backup is damaged or the key is wrong.\n";
    }
}

// Writes all of `text` without a buffer, but nothing into one of the two files or into a regular
// file that could be one of them.
bool print(int fd, std::string_view text, const BackupRead &read) {
    struct stat out{};
    if (fstat(fd, &out) != 0 || (S_ISREG(out.st_mode) && !read.inputs_known))
        return false;
    if (std::ranges::any_of(read.inputs, [&](const struct stat &input) {
            return input.st_dev == out.st_dev && input.st_ino == out.st_ino;
        }))
        return false;
    while (!text.empty()) {
        const auto count = ::write(fd, text.data(), text.size());
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            return false;
        text.remove_prefix(static_cast<std::size_t>(count));
    }
    return true;
}

volatile std::sig_atomic_t interrupted = 0;
extern "C" void interrupt(int) { interrupted = 1; }

// While the temporary copy exists, a signal that would end the process only sets the flag. An
// ignored signal stays ignored.
class Signals {
  public:
    Signals() {
        interrupted = 0;
        struct sigaction flag{};
        flag.sa_handler = interrupt;
        sigemptyset(&flag.sa_mask);
        for (std::size_t i = 0; i < numbers.size() && ready_; ++i) {
            ready_ = ::sigaction(numbers[i], nullptr, &before_[i]) == 0;
            if (ready_ && before_[i].sa_handler != SIG_IGN)
                ready_ = changed_[i] = ::sigaction(numbers[i], &flag, nullptr) == 0;
        }
    }
    Signals(const Signals &) = delete;
    Signals &operator=(const Signals &) = delete;
    ~Signals() {
        for (std::size_t i = 0; i < numbers.size(); ++i)
            if (changed_[i])
                ::sigaction(numbers[i], &before_[i], nullptr);
    }
    // False if one of them could still end the process.
    [[nodiscard]] bool ready() const { return ready_; }

  private:
    static constexpr std::array numbers{SIGINT, SIGTERM, SIGHUP};
    std::array<struct sigaction, numbers.size()> before_{};
    std::array<bool, numbers.size()> changed_{};
    bool ready_ = true;
};

// Nobody but root and this user can change where the path leads. It has no links. Everyone may
// write into a sticky folder of root such as /tmp, because nobody can replace an entry of another
// user there.
bool safe_folder(std::string path) {
    for (;;) {
        struct stat info{};
        if (::lstat(path.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) ||
            (info.st_uid != 0 && info.st_uid != geteuid()) ||
            ((info.st_mode & 0022) != 0 && (info.st_uid != 0 || (info.st_mode & S_ISVTX) == 0)))
            return false;
        if (path == "/")
            return true;
        path.resize(std::max<std::size_t>(path.rfind('/'), 1));
    }
}

bool same(const struct stat &a, const struct stat &b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}
bool own(const struct stat &info, mode_t mode) {
    return info.st_uid == geteuid() && (info.st_mode & (S_IFMT | 0777)) == mode;
}

// The private copy of the database: one file in a new folder. Only remove() says whether it is
// gone, and it touches nothing but these two.
class Copy {
  public:
    Copy() = default;
    Copy(const Copy &) = delete;
    Copy &operator=(const Copy &) = delete;
    ~Copy() { (void)remove(); }

    [[nodiscard]] const std::string &image() const { return image_; }
    [[nodiscard]] std::uint64_t bytes() const { return bytes_; }

    // The first bytes make the folder and the file.
    bool write(std::span<const unsigned char> part) {
        if (folder_.empty() && !create())
            return false;
        while (!part.empty()) {
            const auto count = ::write(file_, part.data(), part.size());
            if (count < 0 && errno == EINTR && interrupted == 0)
                continue;
            if (count <= 0)
                return false;
            bytes_ += static_cast<std::size_t>(count);
            part = part.subspan(static_cast<std::size_t>(count));
        }
        return true;
    }
    // After the last byte. The file then has exactly the written size.
    bool finish() {
        struct stat info{};
        return file_ >= 0 && ::fsync(file_) == 0 && ::fstat(file_, &info) == 0 &&
               info.st_size >= 0 && static_cast<std::uint64_t>(info.st_size) == bytes_ && close();
    }
    // False if one of the two is not known to be gone. The signals then have their earlier effect.
    bool remove() {
        (void)close();
        struct stat now{};
        if (has_file_ && ::lstat(image_.c_str(), &now) == 0 && same(now, file_info_) &&
            ::unlink(image_.c_str()) == 0)
            has_file_ = false;
        // The folder is only removed when it is empty.
        if (has_folder_ && !has_file_ && ::lstat(folder_.c_str(), &now) == 0 &&
            same(now, folder_info_) && ::rmdir(folder_.c_str()) == 0)
            has_folder_ = false;
        signals_.reset();
        return !has_folder_;
    }

  private:
    std::string folder_, image_;
    struct stat folder_info_{}, file_info_{};
    bool has_folder_ = false, has_file_ = false;
    int file_ = -1;
    std::uint64_t bytes_ = 0;
    std::optional<Signals> signals_;

    bool create() {
        const char *chosen = std::getenv("TMPDIR");
        std::string base = chosen && *chosen != '\0' ? chosen : "/tmp";
        while (base.size() > 1 && base.ends_with('/'))
            base.pop_back();
        // SQLite gets the path through Qt, so Qt must be able to give back the same bytes.
        if (!base.starts_with('/') || !safe_folder(base) ||
            QFile::encodeName(QFile::decodeName(base.c_str())).toStdString() != base)
            return false;
        folder_ = (base == "/" ? "" : base) + "/subathon-check-XXXXXX";
        signals_.emplace();
        if (!signals_->ready() || !::mkdtemp(folder_.data()))
            return false;
        has_folder_ = true;
        if (::lstat(folder_.c_str(), &folder_info_) != 0 || !own(folder_info_, S_IFDIR | 0700))
            return false;
        image_ = folder_ + "/image.sqlite";
        file_ = ::open(image_.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (file_ < 0)
            return false;
        has_file_ = true;
        return ::fstat(file_, &file_info_) == 0 && own(file_info_, S_IFREG | 0600) &&
               file_info_.st_nlink == 1;
    }
    bool close() { return file_ < 0 || ::close(std::exchange(file_, -1)) == 0; }
};

// Takes the sections of the archive. Nothing here looks into them.
struct Received {
    const BackupCheckSetup &setup;
    const char *problem = no_copy; // Why the reading was stopped.
    QByteArray configuration{};
    std::optional<GuardedBytes> key{};
    std::size_t key_size = 0;
    bool waits_for_review = false; // Set by a check that every part has passed.
    Copy copy{};

    bool take(BackupSection name, std::span<const unsigned char> part) {
        if (name == BackupSection::configuration) {
            configuration += credential_detail::blob(part);
            return true;
        }
        if (name == BackupSection::credential_key) {
            if (!key)
                key.emplace(RepositoryAccess::file_size);
            if (key->bytes().size() - key_size < part.size()) {
                problem = no_crypto; // The memory could not be locked.
                return false;
            }
            std::ranges::copy(part, key->bytes().subspan(key_size).begin());
            key_size += part.size();
            return true;
        }
        const bool first = copy.bytes() == 0;
        if (!copy.write(part))
            return false;
        if (first && setup.at)
            setup.at(BackupCheckStep::wrote, copy.image());
        return interrupted == 0;
    }
};

// Null: every check passed. The copy is gone before the first check, or it is reported.
const char *check(Received &received, char **argv) {
    const char *problem = bad_contents;
    if (!received.copy.finish())
        return no_copy;
    // Qt loads the SQL driver through its application. Its own messages can hold a path.
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &) {});
    int count = 1;
    std::optional<QCoreApplication> app;
    if (!QCoreApplication::instance())
        app.emplace(count, argv);
    const auto step = [&](BackupCheckStep now) {
        if (received.setup.at)
            received.setup.at(now, received.copy.image());
    };
    step(BackupCheckStep::open);
    const auto [reason, crypto_failed, waiting, unasked] = check_inside(
        {QFile::decodeName(received.copy.image().c_str()),
         static_cast<qint64>(received.copy.bytes()), received.configuration,
         received.key ? std::as_const(*received.key).bytes() : std::span<const unsigned char>{},
         [&] {
             if (!received.copy.remove()) {
                 problem = copy_remains;
                 return false;
             }
             if (interrupted != 0) {
                 problem = was_interrupted;
                 return false;
             }
             step(BackupCheckStep::inspect);
             return true;
         }});
    received.waits_for_review = waiting;
    if (reason == MigrationReason::none)
        return nullptr;
    if (reason == MigrationReason::unsupported_version)
        return other_version;
    return crypto_failed ? no_crypto : problem;
}
} // namespace

int run_check_backup(int argc, char **argv) {
    return testing::run_check_backup(argc, argv, {STDOUT_FILENO, STDERR_FILENO, {}});
}

int testing::run_check_backup(int argc, char **argv, const BackupCheckSetup &setup) {
    // A closed output or a file-size limit is an ordinary failure and does not end the process.
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGXFSZ, SIG_IGN);
    BackupRead read{BackupReadStatus::stopped};
    const auto refuse = [&](std::string_view line) {
        print(setup.err, line, read); // Best effort. The exit code tells of the failure too.
        return EXIT_FAILURE;
    };
    if (argc != 5 || *argv[2] == '\0' || std::string_view(argv[3]) != "--recovery-key" ||
        *argv[4] == '\0')
        return refuse(usage);
    Received received{setup};
    interrupted = 0;
    const char *problem = nullptr;
    bool complete = false;
    try {
        read = read_backup(argv[2], argv[4], [&](BackupSection name, auto part) {
            return received.take(name, part);
        });
        complete = read.status == BackupReadStatus::opened && !read.configuration_missing &&
                   read.unopened == 0;
        if (read.status == BackupReadStatus::stopped)
            problem = received.problem;
        else if (read.status != BackupReadStatus::opened)
            problem = refusal(read.status);
        else if (complete && interrupted == 0)
            problem = check(received, argv);
    } catch (...) {
        problem = bad_contents;
    }
    if (!received.copy.remove())
        problem = copy_remains;
    else if (interrupted != 0)
        problem = was_interrupted;
    if (problem)
        return refuse(problem);

    std::string text = "Your recovery key opens this backup file. ";
    text += complete ? "This backup can be read again.\n"
                     : "The database inside was not checked.\nThis backup is incomplete.\n";
    if (received.waits_for_review)
        text += std::string(restore_waiting) + '\n';
    if (read.configuration_missing)
        text += "The configuration file is missing or not valid.\n";
    if (read.unopened != 0)
        text += "Saved credentials that do not open: " + std::to_string(read.unopened) + ".\n";
    if (!print(setup.out, text, read))
        return refuse(not_shown);
    return complete ? EXIT_SUCCESS : 2;
}
} // namespace subathon::server::program
