// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #320, revision 2. Included after the production fresh-store fixture.
#include "../config_1305/fixture.hpp"
#include "sqlite_snapshot.hpp"

#include <QDir>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <cerrno>
#include <fcntl.h>
#include <future>
#include <semaphore>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
namespace snapshots {
using sd::snapshot::Error;
using sd::snapshot::Image;
using sd::snapshot::Result;
using sd::snapshot::testing::Controls;
namespace config = config_1305;
static_assert(!std::is_copy_constructible_v<Image> && std::is_move_constructible_v<Image>);
const auto reference = QByteArray::fromStdString(config::ref_of(config::f_digest));
const QString retained = "INSERT INTO subathon_retained_configurations VALUES(?,?)";
const QString credential = "INSERT INTO subathon_provider_credentials VALUES(?,?)";

// K §Exact bytes. Synthetic one-byte refs, installation subject, one byte of
// ciphertext and 16 bytes of tag. No secret or cryptographic operation.
QByteArray scope(char slot) {
    QByteArray bytes("\0\1I\1\0\1C\1\0\1", 10);
    return bytes + slot;
}
QByteArray record(char id) {
    return "SCR1" + QByteArray(16, id) + QByteArray(24, 'n') + QByteArray("\0\0\0\1", 4) +
           QByteArray(17, id);
}
void write_file(const QString &path, const QByteArray &data) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.flush(),
            "Write the fixture bytes");
}
QStringList entries(const QString &path) {
    return QDir(path).entryList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
}

struct Rig {
    Store store;
    QTemporaryDir scratch;
    QString staging = scratch.filePath("stage");
    QString unrelated = staging + "/keep";
    std::atomic_bool stop{false};
    qint64 maximum = 64 * 1024 * 1024;
    Controls controls;

    // A donor is version 2 of the domain list. It gets the installation there and is then advanced
    // to version 3, which keeps every row.
    explicit Rig(const s3::DisposableFile *donor = nullptr) {
        qt_test_support::fail_on_sql_warnings();
        require(scratch.isValid() && ::mkdir(QFile::encodeName(staging).constData(), 0700) == 0,
                "Private staging");
        write_file(unrelated, "unrelated");
        const WriteBatch installation{
            {"INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')", {}}};
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
        if (donor) {
            donor->copy_to(store.file);
            store.open();
            commit(installation);
            storage_035_domain::advance(store.writer, store.path(), 2);
            store.open();
            return;
        }
#endif
        require(!donor, "Only the domain list has a second version");
        store.open();
        s3::expect_current(fresh(store.writer), head_n, head_n);
        store.open();
        commit(installation);
    }
    void commit(const WriteBatch &batch) {
        in_session(store.writer, [&](const auto &session) {
            for (const auto &statement : batch)
                (void)session.execute(statement);
        });
    }
    void start() {
        expect_w1(stage_initial(store.writer, reference.toStdString()),
                  SqliteBundleInitialDisposition::inserted, "Start with F");
        const auto rules = encode_rule_configuration(
            subathon::core::validate_rule_configuration(config::f_rules(reference.toStdString())));
        commit({{"UPDATE subathon_retained_configurations SET document=? WHERE reference=?",
                 {rules, reference}},
                {retained, {reference + "/file", config::f()}}});
    }
    void preserved() const {
        QFile keep(unrelated);
        require(keep.open(QIODevice::ReadOnly) && keep.readAll() == "unrelated",
                "Unrelated bytes survive");
    }
    void clean() const {
        preserved();
        require(entries(staging) == QStringList{"keep"},
                "No named image, sidecar or attempt remains");
    }
    Result capture(bool controlled) const {
        return controlled
                   ? sd::snapshot::testing::capture(store.path(), staging, maximum, stop, controls)
                   : sd::snapshot::capture(store.path(), staging, maximum, stop);
    }
    Result run(bool controlled = false) const {
        return std::async(std::launch::async, [&] { return capture(controlled); }).get();
    }
    void refused(const Result &result, Error expected) const {
        const auto *error = std::get_if<Error>(&result);
        require(error && *error == expected,
                error && *error == Error::feature_not_implemented
                    ? "Snapshot refusal missing (tests-stage stub)"
                    : "Expected the specified failure without an image");
        preserved();
    }
    void reject(Error expected, bool leftover = false) const {
        const auto before = contents(store.path());
        refused(run(true), expected);
        require(contents(store.path()) == before, "Refusal preserves all live tables and settings");
        if (!leftover)
            clean();
    }
    Image success(Result result) const {
        require(std::holds_alternative<Image>(result),
                "Expected a snapshot image (missing in tests-stage stub)");
        auto image = std::get<Image>(std::move(result));
        require(image.installation == "I" && image.catalog == head_n && image.file &&
                    image.bytes > 0 && image.bytes <= maximum,
                "Installed image within budget");
        struct stat st{};
        const int fd = fileno(image.file.get());
        require(fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && (st.st_mode & 07777) == 0600 &&
                    st.st_uid == geteuid() && st.st_nlink == 0 && st.st_size == image.bytes &&
                    (fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDONLY,
                "Anonymous private read-only image");
        clean();
        return image;
    }
};

// A private copy of the whole image, as a file for a raw connection.
QString copied(const Rig &rig, const Image &image) {
    QFile copy(rig.scratch.filePath("copy.sqlite"));
    require(copy.open(QIODevice::WriteOnly | QIODevice::NewOnly),
            "Create a private inspection copy");
    char buffer[8192];
    while (auto n = std::fread(buffer, 1, sizeof buffer, image.file.get()))
        require(copy.write(buffer, qint64(n)) == qint64(n), "Stream image bytes");
    require(std::feof(image.file.get()) && copy.flush() && copy.size() == image.bytes,
            "Entire image read");
    return copy.fileName();
}

// Signal on early exit too. Release the worker even if a writer assertion throws.
template <class During> Result paused(Rig &rig, bool simulated, During during) {
    std::binary_semaphore ready{0}, resume{0};
    bool entered = false;
    auto pause = [&](const QString &) {
        entered = true;
        ready.release();
        resume.acquire();
    };
    if (simulated)
        rig.controls.dispatch = [&](const QString &path) {
            write_file(path, "prefix");
            pause(path);
            return QSqlError{};
        };
    else
        rig.controls.after_exec = pause;
    auto worker = std::async(std::launch::async, [&] {
        auto notify = qScopeGuard([&] {
            if (!entered)
                ready.release();
        });
        return rig.capture(true);
    });
    ready.acquire();
    if (!entered) {
        const auto early = worker.get();
        require(std::get_if<Error>(&early) &&
                    std::get<Error>(early) != Error::feature_not_implemented,
                "Snapshot barrier missing (tests-stage stub)");
        require(false, "Capture returned before the barrier");
    }
    {
        auto release = qScopeGuard([&] { resume.release(); });
        during();
        require(worker.wait_for(std::chrono::seconds(0)) == std::future_status::timeout,
                "Capture has not returned while held");
    }
    return worker.get();
}

void committed_cut() {
    Rig rig;
    const auto external = QFileInfo(rig.store.path()).dir().filePath("server.json");
    write_file(external, config::f());
    rig.start();
    rig.commit({{retained, {QByteArray("7"), QByteArray("before")}},
                {credential, {scope('a'), record('A')}}});
    require(QFileInfo(rig.store.path() + "-wal").size() > 32, "Committed frames in WAL");
    auto image = rig.success(paused(rig, false, [&] {
        rig.commit({{retained, {QByteArray("8"), QByteArray("after")}},
                    {"UPDATE subathon_provider_credentials SET record=? WHERE scope=?",
                     {record('B'), scope('a')}}});
        write_file(external, config::fixture("g.json"));
        Raw live(rig.store.path());
        require(
            live.run("SELECT record FROM subathon_provider_credentials") ==
                    SqlRows{{record('B')}} &&
                live.run("SELECT document FROM subathon_retained_configurations WHERE reference=?",
                         {QByteArray("8")}) == SqlRows{{QByteArray("after")}},
            "Writer committed the next revision before inspection");
    }));
    require(image.configuration == reference &&
                image.key_ids == QSet<QByteArray>{QByteArray(16, 'A')},
            "Both bindings come from the earlier cut");
    Raw db(copied(rig, image));
    s3::expect_rows(db.run(s3::select_history), sealed_history(), "All sealed migrations");
    require(db.run("SELECT installation_ref FROM subathon_account_installation") ==
                    SqlRows{{QByteArray("I")}} &&
                db.run("SELECT configuration_ref FROM subathon_app_head JOIN subathon_app_states "
                       "USING(token)") == SqlRows{{reference}} &&
                db.run("SELECT scope,record FROM subathon_provider_credentials") ==
                    SqlRows{{scope('a'), record('A')}},
            "Original installation, Start and unchanged ciphertext");
    const auto document = [&](const QByteArray &key) {
        return db.run("SELECT document FROM subathon_retained_configurations WHERE reference=?",
                      {key});
    };
    auto rules = document(reference);
    require(
        document("7") == SqlRows{{QByteArray("before")}} && document("8").isEmpty() &&
            document(reference + "/file") == SqlRows{{config::f()}} && rules.size() == 1 &&
            config::same_rules(rules[0][0].toByteArray(), config::f_rules(reference.toStdString())),
        "Only marker 7 and F's exact bytes and rules");
}

void installed(const s3::DisposableFile *donor) {
    Rig rig(donor);
    int fd;
    {
        const auto image = rig.success(rig.run());
        require(!image.configuration && image.key_ids.isEmpty(),
                "Pre-Start store without credentials");
        Raw db(copied(rig, image));
        s3::expect_rows(db.run(s3::select_history), sealed_history(), "Every row of the history");
        s3::expect_rows(db.run("SELECT * FROM subathon_account_installation"),
                        {{1LL, QByteArray("I"), QByteArray("E"), QByteArray("R")}}, "Installation");
        fd = fileno(image.file.get());
    }
    require(fcntl(fd, F_GETFD) == -1 && errno == EBADF, "Image destruction closes the file");
}

// #1907: SQLite reports a broken CHECK rule only on a writable connection. The export itself gets
// the row, because an ordinary writer cannot store it.
void broken_check() {
    Rig rig;
    bool damaged = false;
    rig.controls.after_exec = [&](const QString &path) {
        {
            Raw image(path);
            image.run("PRAGMA ignore_check_constraints=ON");
            image.run("INSERT INTO subathon_retained_configurations VALUES(X'',X'01')");
            image.run("PRAGMA ignore_check_constraints=OFF");
            require(image.run("PRAGMA integrity_check") ==
                            SqlRows{{"CHECK constraint failed in "
                                     "subathon_retained_configurations"}} &&
                        image.run("PRAGMA foreign_key_check").isEmpty(),
                    "Only the CHECK rule of the image is broken");
        }
        require(entries(QFileInfo(path).path()) == QStringList{"image.sqlite"}, "No side files");
        damaged = true;
    };
    rig.reject(Error::invalid);
    require(damaged, "The finished export was damaged");
}

void invalid_source(const QString &fault) {
    if (fault == "check")
        return broken_check();
    Rig rig;
    if (fault == "installation")
        rig.commit({{"DELETE FROM subathon_account_installation", {}}});
    else if (fault == "history")
        Raw(rig.store.path())
            .run("UPDATE subathon_migration_history SET content_sha256=zeroblob(32) WHERE "
                 "version=1");
    else {
        rig.start();
        if (fault == "rules")
            rig.commit({{"UPDATE subathon_retained_configurations SET document=? WHERE reference=?",
                         {QByteArray("different"), reference}}});
        else
            rig.commit({{"DELETE FROM subathon_retained_configurations WHERE reference=?",
                         {reference + "/file"}}});
    }
    rig.reject(Error::invalid);
}

void credentials(const QString &kind) {
    Rig rig;
    auto second = record(kind == "same" ? 'A' : 'B');
    if (kind == "length")
        second[47] = 2;
    rig.commit({{credential, {scope('a'), record('A')}}, {credential, {scope('b'), second}}});
    if (kind == "length")
        return rig.reject(Error::invalid);
    QSet<QByteArray> ids{QByteArray(16, 'A')};
    if (kind == "different")
        ids.insert(QByteArray(16, 'B'));
    const auto image = rig.success(rig.run());
    require(!image.configuration && image.key_ids == ids, "Distinct IDs even without Start");
}

void extent(const QString &kind) {
    Rig rig;
    const bool output_equal = kind == "output-equal";
    if (output_equal) // The export then has as many pages as its source.
        Raw(rig.store.path()).run("VACUUM");
    const auto extent_row =
        Raw(rig.store.path())
            .run("SELECT page_count,page_size FROM pragma_page_count(),pragma_page_size()")
            .front();
    rig.maximum = extent_row[0].toLongLong() * extent_row[1].toLongLong();
    require(rig.maximum > 0, "Source extent");
    bool dispatched = false, completed = false;
    qint64 exported = 0;
    rig.controls.dispatch = [&](const QString &path) {
        dispatched = true;
        struct stat file{}, dir{};
        const auto parent = QFileInfo(path).absolutePath();
        require(lstat(QFile::encodeName(path).constData(), &file) == 0 && S_ISREG(file.st_mode) &&
                    (file.st_mode & 07777) == 0600 && file.st_nlink == 1 && file.st_size == 0 &&
                    lstat(QFile::encodeName(parent).constData(), &dir) == 0 &&
                    S_ISDIR(dir.st_mode) && (dir.st_mode & 07777) == 0700 &&
                    file.st_uid == geteuid() && dir.st_uid == geteuid(),
                "Private empty scratch before dispatch");
        return std::nullopt;
    };
    rig.controls.after_exec = [&](const QString &path) {
        completed = true;
        exported = QFileInfo(path).size();
        if (kind == "output")
            require(QFileInfo(path).size() <= rig.maximum && QFile::resize(path, rig.maximum + 1),
                    "Extend exported file");
    };
    if (kind == "equal" || output_equal) {
        const auto image = rig.success(rig.run(true));
        require(dispatched && completed, "Equality admits real export");
        require(!output_equal || (exported == rig.maximum && image.bytes == rig.maximum),
                "The finished image is exactly as large as the limit");
    } else {
        if (kind == "source")
            --rig.maximum;
        rig.reject(Error::limit);
        require(dispatched == (kind == "output") && completed == dispatched,
                "Correct side of dispatch");
    }
}

QSqlError full(const QString &path) {
    write_file(path, "prefix");
    return QSqlError({}, {}, QSqlError::StatementError, "13");
}
void disk_full() {
    Rig rig;
    rig.controls.dispatch = full;
    rig.controls.after_exec = [&](const QString &) { rig.stop = true; };
    rig.reject(Error::disk_full);
    require(rig.stop, "The later stop did not mask SQLITE_FULL");
}
void cancellation(const QString &when) {
    Rig rig;
    if (when == "before") {
        const int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        auto close_fd = qScopeGuard([&] {
            if (fd >= 0)
                ::close(fd);
        });
        require(fd >= 0 && inotify_add_watch(fd, QFile::encodeName(rig.staging).constData(),
                                             IN_CREATE) >= 0,
                "Watch staging");
        rig.stop = true;
        rig.reject(Error::cancelled);
        char events[4096];
        require(::read(fd, events, sizeof events) == -1 && errno == EAGAIN,
                "Pre-cancel creates nothing");
    } else if (when == "during") {
        const auto before = contents(rig.store.path());
        rig.refused(paused(rig, true, [&] { rig.stop = true; }), Error::cancelled);
        require(contents(rig.store.path()) == before, "Live store unchanged");
        rig.clean();
    } else {
        rig.controls.after_exec = [&](const QString &path) {
            require(QFileInfo(path).size() > 0, "Real output before cancellation");
            rig.stop = true;
        };
        rig.reject(Error::cancelled);
        require(rig.stop, "Stop follows real export");
    }
}

void unsafe_path(bool link) {
    Rig rig;
    if (link) {
        const auto alias = rig.scratch.filePath("alias");
        require(QFile::link(rig.staging, alias), "Staging symlink");
        rig.staging = alias;
    } else
        require(::chmod(QFile::encodeName(rig.staging).constData(), 0755) == 0,
                "Public staging mode");
    rig.reject(Error::unsafe);
}
void overlap() {
    Rig rig;
    const auto first = rig.success(paused(rig, false, [&] {
        const auto names = entries(rig.staging);
        const auto before = contents(rig.store.path());
        rig.refused(rig.run(), Error::busy);
        require(contents(rig.store.path()) == before && entries(rig.staging) == names,
                "Concurrent refusal leaves first attempt alone");
    }));
    rig.success(rig.run());
    require(fcntl(fileno(first.file.get()), F_GETFD) >= 0,
            "First image still held after another capture");
}

// #1907: an unknown name and a file that others may read each keep a folder named like an attempt.
void foreign_attempts() {
    Rig rig;
    const auto mixed = rig.staging + "/snapshot-AAAAAA", open = rig.staging + "/snapshot-BBBBBB";
    const std::tuple<QString, QByteArray, mode_t> seeds[]{
        {mixed + "/image.sqlite", "private image", 0600},
        {mixed + "/unknown", "unknown file", 0600},
        {open + "/image.sqlite", "readable image", 0644}};
    for (const auto &folder : {mixed, open})
        require(::mkdir(QFile::encodeName(folder).constData(), 0700) == 0, "Seed a folder");
    for (const auto &[path, bytes, mode] : seeds) {
        write_file(path, bytes);
        require(::chmod(QFile::encodeName(path).constData(), mode) == 0, "Seed mode");
    }
    auto result = rig.run();
    rig.preserved();
    require(entries(rig.staging) == QStringList{"keep", "snapshot-AAAAAA", "snapshot-BBBBBB"} &&
                entries(mixed) == QStringList{"image.sqlite", "unknown"} &&
                entries(open) == QStringList{"image.sqlite"},
            "Every foreign entry stays and no other remains");
    struct stat info{};
    for (const auto &folder : {mixed, open})
        require(lstat(QFile::encodeName(folder).constData(), &info) == 0 &&
                    info.st_mode == (S_IFDIR | 0700),
                "The mode of a foreign folder stays");
    for (const auto &[path, bytes, mode] : seeds) {
        QFile file(path);
        require(lstat(QFile::encodeName(path).constData(), &info) == 0 &&
                    info.st_mode == (S_IFREG | mode) && file.open(QIODevice::ReadOnly) &&
                    file.readAll() == bytes && file.remove(),
                "The mode and the bytes of a foreign file stay");
    }
    for (const auto &folder : {mixed, open})
        require(QDir().rmdir(folder), "Remove the seeds");
    rig.success(std::move(result));
}

void cleanup(const QString &kind) {
    if (kind == "foreign")
        return foreign_attempts();
    Rig rig;
    const QString orphan = rig.staging + "/snapshot-AAAAAA";
    const auto file = orphan + "/image.sqlite";
    const bool seeded = kind == "orphan" || kind == "begin";
    if (seeded) {
        require(::mkdir(QFile::encodeName(orphan).constData(), 0700) == 0, "Seed orphan");
        write_file(file, "prefix");
        require(::chmod(QFile::encodeName(file).constData(), 0600) == 0, "Private orphan");
    }
    if (kind == "orphan") {
        rig.controls.dispatch = [&](const QString &path) {
            require(!QFileInfo::exists(orphan) && path != file,
                    "Reap under lock before attempting export");
            return std::nullopt;
        };
        rig.success(rig.run(true));
        return;
    }
    {
        rig.controls.fail_unlink = true;
        bool dispatched = false;
        rig.controls.dispatch = [&](const QString &path) -> std::optional<QSqlError> {
            dispatched = true;
            if (kind == "prior")
                return full(path);
            return std::nullopt;
        };
        rig.reject(kind == "prior" ? Error::disk_full : Error::io_failure, true);
        auto names = entries(rig.staging);
        names.removeOne("keep");
        require(names.size() == 1 && dispatched != seeded,
                "Exactly one leftover and no new export on failed reap");
        const auto dir = rig.staging + "/" + names.front();
        const auto remaining = dir + "/image.sqlite";
        struct stat d{}, f{};
        require(lstat(QFile::encodeName(dir).constData(), &d) == 0 && S_ISDIR(d.st_mode) &&
                    (d.st_mode & 07777) == 0700 && entries(dir) == QStringList{"image.sqlite"} &&
                    lstat(QFile::encodeName(remaining).constData(), &f) == 0 &&
                    S_ISREG(f.st_mode) && (f.st_mode & 07777) == 0600 && f.st_nlink == 1 &&
                    d.st_uid == geteuid() && f.st_uid == geteuid(),
                "Only private scratch remains");
        if (seeded)
            require(dir == orphan && f.st_size == 6, "Original prefix left in place");
    }
    rig.success(rig.run());
}
} // namespace snapshots
} // namespace
