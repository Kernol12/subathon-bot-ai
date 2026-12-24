// SPDX-License-Identifier: GPL-3.0-or-later
// http-api-overlay-links-v1 (#1649), examples X01–X12, X16, X17 and the origin rule of §3. X18 is
// F11 in assembly_credit_tests.cpp. Expected bytes come from the contract, never from the program.
#include "overlay_read_fixture.hpp"
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

using namespace overlay_tests;
namespace {
constexpr auto statePath = "/api/v1/overlay-links"sv;
constexpr auto issuePath = "/api/v1/overlay-links/issue"sv;
constexpr auto revokePath = "/api/v1/overlay-links/revoke"sv;
const std::string conflict = failure("HTTP/1.1 409 Conflict", "conflict");
const std::string invalid = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");
using Rows = QList<QVariantList>;

std::string body(std::string_view name, std::string_view seen, std::string_view id = "0a01") {
    return R"({"overlay":")" + std::string(name) + R"(","operation_id":")" + std::string(id) +
           R"(","expected_revision":")" + std::string(seen) + R"("})";
}

struct Links : Reads {
    std::vector<std::string> replies; // every reply, for X12

    void open() {
        launch_scripted(deployment(true));
        require(ready() && owner(), "signed-in owner");
    }
    std::string act(std::string_view path, std::string_view json, std::string_view lines) {
        return replies.emplace_back(wire(post_json(path, json, lines)).bytes);
    }
    std::string act(std::string_view path, std::string_view json) {
        return act(path, json, auth());
    }
    // The token of a complete 200 reply of issue with `generation`, otherwise empty.
    std::string make(std::string_view name, std::string_view seen, std::string_view generation) {
        const auto reply = act(issuePath, body(name, seen));
        const auto head = R"({"overlay":")" + std::string(name) + R"(","generation":")" +
                          std::string(generation) + R"(","link":")" + std::string(origin) +
                          "/overlay/" + std::string(name) + "#credential=";
        const auto at = reply.find("#credential=");
        const auto token = at == std::string::npos ? std::string() : reply.substr(at + 12, 68);
        static const QRegularExpression form("^ov1\\.[0-9a-f]{64}$");
        return form.match(QString::fromStdString(token)).hasMatch() &&
                       reply == ok_reply(head + token + "\"}")
                   ? token
                   : std::string();
    }
    static std::string revoked(std::string_view name, std::string_view generation,
                               std::string_view disposition = "revoked") {
        return ok_reply(R"({"overlay":")" + std::string(name) + R"(","generation":")" +
                        std::string(generation) + R"(","disposition":")" +
                        std::string(disposition) + R"("})");
    }
    std::string state() {
        return replies.emplace_back(wire(request("GET", statePath, auth())).bytes);
    }
    static std::string entry(std::string_view name, std::string_view value = "none",
                             std::string_view generation = "0", const QVariant &utc = {}) {
        return R"({"overlay":")" + std::string(name) + R"(","state":")" + std::string(value) +
               R"(","generation":")" + std::string(generation) + R"(","changed_utc_ms":)" +
               (utc.isNull() ? "null" : '"' + utc.toString().toStdString() + '"') + "}";
    }
    static std::string states(const std::string &a, const std::string &b) {
        return ok_reply(R"({"overlays":[)" + a + "," + b + "]}");
    }
    std::string poll(std::string_view path, std::string_view token) {
        return wire(pollRequest(path, bearer(token))).bytes;
    }
    bool opens(std::string_view path, std::string_view token) {
        return poll(path, token).starts_with("HTTP/1.1 200 OK\r\n");
    }
    // category, operation, actor, target, subject, time
    Rows actions() {
        Rows out;
        for (const auto &row : image("subathon_identity_security_audit WHERE category LIKE "
                                     "'overlay_link_%' ORDER BY ordinal"))
            out.append(row.mid(2));
        return out;
    }
    Rows console() { return image("subathon_overlay_grant_audit ORDER BY projection,generation"); }
    Rows grants() { return image("subathon_overlay_grants ORDER BY projection"); }
    auto store() { return std::tuple(grants(), console(), history()); }
    QVariantList action(const char *category, const char *target, const char *generation) {
        return {QString(category), QByteArray::fromHex("0a01"),
                value("SELECT account_ref FROM subathon_accounts WHERE account_ref<>X'42'"),
                QByteArray(target), QByteArray(generation)};
    }
    // A second signed-in account B beside the owner: its session is the owner's under another
    // token.
    void other(const std::string &token) {
        const auto digest = std::get<AccountSessionDigest>(prepare_account_session(token));
        const auto hex = QByteArray(reinterpret_cast<const char *>(digest.data()), 32).toHex();
        exec("INSERT INTO subathon_accounts VALUES(X'49',X'42',1,X'45',X'52')");
        exec("INSERT INTO subathon_account_sessions SELECT installation_ref,X'42',X'5342',"
             "installation_epoch_ref,X'45',X'52',digest_format,X'" +
             hex +
             "',state,retention,lifetime_started_utc_ms,authenticated_utc_ms,expires_utc_ms "
             "FROM subathon_account_sessions LIMIT 1");
    }
};
} // namespace

class OverlayLinksTests final : public QObject {
    Q_OBJECT
  private Q_SLOTS:
    void X01() {
        Links r;
        r.open();
        const auto before = QDateTime::currentMSecsSinceEpoch();
        const auto token = r.make("timer", "0", "1");
        const auto after = QDateTime::currentMSecsSinceEpoch();
        QVERIFY(!token.empty());
        QVERIFY(r.poll(timer, token) == ok_reply(l01));
        const auto rows = r.actions();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows[0].first(5), r.action("overlay_link_created", "timer", "1"));
        const auto utc = rows[0][5].toLongLong();
        QVERIFY(before <= utc && utc <= after);
        QVERIFY(r.console().isEmpty());
        QCOMPARE(r.count("subathon_overlay_grants WHERE projection=1 AND generation=1"), 1);
        QVERIFY(r.state() ==
                Links::states(Links::entry("timer", "active", "1", utc), Links::entry("progress")));
    }
    void X02() {
        Links r;
        r.open();
        QVERIFY(r.startTimer());
        const auto old = r.make("timer", "0", "1"), sibling = r.make("progress", "0", "1");
        QVERIFY(!old.empty() && !sibling.empty() && old != sibling);
        const auto next = r.make("timer", "1", "2");
        QVERIFY(!next.empty() && next != old);
        QVERIFY(r.opens(timer, next) && r.poll(timer, old) == forbidden);
        QVERIFY(r.opens(progress, sibling));
        QCOMPARE(r.actions().last().first(5), r.action("overlay_link_replaced", "timer", "2"));
    }
    void X03() {
        Links r;
        r.open();
        const auto token = r.make("timer", "0", "1");
        QVERIFY(!token.empty() && r.opens(timer, token));
        QVERIFY(r.act(revokePath, body("timer", "1")) == Links::revoked("timer", "2"));
        QVERIFY(r.poll(timer, token) == forbidden);
        const auto last = r.actions().last();
        QCOMPARE(last.first(5), r.action("overlay_link_revoked", "timer", "2"));
        QCOMPARE(r.grants(), (Rows{{QByteArray("I"), 1, 2, QByteArray(32, '\0')}}));
        QVERIFY(r.state() == Links::states(Links::entry("timer", "revoked", "2", last[5]),
                                           Links::entry("progress")));
    }
    void X04() {
        Links r;
        r.open();
        QVERIFY(!r.make("timer", "0", "1").empty());
        QVERIFY(r.act(revokePath, body("timer", "1")) == Links::revoked("timer", "2"));
        const auto before = r.store();
        QVERIFY(r.act(revokePath, body("timer", "2")) == Links::revoked("timer", "2", "unchanged"));
        QVERIFY(r.act(revokePath, body("timer", "1")) == conflict);
        QVERIFY(r.act(issuePath, body("timer", "1")) == conflict);
        // Never made.
        QVERIFY(r.act(revokePath, body("progress", "0")) ==
                Links::revoked("progress", "0", "unchanged"));
        QVERIFY(r.act(revokePath, body("progress", "1")) == conflict);
        QVERIFY(r.store() == before);
    }
    void X05() {
        Links r;
        r.open();
        const auto first = r.make("timer", "0", "1");
        QVERIFY(!first.empty());
        QVERIFY(r.act(revokePath, body("timer", "1")) == Links::revoked("timer", "2"));
        const auto second = r.make("timer", "2", "3");
        QVERIFY(!second.empty() && r.opens(timer, second) && r.poll(timer, first) == forbidden);
        QCOMPARE(r.actions().last().first(5), r.action("overlay_link_created", "timer", "3"));
        QVERIFY(r.act(revokePath, body("timer", "3")) == Links::revoked("timer", "4"));
        const auto third = r.issueLink(timer);
        QVERIFY(r.opens(timer, third) && r.poll(timer, second) == forbidden);
        QVERIFY(r.poll(timer, first) == forbidden);
        const auto rows = r.console();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows[0].first(5), (QVariantList{QByteArray("I"), 1, 5, QString("local-console"),
                                                 QString("replace")}));
        QCOMPARE(r.actions().size(), 4);
    }
    void X06() {
        Links r;
        r.open();
        const auto console = r.issueLink(timer);
        QVERIFY(r.opens(timer, console));
        const auto made = r.console();
        QVERIFY(r.state() == Links::states(Links::entry("timer", "active", "1", made[0][5]),
                                           Links::entry("progress")));
        const auto next = r.make("timer", "1", "2");
        QVERIFY(!next.empty() && r.opens(timer, next) && r.poll(timer, console) == forbidden);
        QCOMPARE(r.actions().last().first(5), r.action("overlay_link_replaced", "timer", "2"));
        const auto again = r.issueLink(timer);
        QVERIFY(r.opens(timer, again) && r.poll(timer, next) == forbidden);
        QVERIFY(r.act(revokePath, body("timer", "3")) == Links::revoked("timer", "4"));
        QVERIFY(r.poll(timer, again) == forbidden);
        QCOMPARE(r.actions().last().first(5), r.action("overlay_link_revoked", "timer", "4"));
    }
    void X07() {
        Links r;
        r.open();
        QVERIFY(!r.make("timer", "0", "1").empty());
        const std::string token(64, 'b');
        r.other(token);
        const auto before = r.store();
        for (const auto &[lines, reply] :
             {std::pair{std::string(), unauthorized}, std::pair{bearer(token), forbidden}}) {
            QVERIFY(r.wire(request("GET", statePath, lines)).bytes == reply);
            // The present generation, then a stale one: never a 409.
            for (const auto seen : {"1", "0"}) {
                QVERIFY(r.act(issuePath, body("timer", seen), lines) == reply);
                QVERIFY(r.act(revokePath, body("timer", seen), lines) == reply);
            }
        }
        QVERIFY(r.store() == before);
        QVERIFY(!r.make("timer", "1", "2").empty());
    }
    void X08() {
        Links r;
        r.open();
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        const auto token = r.make("timer", "0", "1");
        QVERIFY(!token.empty() && r.opens(timer, token));
        QVERIFY(r.state().starts_with("HTTP/1.1 200 OK\r\n"));
        QVERIFY(r.act(revokePath, body("timer", "1")) == Links::revoked("timer", "2"));
    }
    void X09() {
        Links r;
        r.open();
        const auto token = r.make("timer", "0", "1");
        QVERIFY(!token.empty());
        const auto before = r.store();
        QVERIFY(r.act(issuePath, body("timer", "0")) == conflict); // the same command again
        QVERIFY(r.store() == before && r.opens(timer, token));
    }
    void X10() {
        Links r;
        r.open();
        const auto linkless = [&](const std::string &reply) {
            return reply.find("ov1.") == std::string::npos &&
                   reply.find("credential") == std::string::npos &&
                   !reply.starts_with("HTTP/1.1 200");
        };
        QVERIFY(!r.make("progress", "0", "1").empty());
        // The writer refuses: every completion admits the next filler, so its queue stays full.
        const auto before = r.store();
        bool full = true;
        qsizetype pending = 0;
        std::function<void()> fill = [&] {
            while (full && r.program->enqueue(
                               [](SqliteWorkContext context) {
                                   context.begin().rollback();
                                   return QVariant{};
                               },
                               [&](SqliteWorkResult) {
                                   --pending;
                                   fill();
                               }) == StorageError::none)
                ++pending;
        };
        fill();
        QVERIFY(pending > 0);
        QVERIFY(linkless(r.act(issuePath, body("timer", "0"))));
        full = false;
        QVERIFY(QTest::qWaitFor([&] { return pending == 0; }, 10000));
        QVERIFY(r.store() == before);
        // The commit's acknowledgement is lost. One attempt, and no link.
        using Fault = subathon::server::testing::WorkControlFault;
        QCOMPARE(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                     *r.writer, Fault::lose_next_commit_ack),
                 StorageError::none);
        QVERIFY(linkless(r.act(issuePath, body("timer", "0"))));
        QCOMPARE(r.actions().size(), 2);
        QCOMPARE(r.count("subathon_overlay_grants WHERE projection=1 AND generation=1"), 1);
        // The unknown outcome stopped the writer.
        QVERIFY(linkless(r.act(issuePath, body("timer", "1"))));
        QVERIFY(r.actions().size() == 2);
    }
    void X11() {
        Links r;
        r.open();
        const auto before = r.store();
        std::vector<std::string> bodies{
            "{}",
            "[]",
            body("scene", "0"),
            body("timer", "0", "0"),
            body("timer", "0", ""),
            body("timer", "0", "0A"),
            R"({"overlay":"timer","operation_id":"0a","expected_revision":"0","link":"x"})",
            R"({"operation_id":"0a","expected_revision":"0"})",
            R"({"overlay":"timer","expected_revision":"0"})",
            R"({"overlay":"timer","operation_id":"0a"})",
            R"({"overlay":1,"operation_id":"0a","expected_revision":"0"})",
            R"({"overlay":"timer","operation_id":10,"expected_revision":"0"})",
            R"({"overlay":"timer","operation_id":"0a","expected_revision":0})"};
        for (const auto seen :
             {"", "01", "-1", "+1", "9223372036854775808", "10000000000000000000"})
            bodies.push_back(body("timer", seen));
        for (const auto path : {issuePath, revokePath})
            for (const auto &json : bodies) {
                const auto reply = r.act(path, json);
                QVERIFY2(reply == invalid, (json + " -> " + reply).c_str());
                QVERIFY(r.act(path, json, "") == invalid); // before the credentials
            }
        for (const auto path : {issuePath, revokePath}) {
            const auto reply = r.act(path, body("timer", "0", std::string(514, 'f')));
            QVERIFY(reply.starts_with("HTTP/1.1 413 ") &&
                    reply.ends_with(R"({"code":"resource_limit","correlation_id":null})"));
        }
        QVERIFY(r.store() == before);
        // Both ends of the accepted range.
        QVERIFY(r.act(issuePath, body("timer", "9223372036854775807")) == conflict);
        QVERIFY(r.act(issuePath, body("timer", "0", std::string(512, 'f')))
                    .starts_with("HTTP/1.1 200"));
    }
    void X12() {
        // The shipped server, so both output streams are captured through shutdown.
        Links r;
        r.configure();
        QVERIFY(r.boot());
        QVERIFY(r.enrollCode(Stack::code_of(r.issue().output)) && r.signIn());
        struct Secret {
            QByteArray token, digest;
        };
        std::vector<Secret> secrets;
        const auto keep = [&](const std::string &token) {
            const auto digest =
                r.value("SELECT digest FROM subathon_overlay_grants WHERE projection=1");
            secrets.push_back({bytes_of(token), digest.toByteArray()});
            return !token.empty() && digest.toByteArray().size() == 32 && !r.state().empty();
        };
        QVERIFY(keep(r.make("timer", "0", "1")) && keep(r.make("timer", "1", "2")));
        QVERIFY(r.act(issuePath, body("timer", "1")) == conflict);
        QVERIFY(r.act(revokePath, body("timer", "2")) == Links::revoked("timer", "3"));
        QVERIFY(r.act(revokePath, body("timer", "3")) == Links::revoked("timer", "3", "unchanged"));
        QVERIFY(keep(r.make("timer", "3", "4")));
        const auto console = r.issueLink(timer);
        QVERIFY(keep(console) && keep(r.make("timer", "5", "6")));
        QVERIFY(r.shutdown());
        const auto log = r.diagnostics + r.server.process.readAllStandardError() +
                         r.server.process.readAllStandardOutput();
        QVERIFY(!log.contains("ov1.") && !log.contains("#credential="));
        for (const auto &[token, digest] : secrets) {
            const auto hex = token.mid(4);
            const auto carried = std::ranges::count_if(
                r.replies, [&](const auto &reply) { return bytes_of(reply).contains(hex); });
            QCOMPARE(carried, bytes_of(console) == token ? 0 : 1);
            for (const auto &form : {digest, digest.toHex(), digest.toBase64()}) {
                QVERIFY(!log.contains(form));
                for (const auto &reply : r.replies)
                    QVERIFY(!bytes_of(reply).contains(form));
            }
            QVERIFY(!log.contains(hex));
            const auto raw = QByteArray::fromHex(hex);
            for (const auto &table : r.image("sqlite_schema WHERE type='table'")) {
                const auto name = table[1].toString();
                for (const auto &row : r.image('"' + name + '"'))
                    for (const auto &cell : row) {
                        const auto data = cell.toByteArray();
                        QVERIFY(!data.contains(hex) && !data.contains(raw) &&
                                !data.contains("#credential=") && !data.contains(digest.toHex()));
                        QVERIFY(!data.contains(digest) || (name == "subathon_overlay_grants" &&
                                                           digest == secrets.back().digest));
                    }
            }
        }
    }
    void X16() {
        Links r;
        r.open();
        const auto token = r.make("timer", "0", "1");
        QVERIFY(!token.empty() && r.opens(timer, token));
        const auto sound = r.state();
        QVERIFY(sound.starts_with("HTTP/1.1 200 OK\r\n"));
        const QString audit("UPDATE subathon_identity_security_audit SET ");
        const QString row(" WHERE category LIKE 'overlay_link_%'");
        for (const auto &[damage, undo] :
             {std::pair{QString("UPDATE subathon_overlay_grants SET generation=7"),
                        QString("UPDATE subathon_overlay_grants SET generation=1")},
              std::pair{audit + "target_ref=X'70726F6772657373'" + row,
                        audit + "target_ref=X'74696D6572'" + row},
              std::pair{audit + "category='overlay_link_revoked'" + row,
                        audit + "category='overlay_link_created'" + row},
              std::pair{audit + "subject_ref=X'3031'" + row, audit + "subject_ref=X'31'" + row}}) {
            r.exec(damage);
            const auto before = r.store();
            QVERIFY(r.poll(timer, token) == unavailable);
            QVERIFY(r.act(issuePath, body("timer", "1")) == unavailable);
            QVERIFY(r.act(revokePath, body("timer", "1")) == unavailable);
            QVERIFY(r.state() == unavailable);
            QVERIFY(r.store() == before);
            r.exec(undo);
            QVERIFY(r.state() == sound && r.opens(timer, token));
        }
        // Damage of the timer link does not stop a command on the other overlay.
        r.exec("UPDATE subathon_overlay_grants SET generation=7");
        QVERIFY(!r.make("progress", "0", "1").empty() && r.state() == unavailable);
    }
    void X17() {
        Links r;
        r.open();
        const auto token = r.make("timer", "0", "1");
        QVERIFY(!token.empty() && r.opens(timer, token));
        QVERIFY(r.act(revokePath, body("timer", "1")) == Links::revoked("timer", "2"));
        for (const auto &value :
             {token, "ov1." + std::string(64, '0'), "ov1." + std::string(64, 'f'), token})
            QVERIFY(r.poll(timer, value) == forbidden);
    }
    // §3: without the verified origin issue is refused before anything is written.
    void C10() {
        Links r;
        auto d = r.deployment(true);
        d.origin = "https://other.example";
        r.launch_scripted(std::move(d));
        QVERIFY(r.ready() && r.owner());
        const auto before = r.store();
        QVERIFY(r.state() == Links::states(Links::entry("timer"), Links::entry("progress")));
        QVERIFY(r.act(issuePath, body("timer", "0")) == unavailable);
        QVERIFY(r.act(revokePath, body("timer", "0")) == Links::revoked("timer", "0", "unchanged"));
        QVERIFY(r.store() == before);
    }
};
QTEST_GUILESS_MAIN(OverlayLinksTests)
#include "overlay_links_tests.moc"
