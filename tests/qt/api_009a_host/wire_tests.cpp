// SPDX-License-Identifier: GPL-3.0-or-later
// #1467 wire rows A10a, B01/B02 (composition part), D02, D04, D06, D07 and D13
// (case-table-map.md): well-formed HTTP/1.1 over loopback to the composed program. Expected
// bytes come from bounded-http-foundation-v1 §5 (BF), http-api-v1 (H), http-api-owner-setup-v1
// (OS), identity-enrollment-v1 (IE), combined_permissions.hpp (#1465) and 1467.3. One process
// per row.
#include "fixture.hpp"

#include <QFile>
#include <subathon/server/testing/api_host_observers.hpp>

using namespace api009ahost;
namespace {
std::string negotiate(std::string_view target, std::string_view offer, std::string_view required) {
    const std::string body = R"({"supported_versions":[")" + std::string(offer) +
                             R"("],"required_capabilities":[)" + std::string(required) + "]}";
    return post(target, body, false);
}
// BF §5 public-profile 200 with no_store, json and nosniff.
std::string ok_json(std::string_view body) {
    return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
           "\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: application/json\r\n"
           "X-Content-Type-Options: nosniff\r\n\r\n" +
           std::string(body);
}
QByteArray bytes_of(const Exchange &e) { return QByteArray::fromStdString(e.bytes); }
constexpr auto provisioned = "owner_permissions_provisioned"sv;
const QString provisioned_count = "SELECT count(*) FROM subathon_identity_security_audit WHERE "
                                  "category='owner_permissions_provisioned'";
} // namespace

class Api009aWireTests : public QObject {
    Q_OBJECT
  private slots:
    // A10a (1467.3 Q2; BF l.1116-1118): without edge facts the program serves with the named
    // reason and the network AUTH paths are no routes: the listener's fixed 400, no account.
    void A10a_no_edge_auth_not_routes() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        QCOMPARE(r.served->second, std::string("auth.unavailable"));
        const std::string code(26, '0');
        QCOMPARE(bytes_of(r.send(post(setup_path, setup_body(code, "streamer"), false))),
                 QByteArray(fixed_400.data(), qsizetype(fixed_400.size())));
        QCOMPARE(bytes_of(r.send(post(login_path, login_body(), false))),
                 QByteArray(fixed_400.data(), qsizetype(fixed_400.size())));
        QCOMPARE(r.count("subathon_accounts"), qint64(0));
    }
    // D02a (IE U2, E1; OS l.146): a stored key `streamer` and input `Streamer` fold equal: the
    // selection refuses 503/unavailable, the code stays current and nothing is written.
    void D02a_m1_collision_refused() {
        Stack r;
        r.launch(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        r.exec("INSERT INTO subathon_accounts VALUES(X'49',X'78',1,X'65',X'72')");
        r.exec("INSERT INTO subathon_identity_directory VALUES(X'49',X'73747265616d6572',1,"
               "X'78',X'62',X'72')");
        const auto code = Stack::code_of(r.console().second);
        QVERIFY(!code.empty());
        const auto digest = r.value("SELECT code_digest FROM subathon_identity_enrollment_control");
        QCOMPARE(bytes_of(r.send(post(setup_path, setup_body(code, "Streamer")))),
                 QByteArray::fromStdString(unavailable));
        QCOMPARE(r.value("SELECT code_digest FROM subathon_identity_enrollment_control"), digest);
        QCOMPARE(r.count("subathon_identity_directory"), qint64(1));
        QCOMPARE(r.count("subathon_accounts"), qint64(1));
        QCOMPARE(r.count("subathon_identity_recovery_sets"), qint64(0));
        QCOMPARE(r.audit("initial_owner_enrolled"), qint64(0));
    }
    // D02b (OS S01; IE E01, T5): the non-colliding control enrolls the owner: 200 with eight
    // codes, bootstrap closed, key `streamer`, one audit row, bootstrap head revision 1.
    void D02b_m1_control_enrolls() {
        Stack r;
        r.launch(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        const auto code = Stack::code_of(r.console().second);
        QVERIFY(!code.empty());
        const auto e = r.send(post(setup_path, setup_body(code, "streamer")));
        QCOMPARE(status_line(e), std::string("HTTP/1.1 200 OK"));
        const auto m =
            QRegularExpression(
                R"(^\{"recovery_codes":\[("[0-9A-HJKMNP-TV-Z]{26}",){7}"[0-9A-HJKMNP-TV-Z]{26}"\]\}$)")
                .match(QString::fromStdString(payload(e)));
        QVERIFY2(m.hasMatch(), payload(e).c_str());
        QCOMPARE(r.value("SELECT bootstrap FROM subathon_identity_enrollment_control"),
                 QVariant(1));
        QCOMPARE(r.value("SELECT CAST(username_key AS TEXT) FROM subathon_identity_directory"),
                 QVariant(QString("streamer")));
        QCOMPARE(r.audit("initial_owner_enrolled"), qint64(1));
        QCOMPARE(r.head(), be(1));
    }
    // B01a (ES A; 1467.3 Q3; combined_permissions.hpp l.41-58): the owner's first committed
    // login grants once (head 4, one T5 row), enqueued before the reply is handed on: a work
    // queued on receipt of the 200 already sees the committed T5 row.
    void B01a_first_login_grants_once() {
        Stack r;
        r.launch(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.enroll());
        QCOMPARE(status_line(r.login()), std::string("HTTP/1.1 200 OK"));
        QCOMPARE(r.through_writer(provisioned_count), std::optional<qint64>(1));
        QCOMPARE(r.head(), be(4));
        QCOMPARE(r.audit(provisioned), qint64(1));
    }
    // B01b (1467.3 Q3: already_provisioned is silent): a second owner login grants nothing
    // more and logs nothing.
    void B01b_second_login_silent() {
        Stack r;
        r.launch(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.enroll());
        QCOMPARE(status_line(r.login()), std::string("HTTP/1.1 200 OK"));
        QCOMPARE(r.through_writer(provisioned_count), std::optional<qint64>(1));
        messages().clear();
        QCOMPARE(status_line(r.login()), std::string("HTTP/1.1 200 OK"));
        QCOMPARE(r.through_writer(provisioned_count), std::optional<qint64>(1));
        QCOMPARE(r.head(), be(4));
        QVERIFY(!logged("permissions.provision_refused"));
    }
    // B02a (1467.3 Q3: no restore after T5; 1113.1): a later change of the graph is not undone
    // or re-granted by the next owner login.
    void B02a_no_restore_after_t5() {
        Stack r;
        r.launch(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.enroll());
        QCOMPARE(status_line(r.login()), std::string("HTTP/1.1 200 OK"));
        QCOMPARE(r.through_writer(provisioned_count), std::optional<qint64>(1));
        r.exec("UPDATE subathon_permission_head SET revision=X'0000000000000005'");
        QCOMPARE(status_line(r.login()), std::string("HTTP/1.1 200 OK"));
        QCOMPARE(r.through_writer(provisioned_count), std::optional<qint64>(1));
        QCOMPARE(r.head(), be(5));
    }
    // B02b (1467.3 Q3; combined_permissions.hpp l.43 "pristine reference head 1"): a refused
    // grant is logged and changes nothing; the next owner login on a pristine head grants.
    void B02b_refusal_logged_then_retried() {
        Stack r;
        r.launch(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.enroll());
        r.exec("UPDATE subathon_permission_head SET revision=X'0000000000000002'");
        messages().clear();
        QCOMPARE(status_line(r.login()), std::string("HTTP/1.1 200 OK"));
        QCOMPARE(r.through_writer(provisioned_count), std::optional<qint64>(0));
        QVERIFY(logged("permissions.provision_refused"));
        QCOMPARE(r.head(), be(2));
        r.exec("UPDATE subathon_permission_head SET revision=X'0000000000000001'");
        QCOMPARE(status_line(r.login()), std::string("HTTP/1.1 200 OK"));
        QCOMPARE(r.through_writer(provisioned_count), std::optional<qint64>(1));
        QCOMPARE(r.head(), be(4));
    }
    // D04a (245.1 R606-4): one elapsed source: the Host's is the native profile's.
    void D04a_one_elapsed_source() {
        Stack r;
        r.launch(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        const auto id = hooks::HostAccess::elapsed_identity(*r.serving->host());
        QVERIFY(id.host != nullptr);
        QCOMPARE(id.profile, id.host);
    }
    // D04b (TB §3, G4; 1467.3): edge facts without a usable edge identity cannot register the
    // budget: startup fails closed instead of serving AUTH without trusted timing.
    void D04b_missing_timing_fails_closed() {
        Stack r;
        auto d = r.deployment(true);
        d.edge->edge = {0, 0, 0};
        r.launch(std::move(d));
        QVERIFY(r.served.has_value());
        QCOMPARE(r.served->first, Serve::refused);
        QCOMPARE(r.served->second, std::string("auth.budget_unavailable"));
        QCOMPARE(r.startup->status, Status::unavailable);
        QVERIFY(!r.serving->endpoints());
    }
    // D06a (H l.85, l.114, A04): without edge facts the timer family is not advertised (#1468
    // advertises it with the AUTH families, D06d), so a required timer family is 422.
    void D06a_required_disabled_family_422() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        QCOMPARE(bytes_of(r.send(
                     negotiate("/api/v1/negotiate", "api.v1", R"("api.timer-lifecycle.v1")"))),
                 QByteArray::fromStdString(
                     failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                             "X-Subathon-Upgrade: compatible-client-or-server\r\n")));
    }
    // D06b (H A01; 1467.3 Q2): without edge facts nothing is advertised.
    void D06b_no_edge_advertises_none() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        QCOMPARE(bytes_of(r.send(negotiate("/api/v1/negotiate", "api.v1", ""))),
                 QByteArray::fromStdString(
                     ok_json(R"({"selected_version":"api.v1","capabilities":[]})")));
        QVERIFY(r.serving->advertised().empty());
    }
    // D06c (560.2/.4: reference.v1 off): its negotiate path is no route: the fixed 400.
    void D06c_reference_negotiate_not_a_route() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        QCOMPARE(bytes_of(r.send(negotiate("/api/reference/v1/negotiate", "reference.v1", ""))),
                 QByteArray(fixed_400.data(), qsizetype(fixed_400.size())));
    }
    // D06d (H §6 registry order; 1280.7 Q6; #1468, 1468.2 Q3): with edge facts the progress, timer
    // and two AUTH families, in registry order.
    void D06d_edge_advertises_auth() {
        Stack r;
        r.launch(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        const std::vector<std::string> four{
            "api.milestone-progress.v1",  "api.timer-lifecycle.v1",
            "api.owner-setup.v1",         "api.login.v1",
            "api.setup-status.v1",        "api.setup-trial.v1",
            "api.provider-status.v1",     "api.overlay-links.v1",
            "api.twitch-setup.v1",        "api.streamelements-setup.v1",
            "api.contribution-review.v1", "api.setup-time.v1",
            "api.setup-rules.v1",         "api.milestone-details.v1",
            "api.setup-milestones.v1",    "api.backup-status.v1",
            "api.backup-settings.v1",     "api.backup-now.v1",
            "api.timer-adjustment.v1",    "api.credited-support.v1",
            "api.timer-debt.v1"};
        QCOMPARE(
            bytes_of(r.send(negotiate("/api/v1/negotiate", "api.v1", ""))),
            QByteArray::fromStdString(ok_json(
                R"({"selected_version":"api.v1","capabilities":["api.milestone-progress.v1",)"
                R"("api.timer-lifecycle.v1","api.owner-setup.v1",)"
                R"("api.login.v1","api.setup-status.v1","api.setup-trial.v1",)"
                R"("api.provider-status.v1","api.overlay-links.v1","api.twitch-setup.v1","api.streamelements-setup.v1","api.contribution-review.v1","api.setup-time.v1","api.setup-rules.v1","api.milestone-details.v1","api.setup-milestones.v1","api.backup-status.v1","api.backup-settings.v1","api.backup-now.v1","api.timer-adjustment.v1","api.credited-support.v1","api.timer-debt.v1"]})")));
        QCOMPARE(r.serving->advertised(), four);
        // http-api-login-v1 §1 (1573.5): not served until #1445, so an unknown path.
        QCOMPARE(bytes_of(r.send(post("/api/v1/reauthenticate", "{}"))),
                 QByteArray(fixed_400.data(), qsizetype(fixed_400.size())));
    }
    // D07 (284.2; overlay_assets.hpp D10): both tracked pages, without credentials, byte for
    // byte. The missing-page 503 stays API-004's (case-table-map.md).
    void D07_overlay_pages_served() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        for (const auto *name : {"timer", "progress"}) {
            QFile page(QString(API_009A_HOST_PAGES) + "/" + name + ".html");
            QVERIFY(page.open(QIODevice::ReadOnly));
            const auto body = page.readAll().toStdString();
            const auto got = r.send("GET /overlay/" + std::string(name) +
                                    " HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
            QCOMPARE(bytes_of(got),
                     QByteArray::fromStdString(
                         "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
                         "\r\nConnection: close\r\nCache-Control: no-store\r\n"
                         "Content-Type: text/html; charset=utf-8\r\n"
                         "X-Content-Type-Options: nosniff\r\n\r\n" +
                         body));
        }
    }
    // D13a (1467.3 Q5): each internal POST path has no state effect and no reply payload.
    void D13a_internal_paths_inert() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        const auto before = r.snapshot();
        for (const auto *path : {"diagnostic", "installation", "credential", "account"}) {
            const auto e = r.send("POST /api-host/" + std::string(path) +
                                  " HTTP/1.1\r\nHost: localhost\r\nX-Host-Correlation: 0a\r\n"
                                  "Content-Length: 1\r\nConnection: close\r\n\r\nx");
            QVERIFY2(payload(e).empty(), path);
        }
        QCOMPARE(r.through_writer("SELECT 1"), std::optional<qint64>(1));
        QVERIFY(r.snapshot() == before);
    }
    // D13b (1467.3 Q5): /api-host/ws gives no usable client session: after any upgrade a
    // client command record is answered by no data frame.
    void D13b_ws_no_client_session() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        auto o = std::make_unique<int>(::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0));
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(r.port());
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        QVERIFY(!::connect(*o, reinterpret_cast<sockaddr *>(&a), sizeof(a)));
        const std::string upgrade = "GET /api-host/ws HTTP/1.1\r\nHost: localhost\r\n"
                                    "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                                    "Sec-WebSocket-Key: AAAAAAAAAAAAAAAAAAAAAA==\r\n"
                                    "Sec-WebSocket-Version: 13\r\n\r\n";
        // One masked binary frame (mask 0): correlation 1, RouteId diagnostic (0), body `x`.
        const std::string frame("\x82\x83\0\0\0\0\x01\x00x", 9);
        std::string got;
        const auto pump = [&](int ms) {
            (void)QTest::qWaitFor(
                [&] {
                    std::array<char, 4096> b{};
                    pollfd p{*o, POLLIN, 0};
                    while (::poll(&p, 1, 0) == 1) {
                        const auto n = ::recv(*o, b.data(), b.size(), 0);
                        if (n <= 0)
                            return true;
                        got.append(b.data(), std::size_t(n));
                    }
                    return false;
                },
                ms);
        };
        (void)::send(*o, upgrade.data(), upgrade.size(), MSG_NOSIGNAL);
        pump(2000);
        if (got.rfind("HTTP/1.1 101", 0) == 0) {
            const auto head = got.find("\r\n\r\n") + 4;
            (void)::send(*o, frame.data(), frame.size(), MSG_NOSIGNAL);
            pump(2000);
            QVERIFY2(got.find('\x82', head) == std::string::npos, "data frame after upgrade");
        }
        ::close(*o);
    }
};
QTEST_GUILESS_MAIN(Api009aWireTests)
#include "wire_tests.moc"
