// SPDX-License-Identifier: GPL-3.0-or-later
// #1467 host rows A08, A09, A10b/c and D01 (case-table-map.md): the composed production Host on
// the program's writer, the startup refusals and the M4 console. One process per row.
#include "fixture.hpp"

#include <subathon/server/api_host_drogon.hpp>

using namespace api009ahost;
namespace {
constexpr auto issued = "setup_code_issued"sv;
} // namespace

class Api009aHostTests : public QObject {
    Q_OBJECT
  private slots:
    // A08a (EO A; 1467.3 Q4 B, Q2): the Host is storage-active on the program's writer when
    // the program reports ready, the clock entered after it, and the listener is loopback.
    void A08a_production_activation() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.active_at_ready);
        QCOMPARE(r.serving->host()->inspect().state, host::State::serving);
        QCOMPARE(r.program->unavailable(), std::optional{sd::LiveUnavailable::not_started});
        QCOMPARE(std::string(r.serving->endpoints()->address.data()), std::string("127.0.0.1"));
        QCOMPARE(r.through_writer("SELECT count(*) FROM subathon_account_installation"),
                 std::optional<qint64>(1));
    }
    // A08b (boundary l.28-31; characterisation): a reference-mode Host on the same head store
    // still refuses activation. Control: the program verified that store as ready.
    void A08b_reference_host_refuses_head_store() {
        {
            Stack r;
            pg::Program p(r.sampler, r.entropy, r.scheduler);
            std::optional<pg::Startup> s;
            p.start(r.arguments(), [&](pg::Startup v) { s = std::move(v); });
            QVERIFY(QTest::qWaitFor([&] { return s.has_value(); }, 60000));
            QCOMPARE(s->status, Status::ready);
            auto done = std::make_shared<bool>(false);
            p.stop([done] { *done = true; });
            QVERIFY(QTest::qWaitFor([done] { return *done; }, 10000));
            r.stopped = true;
            host::Options o;
            o.store_path = r.db.toStdString();
            host::DrogonOptions n;
            n.scratch_parent = QDir(r.dir.path()).canonicalPath().toStdString();
            auto t = host::make_drogon_transport(n);
            QVERIFY(std::holds_alternative<std::unique_ptr<host::Transport>>(t));
            auto log = std::make_shared<Log>();
            auto h = hooks::HostAccess::create(
                std::move(o), std::move(std::get<std::unique_ptr<host::Transport>>(t)),
                std::make_unique<DispatcherOwner>(std::make_shared<Dispatcher>()),
                {{}, [log](const auto &e) { log->add(e); }});
            QVERIFY(std::holds_alternative<host::StartAccepted>(h->start({})));
            QVERIFY(QTest::qWaitFor(
                [&] { return log->count(hooks::EventKind::inspection_completed) == 1; }, wait_ms));
            QVERIFY(log->terminal_refusal());
            QVERIFY(!h->inspect().storage_active);
            h->request_stop();
            QVERIFY(QTest::qWaitFor([&] { return h->inspect().state == host::State::stopped; },
                                    wait_ms));
        }
    }
    // A08c (EO A drain; 1464.4 order): stop runs the Host's barriers, then the program's drain;
    // afterwards the writer admits nothing.
    void A08c_stop_order() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.stop());
        const auto s = r.serving->host()->inspect();
        QCOMPARE(s.state, host::State::stopped);
        QVERIFY(s.network_barrier && s.writer_barrier && s.owner_cleanup);
        QCOMPARE(r.program->enqueue([](auto) { return QVariant(1); }, [](auto) {}),
                 StorageError::shutting_down);
    }
    // A09 (#889 refuses visibly, 1306.4; api_host.hpp l.91-94): pending_batches below
    // associations refuses before any listener or clock entry. Control: A08a.
    void A09_underprovided_limits_refused() {
        Stack r;
        auto d = r.deployment(false);
        d.host.writer_limits.pending_batches = 64;
        r.launch(std::move(d));
        QVERIFY(r.served.has_value());
        QCOMPARE(r.served->first, Serve::invalid_options);
        QCOMPARE(r.served->second, std::string("host.invalid_options"));
        QCOMPARE(r.startup->status, Status::unavailable);
        QVERIFY(!r.serving->endpoints());
        QCOMPARE(r.program->unavailable(), std::optional{sd::LiveUnavailable::stopped});
    }
    // A10b (A10; IE C1): an unusable console socket path fails startup visibly. Control: A08a.
    void A10b_console_unavailable() {
        Stack r;
        QVERIFY(QDir(r.run).mkdir(pg::console_socket_name));
        r.launch(r.deployment(false));
        QVERIFY(r.served.has_value());
        QCOMPARE(r.served->first, Serve::console_unavailable);
        QCOMPARE(r.served->second, std::string("console.unavailable"));
        QCOMPARE(r.startup->status, Status::unavailable);
        QVERIFY(!r.serving->endpoints());
    }
    // A10c (1467.3 Q2): a requested network AUTH mode without edge facts refuses startup.
    void A10c_network_auth_without_edge() {
        Stack r;
        auto d = r.deployment(false);
        d.network_auth = true;
        r.launch(std::move(d));
        QVERIFY(r.served.has_value());
        QCOMPARE(r.served->first, Serve::refused);
        QCOMPARE(r.served->second, std::string("auth.unavailable"));
        QCOMPARE(r.startup->status, Status::unavailable);
        QVERIFY(!r.serving->endpoints());
    }
    // D01a (IE I3, C7, C8, T2, T5): one code; expiry = issued + 900000; one audit row.
    void D01a_console_issues_code() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        const auto [code, out] = r.console();
        QCOMPARE(code, 0);
        const auto m = QRegularExpression("^setup code: [0-9A-HJKMNP-TV-Z]{26}\nexpires: (\\S+)\n$")
                           .match(QString::fromStdString(out));
        QVERIFY2(m.hasMatch(), out.c_str());
        QCOMPARE(r.count("subathon_identity_enrollment_control"), qint64(1));
        const auto issued_ms =
            r.value("SELECT code_issued_utc_ms FROM subathon_identity_enrollment_control")
                .toLongLong();
        const auto expires_ms =
            r.value("SELECT code_expires_utc_ms FROM subathon_identity_enrollment_control")
                .toLongLong();
        QCOMPARE(expires_ms - issued_ms, qint64(900000));
        QCOMPARE(r.value("SELECT length(code_digest) FROM subathon_identity_enrollment_control"),
                 QVariant(qint64(32)));
        QCOMPARE(r.audit(issued), qint64(1));
        QCOMPARE(r.value("SELECT utc_ms FROM subathon_identity_security_audit").toLongLong(),
                 issued_ms);
        const auto shown = QDateTime::fromString(m.captured(1), Qt::ISODateWithMs);
        QVERIFY(shown.isValid() && shown.timeSpec() == Qt::UTC);
        QVERIFY(shown.toMSecsSinceEpoch() <= expires_ms &&
                expires_ms - shown.toMSecsSinceEpoch() < 1000);
    }
    // D01b (IE T2 "replacement overwrites the current code"): a second issue replaces the
    // first: one T2 row, a new code and digest, two audit rows.
    void D01b_console_replaces_code() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        const auto first = r.console();
        QCOMPARE(first.first, 0);
        const auto digest = r.value("SELECT code_digest FROM subathon_identity_enrollment_control");
        const auto second = r.console();
        QCOMPARE(second.first, 0);
        QVERIFY(Stack::code_of(first.second) != Stack::code_of(second.second));
        QCOMPARE(r.count("subathon_identity_enrollment_control"), qint64(1));
        QVERIFY(r.value("SELECT code_digest FROM subathon_identity_enrollment_control") != digest);
        QCOMPARE(r.audit(issued), qint64(2));
    }
    // D01c (IE O1, C7, C8): with bootstrap closed the console answers `owner exists`, nonzero
    // exit, no audit row. Control: D01a.
    void D01c_owner_exists() {
        Stack r;
        r.launch(r.deployment(false));
        QCOMPARE(r.startup->status, Status::ready);
        r.exec("INSERT INTO subathon_identity_enrollment_control "
               "VALUES(X'49',X'72',1,NULL,NULL,NULL)");
        const auto [code, out] = r.console();
        QCOMPARE(out, std::string(subathon::server::identity::owner_exists_line));
        QVERIFY(code != 0);
        QCOMPARE(r.audit(issued), qint64(0));
    }
};
QTEST_GUILESS_MAIN(Api009aHostTests)
#include "host_tests.moc"
