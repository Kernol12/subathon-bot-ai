// SPDX-License-Identifier: GPL-3.0-or-later
// #977: one method per row W01-W25 of the Twitch console (server/src/twitch_console.hpp, rows
// T1-T9; state-v1 §3 "Console authority", §7 "Console-begun attempts"); W26-W27 are #963 C2
// (twitch-management-audit-v1.md §4). Expected values come
// from the contract text, never from the code. Case table:
// build/evidence/977/author-85524ff3/case-table.md.
#include "support.hpp"
#include <QLocalServer>
#include <pty.h>
#include <sys/stat.h>
#include <termios.h>

using namespace twitch_console_test;

namespace {
// A clean exchange and validation of a broadcaster link as `synthetic-user` with `login`.
void script_link(Harness &h, const std::string &login = "synthetic_login") {
    h.http.reply(Endpoint::token, 200,
                 json({{"access_token", "\"at-1\""}, {"refresh_token", "\"rt-1\""}}));
    h.http.reply(Endpoint::validate, 200,
                 json({{"client_id", "\"synthetic-client-id\""},
                       {"login", "\"" + login + "\""},
                       {"scopes", "[\"chat:read\"]"},
                       {"user_id", "\"synthetic-user\""},
                       {"expires_in", "5011271"}}));
}
// The authorize reply's decoded query (empty unless it is one `authorize: ` line).
Params authorize_params(const QByteArray &reply) {
    const auto text = reply.toStdString();
    if (!text.starts_with("authorize: ") || !text.ends_with('\n') || text.find('?') == text.npos)
        return {};
    return decode_params(
        std::string_view(text).substr(text.find('?') + 1, text.size() - text.find('?') - 2));
}
const QByteArray validated = "validated\n";
const QByteArray busy = "busy\n";
const QByteArray unavailable = "unavailable\n";
const QByteArray absent_status = "application: absent\ncallback: configured\nbroadcaster: absent\n";
const QByteArray linked_status = "application: validated\ncallback: configured\n"
                                 "broadcaster: healthy\nlogin: synthetic_login\n";
const QByteArray status_req = "twitch-status\n";
const QByteArray link_req = "twitch-link\n";

QByteArray application_req(const QByteArray &id = client_id,
                           const QByteArray &secret = client_secret) {
    return "twitch-application\n" + id + "\n" + secret + "\n";
}
QByteArray url_of(const std::string &state, const QByteArray &extra = {}) {
    return QByteArray(cb_url) +
           "?code=synthetic-code&scope=chat%3Aread&state=" + QByteArray::fromStdString(state) +
           extra;
}
QByteArray complete_req(const QByteArray &url) { return "twitch-complete\n" + url + "\n"; }
// A begin through the console; the attempt's state, or "" when no authorize line came back.
std::string link(Rig &r) {
    return param(authorize_params(exchange(r.socket, link_req)), "state").value_or("");
}
bool same_fact(const AuditFact &f, Operation op, std::optional<GrantRole> role,
               AuditOutcome outcome) {
    return f.operation == op && f.principal_ref == "console-operator" &&
           f.decision_ref == "console-entitlement" && f.role == role && f.outcome == outcome;
}

QStringList captured;
QtMessageHandler previous = nullptr;
void capture(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    captured.append(message);
    if (previous)
        previous(type, context, message);
}
} // namespace

class TwitchConsole977 : public QObject {
    Q_OBJECT

  private slots:
    void initTestCase() { previous = qInstallMessageHandler(capture); }
    void cleanupTestCase() { qInstallMessageHandler(previous); }

    // Control: every whole-token comparison below is unequal to its near misses.
    void ctrl_whole_tokens() {
        const std::pair<QByteArray, QList<QByteArray>> probes[] = {
            {validated, {"validated", "validated\n\n", "Validated\n", "validated\r\n"}},
            {unavailable, {"unavailable", "unavailable\n\n", "Unavailable\n"}},
            {busy, {"busy", "Busy\n", "busy\r\n"}},
            {absent_status,
             {absent_status.chopped(1), absent_status + "\n",
              "application: absent\ncallback: configured\n"}},
            {"refused: unknown_state\n",
             {"refused: unknown_state", "refused: unknown-state\n", "refused:unknown_state\n"}},
            {"linked: synthetic_login\n", {"linked: synthetic_login", "linked: synthetic-login\n"}},
        };
        for (const auto &[token, misses] : probes)
            for (const auto &miss : misses)
                QVERIFY2(miss != token, miss.toHex().constData());
    }

    // W01 (T2; IE C2): a peer of another uid gets `unavailable` before any call.
    void W01_peer_uid_differs() {
        Rig ok;
        QCOMPARE(exchange(ok.socket, status_req), absent_status); // control
        Rig r({.server_uid = ::geteuid() + 1});
        QCOMPARE(exchange(r.socket, status_req), unavailable);
        QVERIFY(r.no_call());
        QVERIFY(!r.console->invocation_live());
    }
    // W02 (T1; IE C1): the socket folder must have no group or other access.
    void W02_folder_access() {
        Harness h;
        QTemporaryDir dir(QDir::homePath() + "/.t977-XXXXXX");
        need(dir.isValid(), "Folder");
        const auto listens = [&](const char *name, mode_t mode) {
            const auto folder = QFile::encodeName(dir.filePath(name));
            need(::mkdir(folder.constData(), 0700) == 0 && ::chmod(folder.constData(), mode) == 0,
                 "Socket folder made");
            tc::Console console(*h.auth, {dir.filePath(name) + "/c", ::geteuid(), {}});
            return console.listen();
        };
        QCOMPARE(listens("owner-only", 0700), true);
        QCOMPARE(listens("group", 0750), false);
        QCOMPARE(listens("other", 0705), false);
        need(Input(dir.filePath("file"), "x").fd >= 0, "A plain file");
        tc::Console on_file(*h.auth, {dir.filePath("file") + "/c", ::geteuid(), {}});
        QCOMPARE(on_file.listen(), false);
    }
    // W03 (T3, T5, T6; state §3 "Console authority"): first setup by console.
    void W03_application_first_setup() {
        Rig r;
        script_probe(r.h);
        QCOMPARE(exchange(r.socket, application_req()), validated);
        QCOMPARE(r.h.store.staged.size(), 1u);
        const auto &unit = r.h.store.staged[0];
        QVERIFY(!unit.authority.has_value());
        QCOMPARE(unit.guards.size(), 1u);
        QCOMPARE(unit.guards[0].first, Slot::application);
        QVERIFY(!unit.guards[0].second.has_value());
        QCOMPARE(unit.writes.size(), 1u);
        QCOMPARE(unit.writes[0].first, Slot::application);
        QVERIFY(unit.writes[0].second == application_bytes(client_id, client_secret));
        QCOMPARE(r.h.authority.current_calls + r.h.authority.unit_calls, 0);
        QCOMPARE(r.h.audit.facts.size(), 1u);
        QVERIFY(same_fact(r.h.audit.facts[0], Operation::configure_application, std::nullopt,
                          AuditOutcome::application_configured));
        QVERIFY(exchange(r.socket, status_req).startsWith("application: validated\n"));
    }
    // W04 (T3; state §3, §4 "Console caller"): a credential change needs no freshness.
    void W04_credential_change() {
        Rig r({.stored_app = true});
        script_probe(r.h);
        QCOMPARE(exchange(r.socket, application_req(client_id, "synthetic-client-secret-b")),
                 validated);
        QCOMPARE(r.h.store.staged.size(), 1u);
        const auto &unit = r.h.store.staged[0];
        QVERIFY(!unit.authority.has_value());
        QVERIFY(guard_value(unit, Slot::application) ==
                std::optional<Bytes>(application_bytes(client_id, client_secret)));
        QVERIFY(guard_value(unit, Slot::broadcaster) == std::optional<Bytes>());
        QVERIFY(guard_value(unit, Slot::bot) == std::optional<Bytes>());
        QCOMPARE(r.h.authority.current_calls + r.h.authority.unit_calls, 0);
        QCOMPARE(r.h.audit.facts.size(), 1u);
    }
    // W05 (T3): every invalid application request is refused with no call; 256 bytes pass.
    void W05_application_refusals_data() {
        QTest::addColumn<QByteArray>("request");
        QTest::addColumn<bool>("reaches");
        const QByteArray a256(256, 'a'), a257(257, 'a');
        QTest::newRow("empty_id") << application_req("", client_secret) << false;
        QTest::newRow("empty_secret") << application_req(client_id, "") << false;
        QTest::newRow("id_257") << application_req(a257, client_secret) << false;
        QTest::newRow("secret_257") << application_req(client_id, a257) << false;
        QTest::newRow("id_space") << application_req("synthetic client-id", client_secret) << false;
        QTest::newRow("secret_del") << application_req(client_id, "synthetic\x7f") << false;
        QTest::newRow("secret_cr") << application_req(client_id, "synthetic-secret\r") << false;
        QTest::newRow("fourth_line") << application_req() + "x\n" << false;
        QTest::newRow("control_256") << application_req(a256, a256) << true;
    }
    void W05_application_refusals() {
        QFETCH(QByteArray, request);
        QFETCH(bool, reaches);
        Rig r;
        script_probe(r.h, std::string(256, 'a'));
        const auto reply = exchange(r.socket, request);
        if (reaches) {
            QCOMPARE(reply, validated);
            QCOMPARE(r.h.store.staged.size(), 1u);
            return;
        }
        QCOMPARE(reply, unavailable);
        QVERIFY(r.no_call());
        QCOMPARE(exchange(r.socket, status_req), absent_status);
    }
    // W06 (T6; state §4 Callback URL): no callback configured.
    void W06_callback_unconfigured() {
        Rig r({.with_callback = false});
        script_probe(r.h);
        QCOMPARE(exchange(r.socket, application_req()),
                 QByteArray("refused: callback_unconfigured\n"));
        QVERIFY(r.h.http.seen.empty());
        QVERIFY(r.h.store.staged.empty());
    }
    // W07 (T3, T6; state §3, §7): the authorize link, once, to this invocation only.
    void W07_link() {
        Rig r({.stored_app = true});
        const auto reply = exchange(r.socket, link_req);
        QVERIFY(reply.startsWith("authorize: https://id.twitch.tv/oauth2/authorize?"));
        QCOMPARE(reply.count('\n'), 1);
        const auto query = authorize_params(reply);
        QCOMPARE(param(query, "client_id"), std::optional<std::string>(client_id));
        QCOMPARE(param(query, "redirect_uri"), std::optional<std::string>(cb_url));
        QCOMPARE(param(query, "state"), std::optional<std::string>(state_fe_url));
        QCOMPARE(r.h.authority.current_calls, 0);
        const auto status = exchange(r.socket, status_req);
        QVERIFY(!status.contains("authorize") && !status.contains(state_fe_url));
    }
    // W08 (T3): a link refusal or malformed link line begins no attempt.
    void W08_link_refusals_data() {
        QTest::addColumn<bool>("stored");
        QTest::addColumn<QByteArray>("request");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("app_absent")
            << false << link_req << QByteArray("refused: application_missing\n");
        QTest::newRow("extra_line") << true << link_req + "x\n" << unavailable;
        QTest::newRow("suffix") << true << QByteArray("twitch-linkx\n") << unavailable;
    }
    void W08_link_refusals() {
        QFETCH(bool, stored);
        QFETCH(QByteArray, request);
        QFETCH(QByteArray, expected);
        Rig r({.stored_app = stored});
        QCOMPARE(exchange(r.socket, request), expected);
        QVERIFY(r.h.states.issued.empty());
        QCOMPARE(exchange(r.socket, complete_req(url_of(state_fe_url))),
                 QByteArray("refused: unknown_state\n"));
    }
    // W09 (T3, T6; state §7 "Console-begun attempts"): the pasted URL completes the link.
    void W09_complete() {
        Rig r({.stored_app = true});
        const auto state = link(r);
        script_link(r.h);
        QCOMPARE(exchange(r.socket, complete_req(url_of(state))),
                 QByteArray("linked: synthetic_login\n"));
        QCOMPARE(r.h.http.count(Endpoint::token), 1);
        QCOMPARE(param(r.h.http.seen[0].form, "code"), std::optional<std::string>(code));
        QCOMPARE(r.h.store.staged.size(), 1u);
        QCOMPARE(r.h.store.staged[0].writes.at(0).first, Slot::broadcaster);
        QVERIFY(!r.h.store.staged[0].authority.has_value());
        QCOMPARE(r.h.authority.current_calls + r.h.authority.unit_calls, 0);
        QCOMPARE(r.h.audit.facts.size(), 1u);
        QVERIFY(same_fact(r.h.audit.facts[0], Operation::link_grant, GrantRole::broadcaster,
                          AuditOutcome::grant_linked));
        QCOMPARE(exchange(r.socket, status_req), linked_status);
    }
    // W10 (T3): an invalid pasted URL calls nothing and the attempt stays pending.
    void W10_complete_refusals_data() {
        QTest::addColumn<int>("kind");
        QTest::newRow("no_question") << 0;
        QTest::newRow("empty") << 1;
        QTest::newRow("over_limit") << 2;
        QTest::newRow("space") << 3;
        QTest::newRow("extra_line") << 4;
        QTest::newRow("control_at_limit") << 5;
    }
    void W10_complete_refusals() {
        QFETCH(int, kind);
        Rig r({.stored_app = true});
        const auto state = link(r);
        const auto url = url_of(state);
        const auto padded = [&](qsizetype size) {
            return url + "&pad=" + QByteArray(size - url.size() - 5, 'a');
        };
        const QByteArray requests[] = {
            complete_req(QByteArray(cb_url) + "code=synthetic-code&state=" + state.c_str()),
            complete_req(""),
            complete_req(padded(qsizetype(tc::url_limit) + 1)),
            complete_req(url_of(state, "&x=a b")),
            complete_req(url) + "x\n",
            complete_req(padded(qsizetype(tc::url_limit))),
        };
        const auto reply = exchange(r.socket, requests[kind]);
        QCOMPARE(reply, kind == 5 ? QByteArray("refused: resource_limit\n") : unavailable);
        QVERIFY(r.h.http.seen.empty());
        script_link(r.h);
        QCOMPARE(exchange(r.socket, complete_req(url)), QByteArray("linked: synthetic_login\n"));
    }
    // W11 (T3): the query ends before a fragment.
    void W11_fragment() {
        Rig r({.stored_app = true});
        const auto state = link(r);
        script_link(r.h);
        QCOMPARE(exchange(r.socket, complete_req(url_of(state, "#synthetic-fragment"))),
                 QByteArray("linked: synthetic_login\n"));
        QCOMPARE(param(r.h.http.seen[0].form, "code"), std::optional<std::string>(code));
    }
    // W12 (T6; state §7 steps 4 and 8): refusal names as reply lines.
    void W12_refusal_names() {
        Rig r({.stored_app = true});
        QCOMPARE(exchange(r.socket, complete_req(url_of("synthetic-state"))),
                 QByteArray("refused: unknown_state\n"));
        const auto state = link(r);
        QCOMPARE(exchange(r.socket, complete_req(QByteArray(cb_url) +
                                                 "?error=access_denied&state=" + state.c_str())),
                 QByteArray("refused: authorization_not_completed\n"));
        QVERIFY(r.h.http.seen.empty());
    }
    // W13 (state §7 step 10): a session-begun attempt keeps its AuthorityPort check.
    void W13_session_attempt() {
        Rig r({.stored_app = true});
        r.h.authority.sessions["S1"] = {"acct-1", true, true, {{Operation::link_grant, 1}}};
        const auto url = r.h.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                       AuthorizationIntent::link, context(true));
        need(std::holds_alternative<std::string>(url), "Session begin");
        const auto before = r.h.authority.current_calls;
        r.h.authority.sessions.clear();
        QCOMPARE(exchange(r.socket, complete_req(url_of(state_fe_url))),
                 QByteArray("refused: denied\n"));
        QCOMPARE(r.h.authority.current_calls, before + 1);
        QCOMPARE(r.h.http.count(Endpoint::token), 0);
    }
    // W14 (T3; #1303): cut and unknown lines call nothing.
    void W14_cut_lines_data() {
        QTest::addColumn<QByteArray>("request");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("bot_link") << QByteArray("twitch-bot-link\n") << unavailable;
        QTest::newRow("sign_in") << QByteArray("twitch-sign-in\n") << unavailable;
        QTest::newRow("disconnect") << QByteArray("twitch-disconnect\n") << unavailable;
        QTest::newRow("upper") << QByteArray("TWITCH-LINK\n") << unavailable;
        QTest::newRow("control_status") << status_req << absent_status;
    }
    void W14_cut_lines() {
        QFETCH(QByteArray, request);
        QFETCH(QByteArray, expected);
        Rig r({.stored_app = false});
        QCOMPARE(exchange(r.socket, request), expected);
        QVERIFY(r.no_call());
        QVERIFY(r.h.states.issued.empty());
    }
    // W15 (T6): the status lines.
    void W15_status() {
        Rig r;
        QCOMPARE(exchange(r.socket, status_req), absent_status);
        Rig none({.with_callback = false});
        QCOMPARE(exchange(none.socket, status_req),
                 QByteArray("application: absent\ncallback: unconfigured\nbroadcaster: absent\n"));
        Rig early({.start = false});
        QVERIFY(exchange(early.socket, status_req)
                    .startsWith("application: unknown\ncallback: configured\nbroadcaster: "));
    }
    // W16 (T4): one live invocation; a second entitled connection is `busy`.
    void W16_busy() {
        Rig r;
        QLocalSocket first;
        QByteArray got;
        QObject::connect(&first, &QLocalSocket::readyRead, [&] { got += first.readAll(); });
        first.connectToServer(r.socket);
        need(first.waitForConnected(timeout), "First connects");
        QVERIFY(QTest::qWaitFor([&] { return r.console->invocation_live(); }, timeout));
        QCOMPARE(exchange(r.socket, status_req), busy);
        first.write(status_req);
        QVERIFY(QTest::qWaitFor([&] { return first.state() == QLocalSocket::UnconnectedState; },
                                timeout));
        QCOMPARE(got, absent_status);
    }
    // W17 (T4): an incomplete request ends at the deadline or the peer's close, with no call.
    void W17_deadline_and_close() {
        Rig r({.deadline_ms = 300});
        QCOMPARE(exchange(r.socket, status_req), absent_status); // control: in time
        QCOMPARE(exchange(r.socket, "twitch-application\nsynthetic-client-id\n"), unavailable);
        QVERIFY(r.no_call());
        QLocalSocket s;
        s.connectToServer(r.socket);
        need(s.waitForConnected(timeout), "Client connects");
        QVERIFY(QTest::qWaitFor([&] { return r.console->invocation_live(); }, timeout));
        s.write("twitch-application\n");
        (void)s.waitForBytesWritten(timeout);
        s.abort();
        QVERIFY(QTest::qWaitFor([&] { return !r.console->invocation_live(); }, timeout));
        QVERIFY(r.no_call());
    }
    // W18 (T4): a peer gone during the call; the link stands and no reply is written.
    void W18_disconnect_during_call() {
        Rig r({.stored_app = true});
        const auto state = link(r);
        script_link(r.h);
        QLocalSocket *client = nullptr;
        r.h.http.on_exchange = [&client](const HttpRequest &) {
            if (client)
                client->abort();
        };
        QCOMPARE(exchange(r.socket, complete_req(url_of(state)), &client), QByteArray());
        r.h.http.on_exchange = nullptr;
        QVERIFY(QTest::qWaitFor([&] { return !r.console->invocation_live(); }, timeout));
        QCOMPARE(r.h.audit.facts.size(), 1u);
        QCOMPARE(exchange(r.socket, status_req), linked_status);
    }
    // W19 (T5, T7; 977.6): no secret or code in any reply, Qt message or audit fact.
    void W19_no_leak() {
        Rig r;
        script_probe(r.h);
        QCOMPARE(exchange(r.socket, application_req()), validated);
        const auto state = link(r);
        script_link(r.h);
        QCOMPARE(exchange(r.socket, complete_req(url_of(state))),
                 QByteArray("linked: synthetic_login\n"));
        // Controls: the secret reached the stored record and the code reached the exchange.
        QVERIFY(QByteArray::fromStdString(text_of(r.h.store.staged.at(0).writes.at(0).second))
                    .contains(client_secret));
        QCOMPARE(param(r.h.http.seen.at(2).form, "code"), std::optional<std::string>(code));
        const QList<QByteArray> secrets{client_secret, code};
        for (const auto &secret : secrets) {
            for (qsizetype i = 0; i < captured.size(); ++i)
                QVERIFY2(!captured.at(i).toLatin1().contains(secret), qPrintable(captured.at(i)));
            for (qsizetype i = 0; i < replies.size(); ++i)
                QVERIFY2(!replies.at(i).contains(secret), replies.at(i).constData());
            for (const auto &fact : r.h.audit.facts)
                QVERIFY(!QByteArray::fromStdString(fact.principal_ref + fact.decision_ref)
                             .contains(secret));
        }
    }
    // W20 (T8): the CLI reads the pair from its input.
    void W20_cli_application() {
        Rig r;
        script_probe(r.h);
        const Input in(r.dir.filePath("in"), "synthetic-client-id\nsynthetic-client-secret\n");
        const auto run = run_cli(r.socket, tc::Command::application, in.fd);
        QCOMPARE(run.out, validated);
        QCOMPARE(run.status, 0);
        QVERIFY(r.h.store.staged.at(0).writes.at(0).second ==
                application_bytes(client_id, client_secret));
    }
    // W21 (T8): input above a bound is refused locally without connecting.
    void W21_cli_over_bound_data() {
        QTest::addColumn<int>("command");
        QTest::addColumn<QByteArray>("input");
        QTest::addColumn<bool>("connects");
        QTest::newRow("secret_257") << int(tc::Command::application)
                                    << "synthetic-client-id\n" + QByteArray(257, 'a') + "\n"
                                    << false;
        QTest::newRow("url_over") << int(tc::Command::complete)
                                  << QByteArray(qsizetype(tc::url_limit) + 1, 'a') + "\n"
                                  << false;
        QTest::newRow("control_256") << int(tc::Command::application)
                                     << "synthetic-client-id\n" + QByteArray(256, 'a') + "\n"
                                     << true;
    }
    void W21_cli_over_bound() {
        QFETCH(int, command);
        QFETCH(QByteArray, input);
        QFETCH(bool, connects);
        QTemporaryDir dir(QDir::homePath() + "/.t977-XXXXXX");
        QLocalServer listener;
        need(dir.isValid() && listener.listen(dir.filePath("c")), "Listener");
        const Input in(dir.filePath("in"), input);
        bool connected = false;
        const auto run = run_cli(dir.filePath("c"), tc::Command(command), in.fd, [&] {
            connected = listener.waitForNewConnection(connects ? timeout : 300);
            if (connected)
                listener.nextPendingConnection()->abort();
        });
        QCOMPARE(connected, connects);
        QCOMPARE(run.out, unavailable);
        QCOMPARE(run.status, 1);
    }
    // W22 (T8; DR note): echo is off on a terminal while the pasted URL is read.
    void W22_cli_echo_off() {
        Rig r({.stored_app = true});
        const auto url = url_of(link(r)) + "\n";
        script_link(r.h);
        int master = -1, slave = -1;
        need(::openpty(&master, &slave, nullptr, nullptr, nullptr) == 0, "Pseudo-terminal");
        termios mode{};
        need(::tcgetattr(slave, &mode) == 0, "Terminal mode read");
        mode.c_lflag |= ECHO | ICANON;
        need(::tcsetattr(slave, TCSANOW, &mode) == 0, "Echo on before the CLI");
        bool echo_off = false;
        const auto run = run_cli(r.socket, tc::Command::complete, slave, [&] {
            echo_off = QTest::qWaitFor(
                [&] {
                    termios now{};
                    return ::tcgetattr(slave, &now) == 0 && (now.c_lflag & ECHO) == 0;
                },
                5000);
            need(::write(master, url.constData(), url.size()) == url.size(), "Line typed");
        });
        QVERIFY(echo_off);
        termios after{};
        QVERIFY(::tcgetattr(slave, &after) == 0 && (after.c_lflag & ECHO) != 0);
        QCOMPARE(run.out, QByteArray("linked: synthetic_login\n"));
        QCOMPARE(run.status, 0);
        QByteArray shown(16384, '\0');
        (void)::fcntl(master, F_SETFL, O_NONBLOCK);
        const auto n = ::read(master, shown.data(), shown.size());
        shown.resize(n > 0 ? n : 0);
        QVERIFY(!shown.contains(code));
        ::close(slave);
        ::close(master);
    }
    // W23 (T8): status and link read no input; a refusal exits 1.
    void W23_cli_status_and_refusal() {
        Rig r;
        const Input in(r.dir.filePath("in"), "synthetic-unread\n");
        const auto status = run_cli(r.socket, tc::Command::status, in.fd);
        QCOMPARE(status.out, absent_status);
        QCOMPARE(status.status, 0);
        const auto refused = run_cli(r.socket, tc::Command::link, in.fd);
        QCOMPARE(refused.out, QByteArray("refused: application_missing\n"));
        QCOMPARE(refused.status, 1);
    }
    // W24 (T8): a reply with a control byte or without its final LF prints `unavailable`.
    void W24_cli_bad_reply_data() {
        QTest::addColumn<QByteArray>("reply");
        QTest::addColumn<QByteArray>("printed");
        QTest::newRow("control_byte") << QByteArray("linked: a\x01\n") << unavailable;
        QTest::newRow("no_final_lf") << QByteArray("linked: a") << unavailable;
        QTest::newRow("control_clean") << QByteArray("linked: a\n") << QByteArray("linked: a\n");
    }
    void W24_cli_bad_reply() {
        QFETCH(QByteArray, reply);
        QFETCH(QByteArray, printed);
        QTemporaryDir dir(QDir::homePath() + "/.t977-XXXXXX");
        QLocalServer listener;
        need(dir.isValid() && listener.listen(dir.filePath("c")), "Listener");
        const Input in(dir.filePath("in"), "");
        bool connected = false;
        const auto run = run_cli(dir.filePath("c"), tc::Command::status, in.fd, [&] {
            connected = listener.waitForNewConnection(5000);
            if (!connected)
                return;
            auto *s = listener.nextPendingConnection();
            (void)QTest::qWaitFor([s] { return s->bytesAvailable() > 0; }, timeout);
            s->write(reply);
            (void)s->waitForBytesWritten(timeout);
            s->disconnectFromServer();
        });
        QVERIFY(connected);
        QCOMPARE(run.out, printed);
        QCOMPARE(run.status, printed == unavailable ? 1 : 0);
    }
    // W25 (T6): a login byte outside 0x21-0x7E prints as `?`.
    void W25_login_bytes() {
        Rig r({.stored_app = true});
        const auto state = link(r);
        script_link(r.h, "synthetic login");
        QCOMPARE(exchange(r.socket, complete_req(url_of(state))),
                 QByteArray("linked: synthetic?login\n"));
    }
    // #963 C2 (twitch-management-audit-v1.md §4 table; 963.4 point 1): console setup and change
    // stage ConsoleUnit{configure_application, none} with no intent through stage_management,
    // never stage().
    void W26_console_application_uses_stage_management_data() {
        QTest::addColumn<bool>("stored");
        QTest::newRow("first_setup") << false;
        QTest::newRow("credential_change") << true;
    }
    void W26_console_application_uses_stage_management() {
        QFETCH(bool, stored);
        Rig r({.stored_app = stored});
        script_probe(r.h);
        QCOMPARE(exchange(r.socket, application_req(client_id, stored ? "synthetic-client-secret-b"
                                                                      : client_secret)),
                 validated);
        QCOMPARE(r.h.store.management_calls, 1);
        QCOMPARE(r.h.store.stage_calls, 0);
        QCOMPARE(r.h.store.staged.size(), 1u);
        QVERIFY(console_unit(r.h.store.staged[0], Operation::configure_application, std::nullopt,
                             std::nullopt));
        QCOMPARE(r.h.audit.facts.size(), 1u);
    }
    // #963 C2: a console-begun link stages ConsoleUnit{link_grant, broadcaster} with the recorded
    // intent link through stage_management, never stage().
    void W27_console_link_uses_stage_management() {
        Rig r({.stored_app = true});
        const auto state = link(r);
        QCOMPARE(r.h.store.management_calls, 0); // begin stages nothing
        script_link(r.h);
        QCOMPARE(exchange(r.socket, complete_req(url_of(state))),
                 QByteArray("linked: synthetic_login\n"));
        QCOMPARE(r.h.store.management_calls, 1);
        QCOMPARE(r.h.store.stage_calls, 0);
        QCOMPARE(r.h.store.staged.size(), 1u);
        QVERIFY(console_unit(r.h.store.staged[0], Operation::link_grant, GrantRole::broadcaster,
                             AuthorizationIntent::link));
        QCOMPARE(r.h.audit.facts.size(), 1u);
    }

    // W28 (#1657, state §7 "Completion with a caller"): no session completes an attempt of the
    // console or reads that it waits. The console still completes it.
    void W28_session_completes_no_console_attempt() {
        Rig r({.stored_app = true});
        const auto state = link(r);
        QVERIFY(!state.empty());
        QCOMPARE(r.h.auth->attempt(GrantRole::broadcaster), AttemptState::none);
        const auto query = url_of(state).toStdString();
        for (const auto &caller : {binding(), SessionBinding{}})
            QVERIFY(refused_with(
                r.h.auth->complete_callback(caller, {query.substr(query.find('?') + 1)}),
                Refusal::unknown_state));
        QCOMPARE(r.h.http.count(Endpoint::token), 0);
        script_link(r.h);
        QCOMPARE(exchange(r.socket, complete_req(url_of(state))),
                 QByteArray("linked: synthetic_login\n"));
    }

  private:
    static std::optional<Bytes> guard_value(const FakeStore::Staged &unit, Slot slot) {
        for (const auto &[s, bytes] : unit.guards)
            if (s == slot)
                return bytes;
        return Bytes{0xFF}; // no guard for the slot: unequal to every expectation
    }
};

QTEST_GUILESS_MAIN(TwitchConsole977)
#include "console_tests.moc"
