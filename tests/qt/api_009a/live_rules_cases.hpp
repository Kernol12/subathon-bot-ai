// SPDX-License-Identifier: GPL-3.0-or-later
// #1944: rows L01 to L20, L23 and L35 of sqlite-setup-sections-v1.md §5, which start_tests.cpp runs
// on the real program. Nothing in the program calls the save yet, so the rows queue it themselves
// and complete it as a route will. What is stored and in force is compared with
// live_rules_fixture.hpp.
#pragma once
#include "../support/restart_store_copy.hpp"
#include "live_rules_fixture.hpp"
#include "program/writer_profile.hpp"
#include "start_fixture.hpp"

#include <QProcess>

namespace live_rules {
using api009a3::Route, api009a3::StartRig, api009a3::disposition, api009a3::state;
namespace faults = subathon::server::testing;
constexpr auto newest_revision = std::numeric_limits<qint64>::max();

// The rules in force: the version, the file with its version, the RCF1, the revision of a live save
// and the context of new arrivals. Before the first live save they are those of the Start, 0 and
// nothing.
struct View {
    std::string ref, file_ref, context;
    QByteArray rcf1, file;
    qint64 revision = 0;
    bool operator==(const View &) const = default;
};
inline View expected(const Live &x) {
    return {x.ref.toStdString(), x.file_key.toStdString(), x.context.toStdString(), x.rcf1, x.file,
            x.revision};
}
// The RCF1 of F's one rule, laid out by hand from API-036 rule 7, with other versions or another
// description.
inline QByteArray rule_rcf1(const QByteArray &ref, const std::string &version = "1",
                            const std::optional<std::string> &description = {}) {
    const auto text = [](const QByteArray &bytes) -> QByteArray {
        return u32(quint32(bytes.size())) + bytes;
    };
    const auto own = text(QByteArray::fromStdString(version));
    const auto told = description.value_or("One minute per subscription");
    QByteArray out = "RCF1" + text(ref) + u32(32) + u32(256) + u32(1); // Both limits and one rule.
    out += text("sub") + own + text("Subscription") + text(QByteArray::fromStdString(told));
    out += '\1' + QByteArray(8, 0) + '\0';  // Enabled, priority 0 and no exclusive group.
    out += u32(0) + u32(0) + u32(1);        // No exclusion, no common condition, one trigger:
    out += '\0' + u32(0) + u32(1);          // a subscription without a condition. One action:
    out += text("add") + own + '\0' + '\0'; // a delta in milliseconds
    return out + text("main") + '\0' + text("60000"); // of a fixed amount.
}
inline View started(const QByteArray &file = f()) {
    const auto ref = version_of(file);
    return {ref.toStdString(), ref.toStdString() + "/file", {}, rule_rcf1(ref), file};
}
// A live row with this rule, in the compact form that a save stores.
inline Live one_rule(const QByteArray &start, qint64 revision, const std::string &version,
                     const std::optional<std::string> &description = {}) {
    auto rules = QJsonDocument::fromJson(rules_of(start)).toJson(QJsonDocument::Compact);
    rules.replace(R"("version_ref":"1")", R"("version_ref":")" + QByteArray(version) + '"');
    if (description)
        rules = edit(rules, "One minute per subscription", QByteArray(*description));
    auto out = live(start, revision, rules);
    out.rcf1 = rule_rcf1(out.ref, version, description);
    return out;
}

inline View view_of(const Program &program) {
    if (const auto *live = program.live_rules())
        return {live->file.configuration_ref, live->file.file_ref,      live->context_ref,
                live->file.rules_document,    live->file.file_document, live->revision};
    const auto *file = program.configuration();
    return {file->configuration_ref, file->file_ref, {}, file->rules_document, file->file_document};
}

// One save by the owner A of `wanted`, from the version and revision that A saw.
struct Ask {
    Live wanted;
    std::string base = started().ref;
    qint64 revision = 0;
    std::function<RulesSave(RulesCandidate &)> check = {}; // Without it, the sound candidate.
    std::function<void(const QString &)> staged = {}, stored = {}; // Before and after the COMMIT.
};
struct Save {
    StorageError admitted = StorageError::none;
    QString end; // The result of the unit, if it has one, and then that of its transaction.
    int checks = 0;
};
inline RulesCandidate candidate(const QByteArray &file, const QByteArray &rules) {
    return {std::make_unique<const ServerFileConfiguration>(resolved(decode_server_file(file))),
            rules};
}
inline QString named(RulesSave result) {
    return QStringList{"unavailable", "conflict", "refused", "staged"}[int(result)];
}
inline std::shared_ptr<Save> queue(StartRig &r, const Ask &ask,
                                   std::function<void()> completed = {}) {
    auto &program = *r.program;
    auto save = std::make_shared<Save>();
    auto next = std::make_shared<std::unique_ptr<const LiveRules>>();
    auto result = std::make_shared<QString>("none");
    save->admitted = program.enqueue(
        [=, &program](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            *result = named(program.stage_live_rules(
                session, {ask.base, ask.revision, "A", 500},
                [&](RulesCandidate &out) {
                    ++save->checks;
                    if (ask.check)
                        return ask.check(out);
                    out = candidate(ask.wanted.file, ask.wanted.rules);
                    return RulesSave::staged;
                },
                *next));
            if (ask.staged)
                ask.staged(*result);
            session.commit();
            if (ask.stored)
                ask.stored(*result);
            return 1;
        },
        [=, &program](SqliteWorkResult work) {
            program.publish_live_rules(work, std::move(*next));
            save->end = *result + (work.transaction == Tx::committed     ? " committed"
                                   : work.transaction == Tx::rolled_back ? " rolled back"
                                                                         : " unknown");
            if (completed)
                completed();
        });
    return save;
}
inline void ends(const std::shared_ptr<Save> &save, const QString &end, int checks) {
    require(save->admitted == StorageError::none &&
                QTest::qWaitFor([&] { return !save->end.isEmpty(); }, 10000),
            "PREREQUISITE: the save runs");
    require(save->end == end && save->checks == checks,
            QString("Expected %1 with %2 checks, got %3 with %4")
                .arg(end)
                .arg(checks)
                .arg(save->end)
                .arg(save->checks));
}

inline QMap<QString, SqlRows> tables(const QString &db) {
    sql::Observer store(db);
    QMap<QString, SqlRows> all;
    for (const auto &table : store.rows("SELECT name FROM sqlite_schema WHERE type='table'"))
        all[table[0].toString()] = store.rows("SELECT * FROM " + table[0].toString());
    return all;
}
// The same without the three tables that a save extends. `records` compares those.
inline QMap<QString, SqlRows> others(const QString &db) {
    auto all = tables(db);
    for (const auto *table : {"subathon_setup_sections", "subathon_retained_configurations",
                              "subathon_retained_contexts"})
        require(all.remove(table) == 1, "The store has the three tables");
    return all;
}
// The save ends so, and neither the store nor the rules in force change.
inline void keeps(StartRig &r, const Ask &ask, const QString &end, int checks = 0) {
    const auto before = tables(r.db);
    const auto was = view_of(*r.program);
    ends(queue(r, ask), end, checks);
    require(tables(r.db) == before && view_of(*r.program) == was, "Nothing changes");
}
// The save stores exactly `x` beside what was there, and it is in force at once.
inline void saves(StartRig &r, const Ask &ask) {
    auto wanted = records(r.db);
    const auto before = others(r.db);
    const auto sections = r.count("subathon_setup_sections");
    wanted.add(ask.wanted);
    ends(queue(r, ask), "staged committed", 1);
    require(records(r.db) == wanted && others(r.db) == before &&
                r.count("subathon_setup_sections") == sections + 1,
            "Exactly the row and its three values");
    require(view_of(*r.program) == expected(ask.wanted), "The new rules are in force");
}

inline void ready(StartRig &r) {
    const auto status = r.launch(production_profile.writer).status;
    require(status == Status::ready, QString("The start is ready, not %1").arg(int(status)));
}
// Started by the real program at UTC 1000.
inline void start(StartRig &r) {
    ready(r);
    r.now = {0, 1000};
    require(r.call(Route::start, api009a3::start_01) == disposition("started"), "The Start");
}
inline void running(StartRig &r) {
    r.prepare();
    start(r);
}
// The next start shows exactly `view` over the unchanged file of the Start.
inline void again(StartRig &r, const View &view, const QByteArray &file = f()) {
    r.stop();
    ready(r);
    require(r.connects == 1, "The gate opens once");
    require(view_of(*r.program) == view, "The same rules after a restart");
    require(r.program->configuration()->file_document == file, "The settings of the Start stay");
}
// A stopped store that has started on `file` from saved rules of the revision `n`.
inline void seeded(StartRig &r, qint64 n = 0, const QByteArray &file = f()) {
    r.bytes = file;
    r.prepare();
    if (n)
        seed::commit(r.db, [&](const SqliteWorkSession &s) {
            (void)s.execute({"INSERT INTO main.subathon_setup_sections "
                             "VALUES(X'49','rules',?,CAST(? AS TEXT),X'41',500)",
                             {n, rules_of(file)}});
        });
    seed::started(r.db, r.settings(), 1000);
}
// The start refuses this store before any activation and changes nothing in it.
inline void refused(StartRig &r, const char *what) {
    const auto before = tables(r.db);
    const auto status = r.launch(production_profile.writer).status;
    require(status == Status::store_refused,
            QString("%1: expected store_refused, got %2").arg(what).arg(int(status)));
    require(!r.writer && !r.wake && r.connects == 0 && tables(r.db) == before,
            QString("%1: no activation and no write").arg(what));
}

// A fresh store and a started one without any live save behave as before.
inline void L01() {
    row([] {
        StartRig r;
        r.prepare();
        ready(r);
        require(r.connects == 0 && view_of(*r.program) == started(), "F before the Start");
        start(r);
        Records stored;
        stored.configurations = {{version_of(f()), started().rcf1},
                                 {version_of(f()) + "/file", f()}};
        require(r.connects == 1 && records(r.db) == stored, "Only R and R/file");
        again(r, started());
        require(records(r.db) == stored, "No live row");
    });
}
// The newest live row is in force after a restart, and the Start keeps its file and its clock.
inline void L02() {
    row([] {
        StartRig r;
        seeded(r, 2);
        const auto x = live(f(), 3);
        store(r.db, x);
        const auto before = r.cut().cut.value();
        ready(r);
        QVERIFY(view_of(*r.program) == expected(x));
        QCOMPARE(r.program->configuration()->file_document, f());
        r.stop();
        const auto after = r.cut().cut.value();
        QCOMPARE(after.timer_lineage, before.timer_lineage);
        QCOMPARE(after.head.configuration_ref, version_of(f()).toStdString());
        r.bytes = f() + '\n';
        const auto kept = tables(r.db);
        QCOMPARE(r.launch(production_profile.writer).status, Status::configuration_changed);
        QVERIFY(!r.writer && r.connects == 0 && tables(r.db) == kept);
    });
}
inline void L03() {
    row([] {
        StartRig r;
        r.prepare();
        store(r.db, live(f()));
        QVERIFY(!r.cut().cut);
        refused(r, "before the Start");
    });
}
// The newest invalid row is refused despite a sound older row. The invalid one-rule files also have
// zero-rule retained bytes, so those refusals do not isolate one cause.
inline void L05() {
    struct Damage {
        const char *name;
        QByteArray rules;
        std::optional<ServerFileRefusal> why = {}; // Absent: the file itself is sound.
        quint32 depth = 32, events = 256;
    };
    const auto rule = rules_of(f());
    for (const auto &d :
         {Damage{"broken JSON", no_rules.chopped(1), ServerFileRefusal::invalid_syntax},
          Damage{"duplicate key", edit(no_rules, "{", R"({"definitions":[],)"),
                 ServerFileRefusal::invalid_syntax},
          Damage{"target", edit(rule, R"("target_ref": "main")", R"("target_ref": "other")"),
                 ServerFileRefusal::invalid_value},
          Damage{"exclusion",
                 edit(rule, R"("excluded_rule_refs": [])", R"("excluded_rule_refs": ["sub"])"),
                 ServerFileRefusal::invalid_value},
          Damage{"depth limit", edit(no_rules, "32", "33"), {}, 33},
          Damage{"event limit", edit(no_rules, "256", "257"), {}, 32, 257}})
        row([&] {
            StartRig r;
            seeded(r);
            store(r.db, live(f()));
            auto x = live(f(), 2, d.rules);
            x.rcf1 = empty_rcf1(x.ref, d.depth, d.events);
            const auto decoded = decode_server_file(x.file);
            if (d.why)
                QCOMPARE(std::get<ServerFileUnresolved>(decoded).refusal, *d.why);
            else
                QCOMPARE(resolved(decoded).rules_document, x.rcf1);
            store(r.db, x);
            refused(r, d.name);
        });
}
inline void L06() {
    for (const bool large : {false, true})
        row([large] {
            StartRig r;
            seeded(r);
            store(r.db, live(f()));
            const auto x = large
                               ? live(f(), 2, no_rules + QByteArray(262145 - no_rules.size(), ' '))
                               : one_rule(f(), 2, "setup/2/0");
            store(r.db, x);
            if (!large)
                sql::corrupt(r.db, {"UPDATE subathon_setup_sections SET "
                                    "document=CAST(document AS BLOB) WHERE revision=2"});
            QCOMPARE(r.inspect("SELECT typeof(document),length(CAST(document AS BLOB)) FROM "
                               "subathon_setup_sections ORDER BY revision DESC LIMIT 1"),
                     (SqlRows{{large ? "text" : "blob", large ? 262145 : x.rules.size()}}));
            refused(r, large ? "oversized document" : "storage type");
        });
}
// Each of the retained values is missing or another one. The last link names R, which exists.
inline void L08() {
    const std::pair<const char *, std::function<void(Live &)>> damages[]{
        {"no L", [](Live &x) { x.ref.clear(); }},
        {"other L", [](Live &x) { x.rcf1.back() = 1; }},
        {"no L/file", [](Live &x) { x.file_key.clear(); }},
        {"other L/file", [](Live &x) { x.file += ' '; }},
        {"no context", [](Live &x) { x.context.clear(); }},
        {"other context", [](Live &x) { x.text = "empty.v2"; }},
        {"no link", [](Live &x) { x.link = {}; }},
        {"other link", [](Live &x) { x.link = version_of(f()); }}};
    for (const auto &[name, damage] : damages)
        row([&] {
            StartRig r;
            seeded(r);
            auto x = live(f());
            damage(x);
            store(r.db, x);
            Records stored;
            stored.configurations = {{version_of(f()), started().rcf1},
                                     {version_of(f()) + "/file", f()}};
            stored.add(x);
            require(records(r.db) == stored, "PREREQUISITE: one fault");
            refused(r, name);
        });
}
// The removal of the only rule. Work before it sees the old rules, work behind it the new ones.
inline void L09() {
    row([] {
        StartRig r;
        running(r);
        const auto x = live(f());
        View before, after;
        const auto look = [&r](View &out) {
            require(r.program->enqueue(
                        [&r, &out](SqliteWorkContext) -> QVariant {
                            out = view_of(*r.program);
                            return {};
                        },
                        [](SqliteWorkResult) {}) == StorageError::none,
                    "PREREQUISITE: the read is queued");
        };
        auto wanted = records(r.db);
        const auto kept = others(r.db);
        look(before);
        const auto save = queue(r, {x});
        look(after);
        ends(save, "staged committed", 1);
        QVERIFY(QTest::qWaitFor([&] { return !after.ref.empty(); }, 10000));
        QVERIFY(before == started() && after == expected(x));
        wanted.add(x);
        QVERIFY(records(r.db) == wanted);
        QVERIFY(others(r.db) == kept);
        QCOMPARE(r.count("subathon_setup_sections"), qint64(1));
        QCOMPARE(r.connects, 1);
        QCOMPARE(r.program->configuration()->file_document, f());
        again(r, expected(x));
    });
}
// A manual pause stays, and the timer goes on from it.
inline void L10() {
    row([] {
        StartRig r;
        running(r);
        r.now = {2000, 3000};
        QCOMPARE(r.call(Route::manual_pause, api009a3::pause(true)), disposition("applied"));
        auto x = live(f());
        x.utc = 3000;
        saves(r, {x});
        QCOMPARE(r.call(Route::state),
                 state("active", "main", 3598000, 120000, R"(["manual"])", 3000));
        r.now = {10000, 13000};
        QCOMPARE(r.call(Route::manual_pause, api009a3::pause(false, "03")), disposition("applied"));
        QCOMPARE(r.call(Route::state), state("active", "main", 3598000, 120000, "[]", 13000));
    });
}
inline void L11() {
    for (const bool paused : {false, true})
        row([paused] {
            StartRig r;
            running(r);
            QVERIFY(r.fire({3602000, 3603000}));
            if (paused)
                QCOMPARE(r.call(Route::manual_pause, api009a3::pause(true)),
                         disposition("applied"));
            const auto grace =
                state("active", "grace", 0, 118000, paused ? R"(["manual"])" : "[]", 3603000);
            QCOMPARE(r.call(Route::state), grace);
            auto x = live(f());
            x.utc = 3603000;
            saves(r, {x});
            QCOMPARE(r.call(Route::state), grace);
        });
}
// Nothing to change: the timer has run out, first only by the time and then as stored, or it has
// never started.
inline void L12() {
    for (const bool stored : {false, true})
        row([stored] {
            StartRig r;
            running(r);
            r.now = {3720000, 3721000};
            if (stored)
                QVERIFY(r.fire(r.now));
            QCOMPARE(bool(r.wake), !stored); // Only a finished head has no wake.
            keeps(r, {live(f())}, "conflict committed");
        });
    row([] {
        StartRig r;
        r.prepare();
        ready(r);
        keeps(r, {live(f())}, "conflict committed");
    });
}
// A recovery review waits, or there is no time.
inline void L13() {
    row([] {
        StartRig r;
        seeded(r);
        seed::pending_pair(
            r.db, {core::TimerLifecycle::Active, core::CountdownPhase::Main, 3600000, 120000},
            f_config(), 0);
        ready(r);
        QCOMPARE(r.program->unavailable(), Off::review_pending);
        keeps(r, {live(f())}, "unavailable committed");
    });
    row([] {
        StartRig r;
        running(r);
        r.qualified = false;
        keeps(r, {live(f())}, "unavailable committed");
    });
}
// Five saves in one turn. Only the one from the rules in force counts each time.
inline void L14() {
    row([] {
        StartRig r;
        running(r);
        const auto x = live(f()), wanted = one_rule(f(), 2, "setup/2/0");
        QCOMPARE(wanted.rules.count("setup/2/0"), 2);
        const auto old = started().ref, next = expected(x).ref;
        auto stored = records(r.db);
        const auto first = queue(r, {x}), repeat = queue(r, {x}),
                   reference = queue(r, {x, next, 0}), revision = queue(r, {x, old, 1}),
                   insert = queue(r, {wanted, next, 1});
        ends(first, "staged committed", 1);
        for (const auto &late : {repeat, reference, revision})
            ends(late, "conflict committed", 0);
        ends(insert, "staged committed", 1);
        stored.add(x);
        stored.add(wanted);
        QVERIFY(records(r.db) == stored);
        QVERIFY(view_of(*r.program) == expected(wanted));
        again(r, expected(wanted));
    });
}
// No revision is left, the largest file, and one byte more.
inline void L15() {
    row([] {
        StartRig r;
        seeded(r, newest_revision);
        ready(r);
        keeps(r, {live(f()), started().ref, newest_revision}, "unavailable committed");
    });
    const std::string more(1000, 'x');
    const auto room = 262144 - one_rule(f(), 1, "1", more).file.size();
    for (const int over : {0, 1})
        row([&] {
            StartRig r;
            const auto file = f() + QByteArray(room + over, ' ');
            seeded(r, 0, file);
            ready(r);
            const auto x = one_rule(file, 1, "1", more);
            QCOMPARE(x.file.size(), 262144 + over);
            Ask ask{x, started(file).ref};
            if (over) {
                // No settings can hold these bytes, so the candidate has those without the last.
                ask.check = [&](RulesCandidate &out) {
                    out = candidate(x.file.chopped(1), x.rules);
                    return RulesSave::staged;
                };
                return keeps(r, ask, "unavailable committed", 1);
            }
            saves(r, ask);
            again(r, expected(x), file);
        });
}
// The check refuses the change, its two values do not belong together, or the store already holds
// another context under the new key. The last one shows after the row and both files are written.
inline void L16() {
    for (const bool refuses : {true, false})
        row([refuses] {
            StartRig r;
            running(r);
            Ask ask{live(f())};
            ask.check = [refuses](RulesCandidate &out) {
                if (refuses)
                    return RulesSave::refused;
                out = candidate(f(), no_rules);
                return RulesSave::staged;
            };
            keeps(r, ask, refuses ? "refused committed" : "unavailable committed", 1);
        });
    row([] {
        StartRig r;
        seeded(r);
        const auto x = live(f());
        seed::commit(r.db, [&](const SqliteWorkSession &s) {
            (void)s.execute({"INSERT INTO main.subathon_retained_contexts VALUES(?,?,?)",
                             {x.context, x.text, version_of(f())}});
        });
        ready(r);
        keeps(r, {x}, "none rolled back", 1);
        saves(r, {one_rule(f(), 1, "setup/1/0")});
    });
}
// The queue is full, or the program stops before the save, or after its admission.
inline void L17() {
    row([] {
        StartRig r;
        seeded(r);
        auto limits = production_profile.writer;
        limits.pending_batches = 1;
        QCOMPARE(r.launch(limits).status, Status::ready);
        const auto before = tables(r.db);
        bool ended = false;
        QCOMPARE(r.program->enqueue([](SqliteWorkContext) { return QVariant(); },
                                    [&](SqliteWorkResult) { ended = true; }),
                 StorageError::none);
        const auto full = queue(r, {live(f())});
        QCOMPARE(full->admitted, StorageError::queue_full);
        QVERIFY(QTest::qWaitFor([&] { return ended; }, 10000));
        r.stop();
        const auto late = queue(r, {live(f())});
        QCOMPARE(late->admitted, StorageError::shutting_down);
        QVERIFY(full->checks + late->checks == 0 && full->end.isEmpty() && late->end.isEmpty());
        QVERIFY(tables(r.db) == before && view_of(*r.program) == started());
    });
    row([] {
        StartRig r;
        running(r);
        const auto before = tables(r.db);
        bool drained = false, early = false;
        const auto save = queue(r, {live(f())}, [&] { early = !drained; });
        r.program->stop([&] { drained = true; });
        ends(save, "unavailable committed", 0);
        QVERIFY(QTest::qWaitFor([&] { return drained; }, 10000));
        QVERIFY(early && tables(r.db) == before && view_of(*r.program) == started());
    });
}
// The answer of the COMMIT gets lost after it has happened.
inline void L18() {
    row([] {
        StartRig r;
        running(r);
        const auto x = live(f());
        auto wanted = records(r.db);
        wanted.add(x);
        QCOMPARE(faults::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                     *r.writer, faults::WorkControlFault::lose_next_commit_ack),
                 StorageError::none);
        ends(queue(r, {x}), "staged unknown", 1);
        QVERIFY(view_of(*r.program) == started());
        QVERIFY(queue(r, {x})->admitted != StorageError::none);
        r.stop();
        r.db = restart_store::copy(r.db);
        ready(r);
        QVERIFY(records(r.db) == wanted);
        QVERIFY(view_of(*r.program) == expected(x));
    });
}

// L19 and L20 run their own slot once more as a child, which ends itself at one place of the save.
constexpr auto child_folder = "LIVE_RULES_CHILD";
enum Exit { refused_first = 90, never_ended = 92, before_commit = 119, after_commit = 120 };
// `bytes` is the file of the Start, and `ask` the save.
[[noreturn]] inline void child(Exit place, const QByteArray &bytes = f(), Ask ask = {live(f())}) {
    StartRig r;
    r.bytes = bytes;
    r.db = qEnvironmentVariable(child_folder) + "/store";
    r.file = qEnvironmentVariable(child_folder) + "/server.json";
    ready(r);
    ask.staged = [place](const QString &result) {
        if (result != "staged" || place == before_commit)
            _exit(result == "staged" ? before_commit : refused_first);
    };
    ask.stored = [](const QString &) { _exit(after_commit); };
    const auto save = queue(r, ask);
    (void)QTest::qWaitFor([&] { return !save->end.isEmpty(); }, 10000);
    _exit(never_ended);
}
// Runs the current slot once more, as the child on the store in this folder.
inline int exit_of_child(const QString &folder) {
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    for (const auto *name : {child_folder, "TMPDIR"}) // Its own folder goes with this one.
        environment.insert(name, folder);
    for (const auto *name : {"INTAKE_PART", "CREDIT_PART"}) // They would add their other rows.
        environment.remove(name);
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), {QTest::currentTestFunction()});
    require(process.waitForFinished(60000) && process.exitStatus() == QProcess::NormalExit,
            "The child ends by itself");
    require(process.exitCode() != refused_first, "The save was refused before any write");
    return process.exitCode();
}
inline void ended_process(Exit place) {
    if (qEnvironmentVariableIsSet(child_folder))
        return row([place] { child(place); });
    row([place] {
        StartRig r;
        seeded(r);
        auto wanted = records(r.db);
        const auto x = live(f());
        QCOMPARE(exit_of_child(r.dir.path()), int(place));
        if (place == after_commit)
            wanted.add(x);
        QVERIFY(records(r.db) == wanted);
        ready(r);
        QVERIFY(view_of(*r.program) == (place == after_commit ? expected(x) : started()));
        QVERIFY(records(r.db) == wanted);
    });
}
// A live save needs an event that has started. The refused store differs from each of the first
// two only in one thing, and a finished event opens as before.
inline void L23() {
    const auto x = live(f());
    for (const bool saved : {true, false})
        row([&] {
            StartRig r;
            seeded(r);
            if (saved)
                store(r.db, x);
            else
                make_ready(r.db);
            const auto kept = tables(r.db);
            ready(r);
            require(view_of(*r.program) == (saved ? expected(x) : started()) &&
                        r.connects == int(saved),
                    "Active with a live save, or Ready without one");
            if (!saved)
                require(r.program->unavailable() == Off::not_started && tables(r.db) == kept,
                        "A Ready timer has not started");
        });
    row([&] {
        StartRig r;
        running(r);
        saves(r, {x});
        QVERIFY(r.fire({3720000, 3721000}));
        r.stop();
        ready(r);
        QVERIFY(view_of(*r.program) == expected(x));
        QCOMPARE(r.call(Route::state), state("finished", "grace", 0, 0, "[]", 3721000));
    });
    row([&] {
        StartRig r;
        seeded(r);
        store(r.db, x);
        make_ready(r.db);
        refused(r, "Ready with a live save");
    });
}
// A recovery review waits at the opening: the saved rules are in force, and nothing connects.
inline void L35() {
    row([] {
        StartRig r;
        seeded(r);
        const auto x = live(f());
        store(r.db, x);
        seed::pending_pair(
            r.db, {core::TimerLifecycle::Active, core::CountdownPhase::Main, 3600000, 120000},
            f_config(), 0);
        ready(r);
        QVERIFY(view_of(*r.program) == expected(x));
        QCOMPARE(r.program->unavailable(), Off::review_pending);
        QCOMPARE(r.connects, 0);
        keeps(r, {one_rule(f(), 2, "setup/2/0"), expected(x).ref, 1}, "unavailable committed");
    });
}
} // namespace live_rules
