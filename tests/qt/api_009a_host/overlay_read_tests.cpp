// SPDX-License-Identifier: GPL-3.0-or-later
// http-api-overlay-reads-v1. E01 is the browser suite's C01–C03 and C08.
#include "expected_capabilities.hpp"
#include "overlay_read_fixture.hpp"
#include <QTcpSocket>
#include <algorithm>

using namespace overlay_tests;

namespace {
// #1793. The label route answers with this whole body.
void labelled(Reads &r, const QJsonDocument &progress, const QString &next = {}) {
    QCOMPARE(bytes_of(r.read(label)), bytes_of(ok_reply(labelOf(progress, next))));
}
void bothProgress(Reads &r) {
    r.older(1500000000);
    const auto body = ok_reply(example("between").toJson(QJsonDocument::Compact).toStdString());
    QCOMPARE(bytes_of(r.read(progress)), bytes_of(body));
    QCOMPARE(bytes_of(r.exchange(request("GET", "/api/v1/milestones/progress", r.auth()))),
             bytes_of(body));
}
// The progress link is replaced right before the first or the second check of one label read.
void replacedBefore(unsigned check) {
    Reads r;
    r.exampleTrack();
    unsigned checks = 0;
    overlay_probe = {};
    overlay_probe.check = [&](ov::Projection p, ov::Reply) {
        if (p == ov::Projection::progress && ++checks == check)
            r.replace(ov::Projection::progress);
        return false;
    };
    QCOMPARE(bytes_of(r.read(label)), bytes_of(forbidden));
    QCOMPARE(checks, check);
    QCOMPARE(overlay_probe.observations, check - 1);
    QCOMPARE(overlay_probe.answers, 1U);
    QVERIFY(!r.replacement.empty() && r.replacement != r.b);
    overlay_probe.check = {};
    r.b = r.replacement;
    labelled(r, started());
}
const QString padded = QStringLiteral(u"\uFEFF  e\u0301 <b>&  "),
              longest = QStringLiteral(u"\U0001F600").repeated(40);
QByteArray twoNames() { return named(configuration(), {{"1000", padded}, {"2000", longest}}); }
} // namespace

class OverlayReadTests final : public QObject {
    Q_OBJECT
  private slots:
    void E02() {
        Reads r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready());
        for (auto path : paths) {
            const auto response = r.send(pollRequest(path));
            QVERIFY(response.closed);
            QCOMPARE(bytes_of(response.bytes), bytes_of(forbidden));
            QCOMPARE(overlay_probe.observations, 0U);
        }
    }

    void E03() {
        Reads r;
        r.open(true);
        for (auto path : paths) {
            const auto good = bearer(r.grant(path));
            QVERIFY(r.denied(path, "Authorization: Basic " + r.grant(path) + "\r\n"));
            QVERIFY(r.denied(path, bearer("")));
            QVERIFY(r.denied(path, bearer("ov1." + std::string(63, 'a'))));
            QVERIFY(r.denied(path, good + good));
            QVERIFY(r.denied(path, good + account_cookie(r.token)));
            const auto before = overlay_probe.observations;
            QVERIFY(r.read(path, "Cookie: other=allowed\r\n").starts_with("HTTP/1.1 200 OK\r\n"));
            QCOMPARE(overlay_probe.observations, before + 1);
        }
    }

    void E04() {
        Reads r;
        r.open(true);
        QVERIFY(r.exchange(TimerStack::get(r.auth())) == ok_reply(l02));
        for (auto path : paths) {
            QVERIFY(r.denied(path, bearer("ov1." + std::string(64, '0'))));
            QVERIFY(r.denied(path, bearer(path == timer ? r.b : r.a)));
            QVERIFY(r.denied(path, r.auth()));
        }
    }

    void E05() {
        Reads r;
        r.open();
        QVERIFY(r.owner());
        const auto before = r.snapshot();
        QVERIFY(r.exchange(TimerStack::get(bearer(r.a))) == unauthorized);
        QVERIFY(r.exchange(TimerStack::post_json(start_path, start_body, bearer(r.a))) ==
                unauthorized);
        QCOMPARE(r.through_writer("SELECT count(*) FROM subathon_app_head"),
                 std::optional<qint64>(0));
        QVERIFY(r.snapshot() == before);
        QVERIFY(r.exchange(TimerStack::get(r.auth())) == ok_reply(l01));
    }

    void E06() {
        Reads r;
        r.open(true);
        const auto previous = r.read(progress);
        QVERIFY(previous.starts_with("HTTP/1.1 200 OK\r\n"));
        bool queued = false;
        overlay_probe.check = [&](ov::Projection p, ov::Reply) {
            if (p == ov::Projection::timer && !std::exchange(queued, true))
                r.replaceTimer();
            return false;
        };
        QVERIFY(r.denied(timer, bearer(r.a)));
        QVERIFY(queued && !r.replacement.empty() && r.replacement != r.a);
        QVERIFY(r.exchange(pollRequest(timer, bearer(r.replacement))) == ok_reply(l02));
        QVERIFY(r.read(progress) == previous);
    }

    void E07() {
        Reads r;
        r.open();
        overlay_probe.timer_pending = [&] { r.replaceTimer(); };
        QVERIFY(r.read(timer) == forbidden);
        QCOMPARE(overlay_probe.observations, 1U);
        QVERIFY(!r.replacement.empty() && r.replacement != r.a);
        overlay_probe.timer_pending = {};
        QVERIFY(r.exchange(pollRequest(timer, bearer(r.replacement))) == ok_reply(l01));
    }

    void E08() {
        Reads r;
        r.open(true);
        for (auto path : paths) {
            for (const auto &fields :
                 {std::string{}, origin_line, origin_line + std::string(marker)}) {
                const auto reply = r.send(pollRequest(path, bearer(r.grant(path)) + fields));
                QVERIFY(reply.bytes == ok_reply(payload(reply)));
            }
        }
    }

    void E09() {
        Reads r;
        r.open();
        for (auto path : paths) {
            const auto good = bearer(r.grant(path));
            QVERIFY(r.denied(path, good + origin_line + origin_line));
            QVERIFY(r.denied(path, good + "Origin: https://other.example\r\n"));
            QVERIFY(r.denied(path, good + "Origin: null\r\n"));
            QVERIFY(r.denied(path, good + std::string(marker) + std::string(marker)));
            QVERIFY(r.denied(path, good + "X-Subathon-CSRF: 2\r\n"));
        }
    }

    void E10() {
        Reads r;
        r.open(true);
        for (auto path : paths)
            for (unsigned fail : {1U, 2U})
                for (bool later : {false, true}) {
                    unsigned checks = 0;
                    overlay_probe = {};
                    overlay_probe.check = [&](ov::Projection, ov::Reply done) {
                        if (++checks != fail)
                            return false;
                        auto refuse = [done] { done(ov::Answer::unavailable); };
                        if (later)
                            QTimer::singleShot(0, refuse);
                        else
                            refuse();
                        return true;
                    };
                    QVERIFY(r.read(path) == unavailable);
                    QCOMPARE(checks, fail);
                    QCOMPARE(overlay_probe.observations, fail - 1);
                    QCOMPARE(overlay_probe.answers, 1U);
                }
    }

    void E11() {
        Reads r;
        r.open();
        QVERIFY(r.read(timer) == ok_reply(l01));
    }

    void E12() {
        Reads r;
        r.open(true);
        QVERIFY(r.unchangedPoll(l02));
        r.now = {5000, 6000};
        QVERIFY(r.wake);
        std::exchange(r.wake, {})();
        QVERIFY(QTest::qWaitFor([&] { return bool(r.wake); }, 10000));
        QVERIFY(r.unchangedPoll(l03));
    }

    void E13() {
        Reads r;
        r.open(true);
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        QVERIFY(r.read(timer) == ok_reply(l04));
    }

    // #1680. A trial of each of the four samples leaves both overlays as they are.
    void E25() {
        Reads r;
        r.open(true);
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        const auto bar = r.read(progress);
        QVERIFY(bar.starts_with("HTTP/1.1 200 OK\r\n") && r.read(timer) == ok_reply(l04));
        const std::string
            minute = R"("matched_rules":"1","main_delta_ms":"60000","main_after_ms":"3660000")",
            none = R"("matched_rules":"0","main_delta_ms":"0","main_after_ms":"3600000")";
        for (const auto &[members, echoed, numbers] :
             {std::array{std::string(R"("kind":"new_subscription","tier":"1000")"), std::string(),
                         minute},
              {R"("kind":"reported_resub","tier":"1000")", "", minute},
              {R"("kind":"gift_bundle","tier":"3000","gift_count":"5")", "", none},
              {R"("kind":"tip","amount":"4.20")", R"("reporting_currency":"EUR",)", none}}) {
            const auto reply = ok_reply(
                R"({"simulated":true,)" + members + ',' + echoed + numbers +
                R"(,"score_delta_micro_points":"0","limited":false,"not_covered":["other_events",)"
                R"("live_state","permissions","milestones","providers"]})");
            QCOMPARE(bytes_of(r.exchange(
                         Reads::post_json("/api/v1/setup/trial", '{' + members + '}', r.auth()))),
                     bytes_of(reply));
            QVERIFY(r.read(timer) == ok_reply(l04) && r.read(progress) == bar);
        }
    }

    void E14() {
        Reads r;
        pending_store(r.db);
        r.open();
        QVERIFY(r.program->unavailable() == sd::LiveUnavailable::review_pending);
        QVERIFY(r.read(timer) == unavailable);
    }

    void E15() {
        Reads r;
        r.open();
        QVERIFY(r.read(progress) == unavailable);
        QVERIFY(r.owner() && r.startTimer());
        const auto reply = r.send(pollRequest(progress, bearer(r.b)));
        QVERIFY(reply.bytes == ok_reply(payload(reply)));
        const auto body = QJsonDocument::fromJson(bytes_of(payload(reply))).object();
        QCOMPARE(body["score_micro_points"].toString(), "0");
        QCOMPARE(body["completed_count"].toString(), "0");
    }

    void E16() {
        Reads r;
        r.exampleTrack();
        r.exec("UPDATE subathon_app_balances SET units=1500000000 WHERE target_ref=X'74'");
        // The recorded history misses a reached target.
        QVERIFY(r.read(progress) == unavailable);
        // The event of an older version, without a milestone history (#1771).
        for (const auto *table : {"prefix_heads", "prefix_revisions", "definition_heads",
                                  "definition_targets", "definition_versions"})
            r.exec(QString("DELETE FROM subathon_milestone_") + table);
        // Compact the hand-authored M02 using the existing wire's sorted object keys.
        // Compare bytes, including member order and multiplicity, before any parsing.
        const auto body = example("between").toJson(QJsonDocument::Compact).toStdString();
        QVERIFY(r.read(progress) == ok_reply(body));
        QVERIFY(r.exchange(request("GET", "/api/v1/milestones/progress", r.auth())) ==
                ok_reply(body));
    }

    void E17() {
        Reads r;
        r.exampleTrack();
        QVERIFY(r.read(progress).starts_with("HTTP/1.1 200 OK\r\n"));
        r.exec("DELETE FROM subathon_app_balances WHERE target_ref=X'74'");
        QCOMPARE(r.count("subathon_app_head"), 1);
        QCOMPARE(r.count("subathon_app_balances"), 0);
        QVERIFY(r.read(progress) == unavailable);
    }

    void E18() {
        Reads r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready());
        const auto bad = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");
        for (auto path : paths) {
            QVERIFY(r.exchange(pollRequest(path, "Content-Length: 1\r\n") + "x") == bad);
            for (auto fields : {"Content-Type: application/json\r\n", "If-None-Match: *\r\n",
                                "Range: bytes=0-1\r\n", "Cookie: missing-equals\r\n"})
                QVERIFY(r.exchange(pollRequest(path, fields)) == bad);
            std::string pairs = "Cookie: a=b";
            for (int i = 1; i < 65; ++i)
                pairs += "; a=b";
            QVERIFY(r.exchange(pollRequest(path, pairs + "\r\n")) == header_limit);
        }
        QCOMPARE(overlay_probe.observations, 0U);
    }

    void E19() {
        Reads r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready());
        for (auto path : paths) {
            for (const auto &text : {pollRequest(std::string(path) + "?x"), post(path, "{}")}) {
                const auto reply = r.send(text);
                QVERIFY(reply.closed && reply.bytes == fixed_400);
            }
            QVERIFY(r.denied(path, {})); // distinguish an unregistered path
        }
    }

    void E20() {
        Reads r;
        r.open(true);
        // TimerStack reserves eight additional writer slots. Fill on the owner without
        // yielding, then let the real verifier try admission in this same turn.
        const auto capacity = r.deployment(true).host.writer_limits.pending_batches + 8;
        for (auto path : paths) {
            std::optional<StorageError> fill;
            qsizetype queued = 0;
            auto drained = std::make_shared<qsizetype>(0);
            overlay_probe.check = [&](ov::Projection, ov::Reply) {
                while (queued <= capacity) {
                    fill = r.program->enqueue(
                        [](SqliteWorkContext context) {
                            context.begin().rollback();
                            return QVariant{};
                        },
                        [drained](SqliteWorkResult) { ++*drained; });
                    if (*fill != StorageError::none)
                        break;
                    ++queued;
                }
                return false;
            };
            const auto reply = r.read(path);
            overlay_probe.check = {};
            if (!fill) {
                // Surface a missing route's wire response before diagnosing a bypassed hook.
                QCOMPARE(bytes_of(reply), bytes_of(unavailable));
                QFAIL("503 without a verifier check");
            }
            QCOMPARE(*fill, StorageError::queue_full);
            QVERIFY(queued > 0);
            QCOMPARE(bytes_of(reply), bytes_of(unavailable));
            QCOMPARE(overlay_probe.observations, 0U);
            QCOMPARE(overlay_probe.answers, 1U);
            QVERIFY(QTest::qWaitFor([&] { return *drained == queued; }, 10000));
            QVERIFY(r.read(path).starts_with("HTTP/1.1 200 OK\r\n"));
            overlay_probe = {};
        }

        std::vector<ov::Reply> late;
        overlay_probe.check = [&](ov::Projection, ov::Reply reply) {
            late.push_back(std::move(reply));
            return true;
        };
        // Keep one check for each projection pending across the same stop.
        std::array<QTcpSocket, 2> clients;
        for (std::size_t i = 0; i < paths.size(); ++i) {
            auto &client = clients[i];
            client.setProxy(QNetworkProxy::NoProxy);
            client.connectToHost(QHostAddress::LocalHost, r.port());
            QVERIFY(client.waitForConnected(5000));
            const auto text = bytes_of(pollRequest(paths[i], bearer(r.grant(paths[i]))));
            QCOMPARE(client.write(text), text.size());
            client.flush();
        }
        const auto closed = [&] {
            return std::ranges::all_of(clients, [](auto &client) {
                return client.state() == QAbstractSocket::UnconnectedState;
            });
        };
        QVERIFY(QTest::qWaitFor([&] { return late.size() == paths.size() || closed(); }, 5000));
        QCOMPARE(late.size(), paths.size());
        QVERIFY(r.stop());
        QVERIFY(QTest::qWaitFor(closed, 5000));
        for (auto &client : clients) {
            const auto reply = client.readAll();
            QVERIFY(reply.isEmpty() || reply == bytes_of(unavailable));
        }
        const auto delivered = overlay_probe.answers;
        overlay_probe.check = {};
        for (auto &complete : late)
            complete(ov::Answer::permit);
        QCoreApplication::processEvents();
        QCOMPARE(overlay_probe.observations, 0U);
        QCOMPARE(overlay_probe.answers, delivered);
    }

    void E21() {
        Reads r;
        r.launch_scripted(r.deployment(false));
        QVERIFY(r.ready());
        for (auto path : paths) {
            const auto fields = bearer("ov1." + std::string(64, '0'));
            const auto reply = r.send(request("GET", path, fields, false));
            QVERIFY(reply.closed && reply.bytes == fixed_400);
            const auto page = r.send(
                request("GET", path == timer ? "/overlay/timer" : "/overlay/progress", "", false));
            QVERIFY(status_line(page) == "HTTP/1.1 200 OK" && !payload(page).empty());
        }
        QCOMPARE(overlay_probe.observations, 0U);
    }

    void E22() {
        Reads r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready());
        const auto negotiate =
            post("/api/v1/negotiate",
                 R"({"supported_versions":["api.v1"],"required_capabilities":[]})", false);
        QVERIFY(r.exchange(negotiate) == ok_reply(expected_offer::body()));
    }

    void E23() {
        // A separate shipped process captures both output streams through shutdown.
        Reads r;
        r.configure();
        QVERIFY(r.boot());
        r.links();
        QVERIFY(r.enrollCode(Stack::code_of(r.issue().output)) && r.signIn() && r.startTimer());
        QByteArray output;
        std::vector<QByteArray> sensitive;
        for (auto path : paths) {
            const auto &token = r.grant(path);
            const auto digest =
                r.value(path == timer
                            ? "SELECT digest FROM subathon_overlay_grants WHERE projection=1"
                            : "SELECT digest FROM subathon_overlay_grants WHERE projection=2")
                    .toByteArray();
            QCOMPARE(digest.size(), 32);
            sensitive.push_back(bytes_of(token));
            sensitive.push_back(digest);
            sensitive.push_back(digest.toHex());
            sensitive.push_back(digest.toBase64());
            const auto good = r.wire(pollRequest(path, bearer(token)));
            const auto denied =
                r.wire(pollRequest(path == timer ? progress : timer, bearer(token)));
            QVERIFY(good.bytes == ok_reply(payload(good)) && denied.bytes == forbidden);
            output += bytes_of(good.bytes);
            output += bytes_of(denied.bytes);
        }
        QVERIFY(r.shutdown());
        output += r.diagnostics;
        output += r.server.process.readAllStandardError();
        output += r.server.process.readAllStandardOutput();
        for (const auto &value : sensitive)
            QVERIFY(!output.contains(value));
    }

    // #1793, the names in the details and the label.
    void O1() {
        QVERIFY(decodes(twoNames()));
        Reads r;
        r.exampleTrack(twoNames());
        const QStringList names{padded, longest};
        QCOMPARE(r.details(), bytes_of(ok_reply(detailsOf(started(), names))));
        labelled(r, started(), padded);
        r.older(1500000000);
        QCOMPARE(r.details(), bytes_of(ok_reply(detailsOf(example("between"), names))));
        labelled(r, example("between"), longest);
    }
    void O2() {
        Reads r;
        r.exampleTrack();
        r.older(1500000000);
        labelled(r, example("between"));
    }
    void O3() {
        Reads r;
        r.exampleTrack();
        r.older(2000000000);
        labelled(r, example("all-completed"));
    }
    void O4() {
        Reads r;
        r.exampleTrack(configuration(0));
        auto none = example("empty-track").object();
        none["score_micro_points"] = "0";
        labelled(r, QJsonDocument(none));
    }
    void O5() { replacedBefore(1); }
    void O6() { replacedBefore(2); }
    void O7() {
        Reads r;
        r.exampleTrack();
        bothProgress(r);
    }
    void O8() {
        QVERIFY(decodes(twoNames()));
        Reads r;
        r.exampleTrack(twoNames());
        bothProgress(r);
    }
    void O9() {
        Reads r;
        r.configure();
        const QString marker = "Synthetic milestone name 1793";
        r.config = named(r.config, {{"100", marker}});
        QVERIFY(decodes(r.config));
        r.file = r.dir.filePath("named.json");
        Reads::writeOnce(r.file, r.config);
        QVERIFY(r.boot());
        r.links();
        QVERIFY(r.enrollCode(Stack::code_of(r.issue().output)) && r.signIn() && r.startTimer());
        // The track and the two milestones of the sample, before any credit.
        const auto body = QJsonDocument::fromJson(
            R"({"track_ref":"747261636b","score_micro_points":"0","completed_count":"0",)"
            R"("milestones":[{"milestone_ref":"6d31","target_micro_points":"100000000"},)"
            R"({"milestone_ref":"6d32","target_micro_points":"250500000"}],)"
            R"("deficit_micro_points":"0","remaining_micro_points":"100000000","interval":null})");
        QCOMPARE(bytes_of(r.wire(request("GET", "/api/v1/milestones/details", r.auth())).bytes),
                 bytes_of(ok_reply(detailsOf(body, {marker}))));
        QCOMPARE(bytes_of(r.wire(pollRequest(label, bearer(r.b))).bytes),
                 bytes_of(ok_reply(labelOf(body, marker))));
        QVERIFY(r.shutdown());
        const auto output = r.diagnostics + r.server.process.readAllStandardError() +
                            r.server.process.readAllStandardOutput();
        QVERIFY(!output.isEmpty() && !output.contains(marker.toUtf8()));
    }

    void E24() {
        using Purpose = AccountTransportPurpose;
        QVERIFY(admitted("GET", Purpose::overlay_read));
        QVERIFY(!admitted("POST", Purpose::overlay_read));
        QVERIFY(!admitted("GET", Purpose::desktop_sign_in));
        QVERIFY(!admitted("GET", Purpose::public_pre_session));
        Reads r;
        r.open();
        Ingress input(r.a);
        input.method = "POST";
        QVERIFY(std::holds_alternative<AccountTransportFailure>(
            prepare_account_transport(input, Purpose::overlay_read)));
        input.method = "GET";
        const auto result = prepare_account_transport(input, Purpose::overlay_read);
        const auto *guard = std::get_if<BrowserSignInGuard>(&result);
        QVERIFY(guard && guard->policy_revision_ref == "policy-982");
    }
};
QTEST_GUILESS_MAIN(OverlayReadTests)
#include "overlay_read_tests.moc"
