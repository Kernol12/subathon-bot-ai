// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001A (#1154): Qt Quick Test runner for the Subathon.Desktop shell module. The tests
// live in desktop_client_qml/tst_*.qml; the examples table is in tst_shell.qml. That folder is run
// by the CTest entry quick; quick-pages, quick-rules, quick-main, quick-timer, quick-connections,
// quick-elements and quick-password run desktop_client_qml_pages/, _rules/, _main/, _timer/,
// _connections/, _elements/ and _password/ instead, see main().
#include "desktop_client_fake_server.hpp"
#include "desktop_elements_fixture.hpp"
#include "desktop_guided_setup_fixture.hpp"
#include "desktop_milestone_view_fixture.hpp"
#include "desktop_overlay_links_fixture.hpp"
#include "desktop_provider_fixture.hpp"
#include "desktop_restore_fixture.hpp"
#include "desktop_review_fixture.hpp"
#include "desktop_rules_setup_fixture.hpp"
#include "desktop_sign_out_fixture.hpp"
#include "desktop_time_setup_fixture.hpp"
#include "desktop_timer_view_fixture.hpp"
#include "desktop_twitch_setup_fixture.hpp"
#include <QAccessible>
#include <QClipboard>
#include <QCryptographicHash>
#include <QGuiApplication>

#include "subathon/desktop/appearance_model.hpp"
#include "subathon/desktop/connection_model.hpp"
#include "subathon/desktop/desktop_application.hpp"
#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/owner_setup_model.hpp"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGlyphRun>
#include <QHash>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRawFont>
#include <QRegularExpression>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTextLayout>
#include <QtQml/qqmlextensionplugin.h>
#include <QtQuickTest>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

Q_IMPORT_QML_PLUGIN(Subathon_DesktopPlugin)

using namespace subathon::desktop;

// A fresh pair of models per login row, independent of the DESKTOP-001A window fixture.
class LoginFixture : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *connection READ connection NOTIFY prepared)
    Q_PROPERTY(QObject *login READ login NOTIFY prepared)
    Q_PROPERTY(QObject *desktop READ desktop NOTIFY prepared)
    Q_PROPERTY(QObject *ownerSetup READ ownerSetup NOTIFY prepared)

  public:
    QObject *connection() const { return connection_.get(); }
    QObject *login() const { return login_.get(); }
    QObject *desktop() const { return desktop_.get(); }
    QObject *ownerSetup() const { return setup_.get(); }

    Q_INVOKABLE int calls() const { return static_cast<int>(server_.calls.size()); }
    Q_INVOKABLE int setupCalls() const {
        return static_cast<int>(
            std::count_if(server_.calls.begin(), server_.calls.end(),
                          [](const auto &call) { return call.path == u"/api/v1/owner-setup"; }));
    }

    Q_INVOKABLE void prepare(const QString &scenario) {
        using namespace std::chrono_literals;
        setup_.reset();
        login_.reset();
        connection_.reset();
        desktop_.reset();
        clock_.cancel();
        server_.calls.clear();
        server_.replies = {test::negotiatedLogin()};
        server_.loginReplies = {test::loginSuccess()};
        server_.setupReplies = {test::setupSuccess()};
        // #1187: "setup" advertises login and owner setup; "setup-absent" login only.
        if (scenario.startsWith(u"setup") && scenario != u"setup-absent")
            server_.replies = {test::negotiatedWith({"api.login.v1", "api.owner-setup.v1"})};
        if (scenario == u"setup-unavailable")
            server_.setupReplies = {test::setupRefused()};
        if (scenario == u"409" || scenario == u"422") {
            const auto *file = scenario == u"409" ? "failure-incompatible-version.json"
                                                  : "failure-unsupported-capability.json";
            server_.replies = {test::reply(scenario.toInt(), test::example(file),
                                           "application/json",
                                           {"X-Subathon-Upgrade: compatible-client-or-server"})};
        } else if (scenario == u"offline" || scenario == u"reconnecting") {
            server_.replies.clear();
        } else if (scenario == u"absent") {
            server_.replies = {test::negotiatedEmpty()};
        } else if (scenario == u"refused") {
            server_.loginReplies = {test::loginRefused()};
        } else if (scenario == u"failed") {
            server_.loginReplies = {test::reply(400, test::example("failure-invalid-json.json"))};
        } else if (scenario == u"unavailable") {
            server_.loginReplies = {test::reply(503, test::example("failure-unavailable.json"))};
        }
        desktop_ = std::make_unique<DesktopApplication>(server_, clock_);
        connection_ =
            std::make_unique<ConnectionModel>(server_, QStringList{}, RetryPolicy{2s, 2}, clock_);
        login_ = std::make_unique<LoginModel>(*connection_, server_, session_,
                                              [this] { return session_.now(); });
        setup_ = std::make_unique<OwnerSetupModel>(*connection_, server_);
        if (scenario != u"connecting")
            connection_->start();
        if (scenario == u"offline" || scenario == u"reconnecting")
            clock_.advance(2s);
        if (scenario == u"offline")
            clock_.advance(2s);
        emit prepared();
    }

  signals:
    void prepared();

  private:
    test::FakeServer server_;
    test::FakeClock clock_, session_;
    std::unique_ptr<DesktopApplication> desktop_;
    std::unique_ptr<ConnectionModel> connection_;
    std::unique_ptr<LoginModel> login_;
    std::unique_ptr<OwnerSetupModel> setup_;
};

// A fresh shell scenario with the same deterministic clock and protected port as T01-T18.
class TimerScenario final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *connection READ connection CONSTANT)
    Q_PROPERTY(QObject *login READ login CONSTANT)
    Q_PROPERTY(QObject *timerView READ timerView CONSTANT)

  public:
    QObject *connection() { return &rig.connection; }
    QObject *login() { return &rig.login; }
    QObject *timerView() { return &rig.timer; }

    Q_INVOKABLE int calls() const { return static_cast<int>(rig.wire.calls.size()); }
    Q_INVOKABLE bool ready() { return rig.wire.read(test::ready()); }
    Q_INVOKABLE bool started() {
        return !rig.wire.command().isEmpty() && rig.wire.answer(test::disposition("started")) &&
               rig.wire.read(test::active());
    }
    Q_INVOKABLE bool paused() {
        return !rig.wire.command(true).isEmpty() && rig.wire.answer(test::disposition("applied")) &&
               rig.wire.read(test::paused());
    }
    Q_INVOKABLE bool uncertainResume() {
        resumeId = rig.wire.command(false);
        return !resumeId.isEmpty() && rig.wire.answer(test::unknownOutcome());
    }
    Q_INVOKABLE bool stillPaused() { return rig.wire.read(test::paused()); }
    Q_INVOKABLE bool retried() const {
        return !resumeId.isEmpty() && rig.wire.command(false) == resumeId;
    }

  private:
    test::TimerRig rig;
    QString resumeId;
};

// Load the real shell through DesktopApplication. Only its network ports are scripted.
class MilestoneScenario : public QObject {
    Q_OBJECT

  protected:
    struct Server : test::FakeServer,
                    test::ProgressPeer,
                    test::ProviderPeer,
                    test::SetupPeer,
                    test::OverlayPeer,
                    test::SignOutPeer,
                    test::ElementsPeer,
                    test::TwitchPeer,
                    test::TimePeer,
                    test::RulesPeer,
                    test::TargetsPeer,
                    test::ReviewPeer,
                    RestoreTransport,
                    TimerTransport {
        // Every timer read gets this at once unless reads are held. Writes wait for the test.
        TransportResult timerReply = test::paused();
        bool timerHeld = false;
        TimerTransport::Completion timerRead, timerWrite, timerLate;
        bool commandLate = false; // timerLate is a command, not a read
        int timerReads = 0;
        int timerAnswers = 0;
        QList<std::pair<Kind, QByteArray>> writes;
        // #1600: an adjustment read gets the same answer beside this revision.
        QByteArray timerRevision = QByteArray(66, '0');
        QByteArray timerDebt = "0"; // #2069: only the newest read has it
        TransportResult adjusted(TransportResult answer, bool debt) const {
            if (auto *reply = std::get_if<HttpReply>(&answer); reply && reply->status == 200)
                reply->body = "{\"timer\":" + reply->body + ",\"revision\":\"" + timerRevision +
                              (debt ? "\",\"time_debt_ms\":\"" + timerDebt : QByteArray()) + "\"}";
            return answer;
        }
        void request(Kind kind, const QByteArray &, const QByteArray &body,
                     TimerTransport::Completion completion) override {
            const bool read =
                kind != Kind::Start && kind != Kind::ManualPause && kind != Kind::Correction;
            timerReads += read;
            if (read)
                completion = [this, kind, plain = std::move(completion)](TransportResult answer) {
                    ++timerAnswers;
                    plain(kind == Kind::Read
                              ? std::move(answer)
                              : adjusted(std::move(answer), kind != Kind::AdjustmentRead));
                };
            if (!read) {
                writes.append({kind, body});
                timerWrite = std::move(completion);
            } else if (timerHeld) {
                timerRead = std::move(completion);
            } else {
                completion(timerReply);
            }
        }
        void cancel() override {
            commandLate = bool(timerWrite);
            timerLate = commandLate ? timerWrite : timerRead;
            timerRead = timerWrite = {};
        }
        // #1878: a part of its own, because other peers use the same names.
        test::RestorePeer restore;
        void readRestore(const QByteArray &authorization,
                         RestoreTransport::Completion completion) override {
            restore.readRestore(authorization, std::move(completion));
        }
        void continueRestore(const QByteArray &authorization, const QByteArray &body,
                             RestoreTransport::Completion completion) override {
            restore.continueRestore(authorization, body, std::move(completion));
        }
        void cancelRestore() override { restore.cancelRestore(); }
    };
    struct Shell {
        Server server;
        test::FakeClock reconnect;
        QTimeZone zone = QTimeZone::systemTimeZone();
        QByteArray maximum = "\"timer_maximum_ms\": null,"; // in setupReply 0 and 1
        DesktopApplication desktop{server, reconnect, nullptr, [this] { return zone; }};
        QQmlApplicationEngine engine;
    };
    std::unique_ptr<QTemporaryDir> profile;
    std::unique_ptr<Shell> shell;

  public:
    Q_INVOKABLE QObject *open() { return load({}); }
    Q_INVOKABLE QObject *openWithPreferences(bool fresh) {
        if (fresh)
            profile = std::make_unique<QTemporaryDir>();
        if (!profile || !profile->isValid())
            return nullptr;
        return load(profile->filePath("preferences.ini"));
    }
    // The text of that file as it is on the disk, read without QSettings.
    Q_INVOKABLE QString preferencesFile(const QString &name = "preferences.ini") const {
        QFile file(profile->filePath(name));
        if (!file.exists())
            return "no file";
        const bool open = file.open(QIODevice::ReadOnly | QIODevice::Text);
        const auto text = QString::fromUtf8(file.readAll());
        return open && file.error() == QFile::NoError ? text : "not read: " + file.errorString();
    }
    // What this computer says, asked without the language model.
    Q_INVOKABLE bool germanSystem() const {
        return QLocale::system().language() == QLocale::German;
    }
    Q_INVOKABLE QObject *openProviders() { return load({}, true); }
    Q_INVOKABLE bool providersPending() const { return bool(shell->server.current); }
    Q_INVOKABLE bool answerProviders(bool known) {
        return shell->server.deliver(test::providers(known));
    }
    Q_INVOKABLE QString copiedLine() const { return QGuiApplication::clipboard()->text(); }

    Q_INVOKABLE QObject *openGuide(bool status, bool trial, bool panels) {
        return load({}, false, test::setupCapabilities(status, trial, panels));
    }
    Q_INVOKABLE bool setupPending() const { return bool(shell->server.get.pending); }
    Q_INVOKABLE bool setupReply(int code) {
        auto &read = shell->server.get;
        if (code == 0 || code == 1) {
            auto sample = test::setupSample(code == 1);
            if (sample.body.count("\"timer_maximum_ms\": null,") != 1)
                qFatal("the setup example does not hold one null maximum");
            sample.body.replace("\"timer_maximum_ms\": null,", shell->maximum);
            return read.deliver(std::move(sample));
        }
        if (code == 2)
            return read.deliver(test::blockedSetup());
        if (code == 3) // The timer has started, and Twitch is configured.
            return read.deliver(
                test::reply(200, test::setupSample(true)
                                     .body
                                     .replace("\"services\", \"state\": \"open\"",
                                              "\"services\", \"state\": \"not_available\"")
                                     .replace("\"twitch\", \"configured\": false",
                                              "\"twitch\", \"configured\": true")));
        return read.deliver(code == 503 ? test::unavailable() : test::reply(code, {}));
    }
    Q_INVOKABLE bool trialReply(bool numeric) {
        return !shell->server.submitted.isEmpty() && shell->server.submitted.last() == "100" &&
               shell->server.postTrial.deliver(numeric ? test::trialSample()
                                                       : test::refusedTrial("missing_fact"));
    }
    Q_INVOKABLE void loseServer() {
        shell->server.replies.clear();
        shell->desktop.connection()->transportLost();
    }
    Q_INVOKABLE bool reconnectGuide(bool replace) {
        shell->server.replies = {test::setupCapabilities()};
        if (replace)
            return shell->desktop.connectToServer("http://127.0.0.1");
        shell->reconnect.advance(std::chrono::seconds(2));
        return shell->desktop.connection()->state() == ConnectionState::Connected;
    }

    QObject *load(const QString &preferences, bool providers = false,
                  std::optional<HttpReply> guide = {}) {
        shell = std::make_unique<Shell>();
        shell->server.replies = {providers ? test::providerCapabilities()
                                           : test::bothCapabilities()};
        if (guide)
            shell->server.replies = {*guide};
        shell->server.loginReplies = {test::loginSuccess()};
        if (!shell->desktop.loadShell(shell->engine, preferences) ||
            !shell->desktop.connectToServer("http://127.0.0.1"))
            return nullptr;
        auto *window = shell->engine.rootObjects().first();
        QQmlEngine::setObjectOwnership(window, QQmlEngine::CppOwnership);
        return window;
    }
    Q_INVOKABLE void close() { shell.reset(); }

    // In Qt 6.12.0 already reading a var of the window's other QML engine can crash, before
    // close() (QTBUG-60984). Read them here and keep the models owned by C++.
    Q_INVOKABLE QObject *appearanceModel() const { return windowModel("appearance"); }
    Q_INVOKABLE QObject *languageModel() const { return windowModel("language"); }
    Q_INVOKABLE QObject *rulesSetup() const { return windowModel("rulesSetup"); }
    Q_INVOKABLE QObject *timeSetup() const { return windowModel("timeSetup"); }
    Q_INVOKABLE QObject *guidedSetup() const { return windowModel("guidedSetup"); }

    Q_INVOKABLE bool signIn() {
        auto *login = shell->desktop.login();
        login->signIn(QString(8, 'u'), QString(8, 'p'));
        return login->state() == LoginModel::State::SignedIn;
    }
    // The password is entered again on another card.
    Q_INVOKABLE bool renew() {
        return shell->desktop.login()->renew(QString(8, 'p')) == LoginModel::Renewal::Renewed;
    }
    Q_INVOKABLE int reads() const {
        return static_cast<const test::ProgressPeer &>(shell->server).calls;
    }
    Q_INVOKABLE bool pending() const { return bool(shell->server.pending); }
    Q_INVOKABLE bool answer(int row) {
        if (row == 403)
            return shell->server.answer(test::reply(403, {}));
        if (row == 503)
            return shell->server.answer(test::unavailable());
        if (row == 400)
            return shell->server.answer(test::reply(400, {}));
        if (row == 6) { // the longest numbers of the contract
            auto body = QJsonDocument::fromJson(test::progressExample(1).body).object();
            body["score_micro_points"] = "-9223372036854775808";
            body["milestones"] = QJsonArray{QJsonObject{
                {"milestone_ref", "61"}, {"target_micro_points", "9223372036854775807"}}};
            body["remaining_micro_points"] = "18446744073709551615";
            return shell->server.answer(test::reply(200, QJsonDocument(body).toJson()));
        }
        if (row == 7) { // #1749: a first target of zero, one point above the score
            auto body = QJsonDocument::fromJson(test::progressExample(1).body).object();
            body["score_micro_points"] = "-1000000";
            body["milestones"] =
                QJsonArray{QJsonObject{{"milestone_ref", "61"}, {"target_micro_points", "0"}}};
            body["remaining_micro_points"] = "1000000";
            return shell->server.answer(test::reply(200, QJsonDocument(body).toJson()));
        }
        if (row >= 100 && row <= 165)
            return shell->server.answer(manyTargets(row));
        if (row == 209) // #1515
            return shell->server.answer(test::startedDetails());
        if (row >= 200 && row <= 208)
            return shell->server.answer(namedTargets(row));
        return row >= 1 && row <= 5 && shell->server.answer(test::progressExample(row));
    }

    // 64 targets. 100 + k: 1000, 2000 to 64000, the first k reached and the score 500 above them.
    // 165: from the lowest number up by one micro-point, 32 reached and the score on the 32nd.
    static HttpReply manyTargets(int row) {
        const bool lowest = row == 165;
        const int reached = lowest ? 32 : row - 100;
        const qint64 step = lowest ? 1 : 1000000000;
        const auto target = [&](int number) { // from 1
            return lowest ? std::numeric_limits<qint64>::min() + number - 1 : number * step;
        };
        const qint64 last = reached ? target(reached) : 0;
        const qint64 score = lowest ? last : last + 500000000;
        QJsonArray targets;
        for (int number = 1; number <= 64; ++number)
            targets.append(QJsonObject{{"milestone_ref", QString::number(number + 15, 16)},
                                       {"target_micro_points", QString::number(target(number))}});
        auto body = QJsonDocument::fromJson(test::progressExample(5).body).object();
        body["score_micro_points"] = QString::number(score);
        body["milestones"] = targets;
        body["completed_count"] = QString::number(reached);
        if (reached < 64)
            body["remaining_micro_points"] = QString::number(target(reached + 1) - score);
        if (reached && reached < 64)
            body["interval"] = QJsonObject{{"earned_micro_points", QString::number(score - last)},
                                           {"span_micro_points", QString::number(step)}};
        return test::reply(200, QJsonDocument(body).toJson());
    }

    // #1794: 200 is the example of the details, 207 a refusal with its body and 208 as 140 with the
    // longest names; the others have "Karaoke <3" and a second name. The progress route gets the
    // same numbers alone.
    HttpReply namedTargets(int row) const {
        const bool details = shell->server.routes.last() == "details";
        const QJsonValue none;
        if (row == 207)
            return test::reply(403, test::example("failure-not-authorized.json"));
        if (row == 200 && details)
            return test::reply(200, test::example("milestone-details.json"));
        if (row == 208) {
            QJsonArray names, times;
            for (int i = 0; i < 64; ++i) {
                names.append(QString(160, 'W'));
                times.append(i < 40 ? QJsonValue("0") : none);
            }
            return details ? test::detailed(manyTargets(140), names, times) : manyTargets(140);
        }
        // N10: a byte order mark, a space, a direction mark, 76 letters and a space are 160 bytes.
        const QString markup = QStringLiteral("<b>{score}</b> & 猫"), dance = "Dance",
                      marks = QChar(0xFEFF) + QString(" ") + QChar(0x200F) +
                              QString(76, QChar(0xE9)) + " ",
                      largest = "9223372036854775807";
        struct Row {
            int progress = 2;
            QString second;
            QJsonValue first, last;
        };
        const auto named =
            QHash<int, Row>{
                {201, {2, markup, none, none}},      {202, {3, markup, none, none}},
                {203, {2, dance, "0", none}},        {204, {3, dance, "0", "0"}},
                {205, {3, dance, largest, largest}}, {206, {2, marks, "-20700001", none}}}
                .value(row);
        const auto progress = test::progressExample(named.progress);
        return details ? test::detailed(progress, {"Karaoke <3", named.second},
                                        {named.first, named.last})
                       : progress;
    }

  private:
    QObject *windowModel(const char *name) const {
        if (!shell || shell->engine.rootObjects().isEmpty())
            return nullptr;
        auto *model = shell->engine.rootObjects().first()->property(name).value<QObject *>();
        if (model)
            QQmlEngine::setObjectOwnership(model, QQmlEngine::CppOwnership);
        return model;
    }
};

// #1601: the shipped window from launch to sign-in. The shell is loaded without a connection,
// every answer is scripted, and the window is judged by the pixels it really draws.
class OrbitScenario final : public MilestoneScenario {
    Q_OBJECT
    Q_PROPERTY(QString postName MEMBER postName_)
    Q_PROPERTY(QString postStatus MEMBER postStatus_)
    Q_PROPERTY(QString postProblems MEMBER postProblems_)
    Q_PROPERTY(QQuickItem *codeField MEMBER codeField_)
    Q_PROPERTY(bool codeMaskedOnPost MEMBER codeMaskedOnPost_)

  public:
    // With `files` the window keeps its preferences in a fresh profile, for linkTraces.
    Q_INVOKABLE QObject *launch(const QStringList &capabilities, bool files = false) {
        profile = files ? std::make_unique<QTemporaryDir>() : nullptr;
        return launchAt(capabilities, files ? profile->filePath("preferences.ini") : QString());
    }
    // The same with this file, and the profile stays.
    Q_INVOKABLE QObject *launchAt(const QStringList &capabilities, const QString &preferences) {
        codeField_ = nullptr;
        shell = std::make_unique<Shell>();
        serve(capabilities);
        script("login", 200);
        script("owner-setup", 200);
        wire().onPost = [this] { observePost(); };
        if (!shell->desktop.loadShell(shell->engine, preferences))
            return nullptr;
        QQmlEngine::setObjectOwnership(window(), QQmlEngine::CppOwnership);
        return window();
    }

    // #2045: a fresh profile with these folders. With `blocked` a file of that name stands where
    // the folder of the preferences would be, until unblock() puts the folder there.
    Q_INVOKABLE bool newProfile(const QStringList &folders, bool blocked = false) {
        profile = std::make_unique<QTemporaryDir>();
        for (const auto &name : folders)
            QDir().mkpath(inProfile(name));
        QFile file(inProfile("blocked"));
        return profileEntries() == folders &&
               (!blocked || (file.open(QIODevice::WriteOnly) && file.write("stop") == 4));
    }
    Q_INVOKABLE bool unblock() const {
        return QFile::remove(inProfile("blocked")) && QDir().mkpath(inProfile("blocked"));
    }
    Q_INVOKABLE bool moveFolder(const QString &from, const QString &to) const {
        return QDir().rename(inProfile(from), inProfile(to));
    }
    Q_INVOKABLE QString inProfile(const QString &name) const { return profile->filePath(name); }
    // Every file and folder in the profile.
    Q_INVOKABLE QStringList profileEntries() const {
        QStringList found;
        QDirIterator all(profile->path(), QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
                         QDirIterator::Subdirectories);
        while (all.hasNext())
            found << QDir(profile->path()).relativeFilePath(all.next());
        found.sort();
        return found;
    }
    // The program's own choice of the file, for either system.
    Q_INVOKABLE QString choosePath(bool windows, const QString &program,
                                   const QString &settings) const {
        return preferencesPath(windows ? DesktopPlatform::Windows : DesktopPlatform::Linux, program,
                               settings);
    }

    Q_INVOKABLE void serve(const QStringList &capabilities) {
        wire().replies = {test::negotiatedWith(capabilities)};
    }
    // Every later answer of one route; status 0 is a transport failure.
    Q_INVOKABLE void script(const QString &route, int status) {
        static const QHash<int, const char *> failures{{400, "failure-invalid-json.json"},
                                                       {403, "login-refused.json"},
                                                       {409, "failure-incompatible-version.json"},
                                                       {422, "failure-unsupported-capability.json"},
                                                       {503, "owner-setup-refused.json"}};
        const bool login = route == u"login";
        auto &answers = login                     ? wire().loginReplies
                        : route == u"owner-setup" ? wire().setupReplies
                                                  : wire().replies;
        answers.clear();
        if (status == 200)
            answers = {login ? test::loginSuccess() : test::setupSuccess()};
        else if (status != 0)
            answers = {test::reply(status, test::compactExample(failures.value(status)),
                                   "application/json",
                                   {"X-Subathon-Upgrade: compatible-client-or-server"})};
    }
    Q_INVOKABLE int posts(const QString &route = {}) const {
        const auto &calls = wire().calls;
        return static_cast<int>(std::count_if(calls.begin(), calls.end(), [&](const auto &call) {
            return route.isEmpty() || call.path == u"/api/v1/" + route;
        }));
    }
    // Compares the last setup body without printing it.
    Q_INVOKABLE bool setupSent(const QString &code, const QString &name,
                               const QString &secret) const {
        const auto &calls = wire().calls;
        return !calls.isEmpty() &&
               QJsonDocument::fromJson(calls.last().body).object() ==
                   QJsonObject{{"setup_code", code}, {"username", name}, {"password", secret}};
    }
    Q_INVOKABLE void nextAttempt() { shell->reconnect.advance(std::chrono::seconds(2)); }
    Q_INVOKABLE void expireSession() { shell->desktop.login()->invalidateSession(); }
    Q_INVOKABLE void setClipboard(const QString &text) {
        QGuiApplication::clipboard()->setText(text);
    }

    Q_INVOKABLE QString nameOf(QQuickItem *item) const {
        auto *face = QAccessible::queryAccessibleInterface(item);
        return face ? face->text(QAccessible::Name) : QString();
    }
    // #1926: sets the value of a field as an assistive tool does.
    Q_INVOKABLE void setByTool(QQuickItem *item, const QString &text) const {
        QAccessible::queryAccessibleInterface(item)->setText(QAccessible::Value, text);
    }
    // #1663: how a menu entry tells a screen reader that it is a page tab, and the open one.
    Q_INVOKABLE QString tabOf(QQuickItem *item) const {
        auto *face = QAccessible::queryAccessibleInterface(item);
        if (!face || face->role() != QAccessible::PageTab)
            return "no page tab";
        return face->state().selected ? "chosen" : "open";
    }
    Q_INVOKABLE bool inView(QQuickItem *item) const {
        return visibleRect(item).adjusted(-1, -1, 1, 1).contains(sceneRect(item));
    }
    // What the text of the item stands on: the colour most pixels have, or on a gradient the
    // corner that surfaceIn takes.
    Q_INVOKABLE QColor surface(QQuickItem *item) { return surfaceIn(window()->grabWindow(), item); }
    // Pixels of `color` in the narrow frame around the item, where a focus mark is drawn.
    Q_INVOKABLE int framePixels(QQuickItem *item, const QColor &color) {
        const auto image = window()->grabWindow();
        const auto outer = sceneRect(item).toAlignedRect().adjusted(-5, -5, 5, 5);
        const auto inner = outer.adjusted(8, 8, -8, -8);
        int found = 0;
        for (int y = outer.top(); y <= outer.bottom(); ++y)
            for (int x = outer.left(); x <= outer.right(); ++x)
                found += !inner.contains(x, y) && image.valid(x, y) &&
                         image.pixelColor(x, y).rgb() == color.rgb();
        return found;
    }
    // Lists text below 4.5:1, faded or cut off sideways. Names a field, never what it holds.
    Q_INVOKABLE QString problems(QQuickItem *root) {
        QStringList found;
        inspect(root, window()->grabWindow(), found);
        return found.join('\n');
    }

    // F1, F2 (#2049). A built-in file: its size and SHA-256, or "missing".
    Q_INVOKABLE QString fontFile(const QString &name) const {
        QFile file(":/fonts/" + name);
        if (!file.open(QIODevice::ReadOnly))
            return "missing";
        const auto bytes = file.readAll();
        return QString("%1 %2").arg(bytes.size()).arg(digest(bytes));
    }
    // The faces of a built-in file and of the one that the program's font selects: whole tables,
    // because a font of the computer can have the same family.
    Q_INVOKABLE QStringList builtInFace(const QString &name) const {
        return face(QRawFont(":/fonts/" + name, 16), {"head", "name", "glyf", "loca"});
    }
    Q_INVOKABLE QStringList selectedFace(int weight) const {
        auto font = QGuiApplication::font();
        font.setWeight(QFont::Weight(weight));
        return face(QRawFont::fromFont(font, QFontDatabase::Latin),
                    {"head", "name", "glyf", "loca"});
    }
    // The faces that draw the text of the item, and its size. The weight is that of the font file:
    // Qt itself reports the weight that was asked for.
    Q_INVOKABLE QStringList drawnFaces(QQuickItem *item) const {
        const auto font = item->property("font").value<QFont>();
        QTextLayout layout(item->property("text").toString(), font);
        layout.beginLayout();
        layout.createLine();
        layout.endLayout();
        QStringList found;
        for (const auto &run : layout.glyphRuns())
            found << face(run.rawFont(), {"head"});
        return found << QString::number(font.pixelSize());
    }
    // How many fonts the program has registered.
    Q_INVOKABLE static int registeredFonts() {
        int found = 0;
        for (int id = 0; id < 9; ++id)
            found += !QFontDatabase::applicationFontFamilies(id).isEmpty();
        return found;
    }

    // Review pictures: only on request, offscreen, into a fresh evidence folder.
    Q_INVOKABLE bool capture(const QString &name) {
        const auto folder = qEnvironmentVariable("ORBIT_CAPTURE_DIR");
        if (folder.isEmpty())
            return true;
        static const QRegularExpression plain("^[a-z0-9-]+$");
        const auto path = QDir(folder).filePath(name + ".png");
        if (QGuiApplication::platformName() != u"offscreen" || !QFileInfo(folder).isDir() ||
            !folder.contains("/build/evidence/416/") || !plain.match(name).hasMatch() ||
            QFileInfo::exists(path))
            return false;
        return savePicture(path);
    }

    // #1602: the same for the main screen, into its own folder, which starts empty.
    Q_INVOKABLE bool captureMain(const QString &name) {
        static const auto folder = qEnvironmentVariable("ORBIT_MAIN_CAPTURE_DIR");
        if (folder.isEmpty())
            return true;
        static const bool fresh = folder.contains("/build/evidence/416/author-") &&
                                  QFileInfo(folder).canonicalFilePath() == folder &&
                                  QFileInfo(folder).isDir() && QDir(folder).isEmpty();
        static const QRegularExpression plain("^[a-z0-9-]+$");
        const auto path = QDir(folder).filePath(name + ".png");
        return fresh && QGuiApplication::platformName() == u"offscreen" &&
               plain.match(name).hasMatch() && !QFileInfo::exists(path) && savePicture(path);
    }

    // #1878: the same for the page of a restored event.
    Q_INVOKABLE bool captureRestore(const QString &name) {
        static const auto folder = qEnvironmentVariable("ORBIT_RESTORE_CAPTURE_DIR");
        if (folder.isEmpty())
            return true;
        static const bool fresh = folder.contains("/build/evidence/1878/author-") &&
                                  QFileInfo(folder).canonicalFilePath() == folder &&
                                  QFileInfo(folder).isDir() && QDir(folder).isEmpty();
        static const QRegularExpression plain("^[a-z0-9-]+$");
        const auto path = QDir(folder).filePath(name + ".png");
        return fresh && QGuiApplication::platformName() == u"offscreen" &&
               plain.match(name).hasMatch() && !QFileInfo::exists(path) && savePicture(path);
    }

    // #1712: the same for the two Twitch cards and the guide.
    Q_INVOKABLE bool captureCards(const QString &name) {
        static const auto folder = qEnvironmentVariable("ORBIT_CARDS_CAPTURE_DIR");
        if (folder.isEmpty())
            return true;
        static const bool fresh = folder.contains("/build/evidence/1712/author-") &&
                                  QFileInfo(folder).canonicalFilePath() == folder &&
                                  QFileInfo(folder).isDir() && QDir(folder).isEmpty();
        static const QRegularExpression plain("^[a-z0-9-]+$");
        const auto path = QDir(folder).filePath(name + ".png");
        return fresh && QGuiApplication::platformName() == u"offscreen" &&
               plain.match(name).hasMatch() && !QFileInfo::exists(path) && savePicture(path);
    }

    // The answer to this and every later timer read; "hold" leaves reads unanswered. "held 100" is
    // paused by hand with this main time, and " newer" behind a state is a later revision (#1600).
    Q_INVOKABLE void timer(const QString &name) {
        using test::active, test::reply;
        const bool newer = name.endsWith(" newer"), held = name.startsWith("held ");
        const auto state = held ? "held" : newer ? name.chopped(6) : name;
        const QHash<QString, TransportResult> replies{
            {"ready", test::ready()},
            {"running", active()},
            {"paused", test::paused()},
            {"scheduled", active({{"pause_reasons", QJsonArray{"schedule"}}})},
            {"grace", active({{"phase", "grace"}, {"main_ms", "0"}})},
            {"paused-grace",
             active(
                 {{"phase", "grace"}, {"main_ms", "0"}, {"pause_reasons", QJsonArray{"manual"}}})},
            {"awaiting", active({{"main_ms", "0"},
                                 {"awaiting_confirmation", true},
                                 {"pause_reasons", QJsonArray{"manual", "stream_offline"}}})},
            {"finished", test::finished()},
            {"ended", active({{"lifecycle", "finished"}, {"main_ms", "0"}})},
            {"long", active({{"main_ms", "3600000000"}, {"pause_reasons", QJsonArray{"manual"}}})},
            {"held", active({{"main_ms", name.section(' ', 1, 1)},
                             {"pause_reasons", QJsonArray{"manual"}}})},
            {"400", reply(400, {})},
            {"403", reply(403, {})},
            {"503", test::unavailable()}};
        auto &peer = shell->server;
        peer.timerHeld = state == u"hold";
        if (peer.timerHeld)
            return;
        if (!replies.contains(state))
            qFatal("unknown timer state");
        peer.timerReply = replies.value(state);
        peer.timerRevision =
            (held || state.startsWith("paused") ? "01" : "00") + QByteArray(64, newer ? '1' : '0');
        if (peer.timerRead)
            std::exchange(peer.timerRead, {})(peer.timerReply);
    }
    // #2069: the debt in every later read that has one, and how many timer reads were answered.
    Q_INVOKABLE void timerDebt(const QString &ms) { shell->server.timerDebt = ms.toLatin1(); }
    Q_INVOKABLE int timerAnswers() const { return shell->server.timerAnswers; }
    // #1666: the maximum in every later setupReply 0 and 1 as JSON; empty leaves the member out.
    Q_INVOKABLE void limit(const QString &json) {
        shell->maximum =
            json.isEmpty() ? QByteArray("") : "\"timer_maximum_ms\": " + json.toLatin1() + ',';
    }
    // Settles the open timer command with a disposition, a refusal or "unknown".
    Q_INVOKABLE bool command(const QString &answer) {
        auto &write = shell->server.timerWrite;
        if (!write)
            return false;
        const auto refusal =
            answer == u"400" ? test::example("failure-invalid-json.json") : QByteArray("");
        std::exchange(write, {})(answer == u"unknown"  ? test::unknownOutcome()
                                 : answer.toInt() != 0 ? test::reply(answer.toInt(), refusal)
                                                       : test::disposition(answer));
        return true;
    }
    // Every timer command sent so far, in order, and the operation ID of the last one.
    Q_INVOKABLE QStringList commands() const {
        QStringList sent;
        for (const auto &[kind, body] : shell->server.writes)
            sent << (kind == TimerTransport::Kind::Start
                         ? !test::operationId(body).isEmpty() ? "start" : "malformed"
                     : !test::operationId(body, true).isEmpty()  ? "pause"
                     : !test::operationId(body, false).isEmpty() ? "resume"
                                                                 : "malformed");
        return sent;
    }
    Q_INVOKABLE QString operation() const {
        const auto body = shell->server.writes.last().second;
        return QJsonDocument::fromJson(body).object().value("operation_id").toString();
    }

    // #1600: every correction that was sent, as "-150 stop_at_zero", with " newer" for the later
    // revision and " why" for exactly this reason, or "again" for the bytes of the one before.
    Q_INVOKABLE QStringList corrections(const QString &reason = {}) const {
        static const QRegularExpression hex(QRegularExpression::anchoredPattern("[0-9a-f]{32}"));
        QStringList sent;
        QSet<QString> ids;
        QByteArray last;
        for (const auto &[kind, body] : shell->server.writes) {
            const bool again = body == std::exchange(last, body);
            if (again || kind != TimerTransport::Kind::Correction) {
                sent << (again ? "again" : "another command");
                continue;
            }
            const auto request = QJsonDocument::fromJson(body).object();
            const auto id = request["operation_id"].toString();
            const auto ms = request["payload"]["requested_ms"].toString();
            const bool newer = request["expected_revision"].toString().endsWith('1');
            QJsonObject payload{{"kind", "signed_delta"}, {"requested_ms", ms}};
            if (ms.startsWith('-'))
                payload["negative_policy"] = request["payload"]["negative_policy"].toString();
            QJsonObject exact{{"operation_id", id},
                              {"expected_revision", "01" + QString(64, newer ? '1' : '0')},
                              {"payload", payload}};
            if (request.contains("reason"))
                exact["reason"] = QString::fromLatin1(reason.toUtf8().toHex());
            const bool good = request == exact && hex.match(id).hasMatch() && !ids.contains(id) &&
                              body.count(':') == exact.size() + payload.size();
            ids << id;
            QStringList words{ms, payload["negative_policy"].toString(), newer ? "newer" : "",
                              request.contains("reason") ? "why" : ""};
            words.removeAll(QString());
            sent << (good ? words.join(' ') : QString("invalid"));
        }
        return sent;
    }
    // Answers the correction that waits: its six amounts as recorded, "409", "403" or "lost".
    Q_INVOKABLE bool correction(const QString &answer) {
        auto &write = shell->server.timerWrite;
        if (!write || shell->server.writes.last().first != TimerTransport::Kind::Correction)
            return false;
        const auto n = answer.split(' ');
        const QJsonObject adjustment{
            {"requested_ms", n.value(0)},   {"main_adjustment_ms", n.value(1)},
            {"debt_repaid_ms", n.value(2)}, {"debt_added_ms", n.value(3)},
            {"cap_limited_ms", n.value(4)}, {"unapplied_ms", n.value(5)}};
        const QJsonObject body{{"disposition", "accepted"},
                               {"prerequisite", "none"},
                               {"adjustment", adjustment},
                               {"warning", QJsonValue::Null}};
        TransportResult result = TransportFailure{};
        if (answer == u"409")
            result = test::reply(409, test::example("failure-conflict.json"));
        else if (answer == u"403")
            result = test::reply(403, test::example("failure-not-authorized.json"));
        else if (n.size() == 6)
            result = test::reply(200, QJsonDocument(body).toJson());
        else if (answer != u"lost")
            return false;
        std::exchange(write, {})(std::move(result));
        return true;
    }
    // Sets how long the system waits for the second click of a double click, and returns the former
    // time.
    Q_INVOKABLE static int doubleClickTime(int ms) {
        const int former = QGuiApplication::styleHints()->mouseDoubleClickInterval();
        QGuiApplication::styleHints()->setMouseDoubleClickInterval(ms);
        return former;
    }
    // Whether this run saves the pictures of the main screen.
    Q_INVOKABLE static bool picturing() {
        return qEnvironmentVariableIsSet("ORBIT_MAIN_CAPTURE_DIR");
    }

    // #1762: the time settings, named as timeReply reads them. This one answers the read that is
    // due and every later one; "hold" leaves them unanswered. "capped" is G with 1:00:10 at most.
    Q_INVOKABLE void time(const QString &name) {
        auto &peer = shell->server;
        peer.timeAlways.reset();
        if (name == u"hold")
            return;
        peer.timeAlways = name == u"capped" ? test::timeWith({{"maximum_main_ms", "3610000"}})
                                            : test::timeReply(name);
        if (peer.timePending)
            peer.timeAnswer(*peer.timeAlways);
    }
    Q_INVOKABLE bool timePending() const { return bool(shell->server.timePending); }
    Q_INVOKABLE bool timeAnswer(const QString &name) {
        return shell->server.timeAnswer(test::timeReply(name));
    }
    Q_INVOKABLE int timeReads() const { return shell->server.timeReads; }
    // Answers every cancelled read, and counts them.
    Q_INVOKABLE int timeLate(const QString &name) {
        const auto late = std::exchange(shell->server.timeLate, {});
        for (const auto &completion : late)
            completion(test::timeReply(name));
        return int(late.size());
    }
    // #1763: answers the save that is out, "200 1" as stored with revision 1, otherwise with a
    // status and its code.
    Q_INVOKABLE bool timeSaveAnswer(const QString &answer) {
        const int status = answer.section(' ', 0, 0).toInt();
        const auto rest = answer.section(' ', 1).toLatin1();
        return shell->server.timeSaveAnswer(status == 200 ? test::timeSaved(rest)
                                                          : test::timeRefused(status, rest));
    }
    // True if exactly these saves were sent, each with an ID of its own.
    Q_INVOKABLE bool timeSent(const QStringList &saves) const {
        const auto &bodies = shell->server.timeSaves;
        QSet<QString> ids;
        for (qsizetype i = 0; i < std::min(bodies.size(), saves.size()); ++i)
            ids << test::timeSaveId(bodies[i], saves[i]);
        return bodies.size() == saves.size() && ids.size() == saves.size() &&
               !ids.contains(QString());
    }
    // #1515: the saved milestones, named as targetsReply reads them, in the same way.
    Q_INVOKABLE void targets(const QString &name) {
        auto &peer = shell->server;
        peer.targetsAlways = name[0].isDigit() ? test::targetsAt(name) : test::targetsReply(name);
        if (peer.targetsPending)
            peer.targetsAnswer(*peer.targetsAlways);
    }
    // How often a read got this answer.
    Q_INVOKABLE int targetsGiven(const QString &name) const {
        return int(shell->server.targetsGiven.count(test::targetsReply(name).body));
    }
    Q_INVOKABLE bool targetsPending() const { return bool(shell->server.targetsPending); }
    // Answers the save that is out, as targetsSaved reads it.
    Q_INVOKABLE bool targetsSaveAnswer(const QString &answer) {
        return shell->server.targetsSaveAnswer(test::targetsSaved(answer));
    }
    // Every save as "61 0 set 6d31 100000000 First".
    Q_INVOKABLE QStringList targetsSaves() const {
        QStringList sent;
        for (const auto &body : shell->server.targetsSaves) {
            const auto request = QJsonDocument::fromJson(body).object();
            QStringList words;
            for (auto key : {"configuration_ref", "expected_revision", "kind", "milestone_ref",
                             "target_micro_points", "name"})
                if (request.contains(key))
                    words << request[key].toString("none");
            sent << words.join(' ');
        }
        return shell->server.targetsValid ? sent : QStringList{"invalid"};
    }
    Q_INVOKABLE bool selectedOf(QQuickItem *item) const {
        return QAccessible::queryAccessibleInterface(item)->state().selected;
    }
    // #1784: the rules, named as rulesReply reads them, in the same way.
    Q_INVOKABLE void rules(const QString &name) {
        auto &peer = shell->server;
        peer.rulesAlways.reset();
        if (name == u"hold")
            return;
        using namespace test;
        const auto m1 =
            trigger("milestone_completion", {leaf("text", "milestone_ref", "equal", "m1")});
        peer.rulesAlways = name == u"milestone m1"
                               ? rulesOf("61", {ruleWhen("61", "Alpha", {}, {m1})})
                           : name == u"live G" // #1944: in force with the settings of targetsReply
                               ? rulesOf("61", listOf(rulesReply("G")))
                               : rulesReply(name);
        if (peer.rulesPending)
            peer.rulesAnswer(*peer.rulesAlways);
    }
    Q_INVOKABLE bool rulesPending() const { return bool(shell->server.rulesPending); }
    // -1 once a read did not come alone or not from the session.
    Q_INVOKABLE int rulesReads() const {
        return shell->server.rulesValid ? shell->server.rulesReads : -1;
    }
    Q_INVOKABLE int rulesLate(const QString &name) {
        const auto late = std::exchange(shell->server.rulesLate, {});
        for (const auto &completion : late)
            completion(test::rulesReply(name));
        return int(late.size());
    }
    // #418: the trial of the rules: the Bits sent so far, and its answers, named as triedReply
    // reads them.
    Q_INVOKABLE QStringList tries() const {
        return shell->server.rulesValid ? shell->server.tries : QStringList{"invalid"};
    }
    Q_INVOKABLE bool tryPending() const { return bool(shell->server.tryPending); }
    Q_INVOKABLE bool tryAnswer(const QString &name) {
        return shell->server.tryAnswer(test::triedReply(name));
    }
    Q_INVOKABLE int triesLate(const QString &name) {
        const auto late = std::exchange(shell->server.triesLate, {});
        for (const auto &completion : late)
            completion(test::triedReply(name));
        return int(late.size());
    }
    // #1826: every switched rule that was tried, as "100 1. Alpha on", and its answers, named as
    // draftReply reads them.
    Q_INVOKABLE QStringList drafts() const {
        QStringList sent;
        for (const auto &body : shell->server.drafts) {
            const auto request = test::draftIn(body);
            const auto rule = request["definition"];
            sent << QString("%1 %2. %3 %4")
                        .arg(request["bits"].toString())
                        .arg(request["index"].toString().toInt() + 1)
                        .arg(rule["name"].toString(), rule["enabled"].toBool() ? "on" : "off");
        }
        return shell->server.rulesValid ? sent : QStringList{"invalid"};
    }
    // The text of the only condition in the last rule that was tried.
    Q_INVOKABLE QString sentText() const {
        if (shell->server.drafts.isEmpty())
            return "no rule was tried";
        const auto request = test::draftIn(shell->server.drafts.last());
        return request["definition"]["triggers"][0]["condition"][0]["text"]["value"].toString();
    }
    Q_INVOKABLE bool draftPending() const { return bool(shell->server.draftPending); }
    Q_INVOKABLE bool draftAnswer(const QString &name) {
        return shell->server.draftAnswer(test::draftReply(name));
    }
    Q_INVOKABLE int draftsLate(const QString &name) {
        const auto late = std::exchange(shell->server.draftsLate, {});
        for (const auto &completion : late)
            completion(test::draftReply(name));
        return int(late.size());
    }
    // #1827: every save of a switched rule, as "1. Alpha on from 0", and its answer, named as
    // saveReply reads it.
    Q_INVOKABLE QStringList ruleSaves() const {
        QStringList sent;
        for (const auto &body : shell->server.saves) {
            const auto request = test::draftIn(body);
            const auto rule = request["definition"];
            sent << QString("%1. %2 %3 from %4")
                        .arg(request["index"].toString().toInt() + 1)
                        .arg(rule["name"].toString(), rule["enabled"].toBool() ? "on" : "off",
                             request["expected_revision"].toString());
        }
        return shell->server.rulesValid ? sent : QStringList{"invalid"};
    }
    Q_INVOKABLE bool ruleSaveAnswer(const QString &name) {
        return shell->server.saveAnswer(test::saveReply(name));
    }
    // #416: what every read of the review list sent, and the answer to the one that waits.
    Q_INVOKABLE QString reviewReads() const { return shell->server.reviewReads.join(' '); }
    Q_INVOKABLE bool reviewAnswer(int status, const QString &body) {
        return shell->server.reviewAnswer(status == 503 ? test::unavailable()
                                                        : test::reply(status, body.toUtf8()));
    }
    // The attempt of every Resume, as "1 2 U1", if each has an ID of its own.
    Q_INVOKABLE QStringList resumes() const {
        QStringList sent;
        QSet<QString> ids;
        for (const auto &body : shell->server.reviewWrites) {
            const auto request = QJsonDocument::fromJson(body);
            sent << QStringList{request["contribution_id"].toString(),
                                request["receipt_id"].toString(), request["unit"].toString()}
                        .join(' ');
            ids << test::resumeId(body, sent.last());
        }
        return ids.size() == sent.size() && !ids.contains(QString()) ? sent
                                                                     : QStringList{"invalid"};
    }
    // Answers the Resume that waits: 200 releases exactly its attempt.
    Q_INVOKABLE bool resumeAnswer(int status) {
        auto &peer = shell->server;
        if (peer.reviewWrites.isEmpty())
            return false;
        const auto attempt = resumes().last();
        const auto id = test::resumeId(peer.reviewWrites.last(), attempt);
        const auto echo = test::reply(200, test::released(attempt, id));
        return peer.reviewAnswer(status == 200 ? echo : test::unavailable(), true);
    }
    // What every preview asked, as previewAsked or with a rate rateAsked reads it, or "0 1 reject"
    // for a rejection, and the answer to the one that waits: ready, or held by these blockers.
    Q_INVOKABLE QStringList previews() const {
        QStringList asked;
        for (const auto &body : shell->server.previews) {
            const auto request = QJsonDocument::fromJson(body);
            asked << (request["intent"] == "reject" ? test::rejectAsked(body) + " reject"
                      : request["manual_inverse_rate"].isString() ? test::rateAsked(body)
                                                                  : test::previewAsked(body));
        }
        return shell->server.reviewValid ? asked : QStringList{"invalid"};
    }
    Q_INVOKABLE bool previewAnswer(const QString &blockers = {}) {
        const auto pair = previews().value(previews().size() - 1).section(' ', 0, 1);
        const auto body = blockers.isEmpty() ? test::previewReady(pair)
                                             : test::previewRefused(pair, "held", blockers);
        return shell->server.previewAnswer(test::reply(200, body.toUtf8()));
    }
    // Answers the preview of a rejection that waits: ready with these blockers, or if there are
    // none with the award of the example, or held by them.
    Q_INVOKABLE bool rejectAnswer(const QString &blockers = {}, bool ready = true) {
        const auto pair = previews().value(previews().size() - 1).section(' ', 0, 1);
        const auto body = ready ? test::rejectReady(blockers, blockers.isEmpty(), pair)
                                : test::toReject(test::previewRefused(pair, "held", blockers));
        return shell->server.previewAnswer(test::reply(200, body.toUtf8()));
    }
    // What every decision sent, as "1 2 paused: checked" or "1 2 reject: checked", or "again" for
    // the same bytes as the one before. No Resume was sent beside them.
    Q_INVOKABLE QStringList decisions() const {
        const auto &peer = shell->server;
        QStringList sent;
        QByteArray last;
        for (const auto &body : peer.decisions) {
            const auto request = QJsonDocument::fromJson(body);
            const auto pair =
                request["contribution_id"].toString() + ' ' + request["receipt_id"].toString();
            const bool rejects = request["intent"] == "reject";
            const auto settle = rejects ? QString("reject")
                                        : request["settle"].toVariant().toStringList().join(',');
            const auto reason = request["reason"].toString();
            const auto id =
                test::decisionId(body, rejects ? test::rejectOf(pair, reason)
                                               : test::decisionOf(pair, settle, reason));
            sent << (id.isEmpty()   ? QString("invalid")
                     : body == last ? QString("again")
                                    : pair + ' ' + settle + ": " + reason);
            last = body;
        }
        return peer.reviewValid && peer.reviewWrites == peer.decisions ? sent
                                                                       : QStringList{"invalid"};
    }
    // #416 part D3: every preview of the tip "0 1" with a rate as rateAsked reads it, and the ready
    // answer to the one that waits, from its sources or the rate by hand.
    Q_INVOKABLE QStringList ratePreviews() const {
        QStringList asked;
        for (const auto &body : shell->server.previews)
            asked << test::rateAsked(body);
        return shell->server.reviewValid ? asked : QStringList{"invalid"};
    }
    Q_INVOKABLE bool rateAnswer(const QString &numbers, const QString &from) {
        const auto body = test::rated(test::previewReady(), numbers, from);
        return shell->server.previewAnswer(test::reply(200, body.toUtf8()));
    }
    Q_INVOKABLE QString rateSource(const QString &from, const QString &day = {}) const {
        return test::rateSource(from, day);
    }
    // Every decision with a rate, as "0 1 accept manual_rate 0.75: checked" or "again", as in
    // decisions().
    Q_INVOKABLE QStringList rateDecisions() const {
        const auto &peer = shell->server;
        QStringList sent;
        QByteArray last;
        for (const auto &body : peer.decisions) {
            auto rest = QJsonDocument::fromJson(body).object();
            const bool exact = !test::decisionId(body, rest).isEmpty() &&
                               rest.take("expected_revision") == QString(64, '0');
            rest.remove("operation_id");
            const auto reason = rest.take("reason").toString();
            const auto asked = test::rateAsked(QJsonDocument(rest).toJson(QJsonDocument::Compact));
            sent << (!exact         ? QString("invalid")
                     : body == last ? QString("again")
                                    : asked + ": " + reason);
            last = body;
        }
        return peer.reviewValid && peer.reviewWrites == peer.decisions ? sent
                                                                       : QStringList{"invalid"};
    }
    // Answers the decision that waits: 200 credits or rejects it, as it was asked.
    Q_INVOKABLE bool decisionAnswer(int status) {
        auto &peer = shell->server;
        const auto request = peer.decisions.value(peer.decisions.size() - 1);
        const bool rejects = QJsonDocument::fromJson(request)["intent"] == "reject";
        const auto echo = rejects ? test::rejected(request) : test::credited(request);
        return peer.decisionAnswer(status == 200 ? test::reply(200, echo.toUtf8())
                                                 : test::unavailable());
    }
    // #2114: what every read of the credited support sent, and the answer to the one that waits or
    // to the cancelled one. Status 0 is a transport failure. Of a denial the port gives the status
    // alone.
    Q_INVOKABLE QString creditReads() const { return shell->server.creditReads.join(' '); }
    Q_INVOKABLE bool creditAnswer(int status, const QString &body, bool late = false) {
        return shell->server.creditAnswer(ported(status, body), late);
    }
    static TransportResult ported(int status, const QString &body) {
        const bool denial = status == 401 || status == 403;
        const auto reply = denial ? HttpReply{status, {}, {}} : test::reply(status, body.toUtf8());
        return status ? TransportResult(reply) : TransportResult(TransportFailure{});
    }
    // #2108: the same for the exchange rates.
    Q_INVOKABLE QStringList rateReads() const { return shell->server.rateReads; }
    Q_INVOKABLE bool ratesAnswer(int status, const QString &body, bool late = false) {
        return shell->server.rateAnswer(ported(status, body), late);
    }
    // Part B: every command as ReviewPeer reads it, and a receipt with these members.
    Q_INVOKABLE QStringList ratesAsked() const { return shell->server.ratesAsked(); }
    Q_INVOKABLE bool ratesReceipt(const QString &others, bool late = false) {
        return shell->server.rateReceipt(others, late);
    }
    // #1599: what every read of the refunds of a tip sent. creditAnswer answers it too.
    Q_INVOKABLE QStringList refundReads() const { return shell->server.refundReads; }
    // Part 3A: the same for every preview of a refund.
    Q_INVOKABLE QStringList refundPreviews() const { return shell->server.refundPreviews; }
    // Part 3B: the same for every recording.
    Q_INVOKABLE QStringList refundRecords() const { return shell->server.refundRecords; }
    // #1677: what every preview of several sent, and the answer to the one that waits or to the
    // cancelled one, as in creditAnswer.
    Q_INVOKABLE QStringList manyPreviews() const { return shell->server.manyPreviews; }
    Q_INVOKABLE bool manyAnswer(int status, const QString &body, bool late = false) {
        auto &peer = shell->server;
        auto result = ported(status, body);
        return peer.deliverReview(late ? peer.previewLate : peer.previewPending, result);
    }
    // Part B: the same for every decision, while each came alone and nothing else was written.
    Q_INVOKABLE QStringList sentDecisions() const {
        const auto &peer = shell->server;
        QStringList sent;
        for (const auto &body : peer.decisions)
            sent << QString::fromUtf8(body);
        return peer.reviewValid && peer.reviewWrites == peer.decisions ? sent
                                                                       : QStringList{"invalid"};
    }
    Q_INVOKABLE bool decideAnswer(int status, const QString &body, bool late = false) {
        auto &peer = shell->server;
        auto result = ported(status, body);
        return peer.deliverReview(late ? peer.decisionLate : peer.decisionPending, result);
    }
    // #1991: whether numbers and dates are written in English whatever the machine says, which
    // SUBATHON_QUICK_LOCALE simulates. Returns its locale, before that or once it is back (#1998).
    Q_INVOKABLE QString fixLocale(bool fixed) {
        if (fixed) {
            outer_ = QLocale();
            if (qEnvironmentVariableIsSet("SUBATHON_QUICK_LOCALE"))
                QLocale::setDefault(QLocale(qEnvironmentVariable("SUBATHON_QUICK_LOCALE")));
            usual_ = QLocale();
        }
        QLocale::setDefault(usual_);
        const auto name = QLocale().name();
        QLocale::setDefault(fixed ? QLocale(QLocale::English) : outer_);
        qInfo() << "locale" << (fixed ? "before:" : "put back:") << name
                << "outer:" << (fixed ? outer_ : QLocale()).name();
        return name;
    }
    Q_INVOKABLE void timeZone(bool berlin) {
        shell->zone = berlin ? test::berlin() : test::quarterToSix();
    }
    Q_INVOKABLE void newYork() { shell->zone = QTimeZone("America/New_York"); } // #2108
    Q_INVOKABLE bool checkedOf(QQuickItem *item) const {
        return QAccessible::queryAccessibleInterface(item)->state().checked;
    }

    Q_INVOKABLE QStringList trials() const { return shell->server.submitted; }
    // Answers the open trial: "result", a status or the reason for no simulation.
    Q_INVOKABLE bool trial(const QString &answer) {
        const int status = answer.toInt();
        return shell->server.postTrial.deliver(
            answer == u"result" ? test::trialSample()
            : status == 503     ? test::unavailable()
            : status == 400     ? test::reply(400, test::example("failure-not-found.json"))
            : status != 0       ? test::reply(status, {})
                                : test::refusedTrial(answer));
    }
    // The known example with these two connection states, why StreamElements refused and the
    // channel it named; alone "unknown", "address" (the same with a return address for Twitch) or a
    // status. After "live" (#1924) both are linked and in one state; once connected, StreamElements
    // has the gap of the example instead of Twitch.
    Q_INVOKABLE bool serviceReply(const QString &twitch, const QString &elements = {},
                                  const QString &refusal = {}, const QString &channel = {}) {
        if (twitch == u"address") {
            auto reply = test::providers(false); // Twitch's `configured` is the first false
            reply.body.replace(reply.body.indexOf("false"), 5, "true");
            return shell->server.deliver(reply);
        }
        if (elements.isEmpty())
            return shell->server.deliver(twitch == u"unknown" ? test::providers(false)
                                         : twitch == u"503"   ? test::unavailable()
                                                              : test::reply(twitch.toInt(), {}));
        auto list = QJsonDocument::fromJson(test::providers().body)["providers"].toArray();
        auto first = list[0].toObject(), second = list[1].toObject();
        first["health"] = twitch == u"live" ? elements : twitch;
        if (twitch == u"live") {
            const bool connected = elements == u"connected";
            for (const char *key : {"gap", "gap_count", "recent_gaps"}) {
                const QJsonValue closed = first[key];
                first[key] = QJsonValue(second[key]);
                if (connected)
                    second[key] = closed;
            }
            if (connected) {
                first["gap"] = "none";
                first["gap_count"] = "0";
            }
        }
        if (twitch == u"setup_required") { // no link, so both permissions are missing
            first["linked"] = false;
            first["missing_grants"] = QJsonArray{"bits:read", "channel:read:subscriptions"};
        }
        second["health"] = elements;
        second["linked"] = elements != u"setup_required";
        if (!refusal.isEmpty())
            second["refusal"] = refusal;
        if (!channel.isEmpty())
            second["reported_channel_id"] = channel;
        const QJsonObject body{{"providers", QJsonArray{first, second}}};
        return shell->server.deliver(test::reply(200, QJsonDocument(body).toJson()));
    }

    // #1654: the links for OBS, in a window that keeps its preferences in a file.
    Q_INVOKABLE QObject *openLinks(const QStringList &capabilities) {
        profile = std::make_unique<QTemporaryDir>();
        return load(profile->filePath("preferences.ini"), false,
                    test::negotiatedWith(capabilities));
    }
    // `answer` is a status or what linkState reads.
    Q_INVOKABLE bool linksPending() const {
        return shell->server.linkOpen(OverlayLinkAction::Read);
    }
    Q_INVOKABLE bool linksRead(const QString &answer) {
        const int status = answer.toInt();
        return linksPending() && shell->server.linkAnswer(status != 0 ? test::reply(status, {})
                                                                      : test::linkStates(answer));
    }
    // A new timer link; `generation` 0 means no usable answer.
    Q_INVOKABLE bool linkIssued(int generation) {
        const auto body = test::issuedBody("timer", QString::number(generation));
        return shell->server.linkOpen(OverlayLinkAction::Issue) &&
               shell->server.linkAnswer(generation ? test::linkReplyOf(body) : test::unavailable());
    }
    Q_INVOKABLE QString madeLink() const { return test::madeLink("timer"); }
    Q_INVOKABLE QStringList linkCommands() const {
        QStringList sent;
        for (const auto &[action, body] : shell->server.linkCalls)
            if (action != OverlayLinkAction::Read)
                sent << (action == OverlayLinkAction::Issue ? "issue " : "revoke ") +
                            QJsonDocument::fromJson(body)["expected_revision"].toString();
        return sent;
    }
    // Every text property, name and file of the window that holds the secret, as a rule the 64
    // characters of the link.
    Q_INVOKABLE QStringList linkTraces(const QString &secret = QString(64, '1')) const {
        if (!profile || !QFileInfo::exists(profile->filePath("preferences.ini")))
            return {"no preferences file"};
        QStringList found;
        QFile file(profile->filePath("preferences.ini"));
        if (!file.open(QIODevice::ReadOnly) || file.readAll().contains(secret.toLatin1()))
            found << "preferences";
        if (window()->title().contains(secret))
            found << "title";
        const auto search = [&](const auto &self, QQuickItem *item) -> void {
            auto text = nameOf(item);
            const auto *meta = item->metaObject();
            for (int i = 0; i < meta->propertyCount(); ++i)
                if (meta->property(i).typeId() == QMetaType::QString)
                    text += ' ' + meta->property(i).read(item).toString();
            if (text.contains(secret))
                found << item->objectName();
            for (auto *child : item->childItems())
                self(self, child);
        };
        search(search, window()->contentItem());
        return found;
    }
    // #1653: the StreamElements token. A read is answered with a status or what elementsState
    // reads.
    Q_INVOKABLE bool elementsPending() const { return shell->server.elementOpen(false); }
    Q_INVOKABLE bool elementsRead(const QString &answer) {
        const int status = answer.toInt();
        return elementsPending() &&
               shell->server.elementAnswer(status ? test::reply(status, {})
                                                  : test::elementsState(answer));
    }
    // Answers the command on its way as elementsCheck reads it (#1817).
    Q_INVOKABLE bool elementsAnswer(const QString &answer) {
        return shell->server.elementOpen(true) &&
               shell->server.elementAnswer(test::elementsCheck(answer));
    }
    // Every command as elementsSaid says it, with exactly this token.
    Q_INVOKABLE QStringList elementsSent(const QString &token) const {
        QStringList sent;
        for (const auto &body : shell->server.elementCalls)
            if (!body.isEmpty())
                sent << test::elementsSaid(body, token.toLatin1());
        return sent;
    }
    // #1698: the Twitch setup. Reads and commands are answered as twitchReply says.
    Q_INVOKABLE bool twitchPending() const { return shell->server.twitch.elementOpen(false); }
    Q_INVOKABLE bool twitchRead(const QString &answer) {
        return twitchPending() && shell->server.twitch.elementAnswer(test::twitchReply(answer));
    }
    // One read that also has a login, an attempt with its address and this return address.
    Q_INVOKABLE bool twitchReadLinked(const QString &callback) {
        auto body = QJsonDocument::fromJson(test::example("twitch-setup-waiting.json")).object();
        const auto linked = test::example("twitch-setup-linked.json");
        body["link"] = QJsonDocument::fromJson(linked)["link"];
        body["callback_address"] = callback;
        return twitchPending() &&
               shell->server.twitch.elementAnswer(test::reply(200, QJsonDocument(body).toJson()));
    }
    Q_INVOKABLE bool twitchAnswer(const QString &answer) {
        return shell->server.twitch.elementOpen(true) &&
               shell->server.twitch.elementAnswer(test::twitchReply(answer));
    }
    // The revision of every request that sent exactly this pair, without printing another.
    Q_INVOKABLE QStringList twitchSent(const QString &id, const QString &secret) const {
        QStringList sent;
        for (const auto &body : shell->server.twitch.elementCalls) {
            const auto revision = QJsonDocument::fromJson(body)["expected_revision"].toString();
            if (!body.isEmpty())
                sent << (body == test::twitchBody(revision.toLatin1(), id.toLatin1(),
                                                  secret.toLatin1())
                             ? revision
                             : "malformed");
        }
        return sent;
    }
    // #1702: every start and finish that was sent, as "start 7", "replace 8" or "finish 9". A
    // finish counts only with exactly this address, which is never printed.
    Q_INVOKABLE QStringList twitchLinks(const QString &pasted = test::kPasted) const {
        QStringList sent;
        const auto &peer = shell->server;
        for (qsizetype i = 0; i < peer.twitchKinds.size(); ++i) {
            const auto &body = peer.twitch.elementCalls[i];
            const auto revision =
                QJsonDocument::fromJson(body)["expected_revision"].toString().toLatin1();
            const QString word = body == test::startBody(revision, false)  ? "start "
                                 : body == test::startBody(revision, true) ? "replace "
                                 : body == test::finishBody(revision, pasted.toLatin1())
                                     ? "finish "
                                     : "malformed ";
            if (peer.twitchKinds[i] == TwitchRequest::Start ||
                peer.twitchKinds[i] == TwitchRequest::Complete)
                sent << word + revision;
        }
        return sent;
    }
    // How often the browser was to open exactly Twitch's address of the example; -1 with another.
    Q_INVOKABLE int twitchOpened() const {
        const auto &opened = shell->server.opened;
        return opened.count(test::kAttempt) == opened.size() ? int(opened.size()) : -1;
    }
    Q_INVOKABLE void breakBrowser() { shell->server.browserWorks = false; }
    // #1878: the reads of the restored event, the digit of each revision that a Continue sent and
    // whether one of them waits, as "2 0 a waits".
    Q_INVOKABLE QString restoreSent() const {
        const auto &peer = shell->server.restore;
        QStringList sent{QString::number(peer.reads)};
        for (const auto &body : peer.writes) {
            const QByteArray digits(64, body.right(3).at(0));
            sent << (body == "{\"expected_revision\":\"" + digits + "\"}" ? digits.first(1)
                                                                          : QByteArray("?"));
        }
        if (peer.pending)
            sent << "waits";
        return peer.valid ? sent.join(' ') : QString("invalid");
    }
    // Answers the request that waits: M of the fixture, "M reached" with another revision, M in its
    // "grace" period, an event "before" its Start, a "conflict", "continued", "lost" or a status.
    Q_INVOKABLE bool restoreAnswer(const QString &name) {
        using test::example, test::reply, test::restoreM;
        const QByteArrayList renewed{QByteArray(64, '0'), QByteArray(64, 'a')};
        const QHash<QString, TransportResult> replies{
            {"M", reply(200, restoreM())},
            {"M reached", reply(200, restoreM(test::kReached + renewed))},
            {"grace",
             reply(200, restoreM({R"("phase":"main")", R"("phase":"grace")", R"("90000")", R"("0")",
                                  R"("120000")", R"("1250")", R"(["manual","schedule"])", "[]",
                                  R"("60000")", "null"}))},
            {"before", reply(200, example("restore-review.json"))},
            {"conflict", reply(409, example("failure-conflict.json"))},
            {"continued", reply(200, example("restore-continued.json"))},
            {"401", reply(401, example("failure-not-authorized.json"))},
            {"403", reply(403, example("failure-not-authorized.json"))},
            {"503", test::unavailable()},
            {"lost", TransportFailure{}}};
        const auto to = std::exchange(shell->server.restore.pending, {});
        if (!to || !replies.contains(name))
            return false;
        to(replies.value(name));
        return true;
    }
    // The session that the next sign-in opens.
    Q_INVOKABLE void account(int digit) {
        auto &peer = shell->server;
        peer.loginReplies = {test::loginAgain(char('0' + digit))};
        peer.restore.bearer = peer.signOutBearer = test::bearerAgain(char('0' + digit));
        peer.reviewBearer = peer.signOutBearer;
    }
    // Takes the window down, as the end of the program does, and names every one of these filled
    // inputs that kept its text.
    Q_INVOKABLE QStringList closeFilled(const QStringList &inputs) {
        kept_.clear();
        for (const auto &name : inputs) {
            auto *input = window()->findChild<QQuickItem *>(name);
            if (!input || input->property("text").toString().isEmpty())
                return {"not filled: " + name};
            kept_ << name;
            connect(input, SIGNAL(textChanged()), this, SLOT(noteText()));
        }
        close();
        return kept_;
    }
    // #1664: signing out; the statuses are those of SignOutPeer.
    Q_INVOKABLE int signOuts() const { return shell->server.signOuts; }
    Q_INVOKABLE bool signOutReply(int status) {
        return shell->server.answerSignOut(shell->server.signOutReply(status));
    }
    Q_INVOKABLE int roleOf(QQuickItem *item) const {
        return QAccessible::queryAccessibleInterface(item)->role();
    }
    // All reads sent so far, while each of the five routes has one waiting for its answer; else 0.
    Q_INVOKABLE int openReads() const {
        const auto &peer = shell->server;
        const bool all =
            peer.timerRead && peer.get.pending && peer.pending && peer.current && peer.linkPending;
        return !all ? 0
                    : peer.timerReads + peer.get.sent + reads() + peer.reads +
                          int(peer.linkCalls.size());
    }
    Q_INVOKABLE bool commandLate() const { return shell->server.commandLate; }
    // Answers the last request that each route cancelled, and counts them.
    Q_INVOKABLE int answerLate() {
        int found = 0;
        const auto answer = [&found](const auto &late, const HttpReply &reply) {
            if (late)
                late(reply);
            found += bool(late);
        };
        auto &peer = shell->server;
        answer(peer.timerLate, test::disposition("applied"));
        answer(peer.get.late, test::setupSample(true));
        answer(peer.postTrial.late, test::trialSample());
        answer(peer.late, test::progressExample(2));
        answer(peer.stale, test::providers());
        answer(peer.linkLate, test::linkStates("active 1"));
        return found;
    }
    Q_INVOKABLE QString describe(QQuickItem *item) const {
        auto *face = QAccessible::queryAccessibleInterface(item);
        return face ? face->text(QAccessible::Description) : QString();
    }

    Q_INVOKABLE QColor pixel(QQuickItem *item, double x, double y) {
        const auto image = window()->grabWindow();
        const auto at = item->mapToScene({x, y}).toPoint();
        return image.valid(at) ? image.pixelColor(at) : QColor();
    }
    // Pixels of exactly `color` in the visible part of the item.
    Q_INVOKABLE int pixels(QQuickItem *item, const QColor &color) {
        const auto image = window()->grabWindow();
        const auto area = visibleRect(item).toRect().intersected(image.rect());
        int found = 0;
        for (int y = area.top(); y <= area.bottom(); ++y)
            for (int x = area.left(); x <= area.right(); ++x)
                found += image.pixelColor(x, y).rgb() == color.rgb();
        return found;
    }
    // Everything the round item shows outside `share` of its radius.
    Q_INVOKABLE QString ringPrint(QQuickItem *item, double share) {
        const auto image = window()->grabWindow();
        const auto box = sceneRect(item);
        QCryptographicHash print(QCryptographicHash::Sha256);
        for (int y = int(box.top()); y < box.bottom(); ++y)
            for (int x = int(box.left()); x < box.right(); ++x)
                if (std::hypot(x - box.center().x(), y - box.center().y()) >
                        share * box.width() / 2 &&
                    image.valid(x, y))
                    print.addData(QByteArray::number(image.pixelColor(x, y).rgb(), 16));
        return QString::fromLatin1(print.result().toHex());
    }
    // problems() plus "drawn": every text whose ink really appears, at its whole width.
    Q_INVOKABLE QVariantMap survey(QQuickItem *root) {
        const auto image = window()->grabWindow();
        QStringList found, drawn;
        if (image.size() != window()->size())
            found << "device scale";
        inspect(root, image, found, &drawn);
        return {{"problems", found.join('\n')}, {"drawn", drawn}};
    }
    // Why one text cannot be read as a whole right now; empty when it can.
    Q_INVOKABLE QString look(QQuickItem *item) {
        const auto image = window()->grabWindow();
        QStringList found;
        if (image.size() != window()->size())
            found << "device scale";
        inspect(item, image, found);
        if (!inView(item))
            found << "out of view";
        if (!inked(image, item, surfaceIn(image, item)))
            found << "not drawn";
        return found.join('\n');
    }

  private:
    static QString digest(const QByteArray &bytes) {
        return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    }
    // Family, usWeightClass and the digests of these tables, all from the font file.
    static QStringList face(const QRawFont &font, const QList<const char *> &tables) {
        const auto os2 = font.fontTable("OS/2").leftJustified(6, '\0');
        QStringList found{font.familyName(),
                          QString::number(quint8(os2[4]) * 256 + quint8(os2[5]))};
        for (const auto *table : tables)
            found << digest(font.fontTable(table));
        return found;
    }
    bool savePicture(const QString &path) {
        const auto image = window()->grabWindow();
        return image.size() == window()->size() && image.save(path, "PNG");
    }
    // True once a pixel of the text's own colour stands out from `base`, its surface.
    bool inked(const QImage &image, const QQuickItem *item, const QColor &base) const {
        if (item->property("text").toString().isEmpty())
            return false;
        const auto ink = item->property("color").value<QColor>();
        const auto apart = [](const QColor &a, const QColor &b) {
            return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) +
                   std::abs(a.blue() - b.blue());
        };
        const auto area = visibleRect(item).toRect().intersected(image.rect());
        for (int y = area.top(); y <= area.bottom(); ++y)
            for (int x = area.left(); x <= area.right(); ++x)
                if (3 * apart(image.pixelColor(x, y), ink) < apart(ink, base))
                    return true;
        return false;
    }
    test::FakeServer &wire() const { return shell->server; }
    QQuickWindow *window() const {
        return qobject_cast<QQuickWindow *>(shell->engine.rootObjects().value(0));
    }
    // Runs while a request is out, the only time the window shows Connecting.
    void observePost() {
        postStatus_ = window()->property("statusLabel").toString();
        if (codeField_)
            codeMaskedOnPost_ = codeField_->property("echoMode").toInt() == 2; // Password
        if (postName_.isEmpty())
            return;
        postProblems_ = problems(window()->contentItem());
        if (!capture(std::exchange(postName_, {})))
            postProblems_ += "picture not saved";
    }

    static QRectF sceneRect(const QQuickItem *item) {
        return item->mapRectToScene({0, 0, item->width(), item->height()});
    }
    QRectF visibleRect(const QQuickItem *item) const {
        auto rect = sceneRect(item).intersected(QRectF({0, 0}, QSizeF(window()->size())));
        for (auto *up = item->parentItem(); up; up = up->parentItem())
            if (up->clip())
                rect = rect.intersected(sceneRect(up));
        return rect;
    }
    // The colour most pixels have. On a gradient the ink of a text can outnumber every single fill
    // colour; its surface is then the corner of its visible box with the lowest contrast to it.
    // Cut off only at the top or only at the bottom, the box counts without the two corners there.
    QColor surfaceIn(const QImage &image, const QQuickItem *item) const {
        const auto area = visibleRect(item).toRect().intersected(image.rect());
        QHash<QRgb, int> counts;
        QRgb most = 0;
        for (int y = area.top(); y <= area.bottom(); ++y)
            for (int x = area.left(); x <= area.right(); ++x) {
                const auto pixel = image.pixelColor(x, y).rgb();
                if (++counts[pixel] > counts.value(most))
                    most = pixel;
            }
        const auto ink = item->property("color").value<QColor>();
        if (!item->inherits("QQuickText") || ink.rgb() != most)
            return QColor(most);
        const auto whole = sceneRect(item).toRect();
        const bool above = area.top() > whole.top(), below = area.bottom() < whole.bottom();
        const int top = above && !below ? area.bottom() : area.top();
        const int bottom = below && !above ? area.top() : area.bottom();
        const QColor corners[]{
            image.pixelColor(area.left(), top), image.pixelColor(area.right(), top),
            image.pixelColor(area.left(), bottom), image.pixelColor(area.right(), bottom)};
        return *std::ranges::min_element(
            corners, {}, [&](const QColor &corner) { return contrast(corner, ink); });
    }
    // Relative luminance and contrast ratio of WCAG 2.
    static double luminance(const QColor &color) {
        const auto linear = [](double c) {
            return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) +
               0.0722 * linear(color.blueF());
    }
    static double contrast(const QColor &a, const QColor &b) {
        const auto [low, high] = std::minmax({luminance(a), luminance(b)});
        return (high + 0.05) / (low + 0.05);
    }
    void inspect(QQuickItem *item, const QImage &image, QStringList &found,
                 QStringList *drawn = nullptr) const {
        if (!item->isVisible())
            return;
        const bool label = item->inherits("QQuickText");
        const bool field = item->inherits("QQuickTextInput") || item->inherits("QQuickTextEdit");
        const auto text = item->property("text").toString();
        const auto seen = visibleRect(item);
        if ((label || field) && !text.isEmpty() && seen.width() >= 2 && seen.height() >= 6) {
            const auto color = [item](const char *name) {
                return item->property(name).value<QColor>();
            };
            const auto id = label ? text : "field " + item->objectName();
            double alpha = color("color").alphaF();
            for (auto *up = item; up; up = up->parentItem())
                alpha *= up->opacity();
            const auto base = surfaceIn(image, item);
            if (alpha < 1 || contrast(color("color"), base) < 4.5)
                found << "contrast: " + id;
            if (field && contrast(color("selectedTextColor"), color("selectionColor")) < 4.5)
                found << "selection contrast: " + id;
            const auto box = sceneRect(item);
            if (box.left() < 0 || box.right() > window()->width() + 1 ||
                (label && (item->property("truncated").toBool() ||
                           item->property("contentWidth").toDouble() > item->width() + 1)))
                found << "cut off: " + id;
            if (drawn && seen.width() >= item->width() - 1 && inked(image, item, base))
                *drawn << text;
        }
        for (auto *child : item->childItems())
            inspect(child, image, found, drawn);
    }

    Q_SLOT void noteText() {
        kept_.removeAll(sender()->objectName());
        if (!sender()->property("text").toString().isEmpty())
            kept_ << sender()->objectName();
    }

    QLocale usual_, outer_;
    QStringList kept_;
    QString postName_;
    QString postStatus_;
    QString postProblems_;
    QQuickItem *codeField_ = nullptr;
    bool codeMaskedOnPost_ = false;
};

// Supplies the application models as context properties: languageModel (detected en_US,
// nothing saved), appearanceModel (system light) and connectionModel, whose fake server answers
// negotiated-empty.json (A01). Models are created after the application exists.
class DesktopQuickSetup : public QObject {
    Q_OBJECT

  public:
    QStringList startupCaches;

  public slots:
    // F1 (#2049), before the first engine: a start whose second font is missing, then the usual
    // one. Each time the result, the program's font, the number of registered fonts and every
    // message.
    void applicationAvailable() {
        const auto now = [this](bool loaded) {
            startupFonts_ << QVariant(QVariantList{loaded, QGuiApplication::font().toString(),
                                                   OrbitScenario::registeredFonts(), messages_});
            messages_.clear();
        };
        qInfo("Font of the system: %s",
              qPrintable(QFontInfo(QGuiApplication::font()).family())); // for the record of the run
        now(false);
        const auto usual = qInstallMessageHandler(
            [](QtMsgType, const QMessageLogContext &, const QString &text) { messages_ << text; });
        now(useBuiltInFont(":/fonts/absent.ttf"));
        now(useBuiltInFont());
        qInstallMessageHandler(usual);
    }
    void qmlEngineAvailable(QQmlEngine *engine) {
        engine->rootContext()->setContextProperty("startupCaches", startupCaches);
        engine->rootContext()->setContextProperty("startupFonts", startupFonts_);
        language_ = std::make_unique<LanguageModel>(QStringLiteral("en_US"), std::nullopt);
        appearance_ = std::make_unique<AppearanceModel>(false);
        server_.replies = {test::negotiatedEmpty()};
        connection_ = std::make_unique<ConnectionModel>(
            server_, QStringList{}, RetryPolicy{std::chrono::milliseconds(1000), 2}, clock_);
        timerScenario_ = std::make_unique<TimerScenario>();
        engine->rootContext()->setContextProperty("milestoneScenario", &milestoneScenario_);
        engine->rootContext()->setContextProperty("orbit", &orbit_);
        engine->rootContext()->setContextProperty("timerScenario", timerScenario_.get());
        engine->rootContext()->setContextProperty("loginFixture", &loginFixture_);
        engine->rootContext()->setContextProperty("languageModel", language_.get());
        engine->rootContext()->setContextProperty("appearanceModel", appearance_.get());
        engine->rootContext()->setContextProperty("connectionModel", connection_.get());
    }

    void cleanupTestCase() {
        connection_.reset();
        appearance_.reset();
        language_.reset();
    }

  private:
    inline static QStringList messages_;
    QVariantList startupFonts_;
    test::FakeServer server_;
    test::FakeClock clock_;
    MilestoneScenario milestoneScenario_;
    OrbitScenario orbit_;
    LoginFixture loginFixture_;
    std::unique_ptr<TimerScenario> timerScenario_;
    std::unique_ptr<LanguageModel> language_;
    std::unique_ptr<AppearanceModel> appearance_;
    std::unique_ptr<ConnectionModel> connection_;
};

// S6 (#2045). The cache controls of Qt before any application exists: as they are, after the
// startup for Linux and for Windows from none set, and after that of this host, which then stays.
static QStringList startCaches() {
    const char *name = "QML_DISK_CACHE";
    const auto shader = Qt::AA_DisableShaderDiskCache;
    const auto now = [&] {
        return QStringLiteral("%1, %2").arg(qEnvironmentVariable(name, "unset"),
                                            QCoreApplication::testAttribute(shader) ? "no shaders"
                                                                                    : "shaders");
    };
    const bool set = qEnvironmentVariableIsSet(name),
               usual = QCoreApplication::testAttribute(shader);
    const auto value = qgetenv(name);
    QStringList seen{now()};
    qunsetenv(name);
    QCoreApplication::setAttribute(shader, false);
    for (const auto platform : {DesktopPlatform::Linux, DesktopPlatform::Windows})
        seen << (limitDiskCaches(platform) ? now() : "refused");
    set ? qputenv(name, value) : qunsetenv(name);
    QCoreApplication::setAttribute(shader, usual);
    return seen << (limitDiskCaches(nativePlatform) ? now() : "refused");
}

// QUICK_TEST_MAIN_WITH_SETUP with a choice of folder: SUBATHON_QUICK_TEST_FOLDER names one beside
// this file. A name without tests in it fails; it never falls back to the usual folder.
int main(int argc, char **argv) {
    QTEST_SET_MAIN_SOURCE_PATH
    const QString name =
        qEnvironmentVariable("SUBATHON_QUICK_TEST_FOLDER", QStringLiteral("desktop_client_qml"));
    const QDir folder(QStringLiteral(SUBATHON_QUICK_TEST_ROOT "/") + name);
    if (folder.entryList({QStringLiteral("tst_*.qml")}, QDir::Files).isEmpty()) {
        qCritical("SUBATHON_QUICK_TEST_FOLDER: no tests in '%s'", qPrintable(folder.path()));
        return 1;
    }
    DesktopQuickSetup setup;
    setup.startupCaches = startCaches();
    return quick_test_main_with_setup(argc, argv, "desktop_client_quick", qPrintable(folder.path()),
                                      &setup);
}
#include "desktop_client_quick_tests.moc"
