// SPDX-License-Identifier: GPL-3.0-or-later
#include "fixture.hpp"
#include "program/container_service.hpp"
#include "program/timer_ports.hpp"
#include "start_program.hpp"
#include "start_seed.hpp"
#include <QCryptographicHash>
#include <QDir>
#include <QSqlDatabase>
#include <map>

using namespace api_009a;
namespace {
constexpr auto slotSql =
    "SELECT generation,revision,main_ms,grace_ms FROM subathon_clock_checkpoint";
constexpr auto identitySql =
    "SELECT installation_ref,session_epoch_ref,revision_ref FROM subathon_account_installation";

struct Entry {
    int completions = 0, drains = 0;
    Status status{};
    Rig r;

    void start(Program::Activate activate) {
        r.program = std::make_unique<Program>(r, r, r);
        r.program->start({"--configuration", r.file, "--database", r.db, "--installation", "I",
                          "--runtime-directory", r.dir.path()},
                         {}, std::move(activate), [&](Startup s) {
                             status = s.status;
                             ++completions;
                         });
    }

    void late(bool accepted, Status expected) {
        std::function<void(bool)> proceed;
        start([&](const Program::Bound &, auto next) { proceed = std::move(next); });
        QVERIFY(QTest::qWaitFor([&] { return bool(proceed); }, 10000));
        r.stop();
        proceed(accepted);
        QVERIFY(QTest::qWaitFor([&] { return completions != 0; }, 10000));
        QCOMPARE(status, expected);
    }
};

// #1750: the name of every rule here, and a rule that no file has. No start may show it (A15).
const QByteArray gone = "not-for-the-log";

// The text of the one rule of F.
QByteArray one_rule() {
    const auto bytes = f();
    const auto begin = bytes.indexOf('[', bytes.indexOf(R"("definitions")")) + 1;
    return bytes.sliced(begin, bytes.lastIndexOf(']') - begin);
}
// That rule as rule `ref`, which excludes `excluded`.
QByteArray rule(const QByteArray &ref, int priority, const QByteArrayList &excluded = {},
                bool on = true) {
    auto text = edit(one_rule(), R"("rule_ref": "sub")", R"("rule_ref": ")" + ref + "\"");
    text = edit(text, R"("name": "Subscription")", R"("name": ")" + gone + "\"");
    text = edit(text, R"("priority": 0)", R"("priority": )" + QByteArray::number(priority));
    if (!excluded.isEmpty())
        text = edit(text, R"("excluded_rule_refs": [])",
                    R"("excluded_rule_refs": [")" + excluded.join(R"(",")") + R"("])");
    return on ? text : edit(text, R"("enabled": true)", R"("enabled": false)");
}
// The file of a Rig with these rules.
QByteArray ruled(const QByteArrayList &rules) {
    return edit(Rig{}.bytes, one_rule(), rules.join(','));
}

// The settings of `bytes`, a file with the rules a(0; b) and b(1). The reader refuses it, so they
// are made by hand, as an older server had them.
ServerFileConfiguration by_hand(const QByteArray &bytes) {
    const auto good = decode_server_file(Rig{}.bytes);
    const auto &rest = resolved(good);
    const auto ref =
        "server-file/2/" +
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
    auto input = f_rules(ref);
    auto &a = input.rules.front();
    a.rule_ref = "a";
    a.name = gone.toStdString();
    auto b = a;
    a.excluded_rule_refs = {"b"};
    b.rule_ref = "b";
    b.priority = 1;
    input.rules.push_back(b);
    const auto rules = core::validate_rule_configuration(input);
    return {ref,
            ref + "/file",
            encode_rule_configuration(rules),
            bytes,
            rest.currency,
            rest.timer,
            rest.streamelements_settlement,
            rest.milestones,
            rules,
            {},
            {}};
}
// Every file of the runtime folder: the store with its side files, and the server file.
QMap<QString, QByteArray> contents(const Rig &r) {
    QMap<QString, QByteArray> found;
    for (const auto &entry :
         QDir(r.dir.path()).entryInfoList(QDir::Files | QDir::Hidden | QDir::System)) {
        QFile file(entry.filePath());
        require(file.open(QIODevice::ReadOnly), "A file of the runtime folder opens");
        found.insert(entry.fileName(), file.readAll());
    }
    return found;
}

// #1781: the fault for more milestones than an event can start with.
const std::string over = "resource_limit at milestones.targets, at most 64 milestones";

// `file` holds exactly `bytes`, whose milestones are m1 to m`count` at 1 to `count` points.
void has_targets(const ServerFileConfiguration *file, const QByteArray &bytes, int revision,
                 int count) {
    const auto ref =
        "server-file/" + std::to_string(revision) + "/" +
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
    require(file && file->file_document == bytes && file->configuration_ref == ref &&
                file->file_ref == ref + "/file" && file->milestones.targets.size() == size_t(count),
            "The exact file and its references");
    for (int i = 0; i < count; ++i)
        require(file->milestones.targets[i].milestone_ref == "m" + std::to_string(i + 1) &&
                    file->milestones.targets[i].target_micro_points == (i + 1) * 1000000,
                "Every milestone in order");
}
// Gives a Rig that file. The decoder and the reader accept it.
void give(Rig &r, int revision, int count) {
    QByteArrayList targets;
    for (int i = 1; i <= count; ++i)
        targets << QString(R"({"milestone_ref":"m%1","target_points":"%1"})").arg(i).toUtf8();
    r.bytes = revision == 1 ? f() : Rig{}.bytes;
    const auto begin = r.bytes.indexOf('[', r.bytes.indexOf(R"("targets")")) + 1;
    r.bytes.replace(begin, r.bytes.indexOf(']', begin) - begin, targets.join(','));
    r.write(r.file, r.bytes);
    for (const auto &read : {decode_server_file(r.bytes), read_server_file(r.file)})
        has_targets(&resolved(read), r.bytes, revision, count);
}
// One start as it ended, then its ordered stop. `store` is the identity and the number of all rows
// of an account, a configuration, an event or a clock.
struct Seen {
    Startup result;
    std::optional<Off> clock;
    bool open, armed;
    SqlRows store{};
};
Seen seen(Rig &r, Startup result) {
    auto &p = *r.program;
    Seen s{std::move(result), p.unavailable(), p.providers().is_open(), bool(r.wake)};
    r.stop();
    s.store = r.inspect("SELECT installation_ref,session_epoch_ref,revision_ref,"
                        "(SELECT count(*) FROM subathon_accounts)+"
                        "(SELECT count(*) FROM subathon_retained_configurations)+"
                        "(SELECT count(*) FROM subathon_app_head)+"
                        "(SELECT count(*) FROM subathon_app_states)+"
                        "(SELECT count(*) FROM subathon_clock_checkpoint) "
                        "FROM subathon_account_installation");
    return s;
}
Seen seen(Rig &r) { return seen(r, r.launch()); }
// Ready with 64 milestones and without an event.
void starts(Rig &r, const Seen &s, int revision) {
    require(s.result.status == Status::ready && s.clock == Off::not_started && !s.open, "Ready");
    has_targets(r.program->configuration(), r.bytes, revision, 64);
    require(s.store.size() == 1 && s.store[0][0] == QByteArray("I") &&
                !s.store[0][1].toByteArray().isEmpty() && !s.store[0][2].toByteArray().isEmpty() &&
                s.store[0][3] == 0,
            "Only an installation");
}
// Refused for the 65 milestones after `applied` steps made or verified the store.
void refused(Rig &r, const Seen &s, int applied) {
    const auto &a = s.result;
    require(a.status == Status::invalid_file,
            "65 milestones, status " + QString::number(int(a.status)));
    require(a.file_error == ServerFileRefusal::resource_limit && a.file_fault == over, "The fault");
    require(a.transaction == Tx::committed && a.reason == Why::none && a.report &&
                a.report->state == CatalogState::current && a.report->version == head &&
                a.report->applied == applied,
            "The store was made or verified before");
    require(!s.open && s.clock == Off::stopped && !s.armed && r.reads == 0 && s.store.size() == 1 &&
                s.store[0][3] == 0,
            "No clock, provider or event");
    QFile file(r.file);
    require(file.open(QIODevice::ReadOnly) && file.readAll() == r.bytes, "The file is unchanged");
}
void revisions() {
    QTest::addColumn<int>("revision");
    QTest::newRow("v1") << 1;
    QTest::newRow("v2") << 2;
}

// #1498: what the service 1001:1001 sees of a good container, by hand from the contract. No disk.
using ContainerSite = std::map<std::string, container::Entry>;
using ContainerChange = std::function<void(ContainerSite &)>;
constexpr uid_t service = 1001;
ContainerSite container_site() {
    ContainerSite site;
    const auto add = [&](const char *path, mode_t mode, uid_t owner, bool mount, bool writable) {
        site[path] = {mode,  owner,     owner,    1,    {1, site.size() + 1},
                      mount, !writable, writable, true, false};
    };
    for (const auto *path : {"/opt", "/opt/subathon", "/etc", "/etc/subathon", "/var", "/var/lib"})
        add(path, S_IFDIR | 0755, 0, false, false);
    add("/", S_IFDIR | 0755, 0, true, false);
    add("/run", S_IFDIR | 0755, 0, false, false);
    add("/etc/subathon/server", S_IFDIR | 0700, service, true, false);
    add("/etc/subathon/server/server.json", S_IFREG | 0600, service, false, false);
    add("/etc/subathon/server/backup-public.key", S_IFREG | 0644, service, false, false);
    add("/etc/subathon/keys", S_IFDIR | 0700, service, true, false);
    add("/etc/subathon/keys/credential.key", S_IFREG | 0400, service, false, false);
    add("/var/lib/subathon", S_IFDIR | 0700, service, true, true);
    add("/var/lib/subathon/state", S_IFDIR | 0700, service, false, true);
    add("/var/lib/subathon/state/store.sqlite", S_IFREG | 0600, service, false, true);
    add("/var/lib/subathon/state/backups", S_IFDIR | 0700, service, false, true);
    add("/var/lib/subathon/assets", S_IFDIR | 0700, service, false, true);
    add("/run/subathon-server", S_IFDIR | 0700, service, true, true);
    site["/run/subathon-server"].empty = true;
    return site;
}

class ProgramTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void A01_sample() {
        row([] {
            Rig control;
            QCOMPARE(control.launch().status, Status::ready);
            control.stop();
            Rig r;
            r.file = API_009A_SAMPLE;
            QCOMPARE(r.launch().status, Status::ready);
            auto p = r.program->configuration();
            QVERIFY(p);
            QFile sample(r.file);
            QVERIFY(sample.open(QIODevice::ReadOnly));
            const auto bytes = sample.readAll();
            const auto ref =
                "server-file/2/" +
                QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
            QCOMPARE(p->file_document, bytes);
            QCOMPARE(p->configuration_ref, ref);
            QCOMPARE(p->file_ref, ref + "/file");
            QCOMPARE(p->currency, "EUR");
            QCOMPARE(p->timer.timer_ref, "main");
            QCOMPARE(p->timer.initial_main_ms, 3600000);
            QVERIFY(!p->timer.maximum_main_ms && same_config(p->timer.config, f_config()));
            QCOMPARE(p->streamelements_settlement,
                     core::SettlementPolicy::accept_provider_settlement);
            QCOMPARE(p->milestones.track_ref, "track");
            std::vector<std::pair<std::string, qint64>> targets;
            for (const auto &t : p->milestones.targets)
                targets.emplace_back(t.milestone_ref, t.target_micro_points);
            QCOMPARE(targets, (decltype(targets){{"m1", 100000000}, {"m2", 250500000}}));
            using namespace core;
            auto rules = f_rules(ref);
            auto &sub = rules.rules.front();
            sub.name = "Subscription or cheer";
            sub.description = "One minute per qualifying event";
            sub.triggers.front().condition = {node(RuleComparison<RuleText, RuleEquality>{
                {RuleTextField::subscription_tier, "1000"}, RuleEquality::equal})};
            sub.triggers.push_back({RuleTriggerKind::cheer,
                                    {node(RuleComparison<RuleCount, RuleOrder>{
                                        {RuleCountField::bits, 100}, RuleOrder::at_least})}});
            QVERIFY(same_rules(p->rules_document, rules));
            r.stop();
        });
    }
    void A02_invalidFile_data() {
        QTest::addColumn<bool>("missing");
        QTest::newRow("missing") << true;
        QTest::newRow("malformed") << false;
    }
    void A02_invalidFile() {
        QFETCH(bool, missing);
        row([&] {
            Rig r;
            if (missing)
                r.file += ".absent";
            else
                r.write(r.file, "{");
            auto result = r.launch();
            QCOMPARE(result.status, Status::invalid_file);
            QCOMPARE(result.file_error, missing ? ServerFileRefusal::file_unavailable
                                                : ServerFileRefusal::invalid_syntax);
            QVERIFY(!QFile::exists(r.db) && !r.program->configuration() && !r.wake);
        });
    }
    void A03_providerSettings_data() {
        QTest::addColumn<bool>("channel");
        QTest::addColumn<bool>("callback");
        QTest::newRow("both") << true << true;
        QTest::newRow("no-channel") << false << true;
        QTest::newRow("no-callback") << true << false;
    }
    void A03_providerSettings() {
        QFETCH(bool, channel);
        QFETCH(bool, callback);
        row([&] {
            Rig r;
            const std::string url = "https://example.invalid/callback";
            if (channel)
                r.bytes = edit(r.bytes, "\"streamelements\": {",
                               "\"streamelements\": {\"channel_id\":\"room\",");
            if (callback)
                r.bytes = edit(r.bytes, "\"providers\": {",
                               "\"providers\": {\"twitch\":{\"installation_callback_url\":\"" +
                                   QByteArray::fromStdString(url) + "\"},");
            r.write(r.file, r.bytes);
            QCOMPARE(r.launch().status, Status::ready);
            const auto *p = r.program->configuration();
            QVERIFY(p);
            QCOMPARE(p->streamelements_channel_id,
                     channel ? std::optional<std::string>("room") : std::nullopt);
            QCOMPARE(p->twitch_installation_callback_url,
                     callback ? std::optional(url) : std::nullopt);
            r.stop();
        });
    }

    void A04_changedFile_data() {
        QTest::addColumn<bool>("changed");
        QTest::newRow("same") << false;
        QTest::newRow("newline") << true;
    }
    void A04_changedFile() {
        QFETCH(bool, changed);
        row([&] {
            Rig r;
            r.started();
            if (changed)
                r.write(r.file, r.bytes + '\n');
            auto result = r.launch();
            QCOMPARE(result.status, changed ? Status::configuration_changed : Status::ready);
            if (changed) {
                QCOMPARE(result.operator_reason, "configuration.changed-after-start");
                QCOMPARE(result.message_id, "configuration.changed_after_start");
                QVERIFY(!r.wake);
            } else {
                QVERIFY(r.wake && !r.program->unavailable());
                QCOMPARE(r.delay, 1000);
            }
            r.stop();
            const int n = changed ? 1 : 2;
            QCOMPARE(r.inspect(slotSql), (SqlRows{{n, n, 3600000, 120000}}));
        });
    }
    void A05_freshAndRestart() {
        row([] {
            Rig r;
            r.write(r.db, {});
            SqlRows identity;
            for (int applied : {head, 0}) {
                auto result = r.launch();
                QCOMPARE(result.status, Status::ready);
                QCOMPARE(result.transaction, Tx::committed);
                QVERIFY(result.report);
                QCOMPARE(result.report->state, CatalogState::current);
                QCOMPARE(result.report->version, head);
                QCOMPARE(result.report->target_version, head);
                QCOMPARE(result.report->applied, applied);
                QCOMPARE(r.program->unavailable(), Off::not_started);
                r.stop();
                const auto rows = r.inspect(identitySql);
                QCOMPARE(rows.size(), 1);
                QCOMPARE(rows.front()[0].toByteArray(), QByteArray("I"));
                QVERIFY(!rows.front()[1].toByteArray().isEmpty() &&
                        !rows.front()[2].toByteArray().isEmpty());
                if (applied)
                    identity = rows;
                QCOMPARE(rows, identity);
                QCOMPARE(r.inspect("SELECT (SELECT count(*) FROM subathon_migration_history),"
                                   "(SELECT count(*) FROM subathon_accounts),"
                                   "(SELECT count(*) FROM subathon_retained_configurations),"
                                   "(SELECT count(*) FROM subathon_app_head)"),
                         (SqlRows{{head, 0, 0, 0}}));
            }
        });
    }
    void A06_refusedStore_data() {
        QTest::addColumn<Why>("reason");
        QTest::addColumn<Tx>("transaction");
        QTest::newRow("intermediate") << Why::feature_not_implemented << Tx::rolled_back;
        // #738: found when the writer opens the store, or only in the transaction (-later).
        QTest::newRow("foreign") << Why::foreign_store << Tx::not_started;
        QTest::newRow("foreign-later") << Why::foreign_store << Tx::rolled_back;
        QTest::newRow("corrupt") << Why::unsupported_catalog_format << Tx::not_started;
        QTest::newRow("corrupt-shipped-later") << Why::catalog_mismatch << Tx::rolled_back;
        QTest::newRow("corrupt-shipped") << Why::catalog_mismatch << Tx::not_started;
        QTest::newRow("cancelled") << Why::cancelled << Tx::rolled_back;
        QTest::newRow("uncertain") << Why::uncertain_outcome << Tx::outcome_unknown;
    }
    void A06_refusedStore() {
        QFETCH(Why, reason);
        QFETCH(Tx, transaction);
        row([&] {
            Rig r, shipped;
            const QByteArray tag = QTest::currentDataTag();
            bool lost = reason == Why::uncertain_outcome;
            Program::FreshStore entry;
            const auto contents = [&r] {
                sql::Observer store(r.db);
                QMap<QString, SqlRows> all{{"", store.rows("SELECT * FROM sqlite_schema")}};
                for (const auto &object : all[""])
                    if (object[0] == "table")
                        all[object[1].toString()] =
                            store.rows("SELECT * FROM " + object[1].toString());
                return all;
            };
            QMap<QString, SqlRows> before;
            const QString history = "subathon_migration_history",
                          damage = "UPDATE " + history +
                                   " SET content_sha256=zeroblob(32) WHERE version=1",
                          foreign = "CREATE TABLE other AS SELECT 1 AS id",
                          installation = "INSERT INTO subathon_account_installation "
                                         "VALUES(1,X'49',X'69',X'6a')";
            QByteArray sound;
            if (tag.startsWith("corrupt-shipped")) {
                shipped.migrate();
                sound = shipped
                            .inspect("SELECT hex(content_sha256) FROM " + history +
                                     " WHERE version=1")[0][0]
                            .toByteArray();
                sql::corrupt(shipped.db, {installation, damage});
            }
            if (lost || reason == Why::cancelled) {
                entry = [lost](SqliteWriter &w, auto done) {
                    using namespace subathon::server::testing;
                    if (lost)
                        require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                                    w, WorkControlFault::lose_next_commit_ack) ==
                                    StorageError::none,
                                "Arm lost ACK");
                    return sd::enqueue_fresh_store(
                        w,
                        [lost](const auto &p) {
                            return !lost && p.checkpoint == MigrationCheckpoint::before_commit;
                        },
                        std::move(done));
                };
            } else if (tag.endsWith("-later")) {
                entry = [&](SqliteWriter &w, auto done) {
                    sql::Observer store(r.db);
                    if (tag == "foreign-later") {
                        (void)store.rows(foreign);
                    } else {
                        sql::Observer image(shipped.db);
                        (void)store.rows("ATTACH '" + shipped.db + "' AS shipped");
                        (void)store.rows("BEGIN IMMEDIATE");
                        for (const auto &object : image.rows(
                                 "SELECT sql,type,name FROM sqlite_schema WHERE sql IS NOT NULL")) {
                            (void)store.rows(object[0].toString());
                            if (object[1] == "table")
                                (void)store.rows(QString("INSERT INTO main.%1 SELECT * FROM "
                                                         "shipped.%1")
                                                     .arg(object[2].toString()));
                        }
                        (void)store.rows("COMMIT");
                    }
                    before = contents();
                    return sd::enqueue_fresh_store(w, {}, std::move(done));
                };
            } else if (tag == "corrupt-shipped") {
                require(QFile::copy(shipped.db, r.db), "The damaged image");
            } else {
                SqliteWriter w;
                require(w.open(r.db, sql::limits()) == StorageError::none, "Setup store");
                QString change = foreign;
                if (reason != Why::foreign_store) {
                    sql::Data{}.schema(w);
                    change = tag == "corrupt" ? damage : installation;
                }
                sql::run(w, [&](SqliteWorkContext ctx) -> QVariant {
                    auto s = ctx.begin();
                    (void)s.execute({change, {}});
                    s.commit();
                    return 1;
                });
            }
            if (!entry)
                before = contents();
            auto result = r.launch(entry);
            QCOMPARE(result.status, Status::store_refused);
            QCOMPARE(result.reason, reason);
            QCOMPARE(result.transaction, transaction);
            QVERIFY(!result.report && !r.wake && r.reads == 0);
            r.stop();
            if (!before.isEmpty())
                QVERIFY(contents() == before);
            if (tag == "corrupt-shipped") { // Only the digest was wrong.
                sql::corrupt(r.db, {"UPDATE " + history + " SET content_sha256=X'" + sound +
                                    "' WHERE version=1"});
                QCOMPARE(r.launch().status, Status::ready);
                r.stop();
            }
            if (reason == Why::cancelled)
                QCOMPARE(r.inspect("SELECT count(*) FROM sqlite_schema"), (SqlRows{{0}}));
        });
    }
    void A07_interruptedCreation() {
        row([] {
            Rig r;
            r.migrate();
            auto result = r.launch();
            QCOMPARE(result.status, Status::installation_missing);
            QVERIFY(result.report && result.report->applied == 0 && !r.wake);
            r.stop();
            QVERIFY(r.inspect(identitySql).isEmpty());
        });
    }

    void B09_clockFailure_data() {
        QTest::addColumn<Off>("why");
        QTest::newRow("foreign") << Off::reanchor_required;
        QTest::newRow("sampler") << Off::unqualified;
        QTest::newRow("missing-R2") << Off::configuration;
    }
    void B09_clockFailure() {
        QFETCH(Off, why);
        row([&] {
            Rig r;
            auto prior = r.started(why != Off::configuration);
            r.qualified = why != Off::unqualified;
            const bool foreign = why == Off::reanchor_required;
            QCOMPARE(r.launch().status, foreign ? Status::ready : Status::clock_unavailable);
            QCOMPARE(std::get<Off>(r.program->project(prior)), why);
            QCOMPARE(r.program->unavailable(), why);
            QVERIFY(!r.wake);
            r.stop();
            const int n = foreign ? 2 : 1;
            QCOMPARE(r.inspect(slotSql), (SqlRows{{n, n, 3600000, 120000}}));
        });
    }

    void A12_stopDuringEntry() {
        row([] {
            Entry e;
            e.start([&](const Program::Bound &, auto proceed) {
                proceed(true);
                e.r.program->stop([&] { ++e.drains; });
            });
            QVERIFY(QTest::qWaitFor([&] { return e.completions && e.drains; }, 10000));
            QCOMPARE(e.completions, 1);
            QCOMPARE(e.drains, 1);
            QVERIFY(!e.r.wake);
            QCOMPARE(e.status, Status::stopped);
        });
    }
    void A13_proceedAfterStop() {
        row([] { Entry{}.late(true, Status::stopped); });
    }
    void A14_refuseAfterStop() {
        row([] { Entry{}.late(false, Status::unavailable); });
    }
    // #1700: the start names the kind of fault and the key, never a value of the file. Every
    // "not-for-the-log" stands where the operator could have pasted a secret.
    void A15_refusalNamesTheKey_data() {
        QTest::addColumn<QByteArray>("bytes"); // empty: the file does not exist
        QTest::addColumn<QByteArray>("fault");
        const auto file = Rig{}.bytes;
        const auto add = [](const char *name, const QByteArray &bytes, const QByteArray &fault) {
            QTest::newRow(name) << bytes << fault;
        };
        const QByteArray euro = R"("currency": "EUR")", marked = R"("currency": "not-for-the-log")";
        const QByteArray name = R"("name": "Subscription")", targets = R"("targets": [)";
        add("missing-file", {}, "file_unavailable, no key");
        add("too-large", file + QByteArray(262145 - file.size(), ' '), "resource_limit, no key");
        add("key-twice", edit(file, euro, marked + "," + euro), "invalid_syntax, no key");
        add("no-object", R"(["not-for-the-log"])", "invalid_value, no key");
        add("unknown-in-object",
            edit(file, R"("settlement_policy")", R"("not-for-the-log": 1, "settlement_policy")"),
            "unknown_key in providers.streamelements");
        add("unknown-at-top", edit(file, euro, R"("jwt": "not-for-the-log",)" + euro),
            "unknown_key at the top level");
        add("unknown-with-dots",
            edit(file, R"("milestone_ref": "m2")",
                 R"("not.for.the.log": 1, "milestone_ref": "m2")"),
            "unknown_key in milestones.targets[1]");
        add("missing-key", edit(file, R"("grace_reuse": "fresh",)", ""),
            "missing_key at timer.grace_reuse");
        add("currency", edit(file, euro, marked), "invalid_value at currency");
        add("main-time", edit(file, "3600000", "0"), "invalid_value at timer.initial_main_ms");
        add("callback",
            edit(file, R"("providers": {)",
                 "\"providers\": {\"twitch\":{\"installation_callback_url\":"
                 "\"http://example.invalid/not-for-the-log\"},"),
            "invalid_value at providers.twitch.installation_callback_url");
        add("too-many-targets", edit(file, targets, targets + QByteArray("0,").repeated(4097)),
            "resource_limit at milestones.targets");
        add("rule",
            edit(edit(file, R"([ { "kind": "subscription", "condition": [] } ])", "[]"), name,
                 R"("name": "not-for-the-log")"),
            "invalid_value at rules.definitions[0]");
        add("end-mode", edit(file, R"("end_mode": "grace")", R"("end_mode": "confirmation")"),
            "unsupported_value at timer.end_mode");
        add("chat", edit(file, R"("delta")", R"("chat": "not-for-the-log", "delta")"),
            "unsupported_value at rules.definitions[0].actions[0].chat");
        // #1750: an exclusion must name a rule of the file that ranks lower.
        const auto wrong = [&](const char *row, const QByteArrayList &rules, const QByteArray &i,
                               const QByteArray &j, const QByteArray &reason) {
            add(row, ruled(rules),
                "invalid_value at rules.definitions[" + i + "].excluded_rule_refs[" + j + "], " +
                    reason);
        };
        const QByteArray unknown = "no such rule";
        const QByteArray first = "rules.definitions[0] does not rank lower";
        const QByteArray second = "rules.definitions[1] does not rank lower";
        wrong("exclusion-missing", {rule("a", 0, {gone})}, "0", "0", unknown);
        wrong("exclusion-higher", {rule("a", 0, {"b"}), rule("b", 1)}, "0", "0", second);
        wrong("exclusion-itself", {rule("a", 0, {"a"})}, "0", "0", first);
        wrong("exclusion-same-priority", {rule("a", 0), rule("b", 0, {"a"})}, "1", "0", first);
        wrong("exclusion-circle", {rule("a", 1, {"b"}), rule("b", 0, {"a"})}, "1", "0", first);
        wrong("exclusion-of-rule-off", {rule("a", 0, {gone}, false)}, "0", "0", unknown);
        wrong("exclusion-to-rule-off", {rule("a", 0, {"b"}), rule("b", 1, {}, false)}, "0", "0",
              second);
        wrong("exclusion-other-spelling", {rule("a", 1, {"B"}), rule("b", 0)}, "0", "0", unknown);
        wrong("exclusion-several", {rule("c", 5), rule("a", 0, {"b", "c", gone}), rule("b", -1)},
              "1", "1", first);
        wrong("exclusion-file-order", {rule("a", 0, {gone}), rule("b", 5, {gone})}, "0", "0",
              unknown);
        // The older checks win.
        add("exclusion-after-rule",
            ruled({rule("a", 0, {gone}),
                   edit(rule("b", 0), R"([ { "kind": "subscription", "condition": [] } ])", "[]")}),
            "invalid_value at rules.definitions[1]");
        QByteArrayList large;
        for (int i = 0; i != 9; ++i)
            large << edit(
                rule("r" + QByteArray::number(i), 0, i ? QByteArrayList{} : QByteArrayList{gone}),
                "One minute per subscription", QByteArray(4000, 'd'));
        add("exclusion-after-size", ruled(large), "resource_limit at rules");
    }
    void A15_refusalNamesTheKey() {
        QFETCH(QByteArray, bytes);
        QFETCH(QByteArray, fault);
        row([&] {
            Rig r;
            if (bytes.isEmpty())
                r.file += ".absent";
            else
                r.write(r.file, bytes);
            refused_start(r.file, r.db, r.dir.path(), "configuration.invalid (" + fault + ")",
                          {"not-for-the-log", "not.for.the.log"});
            QCOMPARE(QDir(r.dir.path())
                         .entryList(QDir::AllEntries | QDir::Hidden | QDir::System |
                                    QDir::NoDotAndDotDot),
                     QStringList{"server.json"});
        });
    }
    void A16_exclusionOfLowerRule_data() {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QByteArrayList>("excluded"); // by the first rule
        const QByteArrayList one{"b"}, twice{"b", "b"};
        QTest::newRow("lower") << ruled({rule("a", 1, one), rule("b", 0)}) << one;
        QTest::newRow("same-priority") << ruled({rule("a", 0, one), rule("b", 0)}) << one;
        QTest::newRow("twice") << ruled({rule("a", 1, twice), rule("b", 0)}) << twice;
        QTest::newRow("off") << ruled({rule("a", 1, one, false), rule("b", 0, {}, false)}) << one;
    }
    void A16_exclusionOfLowerRule() {
        QFETCH(QByteArray, bytes);
        QFETCH(QByteArrayList, excluded);
        row([&] {
            Rig r;
            r.write(r.file, bytes);
            QCOMPARE(r.launch().status, Status::ready);
            const auto *p = r.program->configuration();
            QVERIFY(p);
            QCOMPARE(p->file_document, bytes);
            const auto &rules = p->rules.data().rules;
            QCOMPARE(rules.size(), std::size_t{2});
            QByteArrayList kept;
            for (const auto &ref : rules[0].excluded_rule_refs)
                kept << QByteArray::fromStdString(ref);
            QCOMPARE(kept, excluded);
            QVERIFY(rules[1].excluded_rule_refs.empty());
            r.stop();
        });
    }
    // The refusal comes before the database, also when a started timer is bound to that file.
    void A17_startedTimer_data() {
        QTest::addColumn<bool>("edited");
        QTest::newRow("bound") << false;
        QTest::newRow("edited") << true;
    }
    void A17_startedTimer() {
        QFETCH(bool, edited);
        row([&] {
            const auto wrong = ruled({rule("a", 0, {"b"}), rule("b", 1)});
            Rig r;
            if (edited) {
                r.bytes = ruled({rule("a", 1, {"b"}), rule("b", 0)});
                r.started();
            } else {
                r.started(true, by_hand(wrong));
            }
            r.write(r.file, wrong);
            const auto before = contents(r);
            const auto result = r.launch();
            const bool woken = bool(r.wake);
            r.stop();
            QCOMPARE(result.status, Status::invalid_file);
            QCOMPARE(result.file_error, ServerFileRefusal::invalid_value);
            QCOMPARE(result.file_fault,
                     std::string("invalid_value at rules.definitions[0].excluded_rule_refs[0], "
                                 "rules.definitions[1] does not rank lower"));
            QCOMPARE(result.transaction, Tx::not_started);
            QVERIFY(!result.report && !woken);
            QVERIFY(contents(r) == before);
            if (edited) {
                r.write(r.file, r.bytes);
                const auto again = r.launch();
                r.stop();
                QCOMPARE(again.status, Status::ready);
                QCOMPARE(r.inspect(slotSql), (SqlRows{{2, 2, 3600000, 120000}}));
            }
        });
    }
    // #1781: before the first Start 64 milestones are the most, in both revisions of the file.
    void A18_mostMilestones_data() { revisions(); }
    void A18_mostMilestones() {
        QFETCH(int, revision);
        row([&] {
            Rig r;
            give(r, revision, 64);
            starts(r, seen(r), revision);
        });
    }
    // 65 are refused at every start. With 64 the same installation starts.
    void A19_tooManyMilestones_data() { revisions(); }
    void A19_tooManyMilestones() {
        QFETCH(int, revision);
        row([&] {
            Rig r;
            give(r, revision, 65);
            const auto first = seen(r), again = seen(r);
            refused(r, first, head);
            refused(r, again, 0);
            give(r, revision, 64);
            const auto corrected = seen(r);
            starts(r, corrected, revision);
            QCOMPARE(first.store, corrected.store);
            QCOMPARE(again.store, corrected.store);

            // What the operator sees, on a store of its own.
            Rig shown;
            give(shown, revision, 65);
            for (int i = 0; i != 2; ++i)
                refused_start(shown.file, shown.db, shown.dir.path(),
                              "configuration.invalid (" + QByteArray::fromStdString(over) + ")",
                              {"m64", "m65", "track", "Subscription"});
        });
    }
    // The refusal comes before the activation of the production entry.
    void A20_tooManyBeforeActivation() {
        row([] {
            Rig r;
            give(r, 2, 64);
            starts(r, seen(r), 2);
            const auto identity = r.inspect(identitySql);
            give(r, 2, 65);
            int activations = 0;
            std::optional<Startup> result;
            r.program = std::make_unique<Program>(r, r, r);
            r.program->start(
                {"--configuration", r.file, "--database", r.db, "--installation", "I",
                 "--runtime-directory", r.dir.path()},
                {},
                [&](const Program::Bound &, auto proceed) {
                    ++activations;
                    proceed(true);
                },
                [&](Startup s) { result = std::move(s); });
            QVERIFY(QTest::qWaitFor([&] { return result.has_value(); }, 10000));
            refused(r, seen(r, std::move(*result)), 0);
            QCOMPARE(activations, 0);
            QCOMPARE(r.inspect(identitySql), identity);
        });
    }
    // An event that an older server started with 65 milestones keeps every earlier rule.
    void startedWithTooMany_data() {
        QTest::addColumn<Status>("status");
        QTest::newRow("A21-same-file") << Status::ready;
        QTest::newRow("A22-shortened") << Status::configuration_changed;
        QTest::newRow("A24-no-R2") << Status::clock_unavailable;
    }
    void startedWithTooMany() {
        QFETCH(Status, status);
        row([&] {
            Rig r;
            give(r, 2, 64);
            starts(r, seen(r), 2);
            give(r, 2, 65);
            const auto file = resolved(decode_server_file(r.bytes));
            api009a_seed::started(r.db, file, 0, "\x01", status != Status::clock_unavailable);
            if (status == Status::configuration_changed)
                give(r, 2, 64);
            const auto s = seen(r);
            const bool ready = status == Status::ready;
            const bool changed = status == Status::configuration_changed;
            QCOMPARE(s.result.status, status);
            QVERIFY(s.open == ready && s.armed == ready && !s.result.file_error);
            QVERIFY(ready ? !s.clock : s.clock == (changed ? Off::stopped : Off::configuration));
            if (ready)
                has_targets(r.program->configuration(), r.bytes, 2, 65);
            QCOMPARE(s.result.operator_reason, changed ? "configuration.changed-after-start" : "");
            QCOMPARE(s.result.message_id, changed ? "configuration.changed_after_start" : "");
            const int n = ready ? 2 : 1;
            QCOMPARE(r.inspect(slotSql), (SqlRows{{n, n, 3600000, 120000}}));
            QCOMPARE(r.inspect("SELECT s.configuration_ref,b.target_ref,b.units,"
                               "(SELECT count(*) FROM subathon_milestone_definition_heads)+"
                               "(SELECT count(*) FROM subathon_milestone_prefix_heads) "
                               "FROM subathon_app_head h JOIN subathon_app_states s USING(token) "
                               "LEFT JOIN subathon_app_balances b USING(token)"),
                     (SqlRows{{QByteArray::fromStdString(file.configuration_ref),
                               QByteArray("track"), 0, 0}}));
        });
    }
    // A damaged store is named before the 65 milestones.
    void A23_damageBeforeCount_data() {
        QTest::addColumn<bool>("rules");
        QTest::newRow("catalog") << false;
        QTest::newRow("rules") << true;
    }
    void A23_damageBeforeCount() {
        QFETCH(bool, rules);
        row([&] {
            Rig r;
            if (rules) {
                give(r, 2, 64);
                starts(r, seen(r), 2);
            } else { // the store of A06, corrupt-shipped
                r.migrate();
            }
            const QString damage =
                rules ? "INSERT INTO subathon_setup_sections VALUES(X'49','rules',1,'{',X'41',500)"
                      : "UPDATE subathon_migration_history SET content_sha256=zeroblob(32) "
                        "WHERE version=1";
            if (rules)
                api009a_seed::commit(r.db, [&](const auto &s) { (void)s.execute({damage, {}}); });
            else
                sql::corrupt(r.db, {damage});
            give(r, 2, 65);
            const auto result = r.launch();
            const bool armed = bool(r.wake);
            r.stop();
            QCOMPARE(result.status, Status::store_refused);
            QVERIFY(!result.file_error && result.file_fault.empty() && !armed && r.reads == 0);
            QCOMPARE(result.reason, rules ? Why::none : Why::catalog_mismatch);
            QCOMPARE(result.report.has_value(), rules);
            if (rules)
                QCOMPARE(r.inspect("SELECT * FROM subathon_setup_sections"),
                         (SqlRows{{QByteArray("I"), "rules", 1, "{", QByteArray("A"), 500}}));
        });
    }
    void B10_lostRollbackAck() {
        row([] {
            using namespace subathon::server::testing;
            Entry e;
            e.start([](const Program::Bound &bound, auto proceed) {
                QCOMPARE(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                             bound.writer, WorkControlFault::lose_next_rollback_ack),
                         StorageError::none);
                proceed(true);
            });
            QVERIFY(QTest::qWaitFor([&] { return e.completions != 0; }, 10000));
            const auto reason = e.r.program->unavailable();
            e.r.stop();
            QCOMPARE(e.status, Status::clock_unavailable);
            QCOMPARE(reason, Off::stopped);
        });
    }

    // #1498: container-service checks its mounts before the ordinary start. Each row
    // changes the good site, all but M10 by one fact.
    void M_containerSite_data() {
        QTest::addColumn<ContainerChange>("change");
        QTest::addColumn<uid_t>("uid");
        QTest::addColumn<QByteArray>("category");
        const auto add = [](const char *name, const QByteArray &category, ContainerChange change,
                            uid_t uid = service) {
            QTest::newRow(name) << std::move(change) << uid << category;
        };
        add("good", "", [](auto &) {});
        add("M1-writable-release", "release",
            [](auto &site) { site.at("/opt/subathon").read_only = false; });
        add("M2-no-store", "store",
            [](auto &site) { site.erase("/var/lib/subathon/state/store.sqlite"); });
        add("M3-read-only-data", "data",
            [](auto &site) { site.at("/var/lib/subathon").read_only = true; });
        add("M4-foreign-credential", "credential",
            [](auto &site) { site.at("/etc/subathon/keys/credential.key").uid = 1002; });
        add("M5-no-public-key", "public",
            [](auto &site) { site.erase("/etc/subathon/server/backup-public.key"); });
        add("M6-unwritable-backups", "backups",
            [](auto &site) { site.at("/var/lib/subathon/state/backups").writable = false; });
        add("M7-foreign-runtime", "runtime",
            [](auto &site) { site.at("/run/subathon-server").uid = 1002; });
        add("M8-root", "identity", [](auto &) {}, 0);
        add("M9-emptied-store", "store", // Its backups are still there.
            [](auto &site) { site.at("/var/lib/subathon/state/store.sqlite").empty = true; });
        add("M10-new-store-and-lock", "", [](auto &site) { // An interrupted first start.
            auto &store = site.at("/var/lib/subathon/state/store.sqlite");
            store.empty = site.at("/var/lib/subathon/state/backups").empty = true;
            auto &lock = site["/var/lib/subathon/state/store.sqlite.lock"] = store;
            lock.file.second = site.size();
        });
        add("M11-unreadable-configuration", "configuration",
            [](auto &site) { site.at("/etc/subathon/server/server.json").readable = false; });
    }
    void M_containerSite() {
        QFETCH(ContainerChange, change);
        QFETCH(uid_t, uid);
        QFETCH(QByteArray, category);
        auto site = container_site();
        change(site);
        int looks = 0;
        const auto refused = container::refusal(uid, service, [&](const std::string &path) {
            ++looks;
            const auto found = site.find(path);
            return found == site.end() ? std::nullopt : std::optional(found->second);
        });
        QCOMPARE(QByteArray::fromStdString(refused), category);
        if (uid == 0)
            QCOMPARE(looks, 0);
    }
    // Real folders: the data folder holds the keys or the configuration, or neither.
    void M12_inputBelowData() {
        const QTemporaryDir site;
        const auto at = [&](const char *name) { return site.filePath(name).toStdString(); };
        for (const auto *name : {"server", "keys", "data/state/input"})
            QVERIFY(QDir(site.path()).mkpath(name));
        QVERIFY(!container::below(at("data"), at("server"), at("keys")));
        QVERIFY(container::below(at("data"), at("server"), at("data/state/input")));
        QVERIFY(container::below(at("data"), at("data/state/input"), at("keys")));
        QVERIFY(QFile::link(site.filePath("keys"), site.filePath("data/link"))); // Not followed.
        QVERIFY(!container::below(at("data"), at("server"), at("keys")));
        // This folder can be listed, but what it holds cannot be looked up.
        QVERIFY(QDir(site.path()).mkpath("data/closed/inside"));
        QCOMPARE(::chmod(at("data/closed").c_str(), 0400), 0);
        const bool refused = container::below(at("data"), at("server"), at("keys"));
        QCOMPARE(::chmod(at("data/closed").c_str(), 0700), 0);
        QVERIFY(refused);
    }

    void A11_drain() {
        row([] {
            Rig r;
            r.started();
            const auto before = QSqlDatabase::connectionNames();
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(QSqlDatabase::connectionNames().size(), before.size() + 1);
            const auto stale = r.wake;
            QVERIFY(stale);
            QCOMPARE(r.delay, 1000);

            struct Trace {
                QStringList events, connections;
                SqliteWorkResult result;
            };
            auto trace = std::make_shared<Trace>();
            auto submit = [&](QString name) {
                return r.program->enqueue(
                    [trace, name](SqliteWorkContext c) -> QVariant {
                        trace->events.append(name + ".body");
                        c.begin().commit();
                        return name;
                    },
                    [trace, name](SqliteWorkResult result) {
                        trace->result = std::move(result);
                        trace->events.append(name + ".done");
                    });
            };
            QCOMPARE(submit("accepted"), StorageError::none);
            QVERIFY(trace->events.isEmpty());
            r.program->stop([trace] {
                trace->connections = QSqlDatabase::connectionNames();
                trace->events.append("drained");
            });
            QCOMPARE(submit("late"), StorageError::shutting_down);
            QVERIFY(!r.wake);
            stale();
            QVERIFY(!r.wake);
            QTRY_VERIFY(trace->events.contains("drained"));
            QCOMPARE(trace->events, (QStringList{"accepted.body", "accepted.done", "drained"}));
            QCOMPARE(trace->result.transaction, Tx::committed);
            QCOMPARE(trace->result.error, WorkError::none);
            QCOMPARE(trace->result.value, std::optional<QVariant>{QStringLiteral("accepted")});
            QCOMPARE(trace->connections, before);
            QVERIFY(!r.wake);
            QCOMPARE(r.inspect(slotSql), (SqlRows{{2, 2, 3600000, 120000}}));
        });
    }
};
} // namespace

// This suite's rows, then those of #1609 (backup_key_tests.cpp), #1646
// (backup_public_key_tests.cpp), #1850 (backup_check_tests.cpp) and #1831 (backup_make_tests.cpp).
// All parts run. #1831 changes TMPDIR and is therefore the last one.
int run_backup_key_tests(int argc, char **argv);
int run_backup_public_key_tests(int argc, char **argv);
int run_backup_check_tests(int argc, char **argv);
int run_backup_make_tests(int argc, char **argv);

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    ProgramTests suite;
    int failed = QTest::qExec(&suite, argc, argv);
    failed += run_backup_key_tests(argc, argv);
    failed += run_backup_public_key_tests(argc, argv);
    failed += run_backup_check_tests(argc, argv);
    return failed + run_backup_make_tests(argc, argv);
}
#include "startup_tests.moc"
