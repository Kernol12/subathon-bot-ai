// SPDX-License-Identifier: GPL-3.0-or-later
// #1330 (http-api-contribution-review-v1): the owner's four routes for held Twitch contributions
// over the real Host, writer, SQLite and rule host, with the scripted Twitch of #978. That suite's
// rig is shared by include. Its hooks are defined here, and its main() starts the HR rows below.
#include "provider_status_tests.cpp"

#include "program/review_routes.hpp"
#include "program/review_service.hpp"
#include "program/writer_profile.hpp"
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

QByteArray read978(QString path) {
    QFile input(path);
    require(input.open(QIODevice::ReadOnly), "fixture");
    return input.readAll();
}
QJsonObject example978(QString name) {
    return QJsonDocument::fromJson(read978(SETUP_EXAMPLES "/" + name + ".json")).object();
}
// Start 80,000 ms, cap 82,000 ms. From 100 bits: 5,000 ms and 2.5 points on the track `goals`,
// with the targets m1, m2 and m3 at 1, 2 and 4 points.
void open978(AssemblyRig &r, p::Reader reader, bool twitch) {
    auto config = read978(API_009A_SAMPLE);
    const auto set = [&config](const char *from, const char *to) {
        require(config.count(from) == 1, "one place in the sample");
        config.replace(from, to);
    };
    set("3600000", "80000");
    set(R"("maximum_main_ms": null)", R"("maximum_main_ms": 82000)");
    set(R"("settlement_policy")", R"("channel_id":"room-1","settlement_policy")");
    if (twitch)
        set(R"("providers": {)",
            R"("providers": {"twitch":{"installation_callback_url":"https://example.test/privatecb"},)");
    set(R"("track_ref": "track")", R"("track_ref": "goals")");
    set(R"("target_points": "100")", R"("target_points": "1")");
    set(R"("250.5" })", R"("2" },{"milestone_ref":"m3","target_points":"4"})");
    set(R"("fixed": "60000" })", R"("fixed": "5000" }},{"action_ref":"points","version_ref":"1",
        "delta":{"unit":"micro_points","target_ref":"goals","fixed":"2500000"})");
    r.writeOnce(r.file, config);
    auto d = r.deployment(true);
    d.providers = std::move(reader);
    // The consoles are made after the program and are replaced by a restart.
    auto &made = static_cast<Consoles &>(r).consoles;
    if (twitch)
        d.review = [&made](const pg::review::Call &call) { return made->review(call); };
    r.program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(r), r.entropy,
                                              static_cast<sd::LiveScheduler &>(r));
    r.serving = std::make_unique<pg::Serving>(std::move(d));
    r.program->start(
        r.launchArgs(), pg::production_profile.writer,
        [&r](const pg::Program::Bound &bound, auto proceed) {
            r.writer = &bound.writer;
            r.serving->start(bound, [&r, proceed](Serve s, std::string reason) {
                r.served.emplace(s, std::move(reason));
                proceed(s == Serve::serving);
            });
        },
        [&r](auto s) { r.startup = std::move(s); });
    require(QTest::qWaitFor([&] { return r.startup.has_value(); }, 60000) && r.ready() && r.owner(),
            "owner with the review configuration");
}

#define SAME(actual, expected) QCOMPARE(bytes_of(actual), bytes_of(expected))
namespace {
namespace rv = pg::review;
namespace rc = reviewed_credit;
using Fields = QJsonObject;
constexpr auto list_path = "/api/v1/review/list"sv, preview_path = "/api/v1/review/preview"sv,
               decision_path = "/api/v1/review/decision"sv, resume_path = "/api/v1/review/resume"sv,
               credited_path = "/api/v1/support/credited"sv,
               previews_path = "/api/v1/review/previews"sv;
const auto conflict = failure("HTTP/1.1 409 Conflict", "conflict");
const auto invalid = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");
const auto broken_json = failure("HTTP/1.1 400 Bad Request", "invalid_json");

// The bytes of an example, without the line feed at the end of its file.
std::string example(const char *name) {
    return read978(QString(SETUP_EXAMPLES "/%1.json").arg(name)).trimmed().toStdString();
}
std::string body_of(const Fields &fields) {
    return QJsonDocument(fields).toJson(QJsonDocument::Compact).toStdString();
}
Fields with(Fields fields, const Fields &more) {
    for (auto i = more.begin(); i != more.end(); ++i)
        fields[i.key()] = i.value();
    return fields;
}
Fields pair(int contribution = 0, int receipt = 1) {
    return {{"contribution_id", QString::number(contribution)},
            {"receipt_id", QString::number(receipt)}};
}
// JSON written with single quotes, because moc does not know raw strings.
std::string json(std::string text) {
    std::ranges::replace(text, '\'', '"');
    return text;
}
// A reply's object about one held contribution.
std::string about(int contribution, const std::string &rest) {
    return json("{'contribution_id':'" + std::to_string(contribution) + "','receipt_id':'" +
                std::to_string(contribution + 1) + "'" + rest + "}");
}
std::string about(const char *intent, const std::string &rest, int contribution = 0) {
    return about(contribution, ",'intent':'" + std::string(intent) + "'" + rest);
}
std::string rejected(const std::string &operation = "01", int contribution = 0) {
    const auto rest = ",'operation_id':'" + operation + "','status':'rejected','actual':null";
    return ok_reply(about("reject", rest, contribution));
}
std::string item(int contribution, const std::string &kind, const std::string &amount,
                 const std::string &name, const std::string &unit = "null") {
    return about(contribution, ",'kind':'" + kind + "','amount':" + amount +
                                   ",'arrival_utc_ms':'1000','supporter_name':" + name +
                                   ",'needs_resume':" + (unit == "null" ? "false" : "true") +
                                   ",'resume_unit':" + unit);
}
std::string page(const std::string &items, const std::string &next = "null") {
    return ok_reply(json("{'items':[" + items + "],'next_after_receipt_id':" + next + "}"));
}
// #1677: one item of several previews, and the expected rows. Two Cheers of 250 Bits earn the first
// and then the next award, every later one the last. `?` is an opaque revision.
Fields choice(int contribution, const char *intent = "accept", const Fields &more = {}) {
    return with(with(pair(contribution, contribution + 1), {{"intent", intent}}), more);
}
std::string award(const char *added, const char *lost, const std::string &crossings) {
    return std::string("{'main_added_ms':'") + added + "','debt_repaid_ms':'0','cap_loss_ms':'" +
           lost + "','micro_points':'2500000','track_ref':'676f616c73','crossings':[" + crossings +
           "]}";
}
const auto first_award = award("2000", "3000",
                               "{'milestone_ref':'6d31','target_micro_points':'1000000'},"
                               "{'milestone_ref':'6d32','target_micro_points':'2000000'}"),
           next_award =
               award("0", "5000", "{'milestone_ref':'6d33','target_micro_points':'4000000'}"),
           last_award = award("0", "5000", "");
std::string ready(int contribution, const std::string &expected, const char *intent = "accept") {
    return about(intent,
                 ",'status':'ready','blockers':[],'award':" + expected + ",'expected_revision':'?'",
                 contribution);
}
std::string without_award(int contribution, const char *status) {
    return about("accept",
                 ",'status':'" + std::string(status) +
                     "','blockers':null,'award':null,'expected_revision':null",
                 contribution);
}
QStringList revisions(const std::string &reply) {
    QStringList out;
    const auto body = QJsonDocument::fromJson(bytes_of(payload({reply}))).object();
    for (const auto &item : body["items"].toArray())
        out << item.toObject()["expected_revision"].toString();
    return out;
}
// The whole expected reply. A revision of another form than 64 hex characters leaves its `?`.
std::string several(const std::string &reply, std::vector<std::string> rows) {
    static const QRegularExpression form("\\A[0-9a-f]{64}\\z");
    const auto shown = revisions(reply);
    std::string items;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto at = rows[i].find('?');
        const auto revision = shown.value(qsizetype(i));
        if (at != std::string::npos && form.match(revision).hasMatch())
            rows[i].replace(at, 1, revision.toStdString());
        items += (i ? "," : "") + rows[i];
    }
    return ok_reply("{\"items\":[" + items + "]}");
}

struct ReviewRig : Consoles {
    int sent = 0;
    using Consoles::Consoles;

    std::string post(std::string_view path, const std::string &body, std::string_view who = {}) {
        return wire(post_json(path, body, bearer(who.empty() ? token : who))).bytes;
    }
    // §6: a request that meets other work gets 503. The client repeats, here a read.
    void settle() {
        (void)QTest::qWaitFor(
            [&] { return post(list_path, json("{'after_receipt_id':null}")) != unavailable; },
            10000);
    }
    std::string ask(std::string_view path, const Fields &fields, std::string_view who = {}) {
        settle();
        return post(path, body_of(fields), who);
    }
    std::string list(QJsonValue after = {}) {
        return ask(list_path, {{"after_receipt_id", after}});
    }
    std::string preview(const char *intent = "accept", const Fields &p = pair()) {
        return ask(preview_path, with(p, {{"intent", intent}}));
    }
    // Empty unless the preview is ready.
    QString revision(const char *intent = "accept", const Fields &p = pair()) {
        return QJsonDocument::fromJson(bytes_of(payload({preview(intent, p)})))
            .object()["expected_revision"]
            .toString();
    }
    static Fields decision(const char *intent, const char *operation, const QString &consent,
                           const Fields &p = pair(), const QString &reason = "checked") {
        return with(p, {{"intent", intent},
                        {"operation_id", operation},
                        {"expected_revision", consent},
                        {"reason", reason}});
    }
    std::string decide(auto... fields) { return ask(decision_path, decision(fields...)); }
    std::string resume(const char *unit, const char *operation, const Fields &p = pair()) {
        return ask(resume_path, with(p, {{"unit", unit}, {"operation_id", operation}}));
    }
    // One well-formed request for each route.
    static std::vector<std::pair<std::string_view, Fields>> family(const QString &consent,
                                                                   const Fields &p = pair()) {
        return {{list_path, {{"after_receipt_id", QJsonValue()}}},
                {preview_path, with(p, {{"intent", "accept"}})},
                {decision_path, decision("accept", "01", consent, p)},
                {resume_path, with(p, {{"unit", "U1"}, {"operation_id", "01"}})}};
    }

    bool connect() {
        return QTest::qWaitFor([&] { return statusOf(0)["health"] == "connected"; }, 10000);
    }
    // The rule host runs and the timer is paused, so that every contribution is held.
    bool open() {
        return listen() && linkUser() && startTimer() && connect() && manual(true, "02");
    }
    // The new consoles validate the stored tokens again.
    bool restart() {
        auto &known = script.http.validate_by_token;
        known["app-1"] = {200,
                          {},
                          json("{'client_id':'cid-A','login':null,'scopes':[],"
                               "'user_id':null,'expires_in':5011271}")};
        known["at-1"] = {200,
                         {},
                         json("{'client_id':'cid-A','login':'" + loginMarker +
                              "','scopes':['bits:read','channel:read:subscriptions'],'user_id':'" +
                              user + "','expires_in':5011271}")};
        resetConsole();
        return listen() && connect();
    }
    void notify(const std::string &type, const std::string &name, const std::string &facts) {
        const auto text = json("{'metadata':{'message_id':'n-" + std::to_string(++sent) +
                               "','message_type':'notification','subscription_type':'" + type +
                               "','subscription_version':'1'},'payload':{'subscription':{'type':'" +
                               type + "','version':'1','condition':{'broadcaster_user_id':'" +
                               user + "'}},'event':{'broadcaster_user_id':'" + user +
                               "','user_id':'2001','user_name':" + name + "," + facts + "}}}");
        tw.invoke([&] { tw.receive(ws978::Text{tw.id, text}); });
    }
    bool hold(const std::string &type, const std::string &name, const std::string &facts) {
        notify(type, name, facts);
        return QTest::qWaitFor([&] { return count("subathon_rule_intake WHERE phase=3") == sent; },
                               10000);
    }
    bool cheer(int bits = 250) {
        return hold("channel.cheer", "'Ada'",
                    "'is_anonymous':false,'bits':" + std::to_string(bits));
    }

    void sql_unit(const QString &text, const SqlRow &values = {}) {
        account_sessions_fixture::run(*writer, [&](SqliteWorkContext c) -> QVariant {
            auto s = c.begin();
            (void)s.execute({text, values});
            s.commit();
            return 1;
        });
    }
    // A session of `account` that signed in at `at`, for one hour.
    void session(const std::string &bearer_token, const QByteArray &account, qint64 at) {
        const auto digest = std::get<AccountSessionDigest>(prepare_account_session(bearer_token));
        sql_unit(
            "INSERT INTO main.subathon_account_sessions SELECT a.installation_ref,"
            "a.account_ref,?,i.session_epoch_ref,a.session_epoch_ref,X'72',1,?,0,0,?,?,? "
            "FROM main.subathon_accounts a JOIN main.subathon_account_installation i "
            "ON i.installation_ref=a.installation_ref WHERE a.account_ref=?",
            {bytes_of(bearer_token.substr(0, 8)),
             QByteArray(reinterpret_cast<const char *>(digest.data()), qsizetype(digest.size())),
             at, at, at + 3600000, account});
    }
    // A signed-in account that is not the owner.
    std::string stranger() {
        const std::string other(64, 'b');
        sql_unit("INSERT INTO main.subathon_accounts VALUES(X'49',X'42',1,X'43',X'4b')");
        session(other, "B", QDateTime::currentMSecsSinceEpoch());
        return other;
    }
    // Everything that a decision, a Resume or a credit writes.
    QList<QList<QVariantList>> written() {
        QList<QList<QVariantList>> all;
        for (const char *table : {"review_work", "review_entries", "app_claims",
                                  "rule_chain_attempts", "rule_chain_closures", "app_head"})
            all.append(image(QString("subathon_") + table));
        return all;
    }
    // That, the clock and the milestones. During a pause nothing else changes them.
    QList<QList<QVariantList>> everything() {
        auto all = written();
        for (const char *table : {"clock_checkpoint", "milestone_prefix_heads",
                                  "milestone_prefix_members", "milestone_groups"})
            all.append(image(QString("subathon_") + table));
        return all;
    }
    std::string previews(const QJsonArray &items, std::string_view who = {}) {
        return ask(previews_path, {{"items", items}}, who);
    }
    qint64 claims() { return count("subathon_app_claims"); }
    qint64 decisions() { return count("subathon_review_entries WHERE decision_kind IS NOT NULL"); }
};

// Each session gets `expected` on all four routes and nothing is written, before the owner's Accept
// and again after it with the used operation.
void refuses(ReviewRig &r, const std::vector<std::string> &sessions,
             const std::vector<Fields> &pairs, const std::string &expected) {
    const auto consent = r.revision();
    for (bool decided : {false, true}) {
        const auto before = r.written();
        for (const auto &who : sessions)
            for (const auto &p : pairs)
                for (const auto &[path, fields] : ReviewRig::family(consent, p))
                    SAME(r.ask(path, fields, who), expected);
        QVERIFY(r.written() == before);
        if (!decided)
            SAME(r.decide("accept", "01", consent), ok_reply(example("review-decision-applied")));
    }
}

class Review1330 final : public QObject {
    Q_OBJECT
  private slots:
    void HR01() {
        ReviewRig r;
        QVERIFY(r.open());
        SAME(r.list(), page(""));
        r.tick = 234;
        QVERIFY(r.cheer(500));
        SAME(r.list(), ok_reply(example("review-list")));
    }
    void HR02() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        const auto before = r.written();
        QStringList revisions;
        for (const char *intent : {"accept", "reject"}) {
            const auto reply = r.preview(intent);
            revisions << r.revision(intent);
            auto expected = QString::fromStdString(example("review-preview"));
            expected.replace("accept", intent).replace(QString(64, '0'), revisions.last());
            SAME(reply, ok_reply(expected.toStdString()));
        }
        QVERIFY(revisions[0].size() == 64 && revisions[0] != revisions[1]);
        QVERIFY(r.written() == before);
    }
    void HR03() {
        ReviewRig r;
        // The rule host runs again after a restart of the consoles: it holds the contribution.
        QVERIFY(r.open() && r.restart() && r.cheer());
        const auto claims = r.claims();
        const auto consent = r.revision();
        const auto applied = ok_reply(example("review-decision-applied"));
        SAME(r.decide("accept", "01", consent), applied);
        SAME(r.decide("accept", "01", consent), applied); // the first answer was lost
        QVERIFY(r.restart());
        SAME(r.decide("accept", "01", consent), applied);
        QCOMPARE(r.claims(), claims + 1);
        QCOMPARE(r.decisions(), 1);
        QCOMPARE(r.mainTime(true), 82000);
        const auto progress = r.wire(request("GET", "/api/v1/milestones/progress", r.auth()));
        QCOMPARE(QJsonDocument::fromJson(bytes_of(payload(progress)))["score_micro_points"],
                 QJsonValue("2500000"));
        SAME(r.list(), page(""));
    }
    void HR04() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        const auto claims = r.claims();
        const auto consent = r.revision("reject");
        SAME(r.decide("reject", "01", consent), rejected());
        SAME(r.decide("reject", "01", consent), rejected());
        SAME(r.decide("reject", "01", consent, pair(), "other"), conflict);
        QCOMPARE(r.claims(), claims);
        QCOMPARE(r.decisions(), 1);
        QCOMPARE(r.mainTime(true), 80000);
        SAME(r.list(), page(""));
    }
    void HR05() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const auto owner = r.image("subathon_account_sessions").at(0).at(1).toByteArray();
        const std::string unknown(64, 'c'), expired(64, 'd'), revoked(64, 'e');
        r.session(expired, owner, now - 3600001);
        r.session(revoked, owner, now);
        r.sql_unit("UPDATE main.subathon_account_sessions SET state=1 WHERE session_ref=?",
                   {bytes_of(revoked.substr(0, 8))});
        refuses(r, {unknown, expired, revoked}, {pair()}, unauthorized);
    }
    void HR06() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        refuses(r, {r.stranger()}, {pair(), pair(8, 9)}, forbidden);
    }
    void HR07() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        const auto consent = r.revision();
        const auto before = r.written();
        for (const auto &p : {pair(8, 9), pair(0, 2), pair(1, 1)}) {
            SAME(r.preview("accept", p), unavailable);
            SAME(r.decide("accept", "01", consent, p), unavailable);
            SAME(r.resume("U1", "01", p), unavailable);
        }
        QVERIFY(r.written() == before);
        QCOMPARE(consent.size(), 64);
    }
    void HR08() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer() && r.cheer());
        const auto claims = r.claims();
        auto accept = r.revision("accept"), reject = r.revision("reject");
        SAME(r.decide("accept", "01", accept), ok_reply(example("review-decision-applied")));
        SAME(r.decide("reject", "02", reject), conflict);
        QCOMPARE(r.decisions(), 1);
        const auto second = pair(1, 2);
        accept = r.revision("accept", second), reject = r.revision("reject", second);
        SAME(r.decide("reject", "03", reject, second), rejected("03", 1));
        SAME(r.decide("accept", "04", accept, second), conflict);
        QCOMPARE(r.decisions(), 2);
        QCOMPARE(r.claims(), claims + 1);
    }
    void HR09() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        const auto old = r.revision();
        QVERIFY(r.manual(false, "03"));
        const auto before = r.written();
        SAME(r.decide("accept", "01", old), conflict);
        QVERIFY(r.written() == before);
        const auto consent = r.revision();
        QVERIFY(consent != old);
        SAME(r.decide("accept", "01", consent), ok_reply(example("review-decision-applied")));
        QCOMPARE(r.mainTime(false), 82000);
    }
    void HR10() {
        ReviewRig r;
        QVERIFY(r.open());
        std::string first;
        const auto row = [](int i) { return item(i, "cheer", "'250'", "'Ada'"); };
        for (int i = 0; i < 16; ++i) {
            QVERIFY(r.cheer());
            first += (i ? "," : "") + row(i);
        }
        SAME(r.list(), page(first));
        QVERIFY(r.cheer());
        SAME(r.list(), page(first, "'16'"));
        SAME(r.list("16"), page(row(16)));
        SAME(r.list("17"), page(""));
    }
    void HR11() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer() && r.cheer() && r.cheer() && r.cheer());
        const auto before = r.written();
        const auto family = ReviewRig::family(r.revision());
        const auto hex = [](int n) { return QString("ab").repeated(n); };
        // Each wrong value alone in an otherwise valid request.
        const std::vector<std::pair<const char *, QJsonArray>> wrong{
            {"contribution_id", {"", "01", "-1", 0, QJsonValue(), "18446744073709551616"}},
            {"receipt_id", {"", "0", "01", 1, QJsonValue(), "18446744073709551616"}},
            {"after_receipt_id", {"", "0", "01", 1, "18446744073709551616"}},
            {"intent", {"", "Accept", "hold", 1, QJsonValue()}},
            {"operation_id", {"", hex(114), hex(256), "abc", "AB", "0g", 1}},
            {"expected_revision",
             {"", QString(63, '0'), QString(65, '0'), QString(64, 'A'), QJsonValue()}},
            {"reason", {"", QString(257, 'a'), QString(129, QChar(0xeb)), 1}},
            {"unit", {"", "U", "U0", "U01", "1", "u1", "U4294967296", QJsonValue()}}};
        int tried = 0;
        for (const auto &[path, valid] : family) {
            SAME(r.ask(path, with(valid, {{"other", "1"}})), invalid);
            auto cut = body_of(valid);
            cut.pop_back();
            SAME(r.post(path, cut), broken_json);
            for (const auto &name : valid.keys()) {
                auto fields = valid;
                fields.remove(name);
                SAME(r.post(path, body_of(fields)), invalid);
                for (const auto &[member, values] : wrong)
                    for (const auto &value : values)
                        if (name == member) {
                            SAME(r.post(path, body_of(with(valid, {{name, value}}))), invalid);
                            ++tried;
                        }
            }
        }
        QCOMPARE(tried, 3 * 6 + 3 * 6 + 5 + 2 * 5 + 2 * 7 + 5 + 4 + 8);
        for (const auto &[index, more] : {std::pair{2, Fields{{"operation_id", hex(257)}}},
                                          {3, Fields{{"operation_id", hex(257)}}},
                                          {2, Fields{{"reason", QString(513, 'a')}}}}) {
            const auto over =
                r.post(family[index].first, body_of(with(family[index].second, more)));
            QVERIFY(over.starts_with("HTTP/1.1 413 ") &&
                    over.ends_with(json("{'code':'resource_limit','correlation_id':null}")));
        }
        SAME(r.resume("U4294967295", "01"), conflict);
        QVERIFY(r.written() == before);

        const auto longest = hex(113).toLatin1();
        const std::tuple<const char *, QString, std::string> accepted[]{
            {"01", "a", ""},
            {longest.constData(), QString(256, 'b'), ""},
            {"03", QString(128, QChar(0xeb)), ""},
            {"04", "?", QString("\\u0061").repeated(256).toStdString()}}; // as the client wrote it
        for (int i = 0; i < 4; ++i) {
            const auto &[operation, reason, escaped] = accepted[i];
            const auto p = pair(i, i + 1);
            auto body = body_of(
                ReviewRig::decision("reject", operation, r.revision("reject", p), p, reason));
            if (!escaped.empty())
                body.replace(body.find('?'), 1, escaped);
            SAME(r.post(decision_path, body), rejected(operation, i));
        }
    }
    void HR12() {
        ReviewRig r;
        QVERIFY(r.open());
        QVERIFY(r.hold("channel.subscription.gift", "null",
                       "'tier':'1000','total':3,'is_anonymous':true"));
        QVERIFY(r.hold("channel.subscribe", "'Ada'", "'tier':'1000','is_gift':false"));
        QVERIFY(
            r.hold("channel.subscription.message", "'Lin'", "'tier':'2000','cumulative_months':7"));
        SAME(r.list(), page(item(0, "gift_bundle", "'3'", "null") + ',' +
                            item(1, "new_subscription", "null", "'Ada'") + ',' +
                            item(2, "reported_resub", "null", "'Lin'")));
    }
    void HR13() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        const auto claims = r.claims();
        // What an Accept leaves that was cut off after its first commit.
        const QByteArray root("rule-intake:1");
        r.sql_unit("INSERT INTO main.subathon_rule_chain_attempts(installation_ref,root_ref,"
                   "unit_ref,purpose,anchor_ref,receipt_id,normalized_occurrence_ref) "
                   "VALUES(X'49',?,X'5531',0,?,?,?)",
                   {root, root, be(1), root});
        SAME(r.list(), page(item(0, "cheer", "'250'", "'Ada'", "'U1'")));
        SAME(r.preview(), ok_reply(about("accept", ",'status':'needs_resume','blockers':null,"
                                                   "'award':null,'expected_revision':null")));
        const auto resumed = ok_reply(example("review-resumed"));
        SAME(r.resume("U1", "01"), resumed);
        SAME(r.resume("U1", "01"), resumed);
        SAME(r.resume("U1", "02"), conflict);
        SAME(r.resume("U2", "01"), conflict);
        QCOMPARE(r.claims(), claims);
        QCOMPARE(r.mainTime(true), 80000);
        SAME(r.list(), page(item(0, "cheer", "'250'", "'Ada'")));
        QCOMPARE(r.revision().size(), 64);
    }
    void HR14() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        const auto old = r.revision();
        r.sql_unit("UPDATE main.subathon_contributions SET settlement=0");
        const auto before = r.written();
        SAME(r.preview(), ok_reply(about("accept", ",'status':'held','blockers':['settlement'],"
                                                   "'award':null,'expected_revision':null")));
        SAME(r.decide("accept", "01", old), ok_reply(example("review-decision-held")));
        QVERIFY(r.written() == before);
        SAME(r.decide("reject", "01", r.revision("reject")), rejected());
    }
    void HR15() {
        ReviewRig r;
        const auto other = r.stranger();
        // No answer about a contribution, and nothing is written.
        const auto unanswered = [&r] {
            const auto before = r.written();
            for (const auto &[path, fields] : ReviewRig::family(QString(64, '0')))
                SAME(r.post(path, body_of(fields)), unavailable);
            QVERIFY(r.written() == before);
        };
        // Nor a new request to a provider.
        const auto refused = [&r, &unanswered] {
            const int requests = r.calls + r.sends;
            unanswered();
            QCOMPARE(r.calls + r.sends, requests);
        };
        refused(); // before the consoles listen
        if (QTest::currentTestFailed())
            return;
        const auto list = body_of({{"after_receipt_id", QJsonValue()}});
        SAME(r.post(list_path, list, std::string(64, 'c')), unauthorized);
        SAME(r.post(list_path, list, other), unavailable); // before the owner check
        QVERIFY(r.listen() && r.linkUser());
        refused(); // linked, but the timer has not started
        if (QTest::currentTestFailed())
            return;
        QVERIFY(r.startTimer() && r.connect());
        SAME(r.list(), page(""));
        // The stop sends one Close, at any time until it is done, and nothing else.
        const int calls = r.calls, sends = r.sends, closes = r.closes;
        bool stopped = false;
        r.consoles->stop([&] { stopped = true; });
        unanswered(); // stopping
        QTRY_VERIFY(stopped);
        QCOMPARE(r.calls.load(), calls);
        QCOMPARE(r.closes.load(), closes + 1);
        QCOMPARE(r.sends.load(), sends + 1);
        refused();
        if (QTest::currentTestFailed())
            return;
        // The Host runs once in a process, so the file without Twitch gets its own.
        QProcess child;
        child.setProcessChannelMode(QProcess::ForwardedChannels);
        child.start(qApp->applicationFilePath(), {"HR15_without_twitch"});
        QVERIFY(QTest::qWaitFor([&] { return child.state() == QProcess::NotRunning; }, 60000));
        QVERIFY(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0);
    }
    void HR15_without_twitch() {
        ReviewRig r(false);
        QVERIFY(r.listen() && r.startTimer());
        for (const auto &[path, fields] : ReviewRig::family(QString(64, '0')))
            SAME(r.post(path, body_of(fields)), unavailable);
    }
    void HR16() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        const auto body = body_of(ReviewRig::decision("reject", "01", r.revision("reject")));
        using namespace subathon::server::testing;
        QCOMPARE(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                     *r.writer, WorkControlFault::lose_next_commit_ack),
                 StorageError::none);
        SAME(r.post(decision_path, body),
             failure("HTTP/1.1 503 Service Unavailable", "outcome_unknown"));
        for (const auto &[path, fields] : ReviewRig::family(QString(64, '0')))
            SAME(r.post(path, body_of(fields)), unavailable);
        SAME(r.post(decision_path, body), unavailable);
    }
    // §§3 to 6: every name and code that a row above cannot reach.
    void HR17() {
        const auto is = [](const api_negotiation::Reply &reply, int status,
                           const std::string &body) {
            QCOMPARE(int(reply.status), status);
            SAME(reply.body, json(body));
        };
        using F = rv::Failure;
        for (const auto &[why, status, code] : {std::tuple{F::invalid, 400, "invalid_primitive"},
                                                {F::unauthorized, 401, "not_authorized"},
                                                {F::denied, 403, "not_authorized"},
                                                {F::conflict, 409, "conflict"},
                                                {F::unavailable, 503, "unavailable"},
                                                {F::outcome_unknown, 503, "outcome_unknown"}}) {
            const auto reply = rv::reply(why);
            is(reply, status, "{'code':'" + std::string(code) + "','correlation_id':null}");
            const api_negotiation::Header challenge{"WWW-Authenticate",
                                                    "Bearer realm=\"subathon\""};
            QCOMPARE(std::ranges::count(reply.headers, challenge), status == 401 ? 1 : 0);
        }
        is(rv::reply(rv::Page{}), 200, "{'items':[],'next_after_receipt_id':null}");

        const rc::Selector subject{{0}, {1}};
        using enum rc::Intent;
        using S = rc::Status;
        using D = rc::DecisionStatus;
        const rv::PreviewRequest shown{subject, accept};
        rv::DecisionRequest asked{subject, accept, std::string("\0\xff", 2), {}, "x"};
        const std::string operation = ",'operation_id':'00ff','status':";
        // The smallest and the largest value, all blockers and 64 crossings.
        constexpr auto low = std::numeric_limits<std::int64_t>::min(),
                       high = std::numeric_limits<std::int64_t>::max();
        const std::string totals =
            "'main_added_ms':'-9223372036854775808','debt_repaid_ms':'9223372036854775807',"
            "'cap_loss_ms':'9223372036854775807','micro_points':'-9223372036854775808'";
        rc::Award award{{}, {}, low, high, high, "goals", low, {}};
        std::string crossings;
        const auto hexed = [](char c) { return QByteArray(1, c).toHex().toStdString(); };
        for (char c = '0'; c < '0' + 64; ++c) {
            award.crossings.push_back({{c}, high - c});
            crossings += (c == '0' ? "" : ",") + ("{'milestone_ref':'" + hexed(c)) +
                         "','target_micro_points':'" + std::to_string(high - c) + "'}";
        }
        rc::Basis basis{};
        basis.front() = 0x0f;
        basis.back() = 0xa0;
        is(rv::reply(shown, {S::ready, rc::Details{subject, accept, {}, {}, award}, basis}), 200,
           about("accept", ",'status':'ready','blockers':[],'award':{" + totals +
                               ",'track_ref':'676f616c73','crossings':[" + crossings +
                               "]},'expected_revision':'0f" + std::string(60, '0') + "a0'"));
        is(rv::reply(asked, {D::applied, rv::Totals{low, high, high, low}, {}}), 200,
           about("accept", operation + "'applied','actual':{" + totals + "}"));
        std::vector<rc::Reason> all;
        for (int i = 0; i < 13; ++i) // The rule host has its own order, the reply that of §3.
            all.push_back(rc::Reason((5 * i) % 13));
        for (const auto &[status, decision, name, blocked] :
             {std::tuple{S::held, D::held, "held", true},
              {S::finished, D::finished, "finished", true},
              {S::needs_resume, D::needs_resume, "needs_resume", false},
              {S::unsupported, D::unsupported, "unsupported", false}}) {
            const auto rest =
                ",'status':'" + std::string(name) + "','blockers':" +
                (blocked ? "['evidence','valuation','settlement','recovery','ordinary',"
                           "'financial','repeated_payment','author_use','author_grant',"
                           "'authority_unavailable','capacity','numeric','finished']"
                         : "null");
            rc::Preview preview{status};
            if (blocked)
                preview.details = rc::Details{subject, accept, all, {}, {}};
            is(rv::reply(shown, preview), 200,
               about("accept", rest + ",'award':null,'expected_revision':null"));
            is(rv::reply(asked, {decision, {}, blocked ? std::optional(all) : std::nullopt}), 200,
               about("accept", rest));
        }
        asked.intent = reject;
        is(rv::reply(asked, {D::rejected, {}, {}}), 200,
           about("reject", operation + "'rejected','actual':null"));
        is(rv::reply(rv::ResumeRequest{subject, "U4294967295", "\x01"}), 200,
           about(0, ",'unit':'U4294967295','operation_id':'01','status':'resumed'"));
    }
    // #2029 part C (http-api-credited-support-v1): one credited Cheer over HTTP. No reply with a
    // name is printed.
    void HR18() {
        ReviewRig r;
        const auto after = [](const QJsonValue &mark) {
            return Fields{{"after_receipt_id", mark}};
        };
        const auto first = body_of(after({}));
        const std::string unknown(64, 'c');
        QVERIFY(r.post(credited_path, first) == unavailable);
        QVERIFY(r.post(credited_path, first, unknown) == unauthorized);
        QVERIFY(r.open() && r.cheer());
        SAME(r.decide("accept", "01", r.revision()), ok_reply(example("review-decision-applied")));
        const auto other = r.stranger();
        const auto before = r.written();
        QVERIFY(r.ask(credited_path, after({}), unknown) == unauthorized);
        QVERIFY(r.ask(credited_path, after({}), other) == forbidden);
        // The body comes before the session.
        for (const auto &wrong :
             {Fields{}, with(after({}), {{"limit", "1"}}), Fields{{"stopped_after_receipt_id", {}}},
              with(after({}), {{"stopped_after_receipt_id", {}}}), after(1), after("0"),
              after("01"), after("18446744073709551616")})
            for (const auto &who : {unknown, r.token})
                QVERIFY(r.post(credited_path, body_of(wrong), who) == invalid);
        const auto shown = page(about(0, ",'kind':'cheer','amount':'250','arrival_utc_ms':'1000',"
                                         "'supporter_name':'Ada','timed':true,'actual':{"
                                         "'main_added_ms':'2000','debt_repaid_ms':'0',"
                                         "'cap_loss_ms':'3000','micro_points':'2500000'}"));
        QVERIFY(r.ask(credited_path, after({})) == shown);
        for (const char *mark : {"1", "18446744073709551615"})
            QVERIFY(r.ask(credited_path, after(mark)) == page(""));
        QVERIFY(r.written() == before);
    }
    // #2029 part F2 (http-api-support-refund-v1): access and bodies of its three routes, with valid
    // requests for a credited Cheer, which has no money to refund.
    void HR20() {
        ReviewRig r;
        const auto hex = [](int n) { return QString("ab").repeated(n); };
        const auto paid = with(pair(), {{"amount", "0.42"}, {"currency", "EUR"}});
        const auto record = with(paid, {{"position", "0"},
                                        {"expected_revision", QString(64, '0')},
                                        {"operation_id", hex(113)},
                                        {"reason", QString(128, QChar(0xeb))},
                                        {"policy", "stop_at_zero"}});
        const std::pair<std::string_view, Fields> family[]{
            {"/api/v1/support/refund/preview", paid},
            {"/api/v1/support/refund", record},
            {"/api/v1/support/refund/history", with(pair(), {{"position", "0"}})}};
        for (const auto &[path, valid] : family)
            SAME(r.post(path, body_of(valid)), unavailable);
        QVERIFY(r.open() && r.cheer());
        SAME(r.decide("accept", "01", r.revision()), ok_reply(example("review-decision-applied")));
        const std::string unknown(64, 'c'), other = r.stranger();
        const auto before = r.written();
        const std::pair<const char *, QJsonArray> wrong[]{
            {"contribution_id", {"01", 0}},
            {"receipt_id", {"0", 1}},
            {"amount", {"0", "1e257", 1}},
            {"currency", {"eur", "EURO"}},
            {"position", {0, "00", "9223372036854775808"}},
            {"expected_revision", {QString(63, '0')}},
            {"operation_id", {"AB", "abc", hex(114)}},
            {"reason", {"", QString(255, 'a') + QChar(0xeb)}},
            {"policy", {"require_review", QJsonValue()}}};
        for (const auto &[path, valid] : family) {
            SAME(r.ask(path, valid, unknown), unauthorized);
            SAME(r.ask(path, valid, other), forbidden);
            SAME(r.ask(path, valid), unavailable);
            std::vector<Fields> refused{with(valid, {{"other", "1"}})};
            for (const auto &name : valid.keys()) {
                refused.push_back(valid);
                refused.back().remove(name);
                for (const auto &[member, values] : wrong)
                    for (const auto &value : values)
                        if (name == member)
                            refused.push_back(with(valid, {{name, value}}));
            }
            for (const auto &fields : refused) // The body comes before the session.
                for (const auto &who : {unknown, r.token})
                    SAME(r.post(path, body_of(fields), who), invalid);
        }
        SAME(r.post(family[1].first, body_of(with(record, {{"reason", QString(513, 'a')}}))),
             failure("HTTP/1.1 413 Payload Too Large", "resource_limit"));
        QVERIFY(r.written() == before);
    }
    // #1677: two Accepts from one preview, in receipt order. The second answer is lost.
    void HR21() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer() && r.cheer());
        const auto claims = r.claims();
        const auto before = r.everything();
        const auto reply = r.previews({choice(1), choice(0)});
        SAME(reply, several(reply, {ready(0, first_award), ready(1, next_award)}));
        QVERIFY(r.everything() == before);
        const auto consent = revisions(reply);
        QVERIFY(consent[0] != consent[1]);
        SAME(r.decide("accept", "01", consent[0]), ok_reply(example("review-decision-applied")));
        (void)r.decide("accept", "02", consent[1], pair(1, 2));
        QCOMPARE(r.decisions(), 2);
        QVERIFY(r.restart());
        SAME(r.decide("accept", "02", consent[1], pair(1, 2)),
             ok_reply(about("accept",
                            ",'operation_id':'02','status':'applied','actual':{"
                            "'main_added_ms':'0','debt_repaid_ms':'0','cap_loss_ms':'5000',"
                            "'micro_points':'2500000'}",
                            1)));
        QCOMPARE(r.decisions(), 2);
        QCOMPARE(r.claims(), claims + 2);
        QCOMPARE(r.mainTime(true), 82000);
        const auto progress =
            QJsonDocument::fromJson(
                bytes_of(payload(r.wire(request("GET", "/api/v1/milestones/progress", r.auth())))))
                .object();
        QCOMPARE(progress["score_micro_points"], QJsonValue("5000000"));
        QCOMPARE(progress["completed_count"], QJsonValue("3"));
        QCOMPARE(r.count("subathon_milestone_groups"), 3);
    }
    // A Reject shows what it suppresses and changes nothing for the rows after it.
    void HR22() {
        ReviewRig r;
        QVERIFY(r.open());
        for (int i = 0; i < 5; ++i)
            QVERIFY(r.cheer());
        const auto before = r.everything();
        const QJsonArray asked{choice(4), choice(3), choice(2, "reject"), choice(1),
                               choice(0, "reject")};
        const auto reply = r.previews(asked);
        SAME(reply, several(reply, {ready(0, first_award, "reject"), ready(1, first_award),
                                    ready(2, next_award, "reject"), ready(3, next_award),
                                    ready(4, last_award)}));
        SAME(r.previews(asked), reply);
        QVERIFY(r.everything() == before);
    }
    void HR23() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        const auto before = r.everything();
        const auto send = [&r](const QJsonArray &items) {
            return r.post(previews_path, body_of({{"items", items}}));
        };
        QJsonArray six;
        for (int i = 0; i < 6; ++i)
            six.append(choice(i));
        const std::vector<QJsonArray> wrong{
            six,
            {},
            {choice(0), choice(0)},
            {choice(0), with(pair(0, 2), {{"intent", "accept"}})},
            {choice(0), with(pair(1, 1), {{"intent", "accept"}})},
            {choice(0), choice(1, "accept", {{"other", "1"}})},
            {choice(0), choice(1, "reject", {{"settle", QJsonArray{"paused"}}})}};
        for (const auto &items : wrong)
            SAME(send(items), invalid);
        SAME(send({choice(0), choice(1, "accept", {{"manual_rate", QString(513, '1')}})}),
             failure("HTTP/1.1 413 Payload Too Large", "resource_limit"));
        const auto reply = r.previews({choice(0)});
        SAME(reply, several(reply, {ready(0, first_award)}));
        QVERIFY(r.everything() == before);
    }
    void HR24() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer());
        const std::string expired(64, 'd');
        r.session(expired, r.image("subathon_account_sessions").at(0).at(1).toByteArray(),
                  QDateTime::currentMSecsSinceEpoch() - 3600001);
        const auto other = r.stranger();
        const auto before = r.everything();
        const QJsonArray real{choice(0)}, mixed{choice(8), choice(0)};
        SAME(r.previews(mixed, expired), unauthorized);
        SAME(r.previews(mixed, other), forbidden);
        SAME(r.previews(mixed), unavailable);
        const auto reply = r.previews(real);
        SAME(reply, several(reply, {ready(0, first_award)}));
        QVERIFY(r.everything() == before);
        SAME(r.decide("accept", "01", revisions(reply)[0]),
             ok_reply(example("review-decision-applied")));
        SAME(r.previews(real), unavailable);
    }
    // Only a ready Accept changes the rows after it, and its revision needs that Accept first.
    void HR25() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer() && r.cheer() && r.cheer());
        const QByteArray root("rule-intake:1");
        r.sql_unit("INSERT INTO main.subathon_rule_chain_attempts(installation_ref,root_ref,"
                   "unit_ref,purpose,anchor_ref,receipt_id,normalized_occurrence_ref) "
                   "VALUES(X'49',?,X'5531',0,?,?,?)",
                   {root, root, be(1), root});
        const auto before = r.everything();
        auto reply = r.previews(
            {choice(2), choice(1, "accept", {{"settle", QJsonArray{"paused"}}}), choice(0)});
        SAME(reply, several(reply, {without_award(0, "needs_resume"),
                                    without_award(1, "unsupported"), ready(2, first_award)}));
        reply = r.previews({choice(2), choice(1)});
        SAME(reply, several(reply, {ready(1, first_award), ready(2, next_award)}));
        SAME(r.decide("accept", "01", revisions(reply)[1], pair(2, 3)), conflict);
        QVERIFY(r.everything() == before);
        // A stored first target that differs from the saved file is damaged history.
        const auto consent = revisions(reply)[0];
        const auto first_target = [&r](int micro_points) {
            r.sql_unit("UPDATE main.subathon_milestone_definition_targets SET "
                       "target_micro_points=? WHERE ordinal=1",
                       {micro_points});
        };
        const QJsonArray both{choice(1), choice(0)};
        first_target(1000001);
        SAME(r.previews(both), unavailable);
        SAME(r.preview("accept", pair(1, 2)), unavailable);
        SAME(r.decide("accept", "01", consent, pair(1, 2)), unavailable);
        QVERIFY(r.everything() == before);
        reply = r.previews({choice(0)}); // No award, so its history is not read.
        SAME(reply, several(reply, {without_award(0, "needs_resume")}));
        first_target(1000000);
        reply = r.previews(both);
        SAME(reply, several(reply, {without_award(0, "needs_resume"), ready(1, first_award)}));
        QCOMPARE(r.revision("accept", pair(1, 2)), consent);
        SAME(r.decide("accept", "01", consent, pair(1, 2)),
             ok_reply(about("accept",
                            ",'operation_id':'01','status':'applied','actual':{"
                            "'main_added_ms':'2000','debt_repaid_ms':'0','cap_loss_ms':'3000',"
                            "'micro_points':'2500000'}",
                            1)));
    }
    // #1944: the owner replaces the rule while the event is paused. A held Cheer keeps the rules
    // of its arrival, and the next one on the same connection gets the new ones.
    void HR26() {
        ReviewRig r;
        QVERIFY(r.open() && r.cheer() && r.cheer());
        SAME(r.decide("accept", "01", r.revision()), ok_reply(example("review-decision-applied")));
        const auto second = pair(1, 2);
        const auto consent = r.revision("accept", second);
        const auto credited = [&r] {
            return r.ask(credited_path, {{"after_receipt_id", QJsonValue()}});
        };
        const auto credit = [](int id, const char *added, const char *lost, const char *points) {
            return about(id, ",'kind':'cheer','amount':'250','arrival_utc_ms':'1000',"
                             "'supporter_name':'Ada','timed':true,'actual':{'main_added_ms':'" +
                                 std::string(added) + "','debt_repaid_ms':'0','cap_loss_ms':'" +
                                 lost + "','micro_points':'" + points + "'}");
        };
        const auto first = credit(0, "2000", "3000", "2500000");
        QVERIFY(credited() == page(first));
        const int connected = r.tw.opens, claims = int(r.claims());
        // The rule of open978 with 1,000 ms and one point, as a request writes it.
        const auto rules = [&r] {
            return QJsonDocument::fromJson(
                       bytes_of(payload(r.wire(request("GET", "/api/v1/setup/rules", r.auth())))))
                .object();
        };
        const QJsonValue base = rules()["configuration_ref"];
        // #2164: the reference that the save has to give, from the bytes of the file with these
        // rules.
        const auto file = read978(r.file);
        const auto at = file.indexOf("\"rules\": ") + 9;
        const auto after = file.lastIndexOf('}', file.lastIndexOf('}') - 1) + 1;
        const auto edited =
            file.first(at) +
            QByteArray::fromStdString(json(
                "{'maximum_chain_depth':32,'maximum_generated_events':256,'definitions':["
                "{'rule_ref':'sub','name':'Subscription or cheer',"
                "'description':'One minute per qualifying event','enabled':true,'priority':0,"
                "'exclusive_group_ref':null,'excluded_rule_refs':[],'common_condition':[],"
                "'triggers':[{'kind':'subscription','condition':[{'text':{"
                "'field':'subscription_tier','op':'equal','value':'1000'}}]},{'kind':'cheer',"
                "'condition':[{'count':{'field':'bits','op':'at_least','value':100}}]}],'actions':["
                "{'action_ref':'add','delta':{'unit':'milliseconds','target_ref':'main',"
                "'fixed':'1000'},'version_ref':'setup/1/0'},{'action_ref':'points','delta':{"
                "'unit':'micro_points','target_ref':'goals','fixed':'1000000'},"
                "'version_ref':'setup/1/0'}],'version_ref':'setup/1/0'}]}")) +
            file.sliced(after);
        const auto expected = QString::fromLatin1(
            ("server-file/2/" +
             QCryptographicHash::hash(edited, QCryptographicHash::Sha256).toHex())
                .toHex());
        const auto change = json(
            "{'rule_ref':'737562','name':'Subscription or cheer',"
            "'description':'One minute per qualifying event','enabled':true,'priority':'0',"
            "'exclusive_group_ref':null,'excluded_rule_refs':[],'common_condition':[],'triggers':["
            "{'kind':'subscription','condition':[{'text':{'field':'subscription_tier',"
            "'op':'equal','value':'1000'}}]},{'kind':'cheer','condition':[{'count':{"
            "'field':'bits','op':'at_least','value':'100'}}]}],'actions':["
            "{'action_ref':'616464','delta':{'unit':'milliseconds','target_ref':'6d61696e',"
            "'fixed':'1000'}},{'action_ref':'706f696e7473','delta':{'unit':'micro_points',"
            "'target_ref':'676f616c73','fixed':'1000000'}}]}");
        const auto reply =
            r.ask("/api/v1/setup/rules/save", {{"scope", "live"},
                                               {"configuration_ref", base},
                                               {"kind", "replace"},
                                               {"index", "0"},
                                               {"definition", QString::fromStdString(change)},
                                               {"operation_id", "01"},
                                               {"expected_revision", "0"}});
        const auto live = rules();
        QVERIFY(live["configuration_ref"] != base);
        QCOMPARE(live["configuration_ref"].toString(), expected);
        SAME(reply, ok_reply(json("{'accepted':true,'revision':'1','configuration_ref':'" +
                                  expected.toStdString() +
                                  "','version_ref':'73657475702f312f30'}"))); // setup/1/0
        QStringList fixed;
        for (const QJsonValue action : live["definitions"].toArray().first()["actions"].toArray())
            fixed << action["delta"]["fixed"].toString();
        QCOMPARE(fixed, (QStringList{"1000", "1000000"}));
        QCOMPARE(r.revision("accept", second), consent);
        SAME(r.decide("accept", "02", consent, second),
             ok_reply(about("accept",
                            ",'operation_id':'02','status':'applied','actual':{"
                            "'main_added_ms':'0','debt_repaid_ms':'0','cap_loss_ms':'5000',"
                            "'micro_points':'2500000'}",
                            1)));
        QVERIFY(r.manual(false, "03"));
        r.notify("channel.cheer", "'Ada'", "'is_anonymous':false,'bits':250");
        QVERIFY(QTest::qWaitFor(
            [&] {
                return r.count("subathon_rule_intake WHERE phase=4 AND "
                               "receipt_id=X'0000000000000003'") == 1;
            },
            10000));
        QVERIFY(credited() == page(first + ',' + credit(1, "0", "5000", "2500000") + ',' +
                                   credit(2, "0", "1000", "1000000")));
        QCOMPARE(r.claims(), claims + 2);
        QCOMPARE(r.mainTime(false), 82000);
        const auto progress =
            QJsonDocument::fromJson(
                bytes_of(payload(r.wire(request("GET", "/api/v1/milestones/progress", r.auth())))))
                .object();
        QCOMPARE(progress["score_micro_points"], QJsonValue("6000000"));
        QCOMPARE(progress["completed_count"], QJsonValue("3"));
        QCOMPARE(r.count("subathon_milestone_groups"), 3);
        QCOMPARE(int(r.tw.opens), connected);
    }
    // The size of the encoded reply, and the rows that no row over the store has.
    void HR19() {
        const auto cheer = [](std::uint64_t id, std::string name) {
            return rv::CreditedRow{{{id}, {id + 1}}, rv::Kind::cheer,          250, 1000,
                                   std::move(name),  {2000, 0, 3000, 2500000}, true};
        };
        // The text of such a row, with the name as the reply has to escape it.
        const auto text = [](int id, const std::string &name) {
            return about(id, ",'kind':'cheer','amount':'250','arrival_utc_ms':'1000',"
                             "'supporter_name':'" +
                                 name +
                                 "','timed':true,'actual':{"
                                 "'main_added_ms':'2000','debt_repaid_ms':'0',"
                                 "'cap_loss_ms':'3000','micro_points':'2500000'}");
        };
        const auto body = [](const std::string &rows, const char *next) {
            return "{\"items\":[" + rows + "],\"next_after_receipt_id\":" + next + "}";
        };
        const auto is = [](const api_negotiation::Reply &reply, int status,
                           const std::string &expected) {
            return reply.status == status && reply.body == expected;
        };
        const std::string quotes(20000, '"');
        std::string escaped;
        for (int i = 0; i < 20000; ++i)
            escaped += "\\\"";
        const auto rest = 65536 - body(text(0, escaped) + ',' + text(1, ""), "\"2\"").size();
        const std::string padded(rest, 'x');
        QVERIFY(is(rv::reply(rv::CreditedPage{{cheer(0, quotes), cheer(1, padded)}, 2}), 200,
                   body(text(0, escaped) + ',' + text(1, padded), "\"2\"")));
        QVERIFY(is(rv::reply(rv::CreditedPage{{cheer(0, quotes), cheer(1, padded + 'x')}, 2}), 200,
                   body(text(0, escaped), "\"1\"")));
        QVERIFY(is(rv::reply(rv::CreditedPage{{cheer(0, std::string(32768, '"'))}, {}}), 503,
                   json("{'code':'unavailable','correlation_id':null}")));
        rv::CreditedRow tip{{{2}, {3}}, rv::Kind::tip, {}, 1000, "Viewer", {2000, 0, 3000, 2500000},
                            true},
            gift{{{3}, {4}}, rv::Kind::gift_bundle, 3, 1000};
        tip.tip =
            rv::CreditedTip{{"4.20", "EUR"},
                            subathon::core::Exact(21) / 5,
                            "EUR",
                            subathon::core::UnresolvedSettlementReason::refund_coverage_unverified,
                            rv::CreditedTip::History::reversed,
                            {}};
        const bool both = // Outside the macro, which would print the names.
            is(rv::reply(rv::CreditedPage{{tip, gift}, {}}), 200,
               body(about(2, ",'kind':'tip','amount':null,'arrival_utc_ms':'1000',"
                             "'supporter_name':'Viewer','timed':true,'actual':{"
                             "'main_added_ms':'2000','debt_repaid_ms':'0','cap_loss_ms':'3000',"
                             "'micro_points':'2500000'},'tip':{'amount':'4.20','currency':'EUR',"
                             "'settlement_reason':'refund_coverage_unverified',"
                             "'comparison_currency':'EUR',"
                             "'comparison_money':{'numerator':'21','denominator':'5'},"
                             "'history':'reversed'}") +
                        ',' +
                        about(3, ",'kind':'gift_bundle','amount':'3','arrival_utc_ms':'1000',"
                                 "'supporter_name':null,'timed':false,'actual':{"
                                 "'main_added_ms':'0','debt_repaid_ms':'0','cap_loss_ms':'0',"
                                 "'micro_points':'0'}"),
                    "null"));
        QVERIFY(both);
    }
};
} // namespace

int runHost978(int argc, char **argv) {
    Review1330 tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "review_tests.moc"
