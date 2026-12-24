// SPDX-License-Identifier: GPL-3.0-or-later
// The console command set-backup-key and the reader of its file (#1646). Rows with real owners run
// the built program; only foreign owners are simulated. The expected public text comes from Qt's
// hexadecimal encoding and SHA-256. The checks compare in memory and give a fixed text, so a
// failure never prints a key or a path.
#include "program/backup_public_key.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QMap>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <functional>
#include <numeric>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace program = subathon::server::program;
using Status = program::BackupPublicKeyStatus;
using Owners = program::testing::SimulatedOwners;

namespace {
const QByteArray fine; // What the checks below return when nothing is wrong.

// 32 visibly synthetic bytes: first, first + 1 and so on.
QByteArray key_from(int first) {
    QByteArray key(32, '\0');
    std::iota(key.begin(), key.end(), char(first));
    return key;
}
QByteArray text_of(const QByteArray &key) {
    const auto hash = QCryptographicHash::hash(key, QCryptographicHash::Sha256);
    return "SBK1-" + key.toHex() + '-' + hash.toHex().first(8);
}
const QByteArray key = key_from(0xa0), other = key_from(0xc0);
const QByteArray key_text = text_of(key), other_text = text_of(other);
const QByteArray wrong_check_digits = key_text.first(70) + other_text.last(8);
const QByteArrayList replacement{other_text, "--replace", key_text};

// A failed setup ends the run, so that it never counts as an intended failure.
void require(bool done) {
    if (!done)
        qFatal("The setup of the test failed");
}
QByteArray encoded(const QString &path) { return QFile::encodeName(path); }
void set_mode(const QString &path, mode_t mode) {
    require(chmod(encoded(path).constData(), mode) == 0);
}
void put(const QString &path, const QByteArray &bytes, mode_t mode) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush());
    set_mode(path, mode);
}
QByteArray content(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
struct stat info_of(const QString &path) {
    struct stat info{};
    require(lstat(encoded(path).constData(), &info) == 0);
    info.st_atim = {};
    return info;
}

using State = QMap<QString, QByteArray>;
struct Place {
    QTemporaryDir dir;
    QString folder = dir.path(), file = dir.filePath("server.json"),
            saved = dir.filePath("backup-public.key");
    int lock = -1;
    Place() { put(file, "{}\n", 0640); }
    ~Place() {
        ::close(lock);
        chmod(encoded(folder).constData(), 0700); // Lets the folder be removed.
    }
    void save(const QByteArray &text = key_text + '\n', mode_t mode = 0644) const {
        put(saved, text, mode);
    }
    // For each entry all of its metadata but the access time, and its content.
    State state() const {
        State all;
        const auto every = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
        for (const auto &name : QDir(folder).entryList(every)) {
            const auto info = info_of(dir.filePath(name));
            all[name] = QByteArray(reinterpret_cast<const char *>(&info), sizeof info) +
                        (S_ISREG(info.st_mode) ? content(dir.filePath(name)) : QByteArray());
        }
        return all;
    }
};

struct Run {
    int code = -1; // -1: it did not start, end in time or exit normally.
    QByteArray out, err;
};
Run set_key(const Place &place, const QByteArrayList &texts, mode_t mask = 022,
            const QByteArray &working_folder = ".") {
    QStringList arguments{"set-backup-key", "--configuration", place.file};
    for (const auto &text : texts)
        arguments << QString::fromLatin1(text);
    QProcess process;
    process.setChildProcessModifier([&] {
        umask(mask);
        if (chdir(working_folder.constData()) != 0)
            _exit(126);
    });
    process.start(SUBATHON_SERVER_PROGRAM, arguments, QIODevice::ReadOnly);
    if (!process.waitForFinished(20000) || process.exitStatus() != QProcess::NormalExit)
        return {};
    return {process.exitCode(), process.readAllStandardOutput(), process.readAllStandardError()};
}
Run set_key(const Place &place, const QByteArrayList &texts, const Owners &owners) {
    const auto [code, text] = program::testing::set_backup_key(
        QByteArrayList{"--configuration", encoded(place.file)} + texts, owners);
    const auto bytes = QByteArray::fromStdString(text);
    return code ? Run{code, {}, bytes} : Run{code, bytes, {}};
}

// Tells of every open of the entry, and of the files in it if it is a folder.
class Watch {
  public:
    explicit Watch(const QString &path) {
        require(inotify_add_watch(fd_, encoded(path).constData(), IN_OPEN) >= 0);
    }
    ~Watch() { ::close(fd_); }
    bool opened() const {
        char event[4096];
        const auto count = read(fd_, event, sizeof event);
        require(count > 0 || (count < 0 && errno == EAGAIN));
        return count > 0;
    }

  private:
    int fd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
};

QByteArray ended(const Run &run, int code, const QByteArray &out, const QByteArray &err) {
    if (run.code != code)
        return "Exit code " + QByteArray::number(run.code);
    return run.out == out && run.err == err ? fine : "The output is not the agreed text";
}
QByteArray saved(const Run &run, const QByteArray &bytes, const Place &place, State before) {
    const auto text = text_of(bytes) + '\n';
    const auto problem = ended(
        run, 0, "Saved backup-public.key. Later backups are for this public key:\n" + text, {});
    if (!problem.isEmpty())
        return problem;
    const auto info = info_of(place.saved);
    if (info.st_mode != (S_IFREG | 0644) || info.st_nlink != 1 || info.st_uid != geteuid())
        return "The file has the wrong kind, mode, link count or owner";
    if (content(place.saved) != text)
        return "The file is not the public text and one line feed";
    auto after = place.state();
    after.remove("backup-public.key");
    before.remove("backup-public.key");
    if (after != before)
        return "The command changed another entry";
    const auto read = program::read_backup_public_key(place.file);
    return read.status == Status::usable && std::ranges::equal(read.bytes, bytes.toStdString(), {},
                                                               {}, [](char c) { return uchar(c); })
               ? fine
               : "The reader does not give the same key";
}

using Make = std::function<void(Place &)>;
Make holds(const QByteArray &text, mode_t mode = 0644) {
    return [=](Place &place) { place.save(text, mode); };
}
Make folder_mode(mode_t mode) {
    return [=](Place &place) { set_mode(place.folder, mode); };
}
Make file_mode(mode_t mode) {
    return [=](Place &place) { set_mode(place.file, mode); };
}
Make file_name(const QString &name) {
    return [=](Place &place) { place.file = place.dir.filePath(name); };
}
// Links backup-public.key to `name`. A good public text is in the file "target".
Make links(int (*call)(const char *, const char *), const QString &name) {
    return [=](Place &place) {
        put(place.dir.filePath("target"), key_text + '\n', 0644);
        require(call(encoded(place.dir.filePath(name)).constData(),
                     encoded(place.saved).constData()) == 0);
    };
}

// An unusable backup-public.key: what the reader and the command say about it.
struct Unusable {
    const char *name;
    Status status;
    QByteArray reason;
    Make make;
    Owners owners = {};
};
const std::vector<Unusable> &unusable() {
    const QByteArray kind = "is not a regular file", good = key_text + '\n';
    const QByteArray writable = "can be changed by its group or by others";
    const QByteArray damaged = "does not hold exactly one valid public text";
    static const std::vector<Unusable> all{
        {"link", Status::not_regular, kind, links(symlink, "target")},
        {"dangling link", Status::not_regular, kind, links(symlink, "absent")},
        {"directory", Status::not_regular, kind,
         [](Place &place) { require(QDir().mkdir(place.saved)); }},
        {"named pipe", Status::not_regular, kind,
         [](Place &place) { require(mkfifo(encoded(place.saved).constData(), 0644) == 0); }},
        {"hard link", Status::several_links, "has more than one hard link", links(link, "target")},
        {"owner", Status::wrong_owner, "belongs to another user", holds(good),
         Owners{{}, {}, geteuid() + 1}},
        {"group may write", Status::writable_by_others, writable, holds(good, 0664)},
        {"others may write", Status::writable_by_others, writable, holds(good, 0646)},
        {"no permission", Status::unreadable, "cannot be read", holds(good, 0)},
        {"empty", Status::damaged, damaged, holds({})},
        {"no line feed", Status::damaged, damaged, holds(key_text)},
        {"second line", Status::damaged, damaged, holds(good + '\n')},
        {"check digits", Status::damaged, damaged, holds(wrong_check_digits + '\n')},
    };
    return all;
}

struct Refusal {
    QByteArray name, answer;
    QByteArrayList texts;
    Make make;
    Owners owners = {};
};
const std::vector<Refusal> &refusals() {
    const QByteArray folder = "The folder of the configuration file is not safe. You must own it, "
                              "and neither the group nor others may write to it.\n";
    const QByteArray file = "The configuration file is not safe. It must be a regular file that "
                            "you own, and neither the group nor others may write to it.\n";
    const QByteArray missing = "Could not open the configuration file.\n";
    const auto stranger = geteuid() + 1;
    static const auto all = [&] {
        std::vector<Refusal> list{
            {"other key without --replace",
             "Another public key is already saved. Nothing was changed. Older backups still need "
             "their older private key. To replace the saved key, repeat the command and add:\n"
             "--replace " +
                 key_text + '\n',
             {other_text},
             holds(key_text + '\n')},
            {"--replace with another key than the saved one",
             "The text after --replace is not the saved public key. Nothing was changed.\n",
             {other_text, "--replace", text_of(key_from(0xe0))},
             holds(key_text + '\n')},
            {"--replace without a saved key", "No public key is saved yet. Leave out --replace.\n",
             replacement, [](Place &) {}},
            {"folder: group may write", folder, {key_text}, folder_mode(0770)},
            {"folder: others may write", folder, {key_text}, folder_mode(0707)},
            {"folder: owner", folder, {key_text}, [](Place &) {}, {stranger, {}, {}}},
            {"folder: missing", missing, {key_text}, file_name("absent/server.json")},
            {"configuration: group may write", file, {key_text}, file_mode(0660)},
            {"configuration: others may write", file, {key_text}, file_mode(0642)},
            {"configuration: owner", file, {key_text}, [](Place &) {}, {{}, stranger, {}}},
            {"configuration: missing", missing, {key_text}, file_name("absent.json")},
            {"configuration: link to a file that the group may write to",
             file,
             {key_text},
             [](Place &place) {
                 set_mode(place.file, 0660);
                 require(QFile::link(place.file, place.dir.filePath("link.json")));
                 place.file = place.dir.filePath("link.json");
             }},
            {"another command has the lock",
             "Another command is changing the public key. Try again.\n",
             {key_text},
             [](Place &place) {
                 place.lock = open(encoded(place.folder).constData(), O_RDONLY | O_CLOEXEC);
                 require(flock(place.lock, LOCK_EX | LOCK_NB) == 0);
             }},
            {"folder without write permission",
             "Could not save the public key. Nothing was changed. Check the free space and that "
             "you may write to the folder.\n",
             replacement,
             [](Place &place) {
                 place.save();
                 set_mode(place.folder, 0500);
             }},
        };
        for (const auto &item : unusable())
            list.push_back({QByteArray("saved key: ") + item.name,
                            "backup-public.key " + item.reason +
                                ". Nothing was changed. Inspect the file and remove it by hand.\n",
                            replacement, item.make, item.owners});
        return list;
    }();
    return all;
}

class BackupPublicKeyTests final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { QVERIFY(key_text.size() == 78 && geteuid() != 0); }

    void A_saves_the_key_data() {
        QTest::addColumn<uint>("mask");
        QTest::newRow("umask 022") << 022U;
        QTest::newRow("umask 077") << 077U;
    }
    void A_saves_the_key() {
        QFETCH(uint, mask);
        const Place place;
        const auto before = place.state();
        QCOMPARE(saved(set_key(place, {key_text}, mask), key, place, before), fine);
    }
    // The key belongs beside the path as it is given, where the server looks for it.
    void A_saves_beside_a_link() {
        const Place real;
        Place place;
        place.file = place.dir.filePath("link.json");
        require(QFile::link(real.file, place.file));
        const auto before = place.state(), real_before = real.state();
        QCOMPARE(saved(set_key(place, {key_text}), key, place, before), fine);
        QVERIFY(real.state() == real_before);
    }
    void A_replaces_the_key() {
        const Place place;
        place.save(key_text + '\n', 0600); // The new file does not take over this mode.
        const auto before = place.state();
        QCOMPARE(saved(set_key(place, replacement), other, place, before), fine);
    }

    void B_same_key_again_data() {
        QTest::addColumn<QByteArrayList>("texts");
        QTest::newRow("plain") << QByteArrayList{key_text};
        QTest::newRow("replacement repeated") << QByteArrayList{key_text, "--replace", other_text};
    }
    void B_same_key_again() {
        QFETCH(QByteArrayList, texts);
        const Place place;
        place.save();
        const auto before = place.state();
        QCOMPARE(ended(set_key(place, texts), 0,
                       "This public key is already saved. Nothing was changed.\n", {}),
                 fine);
        QVERIFY(place.state() == before);
    }

    // The folder already has a saved key and a file with the name of the private one.
    void C_wrong_arguments_data() {
        QTest::addColumn<QByteArrayList>("texts");
        QTest::addColumn<QByteArray>("answer");
        const QByteArray form = "Enter the public text that starts with SBK1-. Never give the "
                                "server the file backup-recovery.key.\n";
        const std::vector<std::array<QByteArray, 3>> rows{
            {"empty", "", form},
            {"no SBK1-", key_text.sliced(5), form},
            {"upper case", "SBK1-" + key_text.sliced(5).toUpper(), form},
            {"too short", key_text.chopped(1), form},
            {"too long", key_text + '0', form},
            {"not hexadecimal", "SBK1-g" + key_text.sliced(6), form},
            {"path of the private file", "PATH", form},
            {"name of the private file", "backup-recovery.key", form},
            {"check digits", wrong_check_digits,
             "The check digits do not match. Copy the whole public text again.\n"},
        };
        for (const auto &[name, text, answer] : rows) {
            QTest::newRow("key: " + name) << QByteArrayList{text} << answer;
            QTest::newRow("--replace: " + name)
                << QByteArrayList{other_text, "--replace", text} << answer;
        }
        const QByteArray usage = "Run subathon-server set-backup-key --configuration FILE SBK1-... "
                                 "[--replace SBK1-...]\n";
        QTest::newRow("no key") << QByteArrayList{} << usage;
        QTest::newRow("no text after --replace") << QByteArrayList{key_text, "--replace"} << usage;
        QTest::newRow("another option") << QByteArrayList{other_text, "--force", key_text} << usage;
        QTest::newRow("another argument") << replacement + QByteArrayList{"extra"} << usage;
    }
    void C_wrong_arguments() {
        QFETCH(QByteArrayList, texts);
        QFETCH(QByteArray, answer);
        const Place place;
        place.save();
        const auto secret = place.dir.filePath("backup-recovery.key");
        put(secret, "synthetic private file", 0600);
        std::ranges::replace(texts, QByteArray("PATH"), encoded(secret));
        const auto before = place.state();
        const Watch watch(place.folder);
        // In the folder, the name of the private file alone would lead to it.
        const auto run = set_key(place, texts, 022, encoded(place.folder));
        const bool opened = watch.opened();
        QCOMPARE(ended(run, 1, {}, answer), fine);
        QVERIFY(!opened && place.state() == before);
    }

    void D_refuses_data() { rows(refusals()); }
    void D_refuses() {
        QFETCH(int, row);
        const auto &item = refusals()[size_t(row)];
        const auto &simulated = item.owners;
        Place place;
        item.make(place);
        const auto before = place.state();
        const auto run = simulated.folder || simulated.configuration || simulated.key
                             ? set_key(place, item.texts, simulated)
                             : set_key(place, item.texts);
        QCOMPARE(ended(run, 1, {}, item.answer), fine);
        QVERIFY(place.state() == before);
    }
    // The reader refuses the new file, because it seems to belong to another user.
    void D_read_back_fails() {
        const Place place;
        const auto run = set_key(place, {key_text}, Owners{{}, {}, geteuid() + 1});
        QCOMPARE(
            ended(run, 1, {},
                  "Could not confirm the save. Inspect backup-public.key before you use it.\n"),
            fine);
        QVERIFY(content(place.saved) == key_text + '\n');
    }
    // Qt reads the first name as the second one, so the key would go to the wrong folder.
    void D_path_is_not_utf8() {
        const QTemporaryDir dir;
        const auto raw = encoded(dir.path()) + "/\xff";
        const auto decoded = encoded(dir.path()) + "/\xef\xbf\xbd", file = raw + "/server.json";
        require(mkdir(raw.constData(), 0700) == 0 && mkdir(decoded.constData(), 0700) == 0);
        const int fd = open(file.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0640);
        require(fd >= 0 && ::close(fd) == 0);
        const auto [code, text] =
            program::testing::set_backup_key({"--configuration", file, key_text}, {});
        // System calls on raw bytes: QTemporaryDir cannot remove the first name.
        const bool saved = unlink((raw + "/backup-public.key").constData()) == 0;
        const bool misplaced = unlink((decoded + "/backup-public.key").constData()) == 0;
        require(unlink(file.constData()) == 0 && rmdir(raw.constData()) == 0 &&
                rmdir(decoded.constData()) == 0);
        QCOMPARE(ended({code, {}, QByteArray::fromStdString(text)}, 1, {},
                       "Could not open the configuration file.\n"),
                 fine);
        QVERIFY(!saved && !misplaced);
    }
    // An open could wake a program that waits at the other end.
    void D_never_opens_a_named_pipe() {
        const Place place;
        require(mkfifo(encoded(place.saved).constData(), 0644) == 0);
        const Watch watch(place.saved);
        const auto run = set_key(place, replacement);
        const bool opened = watch.opened();
        QCOMPARE(ended(run, 1, {},
                       "backup-public.key is not a regular file. Nothing was changed. Inspect the "
                       "file and remove it by hand.\n"),
                 fine);
        QVERIFY(!opened);
    }

    void E_reader_finds_no_key() {
        const Place place;
        QVERIFY(program::read_backup_public_key(place.file).status == Status::none);
    }
    void E_reader_finds_no_folder() {
        const Place place;
        const auto read = program::read_backup_public_key(place.dir.filePath("absent/server.json"));
        QVERIFY(read.status == Status::unreadable);
    }
    void E_reader_accepts_a_file_of_root() {
        const Place place;
        place.save();
        const auto read = program::testing::read_backup_public_key(place.file, {{}, {}, 0});
        QVERIFY(read.status == Status::usable);
    }
    void E_reader_refuses_data() { rows(unusable()); }
    void E_reader_refuses() {
        QFETCH(int, row);
        const auto &item = unusable()[size_t(row)];
        Place place;
        item.make(place);
        const auto read = program::testing::read_backup_public_key(place.file, item.owners);
        QVERIFY(read.status == item.status);
    }
    void E_reader_never_opens_a_named_pipe() {
        const Place place;
        require(mkfifo(encoded(place.saved).constData(), 0644) == 0);
        const Watch watch(place.saved);
        const auto status = program::read_backup_public_key(place.file).status;
        QVERIFY(status == Status::not_regular);
        QVERIFY(!watch.opened());
    }

  private:
    static void rows(const auto &items) {
        QTest::addColumn<int>("row");
        for (int row = 0; const auto &item : items)
            QTest::newRow(item.name) << row++;
    }
};
} // namespace

int run_backup_public_key_tests(int argc, char **argv) {
    BackupPublicKeyTests suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "backup_public_key_tests.moc"
