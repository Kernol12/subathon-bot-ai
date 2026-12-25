// SPDX-License-Identifier: GPL-3.0-or-later
// http-api-setup-rules-v1, examples Y01–Y14 of the read (#1729).
// Expected bytes come from the contract, never from the program.
#include "assembly_fixture.hpp"
#include "program/setup_rules.hpp"

using namespace assembly;
namespace {
constexpr auto rulesPath = "/api/v1/setup/rules"sv;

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

const QByteArray sample = readFile(API_009A_SAMPLE);
// The package example: the rules of the sample.
const QByteArray example = readFile(SETUP_EXAMPLES "/setup-rules.json").trimmed();

// The version of the settings in the reply: the file or, after a save, the file with its timer
// value replaced (server_file_configuration.hpp, VERSION).
QByteArray version(const QByteArray &file) {
    return ("server-file/2/" + QCryptographicHash::hash(file, QCryptographicHash::Sha256).toHex())
        .toHex();
}
// The example for a file with the same rules.
QByteArray rulesOf(const QByteArray &file) { return edit(example, version(sample), version(file)); }

// Rules are written once, with a mark at each difference between file and reply (contract §2):
// #1# is an integer and @main@ an identifier. Every other byte is the same in both.
QByteArray text(const QByteArray &marked, bool reply) {
    QByteArray out;
    const auto parts = marked.split('@');
    for (qsizetype i = 0; i < parts.size(); ++i)
        out += i % 2 ? '"' + (reply ? parts[i].toHex() : parts[i]) + '"' : parts[i];
    return out.replace("#", reply ? "\"" : "");
}
QByteArray withRules(const QByteArray &definitions) {
    const QByteArray key = "\"definitions\": ";
    return sample.first(sample.indexOf(key) + key.size()) + text(definitions, false) + "}}";
}
QByteArray expected(const QByteArray &definitions) {
    return R"({"configuration_ref":")" + version(withRules(definitions)) +
           R"(","maximum_chain_depth":"32","maximum_generated_events":"256","definitions":)" +
           text(definitions, true) + '}';
}
api_negotiation::Reply shown(const QByteArray &definitions) {
    return pg::setup_rules::reply(
        std::get<ServerFileConfiguration>(decode_server_file(withRules(definitions))));
}
void check(const QByteArray &definitions) {
    const auto reply = shown(definitions);
    QCOMPARE(reply.status, 200);
    QCOMPARE(bytes_of(reply.body), expected(definitions));
}

QByteArray action(const QByteArray &ref, const QByteArray &fixed, bool score = false) {
    return R"({"action_ref":@)" + ref + R"(@,"version_ref":@1@,"delta":{"unit":")" +
           (score ? "micro_points" : "milliseconds") + R"(","target_ref":)" +
           (score ? "@track@" : "@main@") + R"(,"fixed":")" + fixed + "\"}}";
}
QByteArray rule(const QByteArray &ref, const QByteArray &priority, const QByteArray &condition,
                const QByteArray &triggers, const QByteArray &actions) {
    return R"({"rule_ref":@)" + ref + R"(@,"version_ref":@2@,"name":"n","description":"",)" +
           R"("enabled":true,"priority":#)" + priority +
           R"(#,"exclusive_group_ref":null,"excluded_rule_refs":[],"common_condition":[)" +
           condition + R"(],"triggers":[)" + triggers + R"(],"actions":[)" + actions + "]}";
}
const QByteArray cheer = R"({"kind":"cheer","condition":[]})";
const QByteArray escaped = "\"a\\\"b\\\\c\\nd\\u0001é\"";

struct RulesRig : AssemblyRig {
    void open() {
        launch_scripted(deployment(true));
        require(ready() && owner(), "signed-in owner");
    }
    std::string rules(std::string_view lines) {
        return wire(request("GET", rulesPath, lines)).bytes;
    }
    std::string rules() { return rules(auth()); }
    // The shipped server, a process of its own, on `bytes`.
    bool bootFile(const QByteArray &bytes) {
        file = dir.filePath("rules-" + QString::number(launchIndex) + ".json");
        config = bytes;
        writeOnce(file, config);
        return boot(true, {}, [&] { return diagnostics.contains("Twitch setup unavailable"); });
    }
    void first(const QByteArray &bytes) {
        require(bootFile(bytes) && libraryOwner() && signIn(),
                "signed-in owner of the shipped server");
    }
};
} // namespace

#define REPLY(actual, expected) QCOMPARE(bytes_of(actual), bytes_of(expected))
#define RULES(actual, body) REPLY(actual, ok_reply((body).toStdString()))

class SetupRulesTests final : public QObject {
    Q_OBJECT
  private slots:
    void Y01() {
        RulesRig r;
        r.open();
        RULES(r.rules(), example);
    }
    void Y02() {
        const QByteArray condition =
            R"({"all":[#1#,#2#,#3#]},{"any":[#4#,#5#,#6#,#7#]},{"not":#8#},)"
            R"({"any":[#9#,#10#,#11#,#12#,#13#,#14#,#15#,#16#,#17#,#18#,#19#]},)"
            R"({"text":{"field":"provider","op":"equal","value":"twitch"}},)"
            R"({"text":{"field":"source_account","op":"not_equal","value":"7"}},)"
            R"({"text":{"field":"connection_ref","op":"equal","value":"c"}},)"
            R"({"text":{"field":"actor_display_name","op":"equal","value":""}},)"
            R"({"flag":{"field":"paused","op":"not_equal","value":true}},)"
            R"({"integer":{"field":"source_utc_ms","op":"equal","value":#1#}},)"
            R"({"integer":{"field":"arrival_utc_ms","op":"not_equal","value":#2#}},)"
            R"({"integer":{"field":"main_remaining_ms","op":"less","value":#3#}},)"
            R"({"integer":{"field":"grace_remaining_ms","op":"at_most","value":#4#}},)"
            R"({"integer":{"field":"score_micro_points","op":"greater","value":#-5#}},)"
            R"({"actor":{"provider":"p","source_account":"s","actor_id":"a","op":"not_equal"}},)"
            R"({"timer_lifecycle":{"value":"ready","op":"equal"}},)"
            R"({"timer_lifecycle":{"value":"active","op":"not_equal"}},)"
            R"({"timer_lifecycle":{"value":"finished","op":"equal"}},)"
            R"({"countdown_phase":{"value":"main","op":"equal"}},)"
            R"({"countdown_phase":{"value":"grace","op":"not_equal"}})";
        const QByteArray triggers =
            R"({"kind":"subscription","condition":[{"any":[#1#,#2#,#3#]},)"
            R"({"text":{"field":"subscription_tier","op":"equal","value":"1000"}},)"
            R"({"text":{"field":"subscription_classification","op":"equal","value":"new"}},)"
            R"({"money":{"field":"subscription_valuation","op":"at_least","amount":"4","currency":"EUR"}}]},)"
            R"({"kind":"gift_bundle","condition":[{"count":{"field":"gift_count","op":"at_least","value":#5#}}]},)"
            R"({"kind":"cheer","condition":[{"count":{"field":"bits","op":"less","value":#100#}}]},)"
            R"({"kind":"payment_received","condition":[{"all":[#1#,#2#,#3#,#4#,#5#]},)"
            R"({"text":{"field":"payment_kind","op":"equal","value":"tip"}},)"
            R"({"money":{"field":"source_amount","op":"greater","amount":"5","currency":"USD"}},)"
            R"({"payment_evidence":{"value":"unconfirmed","op":"equal"}},)"
            R"({"payment_evidence":{"value":"confirmed","op":"not_equal"}},)"
            R"({"payment_evidence":{"value":"not_applicable","op":"equal"}}]},)"
            R"({"kind":"payment_confirmed","condition":[]},{"kind":"refund","condition":[]},)"
            R"({"kind":"support_aggregate_change","condition":[)"
            R"({"money":{"field":"aggregate_amount","op":"at_most","amount":"6","currency":"EUR"}}]},)"
            R"({"kind":"chat_command","condition":[{"any":[#1#,#2#,#3#,#4#,#5#,#6#]},)"
            R"({"text":{"field":"command_ref","op":"equal","value":"go"}},)"
            R"({"flag":{"field":"chat_broadcaster","op":"equal","value":true}},)"
            R"({"flag":{"field":"chat_moderator","op":"equal","value":false}},)"
            R"({"flag":{"field":"chat_vip","op":"equal","value":true}},)"
            R"({"flag":{"field":"chat_subscriber","op":"equal","value":true}},)"
            R"({"flag":{"field":"chat_unsubscribed","op":"equal","value":true}}]},)"
            R"({"kind":"manual_adjustment","condition":[)"
            R"({"integer":{"field":"adjustment_ms","op":"greater","value":#0#}}]},)"
            R"({"kind":"schedule","condition":[)"
            R"({"text":{"field":"schedule_ref","op":"equal","value":"s"}}]},)"
            R"({"kind":"timer_expiry","condition":[{"any":[#1#,#2#,#3#,#4#,#5#,#6#]},)"
            R"({"timer_transition":{"value":"main_expired","op":"equal"}},)"
            R"({"timer_transition":{"value":"grace_started","op":"equal"}},)"
            R"({"timer_transition":{"value":"grace_expired","op":"equal"}},)"
            R"({"timer_transition":{"value":"confirmation_required","op":"equal"}},)"
            R"({"timer_transition":{"value":"hard_end_reached","op":"equal"}},)"
            R"({"timer_transition":{"value":"finished","op":"equal"}}]},)"
            R"({"kind":"milestone_completion","condition":[)"
            R"({"text":{"field":"milestone_ref","op":"equal","value":"m1"}}]},)"
            R"({"kind":"modifier_activation","condition":[)"
            R"({"text":{"field":"modifier_ref","op":"equal","value":"x"}}]},)"
            R"({"kind":"modifier_expiry","condition":[]},{"kind":"named_event","condition":[)"
            R"({"text":{"field":"event_name","op":"equal","value":"e"}}]})";
        check('[' +
              rule("b", "0", condition, triggers, action("t", "1") + ',' + action("p", "2", true)) +
              ',' + rule("a", "1", "", cheer + ',' + cheer, "") + ']');
    }
    void Y03() {
        const QByteArray count =
            R"({"kind":"cheer","condition":[{"count":{"field":"bits","op":"equal","value":#18446744073709551615#}}]})";
        const QByteArray amount =
            R"({"kind":"refund","condition":[{"money":{"field":"source_amount","op":"equal","amount":"1.50","currency":"EUR"}}]})";
        check('[' +
              rule("low", "-9223372036854775808", "", count,
                   action("x", "-0.4") + ',' + action("y", "0") + ',' +
                       action("z", "9007199254740993", true)) +
              ',' + rule("high", "9223372036854775807", "", amount, "") + ']');
    }
    void Y04() {
        auto off = rule("off", "1", "", cheer, action("t", "1"));
        off = edit(off, "\"n\"", escaped);
        off = edit(off, "\"\"", escaped);
        off = edit(off, R"("enabled":true)", R"("enabled":false)");
        off = edit(off, R"("exclusive_group_ref":null)", R"("exclusive_group_ref":@one@)");
        off = edit(off, R"("excluded_rule_refs":[])", R"("excluded_rule_refs":[@on@])");
        const QByteArray definitions = '[' + off + ',' + rule("on", "0", "", cheer, "") + ']';
        const auto reply = shown(definitions);
        QCOMPARE(reply.status, 200);
        QVERIFY(std::ranges::none_of(reply.body, [](unsigned char c) { return c < 0x20; }));
        const auto parsed = QJsonDocument::fromJson(bytes_of(reply.body));
        QVERIFY(parsed.isObject());
        QCOMPARE(parsed, QJsonDocument::fromJson(expected(definitions)));
    }
    void Y05() { check("[]"); }
    void Y06() {
        QByteArray actions;
        for (int i = 1000; i < 1570; ++i)
            actions += (i > 1000 ? "," : "") + action(QByteArray::number(i), "1");
        const auto filled = [&](qsizetype size) {
            const auto described = '"' + QByteArray(size, 'x') + '"';
            return '[' + edit(rule("r", "0", "", cheer, actions), "\"\"", described) + ']';
        };
        const auto room = 65536 - expected(filled(0)).size();
        QVERIFY2(0 < room && room < 4096, qPrintable(QString::number(room)));
        check(filled(room));
        const auto over = shown(filled(room + 1));
        QCOMPARE(over.status, 503);
        QCOMPARE(over.body, R"({"code":"unavailable","correlation_id":null})");
    }
    void Y07() {
        RulesRig r;
        r.first(sample);
        RULES(r.rules(), example);
        constexpr auto longer =
            R"({"initial_main_ms":"3500000","maximum_main_ms":"3510000","hard_end_utc_ms":null,)"
            R"("end_mode":"grace","grace_duration_ms":"120000","grace_reuse":"fresh",)"
            R"("operation_id":"0a01","expected_revision":"0"})"sv;
        REPLY(r.wire(RulesRig::post_json("/api/v1/setup/time/save", longer, r.auth())).bytes,
              ok_reply(R"({"revision":"1"})"));
        const auto timer =
            r.value("SELECT document FROM subathon_setup_sections").toString().toUtf8();
        const auto inForce = [&](const QByteArray &file) {
            const auto begin = file.indexOf("\"timer\": ") + 9;
            return file.first(begin) + timer + file.sliced(file.indexOf('}', begin) + 1);
        };
        RULES(r.rules(), rulesOf(inForce(sample)));
        // The same values once more: another revision of the timer, the same settings in force.
        const auto again =
            edit(edit(QByteArray::fromStdString(std::string(longer)), "0a01", "0a02"),
                 "revision\":\"0\"", "revision\":\"1\"")
                .toStdString();
        REPLY(r.wire(RulesRig::post_json("/api/v1/setup/time/save", again, r.auth())).bytes,
              ok_reply(R"({"revision":"2"})"));
        RULES(r.rules(), rulesOf(inForce(sample)));
        QVERIFY(r.shutdown());
        r.closeReader();
        const auto changed = edit(sample, "\"60000\"", "\"5000\"");
        QVERIFY(r.bootFile(changed));
        RULES(r.rules(), edit(rulesOf(inForce(changed)), "\"60000\"", "\"5000\""));
        QVERIFY(r.shutdown());
    }
    void Y08() {
        RulesRig r;
        r.open();
        RULES(r.rules(), example);
        QVERIFY(r.startTimer());
        RULES(r.rules(), example);
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        REPLY(r.exchange(RulesRig::get(r.auth())), ok_reply(l04)); // the clock stands
        RULES(r.rules(), example);
    }
    void Y09() {
        RulesRig r;
        r.open();
        // A second signed-in account B: its session is the owner's under another token.
        const std::string token(64, 'b');
        const auto digest = std::get<AccountSessionDigest>(prepare_account_session(token));
        const auto hex = QByteArray(reinterpret_cast<const char *>(digest.data()), 32).toHex();
        r.exec("INSERT INTO subathon_accounts VALUES(X'49',X'42',1,X'45',X'52')");
        r.exec("INSERT INTO subathon_account_sessions SELECT installation_ref,X'42',X'5342',"
               "installation_epoch_ref,X'45',X'52',digest_format,X'" +
               hex +
               "',state,retention,lifetime_started_utc_ms,authenticated_utc_ms,expires_utc_ms "
               "FROM subathon_account_sessions LIMIT 1");
        REPLY(r.rules(""), unauthorized);
        REPLY(r.rules(bearer(token)), forbidden);
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        RULES(r.rules(), example);
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        REPLY(r.rules(), unauthorized);
    }
    void Y10() {
        // Every reply is collected first, so that one run shows all three.
        std::string replies;
        for (const auto &[section, document] : std::vector<std::pair<QString, QByteArray>>{
                 {"rules", "{}"},
                 {"timer", "{}"},
                 {"timer", R"({"timer_ref":"main","initial_main_ms":9000,"maximum_main_ms":null,)"
                           R"("end_mode":"immediate","grace_duration_ms":1,"grace_reuse":"fresh",)"
                           R"("hard_end_utc_ms":null})"}}) {
            RulesRig r;
            r.first(sample);
            RULES(r.rules(), example);
            r.exec("INSERT INTO subathon_setup_sections VALUES(X'49','" + section + "',1,CAST(X'" +
                   document.toHex() + "' AS TEXT),X'41',500)");
            replies += r.rules();
        }
        REPLY(replies, unavailable + unavailable + unavailable);
    }
    void Y11() {
        RulesRig r;
        r.open();
        const auto repeated = [&] {
            const auto db = readFile(r.db), wal = readFile(r.db + "-wal");
            for (int i = 0; i < 3; ++i)
                RULES(r.rules(), example);
            QVERIFY(readFile(r.db) == db && readFile(r.db + "-wal") == wal);
        };
        repeated();
        QVERIFY(r.startTimer());
        repeated();
    }
    void Y12() {
        RulesRig r;
        auto file = edit(sample, "Subscription or cheer", "SecretRule");
        file = edit(file, "\"sub\"", "\"SecretRef\"").replace("\"main\"", "\"SecretTimer\"");
        r.first(file);
        const auto reply = r.rules();
        QVERIFY(r.shutdown());
        auto named = edit(rulesOf(file), "Subscription or cheer", "SecretRule");
        named = edit(named, "\"737562\"", '"' + QByteArray("SecretRef").toHex() + '"');
        named = edit(named, "\"6d61696e\"", '"' + QByteArray("SecretTimer").toHex() + '"');
        RULES(reply, named);
        const auto log = r.diagnostics + r.server.process.readAllStandardError() +
                         r.server.process.readAllStandardOutput();
        QVERIFY(log.contains("listening "));
        for (const auto &marker :
             {QByteArray("Secret"), QByteArray("Secret").toHex(), version(file), bytes_of(r.token)})
            QVERIFY(!log.contains(marker));
    }
    void Y13() {
        const auto offer =
            post("/api/v1/negotiate",
                 R"({"supported_versions":["api.v1"],"required_capabilities":[]})", false);
        {
            RulesRig r;
            r.configure();
            QVERIFY(r.boot(false));
            REPLY(r.wire(offer).bytes,
                  ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            QVERIFY(r.shutdown());
        }
        RulesRig r;
        pending_store(r.db);
        r.open();
        REPLY(r.exchange(RulesRig::get(r.auth())), unavailable); // the pending review
        RULES(r.rules(), example);
        REPLY(
            r.exchange(offer),
            ok_reply(R"({"selected_version":"api.v1","capabilities":["api.milestone-progress.v1",)"
                     R"("api.timer-lifecycle.v1","api.owner-setup.v1","api.login.v1",)"
                     R"("api.setup-status.v1","api.setup-trial.v1","api.provider-status.v1",)"
                     R"("api.overlay-links.v1","api.twitch-setup.v1",)"
                     R"("api.streamelements-setup.v1","api.contribution-review.v1",)"
                     R"("api.setup-time.v1","api.setup-rules.v1"]})"));
    }
    void Y14() {
        RulesRig r;
        r.open();
        const auto read = [&] { return r.ending(request("GET", rulesPath, r.auth())); };
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        QCOMPARE(read(), refused_at_once);
        QVERIFY(queue.drain());
        RULES(r.rules(), example);
        r.lose_next_commit();
        QCOMPARE(read(), closed_at_once);
    }
};
QTEST_GUILESS_MAIN(SetupRulesTests)
#include "setup_rules_tests.moc"
