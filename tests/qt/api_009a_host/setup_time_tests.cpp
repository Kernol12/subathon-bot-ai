// SPDX-License-Identifier: GPL-3.0-or-later
// http-api-setup-time-v1, examples V01–V09 of the read (#1716) and V10–V20 of the save (#1678).
// http-api-backups-v1, examples W01–W04 of the backup status (#1874) and E01–E08 of the backup
// settings in its §4 (#1959). N01–N06 are the manual backup in its §5 (#1960).
// http-api-restore-v1: B01–B04 are the review and Continue of a restored copy (#1877).
// http-api-timer-commands-v1: D01–D09 read and correct the remaining time (#1588).
// http-api-timer-lifecycle-v1 §2.1: TD01–TD06 read it with the outstanding time debt (#2069).
// http-api-rates-v1: R01–R10 choose the rate source, read its status and refresh by hand (#1927).
// Expected bytes come from the contract, never from the program.
#include "../api_009a/start_seed.hpp"
#include "adjustment_http_cases.hpp"
#include "expected_capabilities.hpp"
#include "program/restore.hpp"
#include "program/timer_ports.hpp"
#include "rate_http_cases.hpp"

#include <csignal>
#include <iostream>
#include <set>
#include <subathon/server/session_clock.hpp>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>
#include <unistd.h>

using namespace assembly;
using namespace assembly::correction;
namespace {
constexpr auto timePath = "/api/v1/setup/time"sv, savePath = "/api/v1/setup/time/save"sv;
constexpr auto largest = "9223372036854775807";
const std::string conflict = failure("HTTP/1.1 409 Conflict", "conflict");
const std::string invalid = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");

QByteArray readFile(const QString &path) {
    QFile input(path);
    require(input.open(QIODevice::ReadOnly), "read fixture");
    return input.readAll();
}

// Changes one place of a text and nothing else.
QByteArray edit(QByteArray text, const QByteArray &from, const QByteArray &to) {
    require(text.count(from) == 1, "one place to change");
    return text.replace(from, to);
}

// The package example: the values of deploy/server.example.json, never saved.
const std::string unsaved = readFile(SETUP_EXAMPLES "/setup-time.json").trimmed().toStdString();
std::string settled(std::string body) {
    const auto at = body.find("true");
    require(at != std::string::npos, "an editable example");
    return body.replace(at, 4, "false");
}

// The settings of one save. An empty text is null. The defaults are N of the contract's §5.
struct Values {
    std::string initial = "1000", maximum = "1500", hard_end = "", mode = "grace",
                duration = "7000", reuse = "shared";
};
std::string members(const Values &v) {
    const auto text = [](const std::string &s) { return s.empty() ? "null"s : '"' + s + '"'; };
    return R"("initial_main_ms":)" + text(v.initial) + R"(,"maximum_main_ms":)" + text(v.maximum) +
           R"(,"hard_end_utc_ms":)" + text(v.hard_end) + R"(,"end_mode":)" + text(v.mode) +
           R"(,"grace_duration_ms":)" + text(v.duration) + R"(,"grace_reuse":)" + text(v.reuse);
}
std::string body(const std::string &seen, const Values &v = {}, const std::string &id = "0a01") {
    return '{' + members(v) + R"(,"operation_id":")" + id + R"(","expected_revision":")" + seen +
           "\"}";
}
// The replies of the read and of the save.
std::string shown(const Values &v, const std::string &revision, bool editable = true) {
    return ok_reply('{' + members(v) + R"(,"revision":")" + revision + R"(","editable":)" +
                    (editable ? "true}" : "false}"));
}
std::string stored(const std::string &revision) {
    return ok_reply(R"({"revision":")" + revision + R"("})");
}
QJsonObject json(const std::string &reply) {
    const auto text = bytes_of(reply);
    return QJsonDocument::fromJson(text.sliced(text.indexOf("\r\n\r\n") + 4)).object();
}

struct TimeRig : AssemblyRig {
    void open() {
        launch_scripted(deployment(true));
        require(ready() && owner(), "signed-in owner");
    }
    // The scripted clock with a server file of the row.
    void custom(const QByteArray &bytes) {
        writeOnce(file, bytes);
        require(scripted() && ready() && owner(), "signed-in owner with custom file");
    }
    bool scripted() {
        auto d = deployment(true);
        auto limits = d.host.writer_limits;
        limits.pending_batches += 8;
        program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(*this),
                                                entropy, static_cast<sd::LiveScheduler &>(*this));
        serving = std::make_unique<pg::Serving>(std::move(d));
        program->start(
            launchArgs(), limits,
            [this](const pg::Program::Bound &bound, auto proceed) {
                serving->start(bound, [this, proceed](Serve s, std::string reason) {
                    served.emplace(s, std::move(reason));
                    proceed(s == Serve::serving);
                });
            },
            [this](pg::Startup s) { startup = std::move(s); });
        return QTest::qWaitFor([this] { return startup.has_value(); }, 60000);
    }
    std::string time(std::string_view lines) { return wire(request("GET", timePath, lines)).bytes; }
    std::string time() { return time(auth()); }
    std::string save(std::string_view text, std::string_view lines) {
        return wire(post_json(savePath, text, lines)).bytes;
    }
    std::string save(std::string_view text) { return save(text, auth()); }
    qint64 rows() { return count("subathon_setup_sections"); }
    // The shipped server, a process of its own, on `file`.
    bool bootFile() {
        return boot(true, {}, [&] { return diagnostics.contains("Twitch setup unavailable"); });
    }
    void first(const QByteArray &bytes) {
        config = bytes;
        writeOnce(file, config);
        require(bootFile() && libraryOwner() && signIn(), "signed-in owner of the shipped server");
    }
    void row(const char *section, qint64 revision, const QByteArray &document) {
        exec(QString("INSERT INTO subathon_setup_sections "
                     "VALUES(X'49','%1',%2,CAST(X'%3' AS TEXT),X'41',500)")
                 .arg(section)
                 .arg(revision)
                 .arg(document.toHex()));
    }
    // A second signed-in account B: its session is the owner's under another token.
    void other(const std::string &bearerToken) {
        const auto digest = std::get<AccountSessionDigest>(prepare_account_session(bearerToken));
        const auto hex = QByteArray(reinterpret_cast<const char *>(digest.data()), 32).toHex();
        exec("INSERT INTO subathon_accounts VALUES(X'49',X'42',1,X'45',X'52')");
        exec("INSERT INTO subathon_account_sessions SELECT installation_ref,X'42',X'5342',"
             "installation_epoch_ref,X'45',X'52',digest_format,X'" +
             hex +
             "',state,retention,lifetime_started_utc_ms,authenticated_utc_ms,expires_utc_ms "
             "FROM subathon_account_sessions LIMIT 1");
    }
};

using Manual = pg::ManualBackup; // #1960: what the two scripted ports answer

// The server with the ports of the backup status (#1874) and of a manual backup (#1960), and the
// calls that they got.
struct BackupRig : TimeRig {
    std::optional<pg::BackupStatus> state = pg::BackupStatus{};
    std::atomic<int> keys = 0, states = 0;
    std::atomic<bool> threads = true;               // all are called on Qt
    std::optional<Manual> answer = Manual::unknown; // nothing: no schedule, or it has stopped
    std::vector<std::string> calls;                 // the form and the ID of each request
    void open(std::function<pg::BackupPublicKeyStatus()> key = [] {
        return pg::BackupPublicKeyStatus::usable;
    }) {
        auto d = deployment(true);
        const auto *qt = QThread::currentThread();
        d.backups.key = [this, key, qt] {
            ++keys;
            threads = threads && QThread::currentThread() == qt;
            return key();
        };
        d.backups.status = [this, qt] {
            ++states;
            threads = threads && QThread::currentThread() == qt;
            return state;
        };
        const auto scripted = [this, qt](const char *form) {
            return [this, qt, form](const QByteArray &id) {
                calls.push_back(form + id.toStdString());
                threads = threads && QThread::currentThread() == qt;
                return answer;
            };
        };
        d.backups.back_up = scripted("start ");
        d.backups.manual_state = scripted("check ");
        launch_scripted(std::move(d));
        require(ready() && owner(), "signed-in owner");
    }
    static std::string get(std::string_view lines) {
        return request("GET", "/api/v1/backups/status", lines);
    }
    std::string status(std::string_view lines) { return wire(get(lines)).bytes; }
    std::string status() { return status(auth()); }
};
// No facts yet, by default while the first check runs.
std::string unseen(const char *key, const char *running = "true") {
    return ok_reply(
        R"({"observed_at":"unknown","last_complete":"unknown","last_failure":"unknown",)"
        R"("next_due":"unknown","public_key":")"s +
        key + R"(","running":)" + running + R"(,"last_check":"unknown"})");
}
// The package example with other records or another result.
std::string known(const std::string &records, const std::string &result) {
    return ok_reply(R"({"observed_at":"20270103T120000Z",)" + records +
                    R"(,"next_due":"20270102T120000Z","public_key":"present","running":false,)"
                    R"("last_check":{"utc":"20270103T120000Z","result":")" +
                    result + R"("}})");
}
std::string failed_as(const std::string &reason) {
    return R"("last_complete":"20270101T120000Z","last_failure":{"utc":"20270102T120000Z",)"
           R"("reason":")" +
           reason + R"("})";
}

// The two forms of a manual backup (#1960) and the reply.
constexpr auto start = "operation_id", check = "check_id";
std::string wish(const std::string &form, const std::string &id) {
    return R"({")" + form + R"(":")" + id + R"("})";
}
std::string state_is(const std::string &word) { return ok_reply(R"({"state":")" + word + R"("})"); }

// The body of a save of the backup settings (#1959) and the reply of the read.
std::string schedule(const std::string &hours, const std::string &keep, const std::string &seen,
                     const std::string &id = "01") {
    return R"({"interval_hours":")" + hours + R"(","keep":")" + keep + R"(","operation_id":")" +
           id + R"(","expected_revision":")" + seen + "\"}";
}
std::string in_force(const std::string &hours, const std::string &keep,
                     const std::string &revision) {
    return ok_reply(R"({"interval_hours":")" + hours + R"(","keep":")" + keep +
                    R"(","revision":")" + revision + "\"}");
}
struct SettingsRig : BackupRig {
    static constexpr auto target = "/api/v1/backups/settings"sv,
                          saving = "/api/v1/backups/settings/save"sv,
                          manual_backup = "/api/v1/backups/now"sv;
    // The branches that differ. Each is printed, so that one run names them all.
    int wrong = 0;
    // What each server that `shutdown` ended wrote to its error output, from its start to its end.
    QByteArray log;
    bool shutdown() {
        const bool ended = BackupRig::shutdown();
        log += diagnostics + server.process.readAllStandardError();
        return ended;
    }
    void that(const std::string &name, bool holds) {
        if (!holds)
            std::cerr << ++wrong << ": " << bytes_of(name).replace("\r\n", " ").constData() << '\n';
    }
    void same(const std::string &name, const std::string &actual, const std::string &expected) {
        that(name + " -> " + actual, actual == expected);
    }
    // The folder beside the store, with one file that nobody may touch.
    [[nodiscard]] QString folder() const { return QFileInfo(db).path() + "/backups"; }
    SettingsRig() {
        require(QDir().mkdir(folder()), "a folder for backups");
        writeOnce(folder() + "/backup-20260101T000000Z.sbke", "synthetic");
    }
    [[nodiscard]] QByteArrayList files() const {
        QByteArrayList all;
        for (const auto &one :
             QDir(folder()).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
            all << one.fileName().toUtf8() << readFile(one.filePath());
        return all;
    }
    // One settings request. Only an accepted save may add a row, and none touches the folder.
    std::string ask(const std::string &request, bool saves = false) {
        const auto old = files();
        const auto rows = image("subathon_setup_sections");
        auto reply = wire(request).bytes;
        that("the folder of backups", files() == old && old.size() == 2);
        that("the stored rows", saves || image("subathon_setup_sections") == rows);
        return reply;
    }
    std::string settings(std::string_view lines) { return ask(request("GET", target, lines)); }
    std::string settings() { return settings(auth()); }
    std::string set(std::string_view text, std::string_view lines) {
        return ask(post_json(saving, text, lines));
    }
    std::string set(std::string_view text) { return set(text, auth()); }
    std::string back_up(std::string_view text, std::string_view lines) {
        return ask(post_json(manual_backup, text, lines));
    }
    std::string back_up(std::string_view text) { return back_up(text, auth()); }
    // The newest row, of the owner and from now.
    void row_of(const std::string &hours, const std::string &keep, qint64 revision, qint64 before) {
        const auto after = QDateTime::currentMSecsSinceEpoch();
        const auto rows = image("subathon_setup_sections");
        const auto text = R"({"interval_hours":")" + hours + R"(","keep":")" + keep + "\"}";
        const QVariantList first{QByteArray("I"), QString("backups"), revision,
                                 QString::fromStdString(text),
                                 value("SELECT account_ref FROM subathon_accounts "
                                       "WHERE account_ref<>X'42'")};
        that("the row of revision " + std::to_string(revision),
             std::ranges::count_if(rows, [&](const auto &one) {
                 return one.first(5) == first && before <= one[5].toLongLong() &&
                        one[5].toLongLong() <= after;
             }) == 1);
    }
    // An accepted save: its reply, one more row and the pair at once.
    void saves(const std::string &text, const std::string &hours, const std::string &keep,
               qint64 revision) {
        const auto old = rows();
        const auto before = QDateTime::currentMSecsSinceEpoch();
        const auto next = std::to_string(revision);
        same("save " + next, ask(post_json(saving, text, auth()), true), stored(next));
        that("one more row", rows() == old + 1);
        row_of(hours, keep, revision, before);
        same("read " + next, settings(), in_force(hours, keep, next));
    }
};

// #1877: a stopped store of the owner that the restore of #1875 marked at UTC 2000.
constexpr auto reviewPath = "/api/v1/restore/review"sv, continuePath = "/api/v1/restore/continue"sv;
constexpr auto waiting_line = "server.restricted";
const std::string continued = ok_reply(R"({"state":"continued"})");
const std::string unmatched =
    "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
const std::string ordinary_offer = ok_reply(expected_offer::body());
std::string offer(const std::string &required = {}) {
    return post("/api/v1/negotiate",
                R"({"supported_versions":["api.v1"],"required_capabilities":[)" + required + "]}",
                false);
}
struct RestoredRig : TimeRig {
    const QByteArray id = QByteArray(32, 'r');
    SqliteWriter *lent = nullptr;

    void use(const QByteArray &bytes) {
        config = bytes;
        writeOnce(file, config);
    }
    // The stopped store of another rig. One rig runs either the shipped server or its own.
    void adopt(TimeRig &from) {
        from.closeReader();
        QSqlDatabase::removeDatabase("api009ahost");
        for (const auto *end : {"", "-wal"})
            require(!QFile::exists(from.db + end) || QFile::copy(from.db + end, db + end),
                    "the stopped store");
    }
    // The store of a shipped server on `bytes`. Its owner is enrolled and never signed in.
    void enrolled(const QByteArray &bytes = readFile(API_009A_SAMPLE)) {
        RestoredRig first;
        use(bytes);
        first.use(config);
        require(first.bootFile() && first.libraryOwner() && first.shutdown(), "an enrolled owner");
        adopt(first);
    }
    void restore() {
        closeReader();
        QSqlDatabase::removeDatabase("api009ahost");
        std::optional<pg::RestoreFacts> facts;
        api009a_seed::commit(db, [&](const auto &s) { facts = pg::restore_facts(s, "I"); });
        {
            SqliteWriter w;
            require(facts && w.open(db) == StorageError::none &&
                        pg::mark_restored(w, *facts, {id, "F", "NF", 2000}),
                    "the restore is committed");
        }
        const auto folder = dir.filePath("restored-" + QString::fromLatin1(id.toHex()));
        require(!QFile::exists(db + "-wal") && QDir().mkdir(folder) &&
                    QFile::rename(db, folder + "/store"),
                "the copy is published");
        db = folder + "/store";
    }
    // What the shipped server said until now, and how often it said `line`.
    qsizetype said(const QByteArray &line) {
        diagnostics += server.process.readAllStandardError();
        return diagnostics.split('\n').count(line);
    }
    // The end of a start on the marked store: the restricted line or the refusal.
    QString waits() {
        (void)boot(true, {}, [this] {
            return diagnostics.contains(waiting_line) ||
                   server.process.state() == QProcess::NotRunning;
        });
        if (said(waiting_line) == 1 && server.process.state() == QProcess::Running)
            return waiting_line;
        return refusal(said(pg::restore_waiting) == 1 && said("store.refused") == 1 &&
                       server.process.state() == QProcess::NotRunning &&
                       server.process.exitStatus() == QProcess::NormalExit &&
                       server.process.exitCode() != 0);
    }
    static QString refusal(bool s7) { return s7 ? pg::restore_waiting : "another end"; }

    // The real Program and Serving on the marked store, in this process, as main.cpp starts them.
    QString restricted(bool stop_on_signal) {
        auto d = deployment(true);
        d.stop_on_signal = stop_on_signal;
        auto limits = d.host.writer_limits;
        limits.pending_batches += 8;
        program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(*this),
                                                entropy, static_cast<sd::LiveScheduler &>(*this));
        serving = std::make_unique<pg::Serving>(std::move(d));
        program->start(
            launchArgs(), limits, [](const pg::Program::Bound &, auto proceed) { proceed(false); },
            [this](pg::Startup s) { startup = std::move(s); },
            [this](const pg::Program::Waiting &copy, auto proceed) {
                lent = &copy.writer;
                serving->start(copy, *program, [this, proceed](Serve s, std::string reason) {
                    served.emplace(s, std::move(reason));
                    proceed(s == Serve::serving);
                });
            });
        require(QTest::qWaitFor([this] { return startup.has_value(); }, 60000), "a startup result");
        if (startup->status == pg::Status::restricted)
            return waiting_line;
        return refusal(startup->status == pg::Status::store_refused &&
                       startup->operator_reason == pg::restore_waiting);
    }
    // The restart decision that main.cpp takes.
    int replacements() const { return serving->replaces(); }
    // Serving stops by itself after a decision. How many replacements it wants after the drain.
    int drained() {
        require(QTest::qWaitFor(
                    [this] {
                        const auto *host = serving->host();
                        return !host || host->inspect().state != api_host::State::serving;
                    },
                    10000),
                "the server ends its service");
        bool done = false;
        serving->stop([&] { done = true; });
        require(QTest::qWaitFor([&] { return done; }, 30000), "the drain");
        return replacements();
    }

    std::string review(std::string_view lines) {
        return wire(request("GET", reviewPath, lines)).bytes;
    }
    std::string review() { return review(auth()); }
    static std::string expecting(const std::string &revision) {
        return R"({"expected_revision":")" + revision + "\"}";
    }
    std::string proceed(const std::string &text, std::string_view lines) {
        return wire(post_json(continuePath, text, lines)).bytes;
    }
    std::string proceed(const std::string &revision) {
        return proceed(expecting(revision), auth());
    }
    // The revision of a copy that waits, with `timer`.
    std::string seen(const std::string &reply, const std::string &timer) {
        const auto revision = json(reply)["revision"].toString();
        require(QRegularExpression("\\A[0-9a-f]{64}\\z").match(revision).hasMatch(), "a revision");
        require(reply == ok_reply(R"({"state":"waiting","restored_utc_ms":"2000","revision":")" +
                                  revision.toStdString() + R"(","timer":)" + timer + '}'),
                "the waiting copy");
        return revision.toStdString();
    }
    // The one restore holds the owner's decision for `revision`, or none, and its marker fits.
    bool decided(const std::string &revision) {
        const auto rows = image("subathon_restores");
        const auto open = value("SELECT count(*) FROM subathon_restore_markers h WHERE NOT EXISTS("
                                "SELECT 1 FROM subathon_rule_chain_clearances c WHERE "
                                "c.marker_ref=h.marker_ref)");
        const auto decision =
            value("SELECT (SELECT decision_ref FROM subathon_restores WHERE actor_ref=(SELECT "
                  "account_ref FROM subathon_accounts WHERE account_ref<>X'42') AND "
                  "decided_utc_ms>2000)");
        if (revision.empty())
            return rows.size() == 1 && open.toInt() == 1 && decision.isNull();
        return rows.size() == 1 && !open.toInt() &&
               decision.toByteArray() ==
                   "RC1" + id + QByteArray::fromHex(QByteArray::fromStdString(revision));
    }
};
// SIGINT is ignored in this process. Both stop signals have their former handlers again afterwards.
struct Ignored {
    struct sigaction former{}, former_term{};
    Ignored() {
        struct sigaction ignore{};
        ignore.sa_handler = SIG_IGN;
        require(::sigaction(SIGINT, &ignore, &former) == 0, "SIGINT is ignored");
        require(::sigaction(SIGTERM, nullptr, &former_term) == 0, "the handler of SIGTERM");
    }
    ~Ignored() {
        ::sigaction(SIGINT, &former, nullptr);
        ::sigaction(SIGTERM, &former_term, nullptr);
    }
    static auto handler() {
        struct sigaction now{};
        require(::sigaction(SIGINT, nullptr, &now) == 0, "the handler of SIGINT");
        return now.sa_handler;
    }
};
// The read with the outstanding time debt (#2069) and its reply.
std::string debt_read(std::string_view lines) {
    return request("GET", "/api/v1/timer/with-debt", lines);
}
std::string owed(const Client &c, std::string_view state, const Facts &facts,
                 const std::string &debt) {
    return ok_reply(R"({"timer":)" + std::string(state) + R"(,"revision":")" + c.revision(facts) +
                    R"(","time_debt_ms":")" + debt + "\"}");
}
} // namespace

#define REPLY(actual, expected) QCOMPARE(bytes_of(actual), bytes_of(expected))
#define BRANCHES(rig) QCOMPARE((rig).wrong, 0)

class SetupTimeTests final : public QObject {
    Q_OBJECT
  private slots:
    void V01() {
        TimeRig r;
        r.open();
        REPLY(r.time(), ok_reply(unsaved));
    }
    void V02() {
        TimeRig r;
        auto file = readFile(API_009A_SAMPLE);
        file = edit(file, "3600000", "9223372036854775807");
        file =
            edit(file, R"("maximum_main_ms": null)", R"("maximum_main_ms": 9223372036854775807)");
        file = edit(file, R"("end_mode": "grace")", R"("end_mode": "immediate")");
        file = edit(file, R"("grace_duration_ms": 120000)", R"("grace_duration_ms": 0)");
        file = edit(file, R"("fresh")", R"("shared")");
        file = edit(file, R"("hard_end_utc_ms": null)", R"("hard_end_utc_ms": 1000)");
        r.now = {0, 5000}; // after the hard end
        r.custom(file);
        REPLY(r.time(),
              ok_reply(R"({"initial_main_ms":"9223372036854775807",)"
                       R"("maximum_main_ms":"9223372036854775807","hard_end_utc_ms":"1000",)"
                       R"("end_mode":"immediate","grace_duration_ms":"0","grace_reuse":"shared",)"
                       R"("revision":"0","editable":true})"));
    }
    void V03() {
        TimeRig r;
        const auto boot = [&] {
            return r.boot(true, {},
                          [&] { return r.diagnostics.contains("Twitch setup unavailable"); });
        };
        r.config = readFile(API_009A_SAMPLE);
        TimeRig::writeOnce(r.file, r.config);
        QVERIFY(boot() && r.libraryOwner() && r.signIn());
        REPLY(r.time(), ok_reply(unsaved));
        QVERIFY(r.shutdown());
        r.row("timer", 1,
              R"({"timer_ref":"main","initial_main_ms":9000,"maximum_main_ms":null,)"
              R"("end_mode":"immediate","grace_duration_ms":1,"grace_reuse":"fresh",)"
              R"("hard_end_utc_ms":null})");
        r.row("timer", 2,
              R"({"timer_ref":"main","initial_main_ms":1000,"maximum_main_ms":1500,)"
              R"("end_mode":"grace","grace_duration_ms":7000,"grace_reuse":"shared",)"
              R"("hard_end_utc_ms":2000})");
        r.closeReader();
        r.file = r.dir.filePath("changed.json");
        r.config = edit(r.config, "3600000", "4000");
        TimeRig::writeOnce(r.file, r.config);
        QVERIFY(boot());
        REPLY(r.time(), ok_reply(R"({"initial_main_ms":"1000","maximum_main_ms":"1500",)"
                                 R"("hard_end_utc_ms":"2000","end_mode":"grace",)"
                                 R"("grace_duration_ms":"7000","grace_reuse":"shared",)"
                                 R"("revision":"2","editable":true})"));
        QVERIFY(r.shutdown());
    }
    void V04() {
        TimeRig r;
        r.open();
        REPLY(r.time(), ok_reply(unsaved));
        QVERIFY(r.startTimer());
        REPLY(r.time(), ok_reply(settled(unsaved)));
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        REPLY(r.exchange(TimeRig::get(r.auth())), ok_reply(l04)); // the remaining time differs
        REPLY(r.time(), ok_reply(settled(unsaved)));
    }
    void V05() {
        TimeRig r;
        r.open();
        const std::string token(64, 'b');
        r.other(token);
        REPLY(r.time(""), unauthorized);
        REPLY(r.time(bearer(token)), forbidden);
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        REPLY(r.time(), ok_reply(unsaved));
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        REPLY(r.time(), unauthorized);
    }
    void V06() {
        TimeRig r;
        r.open();
        REPLY(r.time(), ok_reply(unsaved));
        r.row("rules", 1, "{}");
        REPLY(r.time(), unavailable);
        // A newest timer that is damaged, and a sound one that is not in force. Both replies are
        // collected first, so that one run shows both. Each native listener needs its own process.
        // Closing the side connection is not enough: its next use would open the old store again.
        QSqlDatabase::removeDatabase("api009ahost");
        std::string lines, replies;
        for (const auto *timer :
             {"{}", R"({"timer_ref":"main","initial_main_ms":9000,"maximum_main_ms":null,)"
                    R"("end_mode":"immediate","grace_duration_ms":1,"grace_reuse":"fresh",)"
                    R"("hard_end_utc_ms":null})"}) {
            TimeRig fresh;
            fresh.config = readFile(API_009A_SAMPLE);
            TimeRig::writeOnce(fresh.file, fresh.config);
            QVERIFY(fresh.boot(
                true, {}, [&] { return fresh.diagnostics.contains("Twitch setup unavailable"); }));
            QVERIFY(fresh.libraryOwner() && fresh.signIn());
            REPLY(fresh.time(), ok_reply(unsaved));
            fresh.row("timer", 1, timer);
            const auto reply = fresh.time();
            lines += reply.substr(0, reply.find("\r\n")) + '|';
            replies += reply;
        }
        REPLY(lines, "HTTP/1.1 503 Service Unavailable|HTTP/1.1 503 Service Unavailable|"s);
        REPLY(replies, unavailable + unavailable);
        // Unknown names before, between and after the two known ones.
        std::string unknown;
        for (const auto *section : {"a", "s", "z"}) {
            QSqlDatabase::removeDatabase("api009ahost");
            TimeRig fresh;
            fresh.first(readFile(API_009A_SAMPLE));
            fresh.row(section, 1, "{}");
            unknown += fresh.time();
        }
        REPLY(unknown, unavailable + unavailable + unavailable);
    }
    void V07() {
        TimeRig r;
        r.open();
        const auto repeated = [&](const std::string &body) {
            const auto db = readFile(r.db), wal = readFile(r.db + "-wal");
            for (int i = 0; i < 3; ++i)
                REPLY(r.time(), ok_reply(body));
            QVERIFY(readFile(r.db) == db && readFile(r.db + "-wal") == wal);
        };
        repeated(unsaved);
        QVERIFY(r.startTimer());
        repeated(settled(unsaved));
    }
    void V08() {
        TimeRig r;
        auto file = readFile(API_009A_SAMPLE);
        file.replace("Subscription or cheer", "SecretRule");
        file.replace("m1", "SecretGoal");
        file.replace("\"main\"", "\"SecretTimer\"");
        file.replace("\"settlement_policy\"", R"("channel_id":"SecretRoom","settlement_policy")");
        r.custom(file);
        const auto first = messages().size();
        const auto reply = r.time();
        REPLY(reply, ok_reply(unsaved)); // so no name is in it
        for (const auto &marker : {std::string("Secret"), r.token, std::string(origin)})
            for (auto i = first; i < messages().size(); ++i)
                QVERIFY(messages()[i].find(marker) == std::string::npos);
    }
    void V09() {
        const auto offer =
            post("/api/v1/negotiate",
                 R"({"supported_versions":["api.v1"],"required_capabilities":[]})", false);
        {
            TimeRig r;
            r.configure();
            QVERIFY(r.boot(false));
            REPLY(r.wire(offer).bytes,
                  ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            QVERIFY(r.shutdown());
        }
        TimeRig r;
        pending_store(r.db);
        r.open();
        REPLY(r.exchange(TimeRig::get(r.auth())), unavailable); // the pending review
        REPLY(r.time(), ok_reply(settled(unsaved)));
        REPLY(r.exchange(offer), ok_reply(expected_offer::body()));
    }
    void V10() {
        TimeRig r;
        r.open();
        const auto before = QDateTime::currentMSecsSinceEpoch();
        REPLY(r.save(body("0")), stored("1"));
        const auto after = QDateTime::currentMSecsSinceEpoch();
        const auto rows = r.image("subathon_setup_sections");
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows[0].first(3), (QVariantList{QByteArray("I"), QString("timer"), 1}));
        QCOMPARE(QJsonDocument::fromJson(rows[0][3].toString().toUtf8()).object(),
                 (QJsonObject{{"timer_ref", "main"},
                              {"initial_main_ms", 1000},
                              {"maximum_main_ms", 1500},
                              {"end_mode", "grace"},
                              {"grace_duration_ms", 7000},
                              {"grace_reuse", "shared"},
                              {"hard_end_utc_ms", QJsonValue::Null}}));
        QCOMPARE(rows[0][4], r.value("SELECT account_ref FROM subathon_accounts"));
        QVERIFY(before <= rows[0][5].toLongLong() && rows[0][5].toLongLong() <= after);
        REPLY(r.time(), shown({}, "1"));
    }
    void V11() {
        TimeRig r;
        r.open();
        const Values longer{"3500000", "3510000", "", "grace", "120000", "fresh"};
        REPLY(r.save(body("0", longer)), stored("1"));
        auto status =
            QJsonDocument::fromJson(readFile(SETUP_EXAMPLES "/setup-status-before.json")).object();
        status["timer_initial_ms"] = "3500000";
        status["timer_maximum_ms"] = "3510000";
        QCOMPARE(json(r.wire(request("GET", "/api/v1/setup/status", r.auth())).bytes), status);
        // The rule of the file adds 60000 for 100 bits. The new maximum leaves 10000.
        auto trial =
            QJsonDocument::fromJson(readFile(SETUP_EXAMPLES "/setup-trial-result.json")).object();
        trial["main_delta_ms"] = "10000";
        trial["main_after_ms"] = "3510000";
        trial["limited"] = true;
        const auto bits = TimeRig::post_json("/api/v1/setup/trial", R"({"bits":"100"})", r.auth());
        QCOMPARE(json(r.wire(bits).bytes), trial);
        QVERIFY(r.startTimer());
        REPLY(r.exchange(TimeRig::get(r.auth())),
              ok_reply(edit(bytes_of(l02), "3600000", "3500000").toStdString()));
        REPLY(r.time(), shown(longer, "1", false));
    }
    void V12() {
        TimeRig r;
        r.first(readFile(API_009A_SAMPLE));
        const Values longer{"7200000", "7300000", "", "grace", "120000", "fresh"};
        REPLY(r.save(body("0", longer)), stored("1"));
        QVERIFY(r.shutdown());
        r.closeReader();
        QVERIFY(r.bootFile());
        REPLY(r.time(), shown(longer, "1"));
        QVERIFY(r.startTimer());
        const auto main = r.mainTime(false);
        QVERIFY2(3600000 < main && main <= 7200000, qPrintable(QString::number(main)));
        QVERIFY(r.shutdown());
        r.closeReader();
        QVERIFY(r.bootFile());
        REPLY(r.time(), shown(longer, "1", false));
        QVERIFY(r.shutdown());
    }
    void V13() {
        TimeRig r;
        r.open();
        QVERIFY(r.startTimer());
        const auto refused = [&](std::string_view timer) {
            for (const auto *seen : {"0", "1"})
                REPLY(r.save(body(seen)), conflict);
            QCOMPARE(r.rows(), 0);
            REPLY(r.time(), ok_reply(settled(unsaved)));
            REPLY(r.exchange(TimeRig::get(r.auth())), ok_reply(timer));
        };
        refused(l02);
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        refused(l04);
    }
    void V14() {
        TimeRig r;
        r.open();
        REPLY(r.save(body("0")), stored("1"));
        REPLY(r.save(body("0", {.initial = "1100"})), conflict);
        REPLY(r.save(body("0")), conflict);
        REPLY(r.time(), shown({}, "1"));
        REPLY(r.save(body("1")), stored("2"));
        QCOMPARE(r.rows(), 2);
        REPLY(r.time(), shown({}, "2"));
    }
    void V15() {
        TimeRig r;
        r.open();
        const auto good = bytes_of(body("0"));
        std::vector<std::string> wrong{"{}", "[]"};
        const auto with = [&](const QByteArray &from, const QByteArray &to) {
            wrong.push_back(edit(good, from, to).toStdString());
        };
        with("{", R"({"timer_ref":"main",)");
        for (const auto *member : {R"("initial_main_ms":"1000",)", R"("maximum_main_ms":"1500",)",
                                   R"("hard_end_utc_ms":null,)", R"("end_mode":"grace",)",
                                   R"("grace_duration_ms":"7000",)", R"("grace_reuse":"shared",)",
                                   R"("operation_id":"0a01",)", R"(,"expected_revision":"0")"})
            with(member, "");
        // Every number: its form and its range. Only the two limits may be null.
        for (const QByteArray number :
             {R"("initial_main_ms":"1000")", R"("maximum_main_ms":"1500")",
              R"("hard_end_utc_ms":null)", R"("grace_duration_ms":"7000")",
              R"("expected_revision":"0")"}) {
            const auto name = number.first(number.indexOf(':') + 1);
            for (const auto *value : {"2000", "true", R"("")", R"("02000")", R"("-1")",
                                      R"("+2000")", R"("2e3")", R"("9223372036854775808")"})
                with(number, name + value);
            if (!name.contains("maximum") && !name.contains("hard"))
                with(number, name + "null");
        }
        with(R"("1000")", R"("0")");
        with(R"("1500")", R"("999")");
        for (const auto *value : {R"("confirmation")", R"("Grace")", R"("")", "null"})
            with(R"("grace",)", value + QByteArray(","));
        for (const auto *value : {R"("never")", R"("")", "null"})
            with(R"("shared")", value);
        for (const auto *value : {R"("")", R"("0")", R"("0A")", R"("0g")", "10", "null"})
            with(R"("0a01")", value);
        const auto refused = [&](const std::string &text, const std::string &reply) {
            for (const auto &lines : {r.auth(), std::string()}) { // before the credentials
                const auto got = r.save(text, lines);
                QVERIFY2(got == reply, (text + " -> " + got).c_str());
            }
        };
        for (const auto &text : wrong)
            refused(text, invalid);
        refused(good.chopped(1).toStdString(), failure("HTTP/1.1 400 Bad Request", "invalid_json"));
        refused(edit(good, "0a01", R"(\ud800)").toStdString(),
                failure("HTTP/1.1 400 Bad Request", "invalid_encoding"));
        for (const auto &lines : {r.auth(), std::string()}) {
            const auto reply = r.save(body("0", {}, std::string(514, 'f')), lines);
            QVERIFY2(reply.starts_with("HTTP/1.1 413 ") &&
                         reply.ends_with(R"({"code":"resource_limit","correlation_id":null})"),
                     reply.c_str());
        }
        QCOMPARE(r.rows(), 0);
        REPLY(r.time(), ok_reply(unsaved));
        REPLY(r.save(body("0", {}, std::string(512, 'f'))), stored("1"));
    }
    void V16() {
        TimeRig r;
        r.open();
        const Values ends{largest, largest, "0", "immediate", "0", "fresh"};
        REPLY(r.save(body("0", ends)), stored("1"));
        const auto document = r.value("SELECT document FROM subathon_setup_sections").toString();
        for (const auto *digits : {R"("initial_main_ms":9223372036854775807)",
                                   R"("maximum_main_ms":9223372036854775807)",
                                   R"("hard_end_utc_ms":0)", R"("grace_duration_ms":0)"})
            QVERIFY2(document.contains(digits), qPrintable(document));
        REPLY(r.time(), shown(ends, "1"));
        REPLY(r.save(body(largest, ends)), conflict);
        QCOMPARE(r.rows(), 1);
    }
    void V17() {
        TimeRig r;
        r.open();
        const std::string token(64, 'b');
        r.other(token);
        const auto refused = [&](const char *right) {
            for (const std::string seen : {right, "7"}) { // the present revision, then a wrong one
                REPLY(r.save(body(seen), ""), unauthorized);
                REPLY(r.save(body(seen), bearer(token)), forbidden);
                REPLY(r.save(body(seen), r.auth() + origin_line), forbidden);
            }
        };
        refused("0");
        QCOMPARE(r.rows(), 0);
        REPLY(r.save(body("0")), stored("1"));
        QVERIFY(r.startTimer());
        refused("1");
        QCOMPARE(r.rows(), 1);
        REPLY(r.time(), shown({}, "1", false));
    }
    void V18() {
        TimeRig r;
        r.now = {0, 1000};
        r.open();
        REPLY(r.save(body("0", {.hard_end = "1000"})), stored("1"));
        const auto status = json(r.wire(request("GET", "/api/v1/setup/status", r.auth())).bytes);
        QCOMPARE(status["start_blockers"].toArray(), QJsonArray{"hard_end_reached"});
        const auto start = [&] {
            return r.wire(TimeRig::post_json(start_path, start_body, r.auth())).bytes;
        };
        REPLY(start(), ok_reply(R"({"disposition":"deadline_reached"})"));
        REPLY(r.save(body("1")), stored("2"));
        REPLY(start(), ok_reply(R"({"disposition":"started"})"));
    }
    void V19() {
        // Every reply is collected first, so that one run shows all three.
        const auto sample = readFile(API_009A_SAMPLE);
        const Values old{"9000", "", "", "immediate", "1", "fresh"};
        std::string replies, reads;
        {
            TimeRig r;
            r.first(sample);
            QVERIFY(r.shutdown());
            // Before the start, because a row that is not in force refuses the read as well.
            r.row("timer", std::numeric_limits<qint64>::max(),
                  R"({"timer_ref":"main","initial_main_ms":9000,"maximum_main_ms":null,)"
                  R"("end_mode":"immediate","grace_duration_ms":1,"grace_reuse":"fresh",)"
                  R"("hard_end_utc_ms":null})");
            r.closeReader();
            QVERIFY(r.bootFile());
            replies += r.save(body(largest));
            reads += r.time();
            QCOMPARE(r.rows(), 1);
        }
        QSqlDatabase::removeDatabase("api009ahost");
        {
            TimeRig r;
            r.first(sample);
            r.row("rules", 1, "{}");
            replies += r.save(body("0"));
            reads += r.time();
            QCOMPARE(r.rows(), 1);
        }
        QSqlDatabase::removeDatabase("api009ahost");
        {
            // The file has the largest size, and the saved timer needs more digits than its own.
            TimeRig r;
            const auto file = QJsonDocument::fromJson(sample).toJson(QJsonDocument::Compact);
            r.first(file + QByteArray(262144 - file.size(), ' '));
            replies += r.save(body("0", {largest, largest, largest, "grace", largest, "shared"}));
            reads += r.time();
            QCOMPARE(r.rows(), 0);
        }
        // Unknown names before, between and after the two known ones.
        std::string unknown;
        for (const auto *section : {"a", "s", "z"}) {
            QSqlDatabase::removeDatabase("api009ahost");
            TimeRig r;
            r.first(sample);
            r.row(section, 1, "{}");
            unknown += r.save(body("0")) + r.time();
            QCOMPARE(r.rows(), 1);
        }
        REPLY(replies, unavailable + unavailable + unavailable);
        REPLY(reads, shown(old, largest) + unavailable + ok_reply(unsaved));
        const auto both = unavailable + unavailable;
        REPLY(unknown, both + both + both);
    }
    void V20() {
        TimeRig r;
        r.open();
        const auto save = [&] {
            return r.ending(TimeRig::post_json(savePath, body("0"), r.auth()));
        };
        const auto before = r.program->configuration()->file_document;
        // The writer refuses: its queue is full.
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        QCOMPARE(save(), refused_at_once);
        QVERIFY(queue.drain());
        QCOMPARE(r.rows(), 0);
        // The commit's acknowledgement is lost. The row is there, but the server does not know it.
        r.lose_next_commit();
        QCOMPARE(save(), closed_at_once);
        QCOMPARE(r.rows(), 1);
        QCOMPARE(r.program->configuration()->file_document, before);
        REPLY(r.time(), unavailable);
    }
    // The offer of a capability without and with the edge. The full editorial family is in neither.
    // No row, because it has a parameter.
    void offers(const std::string &capability) {
        const auto offer = [](const std::string &required) {
            return post("/api/v1/negotiate",
                        R"({"supported_versions":["api.v1"],"required_capabilities":[)" + required +
                            "]}",
                        false);
        };
        const auto old = offer(""), required = offer('"' + capability + '"'),
                   credited = offer(R"("api.credited-support.v1")"),
                   debt = offer(R"("api.timer-debt.v1")"),
                   refund = offer(R"("api.support-refund.v1")"), rates = offer(R"("api.rates.v1")"),
                   previews = offer(R"("api.review-previews.v1")"),
                   live = offer(R"("api.live-rules.v1")"),
                   kinds = offer(R"("api.setup-trial-kinds.v1")"),
                   own = offer(R"("api.own-sessions.v1")"),
                   full = offer(R"("api.timer-editorial.v1")");
        const auto refused = failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                                     "X-Subathon-Upgrade: compatible-client-or-server\r\n");
        {
            TimeRig r;
            r.configure();
            QVERIFY(r.boot(false));
            REPLY(r.wire(old).bytes,
                  ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            REPLY(r.wire(required).bytes, refused);
            REPLY(r.wire(credited).bytes, refused);
            REPLY(r.wire(debt).bytes, refused);
            REPLY(r.wire(refund).bytes, refused);
            REPLY(r.wire(rates).bytes, refused);
            REPLY(r.wire(previews).bytes, refused);
            REPLY(r.wire(live).bytes, refused);
            REPLY(r.wire(kinds).bytes, refused);
            REPLY(r.wire(own).bytes, refused);
            REPLY(r.wire(full).bytes, refused);
            QVERIFY(r.shutdown());
        }
        SettingsRig r;
        r.open();
        for (const auto &text :
             {own, kinds, old, required, credited, debt, refund, rates, previews, live})
            r.same(capability, r.exchange(text), ok_reply(expected_offer::body()));
        r.same("the full family", r.exchange(full), refused);
        BRANCHES(r);
    }
    void W01() { offers("api.backup-status.v1"); }
    void W02() {
        using Status = pg::BackupStatus;
        BackupRig r;
        pending_store(r.db);
        const auto folder = r.dir.filePath("settings"), saved = folder + "/backup-public.key";
        r.open(
            [file = folder + "/server.json"] { return pg::read_backup_public_key(file).status; });
        r.state->running = true;
        REPLY(r.status(), unseen("unreadable"));
        QVERIFY(QDir().mkdir(folder));
        REPLY(r.status(), unseen("missing"));
        TimeRig::writeOnce(saved, "damaged\n");
        REPLY(r.status(), unseen("invalid"));
        QVERIFY(QFile::remove(saved));
        const QByteArray key(32, 'k'); // synthetic
        const auto check = QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex();
        TimeRig::writeOnce(saved, "SBK1-" + key.toHex() + '-' + check.first(8) + '\n');
        const auto jan = [](int day) { return "2027010" + QByteArray::number(day) + "T120000Z"; };
        const Status::Failure failed{jan(2), Status::Failure::Reason::failed};
        r.state = Status{Status::Facts{jan(3), jan(1), failed, jan(2)}, false,
                         Status::Check{jan(3), Status::Result::ok}};
        REPLY(r.status(),
              ok_reply(readFile(SETUP_EXAMPLES "/backup-status.json").trimmed().toStdString()));
        using Result = Status::Result;
        using Reason = Status::Failure::Reason;
        for (const auto &[result, word] :
             {std::pair{Result::incomplete, "incomplete"}, std::pair{Result::failed, "failed"},
              std::pair{Result::start_failed, "start_failed"},
              std::pair{Result::crashed, "crashed"}, std::pair{Result::timed_out, "timed_out"}}) {
            r.state->last_check->result = result;
            REPLY(r.status(), known(failed_as("failed"), word));
        }
        for (const auto &[reason, word] :
             {std::pair{Reason::incomplete, "incomplete"}, std::pair{Reason::pending, "pending"}}) {
            r.state->facts->last_failure->reason = reason;
            REPLY(r.status(), known(failed_as(word), "timed_out"));
        }
        r.state->facts->last_complete = std::nullopt;
        r.state->facts->last_failure = std::nullopt;
        REPLY(r.status(), known(R"("last_complete":"none","last_failure":"none")", "timed_out"));
        r.state = {}; // no schedule
        REPLY(r.status(), unavailable);
        QVERIFY(r.keys == 13 && r.states == 13 && r.threads);
    }
    void W03() {
        BackupRig r;
        r.open();
        r.state->running = true;
        const std::string token(64, 'b');
        r.other(token);
        REPLY(r.status(""), unauthorized);
        REPLY(r.status(bearer(token)), forbidden);
        REPLY(r.status(r.auth() + origin_line), forbidden);
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        REPLY(r.status(), unseen("present"));
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        REPLY(r.status(), unauthorized);
        QVERIFY(r.keys == 1 && r.states == 1 && r.threads);
    }
    void W04() {
        BackupRig r;
        r.open();
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        QCOMPARE(r.ending(BackupRig::get(r.auth())), refused_at_once);
        QVERIFY(queue.drain());
        QVERIFY(r.keys == 0 && r.states == 0);
        r.lose_next_commit();
        QCOMPARE(r.ending(BackupRig::get(r.auth())), closed_at_once);
        QVERIFY(r.keys == 1 && r.states == 0);
    }
    void E01() { offers("api.backup-settings.v1"); }
    void E02() {
        SettingsRig r;
        r.open([] { return pg::BackupPublicKeyStatus::none; });
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        const auto first = messages().size();
        REPLY(r.status(), unseen("missing", "false")); // the old route works
        r.same("defaults", r.settings(), in_force("24", "14", "0"));
        r.saves(schedule("6", "2", "0"), "6", "2", 1);
        REPLY(r.status(), unseen("missing", "false"));
        r.that("only the status reads the key", r.keys == 2 && r.states == 2);
        r.that("no line in the log", messages().size() == first);
        BRANCHES(r);
    }
    void E03() {
        SettingsRig r;
        r.first(readFile(API_009A_SAMPLE));
        QVERIFY(r.startTimer() && r.manual(true, "02"));
        const auto time = ok_reply(settled(unsaved));
        REPLY(r.time(), time);
        const auto retained = r.image("subathon_retained_configurations");
        QVERIFY(!retained.isEmpty());
        r.saves(schedule("1", "1", "0"), "1", "1", 1);
        r.saves(schedule("8760", "365", "1"), "8760", "365", 2);
        QVERIFY(r.shutdown());
        r.closeReader();
        QVERIFY(r.bootFile());
        r.same("after the restart", r.settings(), in_force("8760", "365", "2"));
        REPLY(r.time(), time);
        QVERIFY(readFile(r.file) == r.config &&
                r.image("subathon_retained_configurations") == retained);
        BRANCHES(r);
        QVERIFY(r.shutdown());
    }
    void E04() {
        const std::string id = "5e7713e1"; // must not get into the log
        SettingsRig r;
        r.first(readFile(API_009A_SAMPLE));
        REPLY(r.time(), ok_reply(unsaved));
        r.saves(schedule("6", "2", "0", id), "6", "2", 1);
        r.same("the other save", r.set(schedule("12", "3", "0", "02")), conflict);
        r.same("an exact repeat", r.set(schedule("6", "2", "0", id)), conflict);
        r.same("a repeat with other hours", r.set(schedule("7", "2", "0", id)), conflict);
        QVERIFY(r.shutdown());
        r.closeReader();
        QVERIFY(r.bootFile());
        r.same("a repeat after the restart", r.set(schedule("6", "2", "0", id)), conflict);
        // ID 02 again after its refused save: a refused ID is neither stored nor recognised again.
        r.saves(R"({"expected_revision":"1", "k\u0065ep":"\u0032","operation_id":"\u00302",)"
                R"("interval_hours":"\u0036"})",
                "6", "2", 2);
        QVERIFY(r.shutdown());
        r.that("the log", !r.log.contains(id.c_str()) && !r.log.contains(r.token.c_str()) &&
                              !r.log.contains("interval_hours"));
        BRANCHES(r);
    }
    void E05() {
        SettingsRig r;
        r.open();
        REPLY(r.status(), unseen("present", "false"));
        const auto good = bytes_of(schedule("6", "2", "0"));
        std::vector<std::string> wrong{"{}", "[]"};
        const auto with = [&](const QByteArray &from, const QByteArray &to) {
            wrong.push_back(edit(good, from, to).toStdString());
        };
        for (const auto *extra : {R"({"folder":"f",)", R"({"key":"k",)", R"({"destination":"d",)",
                                  R"({"revision":"0",)"})
            with("{", extra);
        for (const auto *member : {R"("interval_hours":"6",)", R"("keep":"2",)",
                                   R"("operation_id":"01",)", R"(,"expected_revision":"0")"})
            with(member, "");
        for (const QByteArray number :
             {R"("interval_hours":"6")", R"("keep":"2")", R"("expected_revision":"0")"})
            for (const auto *value : {"1", "true", "null", R"("")", R"("01")", R"("-1")", R"("+1")",
                                      R"("1e0")", R"("9223372036854775808")"})
                with(number, number.first(number.indexOf(':') + 1) + value);
        for (const auto *value : {R"("0")", R"("8761")"})
            with(R"("6")", value);
        for (const auto *value : {R"("0")", R"("366")"})
            with(R"("2")", value);
        for (const auto *value : {R"("")", R"("0")", R"("0A")", R"("0g")", "10", "null"})
            with(R"("01")", value);
        for (const auto &lines : {r.auth(), std::string()}) { // before the credentials
            for (const auto &text : wrong)
                r.same(text, r.set(text, lines), invalid);
            const auto reply = r.set(schedule("6", "2", "0", std::string(513, 'f')), lines);
            r.that("513 characters -> " + reply,
                   reply.starts_with("HTTP/1.1 413 ") &&
                       reply.ends_with(R"({"code":"resource_limit","correlation_id":null})"));
        }
        r.same("nothing saved", r.settings(), in_force("24", "14", "0"));
        r.saves(schedule("6", "2", "0", std::string(512, 'f')), "6", "2", 1);
        BRANCHES(r);
    }
    void E06() {
        SettingsRig r;
        r.open();
        const std::string token(64, 'b');
        r.other(token);
        REPLY(r.status(""), unauthorized);
        const auto refused = [&](const std::string &name, const std::string &lines,
                                 const std::string &reply) {
            r.same(name + ", read", r.settings(lines), reply);
            for (const auto *seen : {"0", "1"}) // one of them is always stale
                r.same(name + ", save at " + seen, r.set(schedule("6", "2", seen), lines), reply);
        };
        const auto strangers = [&] {
            refused("no session", "", unauthorized);
            refused("another account", bearer(token), forbidden);
            refused("a wrong Origin", r.auth() + origin_line, forbidden);
        };
        strangers();
        r.saves(schedule("6", "2", "0"), "6", "2", 1);
        strangers();
        const auto expiry = r.value("SELECT max(expires_utc_ms) FROM subathon_account_sessions");
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1,expires_utc_ms=2");
        refused("expired", r.auth(), unauthorized);
        r.exec("UPDATE subathon_account_sessions SET expires_utc_ms=" + expiry.toString());
        REPLY(r.status(), unseen("present", "false"));
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        refused("after logout", r.auth(), unauthorized);
        BRANCHES(r);
    }
    void E07() {
        const auto sample = readFile(API_009A_SAMPLE);
        int wrong = 0;
        // Every change comes after the launch, and none of it is in force.
        const auto damaged = [&](const char *section, const std::vector<const char *> &documents) {
            QSqlDatabase::removeDatabase("api009ahost");
            SettingsRig r;
            r.first(sample);
            REPLY(r.time(), ok_reply(unsaved));
            for (std::size_t i = 0; i < documents.size(); ++i) {
                r.row(section, qint64(i) + 1, documents[i]);
                const auto name = section + " "s + documents[i];
                r.same(name + ", read", r.settings(), unavailable);
                r.same(name + ", save", r.set(schedule("6", "2", std::to_string(i + 1))),
                       unavailable);
            }
            wrong += r.wrong;
        };
        damaged("a", {"{}"});
        damaged("c", {"{}"});
        damaged("backups",
                {R"({"interval_hours":"24","keep":"14"})", R"({"interval_hours":"6","keep":"2"})",
                 "{}", R"({"keep":"2","interval_hours":"6"})", R"({"interval_hours":6,"keep":2})",
                 R"({"interval_hours":"6", "keep":"2"})", R"({"interval_hours":"06","keep":"2"})",
                 R"({"interval_hours":"8761","keep":"2"})", R"({"interval_hours":"6","keep":"0"})",
                 R"({"interval_hours":"6","keep":"2","folder":"f"})"});
        // A damaged newest file section, which the next start refuses, comes before the revision.
        for (const auto *section : {"timer", "rules", "milestones", "streamelements"}) {
            QSqlDatabase::removeDatabase("api009ahost");
            SettingsRig r;
            r.first(sample);
            REPLY(r.time(), ok_reply(unsaved));
            r.row(section, 1, "{}");
            const auto name = "damaged "s + section;
            r.same(name + ", read", r.settings(), unavailable);
            for (const auto *seen : {"1", "0"}) // first the stale one
                r.same(name + ", save at " + seen, r.set(schedule("6", "2", seen)), unavailable);
            r.that(name + ", only its own row", r.rows() == 1);
            wrong += r.wrong;
        }
        // Only damage counts: the sound timer of V06, which is not in force, refuses neither.
        {
            QSqlDatabase::removeDatabase("api009ahost");
            SettingsRig r;
            r.first(sample);
            r.row("timer", 1,
                  R"({"timer_ref":"main","initial_main_ms":9000,"maximum_main_ms":null,)"
                  R"("end_mode":"immediate","grace_duration_ms":1,"grace_reuse":"fresh",)"
                  R"("hard_end_utc_ms":null})");
            REPLY(r.time(), unavailable);
            r.same("a sound timer, read", r.settings(), in_force("24", "14", "0"));
            r.saves(schedule("6", "2", "0"), "6", "2", 1);
            wrong += r.wrong;
        }
        QSqlDatabase::removeDatabase("api009ahost");
        SettingsRig r;
        r.first(sample);
        QVERIFY(r.shutdown());
        r.row("backups", std::numeric_limits<qint64>::max(),
              R"({"interval_hours":"6","keep":"2"})");
        r.closeReader();
        const bool started = r.bootFile();
        r.that("a start with the largest revision: " + r.diagnostics.toStdString(), started);
        if (started) {
            r.same("the largest revision", r.settings(), in_force("6", "2", largest));
            r.same("a stale save", r.set(schedule("6", "2", "0")), conflict);
            r.same("no revision is left", r.set(schedule("6", "2", largest)), unavailable);
        }
        r.wrong += wrong;
        BRANCHES(r);
    }
    void E08() {
        SettingsRig r;
        r.open();
        REPLY(r.time(), ok_reply(unsaved));
        const auto text =
            TimeRig::post_json(SettingsRig::saving, schedule("6", "2", "0"), r.auth());
        const auto old = r.files();
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        r.that("a full queue", r.ending(text) == refused_at_once);
        QVERIFY(queue.drain());
        r.that("no row", r.rows() == 0);
        const auto before = QDateTime::currentMSecsSinceEpoch();
        r.lose_next_commit();
        r.that("a lost acknowledgement", r.ending(text) == closed_at_once);
        r.that("one row", r.rows() == 1);
        r.row_of("6", "2", 1, before);
        r.that("the folder of backups", r.files() == old);
        // The committed files again, below the shipped server.
        r.closeReader();
        SettingsRig again;
        again.config = readFile(API_009A_SAMPLE);
        TimeRig::writeOnce(again.file, again.config);
        again.token = r.token;
        for (const auto *end : {"", "-wal"})
            QVERIFY(!QFile::exists(r.db + end) || QFile::copy(r.db + end, again.db + end));
        QVERIFY(again.bootFile());
        REPLY(again.time(), ok_reply(unsaved));
        again.same("after the restart", again.settings(), in_force("6", "2", "1"));
        again.same("the old retry", again.set(schedule("6", "2", "0")), conflict);
        again.that("still one row", again.rows() == 1);
        QVERIFY(again.shutdown());
        r.wrong += again.wrong;
        BRANCHES(r);
    }
    void N01() { offers("api.backup-now.v1"); }
    void N02() {
        const auto a = std::string(31, '0') + 'a', b = std::string(31, '0') + 'b';
        SettingsRig r;
        r.open();
        const auto before = r.status();
        REPLY(before, unseen("present", "false")); // the old route works
        std::vector<std::string> expected;
        const auto asks = [&](const std::string &form, const std::string &id, Manual answer,
                              const std::string &reply, const std::string &text = {}) {
            r.answer = answer;
            expected.push_back((form == start ? "start " : "check ") + id);
            r.same(expected.back(), r.back_up(text.empty() ? wish(form, id) : text), reply);
        };
        using enum Manual;
        asks(check, a, unknown, state_is("unknown"));
        asks(start, a, running, state_is("running"));
        asks(check, a, running, state_is("running"));
        asks(start, a, running, state_is("running"),
             R"( {"operation_id" : ")" + std::string(31, '0') + R"(\u0061"})");
        asks(start, b, busy, conflict);
        asks(check, a, complete, state_is("complete"));
        asks(start, a, complete, state_is("complete"));
        asks(start, b, running, state_is("running"));
        QVERIFY(r.startTimer());
        asks(check, b, running, state_is("running"));
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        for (const auto &form : {start, check}) {
            asks(form, b, running, state_is("running"));
            asks(form, b, incomplete, state_is("incomplete"));
            asks(form, b, failed, state_is("failed"));
        }
        REPLY(r.status(), before);
        r.that("each request asks once", r.calls == expected && r.threads);
        BRANCHES(r);
    }
    void N03() {
        SettingsRig r;
        r.open();
        REPLY(r.status(), unseen("present", "false"));
        const std::string id(32, 'a'), upper(32, 'A');
        for (const std::string form : {start, check}) {
            // No member, both, one too many and a number.
            std::vector<std::string> wrong{
                "{}", wish(start, id + R"(","check_id":")" + id),
                wish(form, id + R"(","kind":"manual)"),
                edit(bytes_of(wish(form, "1")), "\"1\"", "1").toStdString()};
            for (const auto &value :
                 {std::string(), id.substr(1), id + 'a', upper, id + "\\n", id.substr(1) + "\\n"})
                wrong.push_back(wish(form, value));
            for (const auto &lines : {r.auth(), std::string()}) { // before the credentials
                for (const auto &text : wrong)
                    r.same(text, r.back_up(text, lines), invalid);
                const auto reply = r.back_up(wish(form, std::string(513, 'a')), lines);
                r.that(form + " with 513 characters -> " + reply,
                       reply.starts_with("HTTP/1.1 413 ") &&
                           reply.ends_with(R"({"code":"resource_limit","correlation_id":null})"));
            }
        }
        r.that("no call", r.calls.empty());
        BRANCHES(r);
    }
    void N04() {
        SettingsRig r;
        r.open();
        const std::string token(64, 'b'), id(32, 'a');
        r.other(token);
        REPLY(r.status(""), unauthorized);
        const auto refused = [&](const std::string &name, const std::string &lines,
                                 const std::string &reply) {
            for (const auto *form : {start, check})
                r.same(name + ", " + form, r.back_up(wish(form, id), lines), reply);
        };
        refused("no session", "", unauthorized);
        refused("a wrong Origin", r.auth() + origin_line, forbidden);
        refused("another account", bearer(token), forbidden);
        const auto expiry = r.value("SELECT max(expires_utc_ms) FROM subathon_account_sessions");
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1,expires_utc_ms=2");
        refused("expired", r.auth(), unauthorized);
        r.exec("UPDATE subathon_account_sessions SET expires_utc_ms=" + expiry.toString());
        r.answer = Manual::running;
        r.same("an old sign-in", r.back_up(wish(start, id)), state_is("running"));
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        refused("after logout", r.auth(), unauthorized);
        r.that("one call", r.calls == std::vector{"start " + id});
        BRANCHES(r);
    }
    void N05() {
        const std::string id(32, 'a');
        int wrong = 0;
        {
            // The shipped server lends its own schedule. The group may write to the folder of the
            // database, so the command refuses it.
            SettingsRig r;
            r.first(readFile(API_009A_SAMPLE));
            QVERIFY(QFile::setPermissions(r.dir.path(), QFile::permissions(r.dir.path()) |
                                                            QFile::ReadGroup | QFile::WriteGroup |
                                                            QFile::ExeGroup));
            r.same("before", r.back_up(wish(check, id)), state_is("unknown"));
            r.same("the start", r.back_up(wish(start, id)), state_is("running"));
            std::string last;
            (void)QTest::qWaitFor(
                [&] { return (last = r.back_up(wish(check, id))) != state_is("running"); }, 30000);
            r.same("the end", last, state_is("failed"));
            r.same("again", r.back_up(wish(start, id)), state_is("failed"));
            QVERIFY(r.shutdown());
            r.that("the log: " + r.log.toStdString(),
                   r.log.contains("The folder of the database is not safe.") &&
                       !r.log.contains(id.c_str()));
            wrong = r.wrong;
        }
        SettingsRig r;
        r.wrong = wrong;
        r.open();
        REPLY(r.status(), unseen("present", "false"));
        r.answer = {}; // no schedule, or it has stopped
        for (const auto *form : {start, check})
            r.same(form, r.back_up(wish(form, id)), unavailable);
        r.answer = Manual::busy;
        r.same("a start during a check", r.back_up(wish(start, id)), conflict);
        r.answer = Manual::unknown;
        r.same("the state during a check", r.back_up(wish(check, id)), state_is("unknown"));
        BRANCHES(r);
    }
    void N06() {
        SettingsRig r;
        r.open();
        REPLY(r.status(), unseen("present", "false"));
        r.answer = Manual::running;
        const auto text = TimeRig::post_json(SettingsRig::manual_backup,
                                             wish(start, std::string(32, 'a')), r.auth());
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        r.that("a full queue", r.ending(text) == refused_at_once);
        QVERIFY(queue.drain());
        r.lose_next_commit();
        r.that("a lost acknowledgement", r.ending(text) == closed_at_once);
        r.that("no start", r.calls.empty());
        BRANCHES(r);
    }
    // #1877, http-api-restore-v1. Main and Grace of the sample are 3600000 and 120000.
    void B01() {
        RestoredRig r;
        r.enrolled();
        const auto head = [&] {
            return r.value("SELECT hex(revision) FROM subathon_permission_head").toString();
        };
        const auto provisioned = [&] {
            return r.count("subathon_identity_security_audit WHERE "
                           "category='owner_permissions_provisioned'");
        };
        QCOMPARE(head(), "0000000000000001");
        QCOMPARE(provisioned(), 0);
        r.restore();
        QCOMPARE(r.waits(), waiting_line);
        const auto offered = ok_reply(R"({"selected_version":"api.v1","capabilities":)"
                                      R"(["api.login.v1","api.restore-review.v1"]})");
        REPLY(r.wire(offer()).bytes, offered);
        REPLY(r.wire(offer(R"("api.restore-review.v1")")).bytes, offered);
        REPLY(r.wire(offer(R"("api.timer-lifecycle.v1")")).bytes,
              failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                      "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
        REPLY(r.wire(offer(R"("api.timer-adjustment.v1")")).bytes,
              failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                      "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
        REPLY(r.wire(offer(R"("api.credited-support.v1")")).bytes,
              failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                      "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
        REPLY(r.wire(offer(R"("api.timer-debt.v1")")).bytes,
              failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                      "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
        REPLY(r.wire(offer(R"("api.support-refund.v1")")).bytes,
              failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                      "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
        REPLY(r.wire(offer(R"("api.rates.v1")")).bytes,
              failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                      "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
        REPLY(r.wire(offer(R"("api.live-rules.v1")")).bytes,
              failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                      "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
        REPLY(r.wire(offer(R"("api.review-previews.v1")")).bytes,
              failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                      "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
        for (const auto name : {R"("api.setup-trial-kinds.v1")", R"("api.own-sessions.v1")"})
            REPLY(r.wire(offer(name)).bytes,
                  failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                          "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
        const correction::Ask one{"1", std::string(66, '0')};
        const auto excluded = [&](std::string_view lines) {
            for (const auto path :
                 {"/api/v1/setup/status"sv, timePath, "/api/v1/timer"sv, "/api/v1/backups/status"sv,
                  "/api/v1/overlay-links"sv, "/api/v1/overlay/timer"sv, "/overlay/timer"sv,
                  "/overlay/progress"sv, "/api-host/ws"sv, "/api/v1/events"sv, "/"sv})
                REPLY(r.wire(request("GET", path, lines)).bytes, unmatched);
            for (const auto path :
                 {"/api/v1/owner-setup"sv, savePath, "/api/v1/timer/start"sv,
                  "/api/v1/backups/now"sv, "/api/v1/overlay-links/issue"sv,
                  "/api/v1/support/credited"sv, "/api/v1/support/refund"sv,
                  "/api/v1/support/refund/preview"sv, "/api/v1/support/refund/history"sv,
                  rates::status_path, rates::choose_path, rates::refresh_path})
                REPLY(r.wire(TimeRig::post_json(path, "{}", lines)).bytes, unmatched);
            REPLY(r.wire(correction::Client::asking(lines)).bytes, unmatched);
            REPLY(r.wire(debt_read(lines)).bytes, unmatched);
            REPLY(r.wire(correction::Client::sending(one.body(), lines)).bytes, unmatched);
        };
        excluded("");
        QVERIFY(r.signIn());
        const auto reply = r.review();
        const auto revision = r.seen(reply, "null");
        REPLY(r.review(), reply);
        QCOMPARE(head(), "0000000000000004");
        QCOMPARE(provisioned(), 1);
        excluded(r.auth());
        const std::string token(64, 'b');
        r.other(token);
        const auto both = [&](const std::string &lines, const std::string &expected) {
            REPLY(r.review(lines), expected);
            REPLY(r.proceed(RestoredRig::expecting(revision), lines), expected);
        };
        both("", unauthorized);
        both(bearer(token), forbidden);
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        both(r.auth(), unauthorized);
        QVERIFY(r.decided(""));
        QVERIFY(r.shutdown());
        QCOMPARE(r.server.process.exitCode(), 0);
        QCOMPARE(r.said(waiting_line), 1);
        QCOMPARE(r.said("server.ready"), 0);
        r.closeReader();
        QCOMPARE(r.waits(), waiting_line);
        QVERIFY(r.shutdown());
    }
    void B02() {
        const auto file = edit(readFile(API_009A_SAMPLE), "3600000", "90000");
        RestoredRig r;
        {
            RestoredRig before;
            before.enrolled(file);
            before.now = {0, 1000};
            QVERIFY(before.scripted() && before.signIn());
            QVERIFY(before.startTimer() && before.manual(true, "02"));
            bool drained = false;
            before.serving->stop([&] { drained = true; });
            QVERIFY(QTest::qWaitFor([&] { return drained; }, 30000));
            r.adopt(before);
        }
        r.use(file);
        r.restore();
        QCOMPARE(r.waits(), waiting_line);
        QVERIFY(r.signIn());
        const auto revision =
            r.seen(r.review(), R"({"lifecycle":"active","phase":"main","main_ms":"90000",)"
                               R"("grace_ms":"120000","awaiting_confirmation":false,)"
                               R"("pause_reasons":["manual"],"saved_utc_ms":"1000",)"
                               R"("hard_end_utc_ms":null,"hard_end_reached":false})");
        REPLY(r.proceed(R"({"expected_revision":")" + revision + R"(","operation_id":"01"})", ""),
              invalid);
        REPLY(r.proceed(RestoredRig::expecting(std::string(64, 'A')), ""), invalid);
        REPLY(r.proceed(RestoredRig::expecting(std::string(513, 'a')), ""),
              failure("HTTP/1.1 413 Payload Too Large", "resource_limit"));
        auto changed = revision;
        changed.back() = changed.back() == '0' ? '1' : '0';
        REPLY(r.proceed(changed), conflict);
        QVERIFY(r.decided(""));
        const auto process = r.server.process.processId();
        const auto listening = [&] {
            (void)r.said(waiting_line);
            QByteArrayList lines;
            for (const auto &line : r.diagnostics.split('\n'))
                if (line.startsWith("listening "))
                    lines << line;
            return lines;
        };
        const auto address = listening();
        QCOMPARE(address.size(), 1);
        REPLY(r.proceed(revision), continued);
        QVERIFY(QTest::qWaitFor([&] { return r.said("server.ready") > 0; }, 60000));
        QCOMPARE(r.server.process.processId(), process);
        QCOMPARE(listening(), address + address);
        REPLY(r.wire(offer()).bytes, ordinary_offer);
        REPLY(r.review(), unmatched);
        REPLY(r.proceed(revision), unmatched);
        const auto timer = json(r.wire(TimeRig::get(r.auth())).bytes);
        QCOMPARE(timer["lifecycle"], "active");
        QCOMPARE(timer["main_ms"], "90000");
        QCOMPARE(timer["grace_ms"], "120000");
        QCOMPARE(timer["pause_reasons"].toArray(), QJsonArray{"manual"});
        QVERIFY(r.decided(revision));
        QVERIFY(r.shutdown());
        QCOMPARE(r.said("server.ready"), 1);
        QCOMPARE(r.said(waiting_line), 1);
    }
    // The next start of the shipped server on the path of `r` is ordinary, after one decision.
    void serves(RestoredRig &r, const std::string &revision) {
        r.closeReader();
        QSqlDatabase::removeDatabase("api009ahost");
        RestoredRig next;
        next.use(r.config);
        next.db = r.db;
        QVERIFY(next.bootFile());
        QCOMPARE(next.said("server.ready"), 1);
        QCOMPARE(next.said(waiting_line), 0);
        REPLY(next.wire(offer()).bytes, ordinary_offer);
        QVERIFY(next.decided(revision));
        QVERIFY(next.shutdown());
    }
    // A program in the background of a shell can start with SIGINT ignored, as this process here.
    // Until main.cpp replaces the program, a stop is noted or ends it, and never ignored again.
    void B03() {
        const Ignored ignored;
        RestoredRig r;
        r.enrolled();
        r.restore();
        QCOMPARE(r.restricted(true), waiting_line);
        QVERIFY(Ignored::handler() != SIG_IGN && Ignored::handler() != SIG_DFL);
        QVERIFY(r.signIn());
        const auto revision = r.seen(r.review(), "null");
        // Inside, a correction is refused before the call returns, so no work was started.
        namespace clocks = subathon::server::session_clock;
        clocks::Monitor clock(clocks::linux_observations());
        pg::TimerPorts ports(
            *r.program, {"I", std::get<AccountSessionDigest>(prepare_account_session(r.token))},
            clock);
        std::optional<pg::AdjustResult> refusal;
        ports.adjust({1, {}}, "one", std::string(33, '0'), {},
                     [&](pg::AdjustResult result) { refusal = std::move(result); });
        QVERIFY(refusal && std::holds_alternative<pg::AdjustFailure>(*refusal) &&
                std::get<pg::AdjustFailure>(*refusal) == pg::AdjustFailure::unavailable);
        using subathon::server::testing::SqliteWriterWorkAccess;
        using subathon::server::testing::WorkControlFault;
        QCOMPARE(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                     *r.lent, WorkControlFault::lose_next_commit_ack),
                 StorageError::none);
        QCOMPARE(
            r.ending(TimeRig::post_json(continuePath, RestoredRig::expecting(revision), r.auth())),
            closed_at_once);
        QCOMPARE(r.drained(), 1);
        serves(r, revision);
        // This Serving ends as in main.cpp before the replacement. The rig needs one at its end.
        r.serving = std::make_unique<pg::Serving>(r.deployment(true));
        QVERIFY(Ignored::handler() != SIG_IGN);
    }
    void B04() {
        RestoredRig r;
        r.enrolled();
        r.restore();
        QCOMPARE(r.restricted(true), waiting_line);
        QVERIFY(r.signIn());
        const auto revision = r.seen(r.review(), "null");
        REPLY(r.proceed(revision), continued);
        QCOMPARE(::kill(::getpid(), SIGINT), 0); // before drained() ends the teardown
        QCOMPARE(r.drained(), 0);
        serves(r, revision);
    }
    // #1588, http-api-timer-commands-v1 §5. The rows start the timer at (0, 1000).
    void D01() {
        TimeRig r;
        r.open();
        Client c{r};
        Facts facts;
        const Facts ready{0};
        REPLY(c.read(), c.shown(l01, ready));
        REPLY(c.repeat({"1", c.revision(ready)}),
              result("prerequisite_not_ready", {"1", "0", "0", "0", "0", "1"},
                     "first_start_absolute_main"));
        QVERIFY(r.startTimer());
        const auto first = c.revision(facts);
        QVERIFY(first != c.revision(ready));
        REPLY(c.read(), c.shown(l02, facts));
        r.now = {5000, 6000};
        QVERIFY(r.wake);
        std::exchange(r.wake, {})();
        QVERIFY(QTest::qWaitFor([&] { return bool(r.wake); }, 10000));
        r.now = {5010, 6010}; // the read does not look at the clock
        REPLY(c.read(), c.shown(timer("3595000", "6000"), facts));
        REPLY(c.accept({"5", first}, facts), result("accepted", {"5", "5", "0", "0", "0", "0"}));
        QCOMPARE(facts.root, 2);
        REPLY(c.read(), c.shown(timer("3594995", "6010"), facts));
    }
    void D02() {
        TimeRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready() && r.libraryOwner() && r.signIn() && r.startTimer());
        Client c{r};
        Facts facts;
        const auto first = c.revision(facts);
        const Ask four{"4", first};
        const Six six{"4", "4", "0", "0", "0", "0"};
        REPLY(c.accept(four, facts, "X-Subathon-Correlation-Id: 0a1b\r\n"),
              result("accepted", six, "none", "0a1b"));
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        QVERIFY(r.signIn());
        REPLY(c.quiet(Client::sending(R"({"payload":{"requested_ms":"4","kind":"signed_delta"},)"
                                      R"("expected_revision":")" +
                                          first + R"(","operation_id":"0a01"})",
                                      r.auth() + "X-Subathon-Correlation-Id: 0a1c\r\n")),
              result("accepted", six, "none", "0a1c"));
        auto amount = four, seen = four, reason = four;
        amount.ms = "5";
        seen.revision = c.revision(facts);
        reason.reason = "";
        for (const auto &changed : {amount, seen, reason})
            REPLY(c.repeat(changed), conflict);
        // The greatest operation and reason.
        std::string longest;
        while (longest.size() < 512)
            longest += "0a";
        Ask three{"-3", first, longest, "stop_at_zero", longest};
        REPLY(c.repeat(three), conflict);
        three.revision = c.revision(facts);
        REPLY(c.accept(three, facts), result("accepted", {"-3", "-3", "0", "0", "0", "0"}));
        three.policy = "carry_time_debt";
        REPLY(c.repeat(three), conflict);
        REPLY(c.read(), c.shown(timer("3600001", "1000"), facts));
        QCOMPARE(r.count("subathon_timer_adjustments"), 2);
    }
    void D03() {
        TimeRig r;
        r.open();
        Values values;
        values.initial = "81998";
        values.maximum = "82000";
        REPLY(r.save(body("0", values)), stored("1"));
        QVERIFY(r.startTimer());
        Client c{r};
        Facts facts;
        std::set<std::string> issued{c.revision(facts)};
        const Ask one{"8", c.revision(facts)};
        c.grant({{{8, 8}}, {{2, 2}}});
        REPLY(c.repeat(one), forbidden);
        c.grant({{{2, 8}}});
        REPLY(c.accept(one, facts), result("accepted", {"8", "2", "0", "0", "6", "0"}));
        issued.insert(c.revision(facts));
        c.grant({{{8, 8}}});
        REPLY(c.repeat(one), forbidden);
        c.grant({std::nullopt});
        REPLY(c.accept({"8", c.revision(facts), "0a02"}, facts),
              result("accepted", {"8", "0", "0", "0", "8", "0"}));
        issued.insert(c.revision(facts));
        REPLY(c.accept({"0", c.revision(facts), "0a03"}, facts),
              result("accepted", {"0", "0", "0", "0", "0", "0"}));
        issued.insert(c.revision(facts));
        QCOMPARE(issued.size(), std::size_t(4));
        REPLY(c.read(), c.shown(timer("82000", "1000", "7000"), facts));
    }
    void D04() {
        TimeRig r;
        r.custom(edit(readFile(API_009A_SAMPLE), "3600000", "1"));
        QVERIFY(r.startTimer());
        Client c{r};
        Facts facts;
        const Six none{"-2", "0", "0", "0", "0", "-2"};
        Ask ask{"-2", c.revision(facts)};
        REPLY(c.repeat(ask), result("policy_not_ready", none));
        ask.policy = "require_review";
        REPLY(c.repeat(ask), result("timer_review_required", none));
        const char *const least = "-9223372036854775808";
        REPLY(c.accept({least, c.revision(facts), "0a02", "carry_time_debt"}, facts, {}, 1),
              result("accepted", {least, "-1", "0", largest, "0", "0"}));
        REPLY(c.read(), c.shown(timer("0", "1000", "120000", "grace"), facts));
        REPLY(c.repeat({"-1", c.revision(facts), "0a03", "carry_time_debt"}),
              result("numeric_overflow_review", {"-1", "0", "0", "0", "0", "-1"}));
    }
    void D05() {
        TimeRig r;
        r.open();
        QVERIFY(r.startTimer());
        Client c{r};
        for (const auto &body : wrong_shapes({"1", c.revision({})}))
            REPLY(body + c.quiet(Client::sending(body, r.auth())), body + invalid);
        REPLY(c.quiet(Client::sending(Ask{"1", std::string(514, '0')}.body(), "")),
              failure("HTTP/1.1 413 Payload Too Large", "resource_limit"));
        QCOMPARE(r.count("subathon_timer_adjustments"), 0);
    }
    void D06() {
        TimeRig r;
        r.open();
        QVERIFY(r.startTimer());
        Client c{r};
        Facts facts;
        const Ask one{"1", c.revision(facts)};
        REPLY(c.accept(one, facts), result("accepted", {"1", "1", "0", "0", "0", "0"}));
        const Ask fresh{"7", c.revision(facts), "0a02"}, malformed{"+7", fresh.revision, "0a03"};
        const std::string token(64, 'b');
        r.other(token);
        REPLY(c.quiet(Client::asking(bearer(token))), forbidden);
        REPLY(c.quiet(Client::sending(fresh.body(), bearer(token))), forbidden);
        c.grant({});
        REPLY(c.read(), c.shown(timer("3600001", "1000"), facts));
        for (const auto &ask : {one, fresh, malformed})
            REPLY(c.repeat(ask), forbidden);
        c.grant({{{8, 8}}});
        REPLY(c.repeat(malformed), invalid);
        const auto extra =
            edit(bytes_of(fresh.body()), R"("payload")", R"("actor":"61","payload")");
        REPLY(c.quiet(Client::sending(extra.toStdString(), r.auth())), forbidden);
        const auto refused = [&](const std::string &lines) {
            REPLY(r.wire(Client::asking(lines)).bytes, unauthorized);
            REPLY(r.wire(Client::sending(malformed.body(), lines)).bytes, unauthorized);
        };
        const auto before = c.tables();
        refused("");
        QCOMPARE(r.program->enqueue(
                     [](SqliteWorkContext context) -> QVariant {
                         auto s = context.begin();
                         (void)s.execute({"UPDATE subathon_account_sessions SET state=1", {}});
                         s.commit();
                         return 1;
                     },
                     [](SqliteWorkResult) {}),
                 StorageError::none);
        refused(r.auth());
        QVERIFY(c.tables() == before);
    }
    void D07() {
        TimeRig r;
        r.open();
        QVERIFY(r.startTimer());
        Client c{r};
        Facts facts;
        const Ask one{"1", c.revision(facts)};
        const auto cookie = account_cookie(r.token);
        for (const auto &[lines, expected] :
             {std::pair{r.auth() + origin_line, forbidden},
              {cookie + origin_line, forbidden},
              {cookie + std::string(marker) + origin_line, unavailable}}) {
            REPLY(c.quiet(Client::asking(lines)), expected);
            REPLY(c.quiet(Client::sending(one.body(), lines)), expected);
        }
        const auto before = c.tables();
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        QCOMPARE(r.ending(Client::asking(r.auth())), refused_at_once);
        QCOMPARE(r.ending(Client::sending(one.body(), r.auth())), refused_at_once);
        QVERIFY(queue.drain());
        QVERIFY(c.tables() == before);
        // One free place is not enough for a correction and its answer, so none is stored.
        const auto all = queue.fill();
        QCOMPARE(all, r.deployment(true).host.writer_limits.pending_batches + 8);
        QVERIFY(queue.drain());
        QCOMPARE(queue.fill(all - 1), all - 1);
        QCOMPARE(r.ending(Client::sending(one.body(), r.auth())), refused_at_once);
        QVERIFY(queue.drain());
        QCOMPARE(r.through_writer("SELECT 1"), std::optional<qint64>(1)); // behind all of it
        QVERIFY(c.tables() == before);
        // Two are.
        QCOMPARE(queue.fill(all - 2), all - 2);
        REPLY(c.accept(one, facts), result("accepted", {"1", "1", "0", "0", "0", "0"}));
        QVERIFY(queue.drain());
        QCOMPARE(r.count("subathon_timer_adjustments"), 1);
    }
    void D08() {
        RestoredRig next;
        Ask seven{"7", {}};
        {
            TimeRig r;
            r.launch_scripted(r.deployment(true));
            QVERIFY(r.ready() && r.libraryOwner() && r.signIn() && r.startTimer() &&
                    r.manual(true, "02"));
            Client c{r};
            const Facts paused{1, 0, 1};
            REPLY(c.read(), c.shown(c.ordinary(), paused));
            seven.revision = c.revision(paused);
            r.lose_next_commit();
            REPLY(r.wire(Client::sending(seven.body(), r.auth())).bytes, outcome_unknown);
            QVERIFY(r.stop());
            next.adopt(r);
        }
        next.use(readFile(API_009A_SAMPLE));
        // One process has one native listener, so the restart is the shipped server.
        QVERIFY(next.bootFile() && next.signIn());
        Client c{next};
        const Facts corrected{1, 0, 1, 3}; // after the Start and the pause
        REPLY(c.read(), c.shown(c.ordinary(), corrected));
        REPLY(c.repeat(seven), result("accepted", {"7", "7", "0", "0", "0", "0"}));
        QCOMPARE(next.mainTime(true), 3600007);
        QCOMPARE(next.count("subathon_timer_adjustments"), 1);
    }
    void D09() { offers("api.timer-adjustment.v1"); }
    // #2069, http-api-timer-lifecycle-v1 §2.1. Main 100 loses 150 with Carry, so 50 are owed.
    void owes(TimeRig &r, Facts &facts) {
        r.custom(edit(readFile(API_009A_SAMPLE), "3600000", "100"));
        QVERIFY(r.startTimer());
        Client c{r};
        REPLY(c.accept({"-150", c.revision(facts), "0a01", "carry_time_debt"}, facts, {}, 1),
              result("accepted", {"-150", "-100", "0", "50", "0", "0"}));
    }
    void TD01() {
        TimeRig r;
        r.open();
        Client c{r};
        const Facts ready{0}, facts{};
        REPLY(c.read(), c.shown(l01, ready));
        REPLY(c.quiet(debt_read(r.auth())), owed(c, l01, ready, "0"));
        QVERIFY(r.startTimer());
        r.now = {5000, 6000};
        QVERIFY(r.wake);
        std::exchange(r.wake, {})();
        QVERIFY(QTest::qWaitFor([&] { return bool(r.wake); }, 10000));
        r.now = {5010, 6010}; // the read does not look at the clock
        const auto state = timer("3595000", "6000");
        REPLY(c.read(), c.shown(state, facts));
        REPLY(c.quiet(debt_read(r.auth())), owed(c, state, facts, "0"));
    }
    void TD02() {
        TimeRig r;
        Facts facts;
        owes(r, facts);
        Client c{r};
        c.grant({});
        const auto state = timer("0", "1000", "120000", "grace");
        REPLY(c.read(), c.shown(state, facts));
        QCOMPARE(facts.root, 2);
        REPLY(c.repeat({"1", c.revision(facts), "0a02"}), forbidden);
        REPLY(c.quiet(debt_read(r.auth())), owed(c, state, facts, "50"));
    }
    void TD03() {
        TimeRig r;
        Facts facts;
        owes(r, facts);
        Client c{r};
        const auto state = timer("0", "1000", "120000", "grace");
        REPLY(c.accept({"17", c.revision(facts), "0a02"}, facts, {}, 1),
              result("accepted", {"17", "0", "17", "0", "0", "0"}));
        QCOMPARE(facts.root, 3);
        REPLY(c.quiet(debt_read(r.auth())), owed(c, state, facts, "33"));
        REPLY(c.accept({"33", c.revision(facts), "0a03"}, facts, {}, 1),
              result("accepted", {"33", "0", "33", "0", "0", "0"}));
        QCOMPARE(facts.root, 4);
        REPLY(c.quiet(debt_read(r.auth())), owed(c, state, facts, "0"));
    }
    void TD04() {
        RestoredRig next;
        Facts facts{1, 0, 1};
        {
            TimeRig r;
            r.launch_scripted(r.deployment(true));
            QVERIFY(r.ready() && r.libraryOwner() && r.signIn() && r.startTimer() &&
                    r.manual(true, "02"));
            Client c{r};
            REPLY(
                c.accept({"-3600050", c.revision(facts), "0a01", "carry_time_debt"}, facts, {}, 1),
                result("accepted", {"-3600050", "-3600000", "0", "50", "0", "0"}));
            QCOMPARE(facts.root, 3); // after the Start and the pause
            QVERIFY(r.stop());
            next.adopt(r);
        }
        next.use(readFile(API_009A_SAMPLE));
        QVERIFY(next.bootFile() && next.signIn());
        Client c{next};
        const auto records = next.image("subathon_timer_adjustments");
        QCOMPARE(records.size(), 1);
        // The shipped server goes on writing its clock, so only its time comes from the reply.
        const auto reply = next.wire(debt_read(next.auth())).bytes;
        const auto utc = json(reply)["timer"].toObject()["observed_utc_ms"].toString();
        const auto state =
            edit(bytes_of(timer("0", utc.toStdString(), "120000", "grace")), "[]", R"(["manual"])");
        REPLY(reply, owed(c, state.toStdString(), facts, "50"));
        QCOMPARE(QString::number(utc.toLongLong()), utc);
        QCOMPARE(next.image("subathon_timer_adjustments"), records);
    }
    void TD05() {
        TimeRig r;
        auto file = edit(readFile(API_009A_SAMPLE), "3600000", "1");
        file = edit(file, R"("end_mode": "grace")", R"("end_mode": "immediate")");
        r.custom(edit(file, R"("grace_duration_ms": 120000)", R"("grace_duration_ms": 0)"));
        QVERIFY(r.startTimer());
        Client c{r};
        const auto *const least = "-9223372036854775808";
        const Ask ask{least, c.revision({}), "0a01", "carry_time_debt"};
        REPLY(r.wire(Client::sending(ask.body(), r.auth())).bytes,
              result("accepted", {least, "-1", "0", largest, "0", "0"}));
        const Facts facts{2, 0, 0, 2};
        const auto state =
            edit(bytes_of(timer("0", "1000", "0")), "active", "finished").toStdString();
        REPLY(c.read(), c.shown(state, facts));
        REPLY(c.quiet(debt_read(r.auth())), owed(c, state, facts, largest));
    }
    void TD06() {
        TimeRig r;
        pending_store(r.db);
        r.open();
        const std::string token(64, 'b');
        r.other(token);
        Client c{r};
        REPLY(c.quiet(debt_read("")), unauthorized);
        REPLY(c.quiet(debt_read(bearer(token))), forbidden);
        REPLY(c.quiet(debt_read(r.auth())), unavailable);
    }
    // #1927, http-api-rates-v1. The rate service, its store and the loopback are real.
    void R01() { rates::r01(TimeRig()); }
    void R02() { rates::r02(TimeRig()); }
    void R03() { rates::r03(TimeRig()); }
    void R04() { rates::r04(TimeRig()); }
    void R05() { rates::r05(TimeRig()); }
    void R06() { rates::r06(TimeRig()); }
    void R07() { rates::r07(TimeRig()); }
    void R08() { rates::r08(TimeRig()); }
    void R09() { rates::r09(TimeRig()); }
    void R10() { rates::r10(TimeRig()); }
};
QTEST_GUILESS_MAIN(SetupTimeTests)
#include "setup_time_tests.moc"
