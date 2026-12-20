// SPDX-License-Identifier: GPL-3.0-or-later
// #1467 row S1 (advisor 1464.4; 1467.3 Q2/Q6): the shipped subathon-server serves on 127.0.0.1
// with an ephemeral port it logs, names the unavailable AUTH capability, and a SIGTERM, caught
// by the StopSignalBridge installed before Host start, ends it in order: exit 0 and a store
// that a fresh program verifies again as ready.
#include "fixture.hpp"

#include <QProcess>

using namespace api009ahost;

class Api009aSignalTests : public QObject {
    Q_OBJECT
  private slots:
    void S1_sigterm_ordered_exit() {
        Stack r;
        QProcess server;
        server.setProcessChannelMode(QProcess::MergedChannels);
        server.start(API_009A_HOST_SERVER, r.arguments());
        QVERIFY(server.waitForStarted(10000));
        QString log;
        QRegularExpressionMatch listening;
        (void)QTest::qWaitFor(
            [&] {
                log += QString::fromUtf8(server.readAll());
                listening = QRegularExpression("listening 127\\.0\\.0\\.1:(\\d+)\n").match(log);
                return listening.hasMatch() || server.state() == QProcess::NotRunning;
            },
            60000);
        QVERIFY2(listening.hasMatch(), qPrintable(log));
        QVERIFY2(log.contains("auth.unavailable"), qPrintable(log));
        const auto page = round_trip(listening.captured(1).toUShort(),
                                     "GET /overlay/timer HTTP/1.1\r\nHost: localhost\r\n"
                                     "Connection: close\r\n\r\n");
        QCOMPARE(status_line(page), std::string("HTTP/1.1 200 OK"));
        server.terminate(); // SIGTERM
        QVERIFY(server.waitForFinished(30000));
        QCOMPARE(server.exitStatus(), QProcess::NormalExit);
        QCOMPARE(server.exitCode(), 0);
        pg::Program again(r.sampler, r.entropy, r.scheduler);
        std::optional<pg::Startup> s;
        again.start(r.arguments(), [&](pg::Startup v) { s = std::move(v); });
        QVERIFY(QTest::qWaitFor([&] { return s.has_value(); }, 60000));
        QCOMPARE(s->status, Status::ready);
        auto done = std::make_shared<bool>(false);
        again.stop([done] { *done = true; });
        QVERIFY(QTest::qWaitFor([done] { return *done; }, 10000));
    }
};
QTEST_GUILESS_MAIN(Api009aSignalTests)
#include "signal_tests.moc"
