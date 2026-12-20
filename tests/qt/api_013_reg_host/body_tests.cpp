// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG) part B, row HB05: well-formed HTTP requests whose JSON body the route
// decoder refuses. Under owner answer EH = B2 (1280.5) every such body keeps the merged fixed
// 503 and close (host-auth rebase part 3 item 9, BF correction 22), and nothing is admitted; a
// Content-Length over the route's 4096-byte ceiling is the foundation's fixed 413 literal
// (BF l.1033, l.1116-1118). The 400/413 table of http-api-login-v1 l.130-149 is the follow-up's
// (EH B1). One process per row. Bodies are built at run time; every value is synthetic.
#include "fixture.hpp"

using namespace api013reg;
namespace {
using account_sessions_fixture::scenario;

std::string login_with(const std::string &username_value, const std::string &password_value) {
    return obj({{"username", username_value}, {"password", password_value}});
}
} // namespace

class Api013RegBodyTests final : public QObject {
    Q_OBJECT
  private slots:
    void HB05_login_body_fixed_503_data() {
        QTest::addColumn<QByteArray>("body");
        const auto u = str(user()), p = str(pw8());
        const auto login = login_body();
        QTest::newRow("invalid-utf8") << QByteArray::fromStdString(login_with(u, "\"aaa\xFF\""));
        QTest::newRow("bom") << QByteArray::fromStdString("\xEF\xBB\xBF" + login);
        QTest::newRow("lone-surrogate")
            << QByteArray::fromStdString(login_with(u, str("\\ud800aaaa")));
        QTest::newRow("syntax") << QByteArray::fromStdString(login.substr(0, login.size() - 1));
        QTest::newRow("duplicate-key")
            << QByteArray::fromStdString(obj({{"username", u}, {"password", p}, {"password", p}}));
        QTest::newRow("trailing-value") << QByteArray::fromStdString(login + "{}");
        QTest::newRow("extra-member") << QByteArray::fromStdString(
            obj({{"username", u}, {"password", p}, {"trusted", "true"}}));
        QTest::newRow("missing-member") << QByteArray::fromStdString(obj({{"username", u}}));
        QTest::newRow("wrong-type") << QByteArray::fromStdString(login_with("12", p));
        QTest::newRow("password-1025")
            << QByteArray::fromStdString(login_with(u, str(std::string(1025, 'a'))));
    }
    void HB05_login_body_fixed_503() {
        QFETCH(QByteArray, body);
        scenario([&] {
            LiveAuthHost h;
            // Positive control in the same process: the well-formed body is admitted.
            auto control = h.open(post(login_path, login_body()));
            require(h.admitted_logins(1), "HB05 control: a valid body is admitted");
            h.logins.clear(); // ends the control original and frees the permit
            const auto r = h.send(post(login_path, body.toStdString()));
            require(r.closed && r.bytes == unavailable, "HB05: fixed 503 and close");
            require(h.logins.empty(), "HB05: nothing admitted");
        });
    }
    // Owner setup, ET-pending (its guard): the same rule for a duplicate key and a missing code.
    void HB05_setup_body_fixed_503_data() {
        QTest::addColumn<QByteArray>("body");
        const auto u = str(user()), p = str(pw8()), c = str(code26());
        QTest::newRow("duplicate-key") << QByteArray::fromStdString(
            obj({{"setup_code", c}, {"setup_code", c}, {"username", u}, {"password", p}}));
        QTest::newRow("missing-code")
            << QByteArray::fromStdString(obj({{"username", u}, {"password", p}}));
    }
    void HB05_setup_body_fixed_503() {
        QFETCH(QByteArray, body);
        scenario([&] {
            LiveAuthHost h;
            const auto r = h.send(post(setup_path, body.toStdString(), marker));
            require(r.closed && r.bytes == unavailable, "HB05 setup: fixed 503 and close");
            require(h.setups.empty(), "HB05 setup: nothing admitted");
        });
    }
    // A Content-Length over the 4096-byte route ceiling: the foundation's 413 literal.
    void HB05_body_over_ceiling_413() {
        scenario([] {
            LiveAuthHost h;
            const std::string body = login_body() + std::string(4097 - login_body().size(), ' ');
            const auto r = h.send(post(login_path, body));
            require(r.closed && r.bytes == fixed_413, "HB05: fixed 413 literal");
            require(h.logins.empty(), "HB05: nothing admitted");
        });
    }
};

QTEST_GUILESS_MAIN(Api013RegBodyTests)
#include "body_tests.moc"
