// SPDX-License-Identifier: GPL-3.0-or-later
// #1468 (API-009a-3) restricted row D09b (1468.2 Q5): the body bound of the timer family's POST
// routes. A well-formed request whose declared and sent body is 4097 bytes gets the
// foundation's fixed 413 (BF l.1115-1117; RH l.256-258; 1463.2 Q5, as #1463's body row) and
// nothing is written. Hosted CI only (1468.1): it runs where the hosted foundation preset runs.
#include "timer_fixture.hpp"

using namespace api009a3host;
namespace {
constexpr std::string_view fixed_413{
    "HTTP/1.1 413 Payload Too Large\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"};
static_assert(fixed_413.size() == 72);
} // namespace

class Api009a3BodyTests : public QObject {
    Q_OBJECT
  private slots:
    void D09b_body_over_4096_is_413() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        const std::string body = "{\"operation_id\":\"" + std::string(4097 - 19, 'a') + "\"}";
        require(body.size() == 4097, "FIXTURE: body length");
        const auto before = r.snapshot();
        QCOMPARE(bytes_of(r.exchange(TimerStack::post_json(start_path, body, r.auth()))),
                 bytes_of(fixed_413));
        QCOMPARE(r.through_writer("SELECT 1"), std::optional<qint64>(1));
        QVERIFY(r.snapshot() == before);
        QCOMPARE(r.count("subathon_app_head"), qint64(0));
    }
};
QTEST_GUILESS_MAIN(Api009a3BodyTests)
#include "timer_body_tests.moc"
