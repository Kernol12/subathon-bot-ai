// SPDX-License-Identifier: GPL-3.0-or-later
// #1468 (API-009a-3) Q/S rows: the program's first Start (318.1), its timer family ports under
// the #280 Dispatcher, the pending pair at opening and the provider connection gate (EQ A). One
// method per row of the PR case table (plan §4 with errata E1, amended by 1468.2). Samples are
// (monotonic since the head's anchor, UTC) as TL §7 gives them. Server file: config_1305 F
// (timer "main", Main 3600000, Grace 120000 fresh, no hard end) unless a row edits it.
#include "program/setup_sections.hpp"
#include "start_fixture.hpp"
#include "start_program.hpp"

#include <QCryptographicHash>
#include <QtEndian>

using namespace api009a3;
namespace {
const auto l02 = state("active", "main", 3600000, 120000, "[]", 1000);            // TL l.225
const auto l04 = state("active", "main", 3598000, 120000, R"(["manual"])", 3000); // TL l.227
const auto hard_end = [](QByteArray bytes) {
    return edit(bytes, R"("hard_end_utc_ms": null)", R"("hard_end_utc_ms": 1000)");
};

// #1682, sqlite-setup-sections-v1.md: a saved timer, one key of it changed, and F's timer value.
const QByteArray saved = R"({"timer_ref":"main","initial_main_ms":1000,"maximum_main_ms":1500,)"
                         R"("end_mode":"grace","grace_duration_ms":7000,"grace_reuse":"shared",)"
                         R"("hard_end_utc_ms":2000})";
const QByteArray older = R"({"timer_ref":"main","initial_main_ms":9000,"maximum_main_ms":null,)"
                         R"("end_mode":"immediate","grace_duration_ms":1,"grace_reuse":"fresh",)"
                         R"("hard_end_utc_ms":null})";
const QByteArray file_timer = R"({
    "timer_ref": "main",
    "initial_main_ms": 3600000,
    "maximum_main_ms": null,
    "end_mode": "grace",
    "grace_duration_ms": 120000,
    "grace_reuse": "fresh",
    "hard_end_utc_ms": null
  })";
QByteArray effective(const QByteArray &file = f(), const QByteArray &timer = saved) {
    return edit(file, file_timer, timer);
}
// #1774: the whole value of F's last key `rules`, and saved rules without any rule.
const QByteArray file_rules = [] {
    const auto file = f();
    const auto begin = file.indexOf("\"rules\": ") + 9;
    return file.sliced(begin, file.lastIndexOf('}') - 1 - begin);
}();
const QByteArray no_rules =
    R"({"maximum_chain_depth":32,"maximum_generated_events":256,"definitions":[]})";
const auto target_place = "rules.definitions[0].actions[0].delta.target_ref";
QByteArray with_rules(const QByteArray &file, const QByteArray &rules) {
    return edit(file, file_rules, rules);
}
// #1834: the whole value of F's key `milestones`, and saved milestones with a name.
const QByteArray file_goals = [] {
    const auto file = f();
    const auto begin = file.indexOf("\"milestones\": ") + 14;
    return file.sliced(begin, file.indexOf(",\n  \"rules\"") - begin);
}();
const QByteArray goals =
    R"({"track_ref":"track","targets":[{"milestone_ref":"m2","target_points":"1.5",)"
    R"("name":"First"}]})";
// Saved milestones always make the revision 3.
QByteArray with_goals(const QByteArray &file, const QByteArray &milestones) {
    return edit(edit(file, file_goals, milestones), "\"revision\": 1", "\"revision\": 3");
}
QByteArray many_goals(int count) {
    QByteArrayList targets;
    for (int i = 1; i <= count; ++i)
        targets += QByteArray(R"({"milestone_ref":"g#","target_points":"#"})")
                       .replace('#', QByteArray::number(i));
    return edit(goals, R"({"milestone_ref":"m2","target_points":"1.5","name":"First"})",
                targets.join(','));
}
// Spaces at the end up to the largest size of a file.
QByteArray filled(const QByteArray &file) { return file + QByteArray(262144 - file.size(), ' '); }
// Other valid values under the same reference.
QByteArray other_values(const QByteArray &file, const QByteArray &initial) {
    return edit(edit(file, "3600000", initial), R"("maximum_main_ms": null)",
                R"("maximum_main_ms": 5000)");
}
QByteArray padded(QByteArray timer, qsizetype spaces) {
    return timer.insert(1, QByteArray(spaces, ' '));
}
void head35(StartRig &r) {
    require(r.inspect("SELECT max(version) FROM subathon_migration_history") == SqlRows{{35}},
            "The new store holds v35 setup-sections-v1");
}
void save(StartRig &r, int revision, const QByteArray &document, const char *section = "timer") {
    head35(r);
    seed::commit(r.db, [&](const SqliteWorkSession &s) {
        (void)s.execute({"INSERT INTO main.subathon_setup_sections "
                         "VALUES(X'49',?,?,CAST(? AS TEXT),X'41',500)",
                         {section, revision, document}});
    });
}
std::string version_of(const QByteArray &bytes) {
    return ref_of(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}
std::string third_of(const QByteArray &bytes) {
    return "server-file/3/" +
           QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
}
void runs_on(StartRig &r, const QByteArray &bytes, const std::string &ref) {
    const auto *file = r.program->configuration();
    require(file && file->file_document == bytes, "Exactly the effective bytes");
    require(file->configuration_ref == ref && file->file_ref == ref + "/file",
            "R and R2 of the effective bytes");
}
void runs_on(StartRig &r, const QByteArray &bytes) { runs_on(r, bytes, version_of(bytes)); }
// #1678: one save by the owner, queued now and completed as its route completes it. The text is
// set by the completion: the result of the unit, or `unknown`.
std::shared_ptr<QString> queue_save(StartRig &r, const QByteArray &timer, std::int64_t expected) {
    struct Unit {
        TimerChange change;
        TimerSave result = TimerSave::unavailable;
        std::unique_ptr<const ServerFileConfiguration> next;
    };
    auto unit = std::make_shared<Unit>();
    unit->change = {resolved(decode_server_file(effective(f(), timer))).timer, expected, "A", 500};
    auto out = std::make_shared<QString>();
    auto *program = r.program.get();
    const auto admitted = program->enqueue(
        [unit, program](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            unit->result =
                save_timer(session, "I", *program->configuration(), unit->change, unit->next);
            session.commit();
            return 1;
        },
        [unit, program, out](SqliteWorkResult work) {
            program->publish(work, std::move(unit->next));
            *out = work.transaction != Tx::committed     ? "unknown"
                   : unit->result == TimerSave::staged   ? "staged"
                   : unit->result == TimerSave::conflict ? "conflict"
                                                         : "unavailable";
        });
    require(admitted == StorageError::none, "FIXTURE: the save is queued");
    return out;
}
bool done(const std::shared_ptr<QString> &save) {
    return QTest::qWaitFor([&] { return !save->isEmpty(); }, 10000);
}
// #1761 and #1834: the owner saves one whole section over F, which then runs on `wanted`. Queued
// now and completed as its route completes it.
struct SectionSave {
    QString staging, end; // the result of the unit, then `known` or `unknown`
    std::unique_ptr<const ServerFileConfiguration> next;
};
std::shared_ptr<SectionSave> queue_section(StartRig &r, decltype(&save_rules) save_section,
                                           const QByteArray &document, const QByteArray &wanted) {
    auto unit = std::make_shared<SectionSave>();
    auto *program = r.program.get();
    const auto admitted = program->enqueue(
        [=](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            const auto result = save_section(
                session, "I", *program->configuration(), {version_of(f()), 0, "A", 500},
                [&](RulesCandidate &out) {
                    out = {std::make_unique<const ServerFileConfiguration>(
                               resolved(decode_server_file(wanted))),
                           document};
                    return RulesSave::staged;
                },
                unit->next);
            unit->staging = result == RulesSave::staged     ? "staged"
                            : result == RulesSave::conflict ? "conflict"
                                                            : "unavailable";
            session.commit();
            return 1;
        },
        [unit, program](SqliteWorkResult work) {
            program->publish(work, std::move(unit->next));
            unit->end = work.transaction == Tx::committed ? "known" : "unknown";
        });
    require(admitted == StorageError::none, "FIXTURE: the save is queued");
    return unit;
}
// The owner removes F's only rule.
std::shared_ptr<SectionSave> queue_removal(StartRig &r) {
    return queue_section(r, save_rules, no_rules, with_rules(f(), no_rules));
}
bool done(const std::shared_ptr<SectionSave> &unit) {
    return QTest::qWaitFor([&] { return !unit->end.isEmpty(); }, 10000);
}
// Exactly the one row of that save.
void only_row(StartRig &r, const char *section, const QByteArray &document) {
    require(r.inspect("SELECT *,typeof(document) FROM subathon_setup_sections") ==
                SqlRows{{QByteArray("I"), section, 1, QString::fromUtf8(document), QByteArray("A"),
                         500, "text"}},
            "One row with exactly the saved section");
}
void removed(StartRig &r) { only_row(r, "rules", no_rules); }
// The milestones that a Start stored under the reference of its settings, none of them reached.
void seeded(StartRig &r, const std::string &ref, SqlRows targets) {
    for (auto &target : targets)
        target.prepend(QByteArray::fromStdString(ref));
    require(r.inspect("SELECT definition_revision,ordinal,milestone_ref,target_micro_points FROM "
                      "subathon_milestone_definition_targets ORDER BY ordinal") == targets,
            "Exactly these targets in the order of their points");
    require(r.inspect("SELECT prefix_length,(SELECT count(*) FROM "
                      "subathon_milestone_prefix_members) FROM "
                      "subathon_milestone_prefix_revisions") == SqlRows{{0, 0}},
            "One empty prefix");
}
// The stored bytes of one revision, which must hold exactly the values of `timer`.
QByteArray document_of(StartRig &r, int revision, const QByteArray &timer) {
    const auto rows = r.inspect("SELECT CAST(document AS BLOB) FROM subathon_setup_sections WHERE "
                                "revision=" +
                                QString::number(revision));
    require(rows.size() == 1, "One row of this revision");
    const auto document = rows[0][0].toByteArray();
    require(QJsonDocument::fromJson(document) == QJsonDocument::fromJson(timer),
            "Exactly the saved values");
    return document;
}
// Nothing of a refused start is left behind.
void untouched(StartRig &r, const std::vector<SqlRows> &before) {
    require(!r.writer && !r.wake && r.connects == 0, "No activation, clock or provider");
    require(r.image() == before, "The store is unchanged");
}

struct Damage {
    const char *name;
    QByteArray document;
};
// Stored text that is no complete and valid timer object.
const Damage damages[]{
    {"broken-json", saved.chopped(1)},
    {"leading-space", " " + saved},
    {"trailing-newline", saved + "\n"},
    {"sibling", saved + R"(,"currency":{})"},
    {"no-object", "[" + saved + "]"},
    {"missing-field", edit(saved, R"("grace_duration_ms":7000,)", "")},
    {"unknown-field", edit(saved, "{", R"({"extra":1,)")},
    {"duplicate-field", edit(saved, "{", R"({"end_mode":"grace",)")},
    {"cap-below-initial", edit(saved, "1500", "999")},
    {"confirmation", edit(saved, R"("grace","grace_d)", R"("confirmation","grace_d)")}};
} // namespace

class StartTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // B03a (318.1; TL S01, L02, G4, G5; EQ A): Start on a Ready store commits W1 once: head
    // Active Main 3600000 Grace 120000 observed at the Start sample, R and R2 retained unlinked,
    // score(track) 0, slot S(1, 1); the gate opens once after the COMMIT.
    void B03a_first_start_commits_w1() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(r.connects, 0);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(r.connects, 1);
            QCOMPARE(r.call(Route::state), l02);
            r.stop();
            const auto file = r.settings();
            const auto read = r.cut();
            QVERIFY(read.cut);
            const auto &head = read.cut->head;
            QCOMPARE(head.configuration_ref, file.configuration_ref);
            QVERIFY(head.timer.lifecycle == core::TimerLifecycle::Active &&
                    head.timer.phase == core::CountdownPhase::Main &&
                    head.timer.main_remaining_ms == 3600000 &&
                    head.timer.grace_remaining_ms == 120000 && !head.timer.awaiting_confirmation);
            QCOMPARE(head.balances.size(), std::size_t(1));
            QVERIFY(head.balances[0].kind == ApplicationBalanceKind::score);
            QCOMPARE(head.balances[0].target_ref, file.milestones.track_ref);
            QCOMPARE(head.balances[0].units, std::int64_t(0));
            QVERIFY(r.retained(file.configuration_ref, file.rules_document));
            QVERIFY(r.retained(file.file_ref, file.file_document));
            QCOMPARE(r.inspect("SELECT generation,revision FROM subathon_clock_checkpoint"),
                     (SqlRows{{1, 1}}));
        });
    }
    // B03b (TL S02): the same operation after W1's commit answers already_started and writes
    // nothing.
    void B03b_repeat_start_already_started() {
        row([] {
            StartRig r;
            r.prepare();
            seed::started(r.db, r.settings(), 1000);
            QCOMPARE(r.launch().status, Status::ready);
            const auto before = r.image();
            r.now = {5000, 6000};
            QCOMPARE(r.call(Route::start, start_01), disposition("already_started"));
            QVERIFY(r.image() == before);
        });
    }
    // B04 (318.1, ST11; Q8 way 1: the production entry's writer bound_value_bytes, set below
    // R2's file bytes and above R's document): R2 retention fails inside the Start work, so the
    // work rolls back: 503 unavailable (TL §3 "any WorkError"), nothing written, gate closed,
    // GET L01. Control: the same store under default limits starts.
    void B04_retention_failure_rolls_back() {
        row([] {
            StartRig r;
            r.prepare();
            const auto file = r.settings();
            StorageLimits limits;
            limits.bound_value_bytes = file.file_document.size() - 1;
            require(file.rules_document.size() < limits.bound_value_bytes,
                    "FIXTURE: R fits the bound, R2 does not");
            QCOMPARE(r.launch(limits).status, Status::ready);
            const auto before = r.image();
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), unavailable);
            QVERIFY(r.image() == before);
            QCOMPARE(r.connects, 0);
            QCOMPARE(r.call(Route::state), ready_state);
            r.stop();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
        });
    }
    // B05a (TL S03; spec l.171 "at or before"): a hard end at the Start observation refuses
    // with deadline_reached; nothing written; GET L01; gate closed.
    void B05a_hard_end_at_start_deadline_reached() {
        row([] {
            StartRig r;
            r.bytes = hard_end(r.bytes);
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto before = r.image();
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("deadline_reached"));
            QVERIFY(r.image() == before);
            QCOMPARE(r.call(Route::state), ready_state);
            QCOMPARE(r.connects, 0);
        });
    }
    // B05b (TL S04, S12, G5): issue_start samples UTC 999 and every later read gives 1000;
    // admission sees 999, so the Start is admitted and the head is observed at 999.
    void B05b_hard_end_after_observation_started() {
        row([] {
            StartRig r;
            r.bytes = hard_end(r.bytes);
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.next = {{0, 999}, {1, 1000}};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(r.call(Route::state), state("active", "main", 3600000, 120000, "[]", 999));
        });
    }
    // B06b (TL S09, §1 "missing or unknown authority denies"): B's session holds no timer USE:
    // the in-work check denies, 403 not_authorized, nothing written, gate closed.
    void B06b_session_without_use_denied() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto before = r.image();
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01, 'B'), refused(403, "not_authorized"));
            QVERIFY(r.image() == before);
            QCOMPARE(r.connects, 0);
        });
    }
    // B06c (TL S11; EQ A): the COMMIT acknowledgement of the Start work is lost: 503
    // outcome_unknown, the gate stays closed; the stopped store shows the committed head.
    void B06c_lost_commit_ack_outcome_unknown() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            QVERIFY(r.writer);
            QCOMPARE(
                subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    *r.writer, subathon::server::testing::WorkControlFault::lose_next_commit_ack),
                StorageError::none);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), refused(503, "outcome_unknown"));
            QCOMPARE(r.connects, 0);
            r.stop();
            QCOMPARE(r.count("subathon_app_head"), qint64(1));
        });
    }
    // B07 (TL L03; #836 restart): after Start, a heartbeat at (5000, 6000) gives L03; after a
    // restart (new process, sample (0, 600000)) Main is still 3595000: no offline debit and no
    // pending review.
    void B07_heartbeat_then_restart_no_debit() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QVERIFY(r.fire({5000, 6000}));
            QCOMPARE(r.call(Route::state), state("active", "main", 3595000, 120000, "[]", 6000));
            r.stop();
            r.now = {0, 600000};
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(r.call(Route::state), state("active", "main", 3595000, 120000, "[]", 600000));
            r.stop();
            const auto read = r.cut();
            QVERIFY(read.cut && !read.cut->pending);
        });
    }
    // B08 (1468.2 Q4: TL l.34-35, P08 l.251, L06 l.229): a pending keyed pair at opening: the
    // program serves, the clock is review_pending, all three routes answer 503 unavailable,
    // nothing is written, no Review is created and the gate stays closed.
    void B08_pending_pair_routes_unavailable() {
        row([] {
            StartRig r;
            r.prepare();
            const auto file = r.settings();
            seed::started(r.db, file, 1000);
            seed::pending_pair(
                r.db,
                {core::TimerLifecycle::Active, core::CountdownPhase::Main, 3600000, 120000, false},
                file.timer.config, 0);
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(r.program->unavailable(), Off::review_pending);
            const auto before = r.image();
            QCOMPARE(r.call(Route::state), unavailable);
            QCOMPARE(r.call(Route::start, start_01), unavailable);
            QCOMPARE(r.call(Route::manual_pause, pause(true)), unavailable);
            QVERIFY(r.image() == before);
            QCOMPARE(r.connects, 0);
        });
    }
    // B10a (TL P01, L04): pause true at (2000, 3000) after Start: applied, then L04.
    void B10a_pause_applied() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            r.now = {2000, 3000};
            QCOMPARE(r.call(Route::manual_pause, pause(true)), disposition("applied"));
            QCOMPARE(r.call(Route::state), l04);
        });
    }
    // B10b (TL P02): the same pause again: unchanged, nothing written.
    void B10b_pause_again_unchanged() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            r.now = {2000, 3000};
            QCOMPARE(r.call(Route::manual_pause, pause(true)), disposition("applied"));
            const auto before = r.image();
            r.now = {2500, 3500};
            QCOMPARE(r.call(Route::manual_pause, pause(true, "03")), disposition("unchanged"));
            QVERIFY(r.image() == before);
        });
    }
    // B10c (TL P03): pause false at (10000, 13000) after B10a: applied; Main stays 3598000.
    void B10c_unpause_applied() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            r.now = {2000, 3000};
            QCOMPARE(r.call(Route::manual_pause, pause(true)), disposition("applied"));
            r.now = {10000, 13000};
            QCOMPARE(r.call(Route::manual_pause, pause(false, "03")), disposition("applied"));
            QCOMPARE(r.call(Route::state), state("active", "main", 3598000, 120000, "[]", 13000));
        });
    }
    // B10d (TL P04): pause before any Start: not_started, nothing written.
    void B10d_pause_before_start_not_started() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto before = r.image();
            QCOMPARE(r.call(Route::manual_pause, pause(true)), disposition("not_started"));
            QVERIFY(r.image() == before);
        });
    }
    // B10e (TL P05, L05, G2): the head is Finished after an unpaused Grace expiry (the wake at
    // elapsed 3720000 = Main 3600000 + Grace 120000, UTC 3721000): pause answers finished,
    // and the GET after the refusal equals the GET before it (L05), not 503.
    void B10e_pause_on_finished_head() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QVERIFY(r.fire({3720000, 3721000}));
            const auto l05 = state("finished", "grace", 0, 0, "[]", 3721000);
            QCOMPARE(r.call(Route::state), l05);
            const auto before = r.image();
            QCOMPARE(r.call(Route::manual_pause, pause(true)), disposition("finished"));
            QVERIFY(r.image() == before);
            QCOMPARE(r.call(Route::state), l05);
        });
    }
    // B10f (TL P10, G2): after Start, a head move by an observation this clock did not issue
    // (a semantic checkpoint written on the program's writer by the store owner); the pause's
    // prerequisite resync fails other than by no head or a Ready head: one 503 unavailable,
    // nothing written.
    void B10f_pause_resync_fails_unavailable() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QVERIFY(r.writer);
            auto read = std::make_shared<std::optional<sd::LiveReadOutcome>>();
            QCOMPARE(sd::LiveClockStore::read(*r.writer, [read](auto o) { *read = std::move(o); }),
                     StorageError::none);
            QVERIFY(QTest::qWaitFor([read] { return read->has_value(); }, 10000));
            QVERIFY((**read).cut);
            const auto &c = *(**read).cut;
            const auto file = r.settings();
            auto moved = std::make_shared<std::optional<sd::LiveOutcome>>();
            QCOMPARE(
                sd::LiveClockStore::checkpoint(*r.writer,
                                               {{c.head.token, c.revision},
                                                {file.configuration_ref, file.timer.config},
                                                {"foreign", c.clock_lineage, 3602000, 3601000}},
                                               [moved](auto o) { *moved = std::move(o); }),
                StorageError::none);
            QVERIFY(QTest::qWaitFor([moved] { return moved->has_value(); }, 10000));
            QVERIFY((**moved).write == sd::LiveWrite::semantic);
            const auto before = r.image();
            r.now = {3602500, 3603500};
            QCOMPARE(r.call(Route::manual_pause, pause(true)), unavailable);
            QVERIFY(r.image() == before);
        });
    }
    // C01g (EQ A; 1348.1): with provider settings present, the adapter is not invoked at a
    // Ready startup or by a refused Start, once after W1's acknowledged COMMIT, and once at a
    // restart on the started store.
    void C01g_gate_opens_once_after_w1() {
        row([] {
            StartRig r;
            r.bytes = edit(r.bytes, R"("revision": 1)", R"("revision": 2)"); // Twitch: revision 2
            r.bytes = edit(r.bytes, "\"streamelements\": {",
                           "\"streamelements\": {\"channel_id\":\"room\",");
            r.bytes = edit(r.bytes, "\"providers\": {",
                           "\"providers\": {\"twitch\":{\"installation_callback_url\":"
                           "\"https://example.invalid/callback\"},");
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(r.connects, 0);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01, 'B'), refused(403, "not_authorized"));
            QCOMPARE(r.connects, 0);
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(r.connects, 1);
            QCOMPARE(r.call(Route::start, start_01), disposition("already_started"));
            QCOMPARE(r.connects, 1);
            r.stop();
            r.now = {0, 60000};
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(r.connects, 1);
        });
    }
    // C08g (EQ A; DF.5): a Ready store after startup and after a refused Start holds no R, no
    // R2 and no application head; the gate is closed.
    void C08g_ready_store_retains_nothing() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto empty = SqlRows{{0, 0}};
            const QString counts = "SELECT (SELECT count(*) FROM subathon_retained_configurations),"
                                   "(SELECT count(*) FROM subathon_app_head)";
            QCOMPARE(r.inspect(counts), empty);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01, 'B'), refused(403, "not_authorized"));
            QCOMPARE(r.inspect(counts), empty);
            QCOMPARE(r.connects, 0);
        });
    }
    // G01 (1468.2 Q4 added row): the gate stays closed in every latched state at entry:
    // review_pending (pending pair), configuration (R2 missing), unqualified (sampler fails).
    // Control: the same started store with R2 and a qualified sampler opens it once at entry.
    void G01_gate_closed_in_latched_states() {
        row([] {
            enum class Latch { review_pending, configuration, unqualified, none };
            for (const auto latch :
                 {Latch::review_pending, Latch::configuration, Latch::unqualified, Latch::none}) {
                StartRig r;
                r.prepare();
                const auto file = r.settings();
                seed::started(r.db, file, 1000, "\x01", latch != Latch::configuration);
                if (latch == Latch::review_pending)
                    seed::pending_pair(r.db,
                                       {core::TimerLifecycle::Active, core::CountdownPhase::Main,
                                        3600000, 120000, false},
                                       file.timer.config, 0);
                r.qualified = latch != Latch::unqualified;
                r.now = {0, 60000};
                (void)r.launch();
                QCOMPARE(r.connects, latch == Latch::none ? 1 : 0);
            }
        });
    }

    // #1682. Without a saved row the file alone decides, before and after a restart.
    void S01_no_saved_section() {
        row([] {
            StartRig r;
            r.prepare();
            head35(r);
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, r.bytes);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(r.call(Route::state), l02);
            r.stop();
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, r.bytes);
            r.stop();
            QCOMPARE(r.count("subathon_setup_sections"), qint64(0));
        });
    }
    // The newest revision decides all six values, whatever the insertion order.
    void S02_newest_saved_timer_starts() {
        row([] {
            StartRig r;
            r.prepare();
            save(r, 2, saved);
            save(r, 1, older);
            const auto rows = r.inspect("SELECT * FROM subathon_setup_sections ORDER BY revision");
            for (int i = 0; i < 2; ++i) {
                QCOMPARE(r.launch().status, Status::ready);
                runs_on(r, effective());
                if (!i)
                    r.stop();
            }
            const auto &timer = r.program->configuration()->timer;
            QVERIFY(timer.timer_ref == "main" && timer.initial_main_ms == 1000 &&
                    timer.maximum_main_ms == 1500 &&
                    timer.config.end_mode == core::TimerEndMode::Grace &&
                    timer.config.grace_duration_ms == 7000 &&
                    timer.config.grace_reuse == core::GraceReuse::Shared &&
                    timer.config.hard_end_utc_ms == 2000);
            QCOMPARE(r.connects, 0);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(r.connects, 1);
            QCOMPARE(r.call(Route::state), state("active", "main", 1000, 7000, "[]", 1000));
            r.stop();
            const auto file = resolved(decode_server_file(effective()));
            QCOMPARE(r.cut().cut->head.configuration_ref, version_of(effective()));
            QVERIFY(r.retained(file.configuration_ref, file.rules_document));
            QVERIFY(r.retained(file.configuration_ref + "/file", effective()));
            QCOMPARE(r.count("subathon_app_head"), qint64(1));
            QCOMPARE(r.inspect("SELECT * FROM subathon_setup_sections ORDER BY revision"), rows);
        });
    }
    // Valid file values that the saved timer replaces are ignored, also after Start. One byte
    // outside the timer value is a changed file.
    void S03_only_outer_bytes_bind() {
        row([] {
            StartRig r;
            r.prepare();
            save(r, 1, saved);
            const auto file = edit(f(), "\"timer\": {", "\"tim\\u0065r\" \n:\t {");
            const auto wanted = effective(file);
            r.bytes = file;
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted);
            r.stop();
            r.bytes = other_values(file, "4000");
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            r.stop();
            r.bytes = other_values(file, "3000");
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted);
            QCOMPARE(r.connects, 1);
            r.stop();
            r.bytes = file + '\n';
            const auto before = r.image();
            const auto changed = r.launch();
            QCOMPARE(changed.status, Status::configuration_changed);
            QCOMPARE(changed.operator_reason, "configuration.changed-after-start");
            untouched(r, before);
        });
    }
    // An invalid file is refused at its own fault before the database opens.
    void S04_invalid_file_despite_saved_timer() {
        row([] {
            StartRig r;
            r.prepare();
            save(r, 1, saved);
            const auto before = r.image();
            r.bytes = edit(f(), "3600000", "0");
            expect_unresolved(decode_server_file(r.bytes), ServerFileRefusal::invalid_value,
                              "timer.initial_main_ms");
            const auto refused = r.launch();
            QCOMPARE(refused.status, Status::invalid_file);
            QCOMPARE(refused.file_error, ServerFileRefusal::invalid_value);
            QVERIFY(!refused.report && refused.transaction == Tx::not_started);
            untouched(r, before);
        });
    }
    // A damaged newest row or an unknown section refuses the store. No older row steps in.
    void S05_damaged_section_data() {
        QTest::addColumn<QByteArray>("document");
        QTest::addColumn<QByteArray>("section");
        for (const auto &d : damages)
            QTest::newRow(d.name) << d.document << QByteArray("timer");
        QTest::newRow("metadata") << QByteArray() << QByteArray("timer");
        QTest::newRow("unknown-before") << saved << QByteArray("rules");
        QTest::newRow("unknown-after") << saved << QByteArray("timer2");
        QTest::newRow("unknown-first") << saved << QByteArray("a");
        QTest::newRow("unknown-between") << saved << QByteArray("s");
    }
    void S05_damaged_section() {
        QFETCH(QByteArray, document);
        QFETCH(QByteArray, section);
        row([&] {
            StartRig r;
            r.prepare();
            save(r, 1, older);
            save(r, 2, document.isEmpty() ? saved : document, section);
            if (document.isEmpty())
                account_sessions_fixture::corrupt(
                    r.db, {"UPDATE subathon_setup_sections SET saved_utc_ms=-1 WHERE revision=2"});
            const auto before = r.image();
            QCOMPARE(r.launch().status, Status::store_refused);
            untouched(r, before);
        });
    }
    // A sound timer that does not fit this file is the file's fault, which the owner can repair.
    void S06_file_does_not_fit_data() {
        QTest::addColumn<bool>("size");
        QTest::newRow("other-reference") << false;
        QTest::newRow("combined-size") << true;
    }
    void S06_file_does_not_fit() {
        QFETCH(bool, size);
        row([&] {
            StartRig r;
            r.prepare();
            save(r, 1, older);
            save(r, 2, size ? padded(saved, 1000) : edit(saved, "main\"", "other\""));
            if (size)
                r.bytes += QByteArray(262144 - r.bytes.size(), ' ');
            const auto before = r.image();
            const auto refused = r.launch();
            QCOMPARE(refused.status, Status::invalid_file);
            QCOMPARE(refused.file_error,
                     size ? ServerFileRefusal::resource_limit : ServerFileRefusal::invalid_value);
            untouched(r, before);
            // #1700: the built program on the same store says so without the other reference.
            r.stop();
            refused_start(r.file, r.db, r.dir.path(),
                          size ? "configuration.invalid (saved timer: resource_limit, no key)"
                               : "configuration.invalid (saved timer: invalid_value at "
                                 "timer.timer_ref)",
                          {"other"});
            untouched(r, before);
        });
    }
    // The saved hard end refuses the Start, and the row stays.
    void S07_saved_deadline() {
        row([] {
            StartRig r;
            r.prepare();
            save(r, 1, edit(saved, "2000", "1000"));
            QCOMPARE(r.launch().status, Status::ready);
            const auto before = r.image();
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("deadline_reached"));
            QCOMPARE(r.call(Route::state), ready_state);
            QVERIFY(r.image() == before && r.connects == 0);
        });
    }
    // Padding outside the timer makes the effective R2 alone exceed the binding limit: Start rolls
    // back. The same limit admits every other binding, as the unpadded file then shows.
    void S08_saved_retention_rolls_back() {
        row([] {
            StartRig r;
            r.prepare();
            save(r, 1, saved);
            const auto file = f();
            r.bytes = file + QByteArray(100000 - file.size(), ' ');
            const auto wanted = effective(r.bytes);
            StorageLimits limits;
            limits.bound_value_bytes = wanted.size() - 1;
            QCOMPARE(r.launch(limits).status, Status::ready);
            runs_on(r, wanted);
            const auto before = r.image();
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), unavailable);
            QVERIFY(r.image() == before && r.connects == 0);
            r.stop();
            r.bytes = file;
            QCOMPARE(r.launch(limits).status, Status::ready);
            runs_on(r, effective());
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(r.call(Route::state), state("active", "main", 1000, 7000, "[]", 1000));
        });
    }
    // The replacement alone, without a store. An empty document means never saved.
    void S09_apply_saved_timer_data() {
        QTest::addColumn<QByteArray>("file");
        QTest::addColumn<QByteArray>("document");
        QTest::addColumn<QByteArray>("wanted"); // effective bytes, "damaged", or the refusal
        const auto text = edit(f(), "One minute per subscription", R"(\"timer\": {\"timer\": 1})");
        const auto escaped = edit(text, "\"timer\": {", "\"\\u0074imer\"\t: \r\n{");
        const auto full = f() + QByteArray(262144 - f().size(), ' ');
        QTest::newRow("never-saved") << f() << QByteArray() << f();
        QTest::newRow("exact") << f() << saved << effective();
        QTest::newRow("escaped-key") << escaped << saved << effective(escaped);
        QTest::newRow("inner-space") << f() << padded(saved, 9) << effective(f(), padded(saved, 9));
        QTest::newRow("largest") << full << padded(saved, file_timer.size() - saved.size())
                                 << effective(full,
                                              padded(saved, file_timer.size() - saved.size()));
        QTest::newRow("too-large") << full << padded(saved, file_timer.size() - saved.size() + 1)
                                   << QByteArray("unresolved 1 at ''");
        QTest::newRow("other-reference") << f() << edit(saved, "main\"", "other\"")
                                         << QByteArray("unresolved 5 at 'timer.timer_ref'");
        for (const auto &d : damages)
            QTest::newRow(d.name) << f() << d.document << QByteArray("damaged");
    }
    void S09_apply_saved_timer() {
        QFETCH(QByteArray, file);
        QFETCH(QByteArray, document);
        QFETCH(QByteArray, wanted);
        row([&] {
            const auto result = apply_saved_timer(resolved(decode_server_file(file)), document);
            if (std::holds_alternative<SavedTimerDamaged>(result)) {
                QCOMPARE(QByteArray("damaged"), wanted);
            } else if (const auto *refusal = std::get_if<ServerFileUnresolved>(&result)) {
                QCOMPARE(refusal_text(*refusal).toUtf8(), wanted);
            } else {
                const auto &got = std::get<ServerFileConfiguration>(result);
                QCOMPARE(got.file_document, wanted);
                QCOMPARE(got.configuration_ref, version_of(wanted));
                QCOMPARE(got.timer.initial_main_ms, document.isEmpty() ? 3600000 : 1000);
            }
        });
    }
    // #1678: save and Start in one turn of the loop. The Start behind the save uses the new values.
    void S10_save_before_start() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto first = queue_save(r, saved, 0);
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(*first, QString("staged"));
            QCOMPARE(r.call(Route::state), state("active", "main", 1000, 7000, "[]", 1000));
            const auto wanted = effective(f(), document_of(r, 1, saved));
            runs_on(r, wanted);
            r.stop();
            const auto file = resolved(decode_server_file(wanted));
            QCOMPARE(r.cut().cut->head.configuration_ref, version_of(wanted));
            QVERIFY(r.retained(file.configuration_ref, file.rules_document) &&
                    r.retained(file.file_ref, wanted));
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted);
        });
    }
    // The Start is first: it uses the old values, and the save behind it is a conflict.
    void S11_start_before_save() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            TimerPorts ports(*r.program, StartRig::lookup('A'), r.session_clock);
            std::optional<tl::StartResult> started;
            ports.start(seed::start_key("\x01"), [&](auto result) { started = std::move(result); });
            const auto late = queue_save(r, saved, 0);
            QVERIFY(done(late) && started);
            QCOMPARE(*late, QString("conflict"));
            QVERIFY(std::holds_alternative<tl::StartCommitted>(*started));
            QCOMPARE(r.count("subathon_setup_sections"), qint64(0));
            runs_on(r, f());
            QCOMPARE(r.call(Route::state), l02);
        });
    }
    // Two saves in one turn see the same revision, and only the first is stored.
    void S12_two_saves() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto first = queue_save(r, saved, 0), second = queue_save(r, older, 0);
            QVERIFY(done(first) && done(second));
            QCOMPARE(*first + ' ' + *second, QString("staged conflict"));
            QCOMPARE(r.count("subathon_setup_sections"), qint64(1));
            runs_on(r, effective(f(), document_of(r, 1, saved)));
            const auto third = queue_save(r, older, 1);
            QVERIFY(done(third));
            QCOMPARE(*third, QString("staged"));
            QCOMPARE(r.count("subathon_setup_sections"), qint64(2));
            runs_on(r, effective(f(), document_of(r, 2, older)));
        });
    }
    // The acknowledgement of a save's commit is lost: nothing is published, and the next server
    // start reads the truth. It runs on a copy, because this process keeps the path locked.
    void S13_lost_commit_ack() {
        row([] {
            using namespace subathon::server::testing;
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                         *r.writer, WorkControlFault::lose_next_commit_ack),
                     StorageError::none);
            const auto lost = queue_save(r, saved, 0);
            QVERIFY(done(lost));
            QCOMPARE(*lost, QString("unknown"));
            runs_on(r, f());
            r.stop();
            runs_on(r, f());
            const auto wanted = effective(f(), document_of(r, 1, saved));
            const auto copy = r.dir.filePath("copy");
            QVERIFY(QFile::copy(r.db, copy));
            for (const auto *side : {"-wal", "-shm"})
                if (QFile::exists(r.db + side))
                    QVERIFY(QFile::copy(r.db + side, copy + side));
            r.db = copy;
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted);
        });
    }
    // A timer reference may begin with U+FEFF. The save stores the server's own bytes.
    void S14_reference_with_bom() {
        row([] {
            const QByteArray plain = R"("main")", marked = "\"\xEF\xBB\xBFmain\"";
            const QByteArray target = R"("target_ref": )";
            StartRig r;
            r.bytes = edit(edit(f(), file_timer, edit(file_timer, plain, marked)), target + plain,
                           target + marked);
            const auto file = r.bytes;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto first = queue_save(r, saved, 0);
            QVERIFY(done(first));
            QCOMPARE(*first, QString("staged"));
            QCOMPARE(r.count("subathon_setup_sections"), qint64(1));
            const auto document = document_of(r, 1, edit(saved, plain, marked));
            QVERIFY(document.contains("\"timer_ref\":" + marked));
            const auto wanted = edit(file, edit(file_timer, plain, marked), document);
            runs_on(r, wanted);
            r.stop();
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted);
        });
    }
    // #1774. The newest rules and the newest timer replace their two values together. Older rows
    // are never read, and other valid values under both keys stay without effect.
    void S15_saved_rules_and_timer() {
        row([] {
            StartRig r;
            r.prepare();
            save(r, 1, "{}", "rules");
            save(r, 1, "{}");
            save(r, 2, no_rules, "rules");
            save(r, 2, older);
            const auto file = edit(f(), "\"rules\": {", "\"\\u0072ules\": {");
            const auto wanted = with_rules(effective(file, older), no_rules);
            r.bytes = file;
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted);
            QVERIFY(r.program->configuration()->rules.data().rules.empty());
            QCOMPARE(r.program->configuration()->timer.initial_main_ms, 9000);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QVERIFY(r.call(Route::state).find(R"("main_ms":"9000")") != std::string::npos);
            r.stop();
            r.bytes = edit(file, "\"Subscription\"", "\"Other\"");
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted);
            QCOMPARE(r.connects, 1);
            r.stop();
            r.bytes = file + '\n';
            const auto before = r.image();
            const auto changed = r.launch();
            QCOMPARE(changed.status, Status::configuration_changed);
            QCOMPARE(changed.operator_reason, "configuration.changed-after-start");
            untouched(r, before);
        });
    }
    // Only the size with both sections counts: each of them alone would be one byte too large.
    void S16_combined_size() {
        row([] {
            const auto wide = padded(saved, file_timer.size() - saved.size() + 1);
            const auto deeper = edit(no_rules, "32", "132");
            const auto large = filled(f()), empty = filled(with_rules(f(), no_rules));
            const struct {
                QByteArray file, timer, rules, wanted;
            } cases[]{{large, wide, no_rules, with_rules(effective(large, wide), no_rules)},
                      {empty, saved, deeper, edit(effective(empty), no_rules, deeper)}};
            for (const auto &c : cases) {
                StartRig r;
                r.prepare();
                save(r, 1, c.timer);
                save(r, 1, c.rules, "rules");
                r.bytes = c.file;
                QCOMPARE(r.launch().status, Status::ready);
                runs_on(r, c.wanted);
            }
        });
    }
    // Sound rules for another timer than the one of this file.
    void S17_rules_do_not_fit() {
        row([] {
            StartRig r;
            r.prepare();
            save(r, 1, file_rules, "rules");
            r.bytes = f().replace("\"main\"", "\"other\"");
            (void)resolved(decode_server_file(r.bytes));
            const auto before = r.image();
            const auto refused = r.launch();
            QCOMPARE(refused.status, Status::invalid_file);
            QCOMPARE(refused.file_error, ServerFileRefusal::invalid_value);
            QCOMPARE(refused.file_fault,
                     "saved rules: invalid_value at " + std::string(target_place));
            untouched(r, before);
        });
    }
    // One byte too large, with saved rules alone and with a timer of the same size as the file's.
    void S18_rules_too_large() {
        row([] {
            for (const bool both : {false, true}) {
                StartRig r;
                r.prepare();
                save(r, 1, edit(no_rules, "32", "132"), "rules");
                if (both)
                    save(r, 1, padded(saved, file_timer.size() - saved.size()));
                r.bytes = filled(with_rules(f(), no_rules));
                const auto before = r.image();
                const auto refused = r.launch();
                QCOMPARE(refused.status, Status::invalid_file);
                QCOMPARE(refused.file_error, ServerFileRefusal::resource_limit);
                QCOMPARE(refused.file_fault, both ? "saved sections: resource_limit, no key"
                                                  : "saved rules: resource_limit, no key");
                untouched(r, before);
            }
        });
    }
    // Damaged newest rules. Neither the older rules nor those of the file step in.
    void S19_damaged_rules() {
        row([] {
            const QByteArray second =
                R"({"action_ref":"b","version_ref":"1","delta":{"unit":"milliseconds",)"
                R"("target_ref":"other","fixed":"1"}},)";
            const Damage cases[]{
                {"broken-json", no_rules.chopped(1)},
                {"leading-space", " " + no_rules},
                {"duplicate-key", edit(no_rules, "{", R"({"definitions":[],)")},
                {"exclusion", edit(file_rules, R"("excluded_rule_refs": [])",
                                   R"("excluded_rule_refs": ["sub"])")},
                {"two-targets", edit(file_rules, "\"actions\": [", "\"actions\": [" + second)},
                {"metadata", {}}};
            for (const auto &c : cases) {
                StartRig r;
                r.prepare();
                save(r, 1, no_rules, "rules");
                save(r, 2, c.document.isEmpty() ? no_rules : c.document, "rules");
                if (c.document.isEmpty())
                    account_sessions_fixture::corrupt(
                        r.db,
                        {"UPDATE subathon_setup_sections SET saved_utc_ms=-1 WHERE revision=2"});
                const auto before = r.image();
                QVERIFY2(r.launch().status == Status::store_refused, c.name);
                untouched(r, before);
            }
        });
    }
    // An invalid file is refused at its own fault before the database opens, although the saved
    // rules would replace that place.
    void S20_invalid_file_despite_saved_rules() {
        row([] {
            StartRig r;
            r.prepare();
            save(r, 1, no_rules, "rules");
            const auto before = r.image();
            r.bytes = edit(f(), R"("target_ref": "main")", R"("target_ref": "other")");
            const auto refused = r.launch();
            QCOMPARE(refused.status, Status::invalid_file);
            QCOMPARE(refused.file_error, ServerFileRefusal::invalid_value);
            QCOMPARE(refused.file_fault, "invalid_value at " + std::string(target_place));
            QVERIFY(!refused.report && refused.transaction == Tx::not_started);
            untouched(r, before);
        });
    }
    // #1761. A save of the rules and a Start in one turn of the loop. The Start behind it uses and
    // retains the new rules.
    void S21_rules_before_start() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto first = queue_removal(r);
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(first->staging, QString("staged"));
            QCOMPARE(r.call(Route::state), l02);
            const auto wanted = with_rules(f(), no_rules);
            runs_on(r, wanted);
            QVERIFY(r.program->configuration()->rules.data().rules.empty());
            removed(r);
            r.stop();
            const auto ref = version_of(wanted);
            QCOMPARE(r.cut().cut->head.configuration_ref, ref);
            // API-036 rule 7: the reference, both generation limits and no rule.
            const auto u32 = [](quint32 value) {
                QByteArray bytes(4, 0);
                qToBigEndian(value, bytes.data());
                return bytes;
            };
            QVERIFY(r.retained(ref, "RCF1" + u32(quint32(ref.size())) +
                                        QByteArray::fromStdString(ref) + u32(32) + u32(256) +
                                        u32(0)));
            QVERIFY(r.retained(ref + "/file", wanted));
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted);
        });
    }
    // The Start is first: it uses the rules of the file, and the save behind it is a conflict.
    void S22_start_before_rules() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            TimerPorts ports(*r.program, StartRig::lookup('A'), r.session_clock);
            std::optional<tl::StartResult> started;
            ports.start(seed::start_key("\x01"), [&](auto result) { started = std::move(result); });
            const auto late = queue_removal(r);
            QVERIFY(done(late) && started);
            QCOMPARE(late->staging, QString("conflict"));
            QVERIFY(std::holds_alternative<tl::StartCommitted>(*started));
            QCOMPARE(r.count("subathon_setup_sections"), qint64(0));
            runs_on(r, f());
            QCOMPARE(r.call(Route::state), l02);
            r.stop();
            QCOMPARE(r.cut().cut->head.configuration_ref, version_of(f()));
            QVERIFY(r.retained(version_of(f()) + "/file", f()));
        });
    }
    // Two saves of the rules in one turn start from the same settings. Only the first is stored.
    void S23_two_rule_saves() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto first = queue_removal(r), second = queue_removal(r);
            QVERIFY(done(first) && done(second));
            QCOMPARE(first->staging + ' ' + second->staging, QString("staged conflict"));
            removed(r);
            runs_on(r, with_rules(f(), no_rules));
        });
    }
    // S13 for the rules. Even a unit that only reads can lose its acknowledgement, so the staging
    // is checked first.
    void S24_lost_rules_ack() {
        row([] {
            using namespace subathon::server::testing;
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                         *r.writer, WorkControlFault::lose_next_commit_ack),
                     StorageError::none);
            const auto lost = queue_removal(r);
            QVERIFY(done(lost));
            QCOMPARE(lost->staging, QString("staged"));
            QCOMPARE(lost->end, QString("unknown"));
            runs_on(r, f());
            r.stop();
            runs_on(r, f());
            removed(r);
            const auto copy = r.dir.filePath("copy");
            QVERIFY(QFile::copy(r.db, copy));
            for (const auto *side : {"-wal", "-shm"})
                if (QFile::exists(r.db + side))
                    QVERIFY(QFile::copy(r.db + side, copy + side));
            r.db = copy;
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, with_rules(f(), no_rules));
        });
    }
    // #1834. The newest timer, milestones and rules replace their three values together, and the
    // revision becomes 3. The other values under these four keys stay without effect.
    void S25_saved_milestones_with_timer_and_rules() {
        row([] {
            StartRig r;
            r.prepare();
            for (const auto *section : {"timer", "milestones", "rules"})
                save(r, 1, "{}", section);
            save(r, 2, older);
            save(r, 2, goals, "milestones");
            save(r, 2, no_rules, "rules");
            auto file = edit(f(), "  \"revision\": 1,\n", "");
            file = edit(file, "  \"milestones\": " + file_goals + ",\n", "");
            file = edit(file, "  \"timer\": ",
                        "  \"mil\\u0065stones\" : " + file_goals + ",\n  \"timer\": ");
            const QByteArray last = "\"\\u0072evision\": ";
            file = edit(file, "\n  }\n}\n", "\n  },\n  " + last + "1\n}\n");
            const auto wanted =
                edit(edit(with_rules(effective(file, older), no_rules), file_goals, goals),
                     last + "1", last + "3");
            r.bytes = file;
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted, third_of(wanted));
            const auto &milestones = r.program->configuration()->milestones;
            QCOMPARE(milestones.targets.size(), std::size_t(1));
            QCOMPARE(milestones.targets[0].target_micro_points, 1500000);
            QCOMPARE(milestones.names.at("m2"), "First");
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QVERIFY(r.call(Route::state).find(R"("main_ms":"9000")") != std::string::npos);
            r.stop();
            r.bytes = edit(edit(edit(file, "\"100\"", "\"7\""), "\"Subscription\"", "\"Other\""),
                           last + "1", last + "2");
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted, third_of(wanted));
            QCOMPARE(r.connects, 1);
            r.stop();
            r.bytes = file + '\n';
            const auto before = r.image();
            const auto changed = r.launch();
            QCOMPARE(changed.status, Status::configuration_changed);
            QCOMPARE(changed.operator_reason, "configuration.changed-after-start");
            untouched(r, before);
        });
    }
    // Sound sections that do not fit the file: the timer first, then the track, the size of all
    // together and at last the target of a rule.
    void S26_milestones_do_not_fit() {
        row([] {
            const auto large = filled(f());
            // Alone too large, and with the shorter rules exactly the largest size.
            const auto wide = padded(goals, file_goals.size() + file_rules.size() -
                                                no_rules.size() - goals.size());
            {
                StartRig r;
                r.prepare();
                save(r, 1, wide, "milestones");
                save(r, 1, no_rules, "rules");
                r.bytes = large;
                QCOMPARE(r.launch().status, Status::ready);
                const auto wanted = with_goals(with_rules(large, no_rules), wide);
                QCOMPARE(wanted.size(), qsizetype(262144));
                runs_on(r, wanted, third_of(wanted));
            }
            const auto other_track = edit(wide, "\"track\"", "\"other\"");
            const auto other_timer = edit(saved, "main\"", "other\"");
            const auto other_target =
                edit(file_rules, R"("target_ref": "main")", R"("target_ref": "other")");
            const auto one_more = padded(goals, file_goals.size() + 1 - goals.size());
            const std::string track = "saved milestones: invalid_value at milestones.track_ref",
                              size = "saved sections: resource_limit, no key";
            const struct {
                QByteArray timer, milestones, rules;
                std::string fault;
            } cases[]{{{}, padded(wide, 1), no_rules, size},
                      {{}, one_more, {}, "saved milestones: resource_limit, no key"},
                      {{}, edit(goals, "\"track\"", "\"other\""), {}, track},
                      {{}, other_track, other_target, track},
                      {other_timer, other_track, other_target,
                       "saved timer: invalid_value at timer.timer_ref"},
                      {{}, one_more, other_target, size},
                      {{},
                       goals,
                       other_target,
                       "saved rules: invalid_value at " + std::string(target_place)}};
            for (const auto &c : cases) {
                StartRig r;
                r.prepare();
                save(r, 1, c.milestones, "milestones");
                if (!c.timer.isEmpty())
                    save(r, 1, c.timer);
                if (!c.rules.isEmpty())
                    save(r, 1, c.rules, "rules");
                r.bytes = large;
                const auto before = r.image();
                const auto refused = r.launch();
                QCOMPARE(refused.status, Status::invalid_file);
                QCOMPARE(refused.file_fault, c.fault);
                untouched(r, before);
            }
        });
    }
    // Damage refuses the store, also beside a timer that does not fit. The older milestones and
    // those of the file do not step in. A fault of the file itself comes before the database.
    void S27_damaged_milestones() {
        row([] {
            {
                StartRig r;
                r.prepare();
                save(r, 1, many_goals(64), "milestones");
                QCOMPARE(r.launch().status, Status::ready);
                QCOMPARE(r.program->configuration()->milestones.targets.size(), std::size_t(64));
            }
            const struct {
                const char *name;
                QByteArray document;
                const char *section = "milestones";
            } cases[]{{"duplicate-reference", edit(many_goals(2), "g2", "g1")},
                      {"too-many", many_goals(65)},
                      {"broken-json", goals.chopped(1)},
                      {"outer-byte", goals + "\n"},
                      {"metadata", {}},
                      {"unknown-section", goals, "n"}};
            for (const auto &c : cases) {
                StartRig r;
                r.prepare();
                save(r, 1, edit(saved, "main\"", "other\""));
                save(r, 1, goals, "milestones");
                save(r, 2, c.document.isEmpty() ? goals : c.document, c.section);
                if (c.document.isEmpty())
                    account_sessions_fixture::corrupt(
                        r.db,
                        {"UPDATE subathon_setup_sections SET saved_utc_ms=-1 WHERE revision=2"});
                const auto before = r.image();
                QVERIFY2(r.launch().status == Status::store_refused, c.name);
                untouched(r, before);
                r.stop();
                r.bytes = edit(f(), R"("track_ref": "track")", R"("track_ref": "")");
                const auto refused = r.launch();
                QCOMPARE(refused.status, Status::invalid_file);
                QCOMPARE(refused.file_fault, "invalid_value at milestones.track_ref");
                QVERIFY(!refused.report && refused.transaction == Tx::not_started);
                untouched(r, before);
            }
        });
    }
    // S21 for the milestones. The Start behind the save stores the new ones as its first
    // definition, in the order of their points.
    void S28_milestones_before_start() {
        row([] {
            const auto two = edit(many_goals(2), "\"g1\"", "\"z\"");
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto wanted = with_goals(f(), two);
            const auto first = queue_section(r, save_milestones, two, wanted);
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(first->staging, QString("staged"));
            const auto ref = third_of(wanted);
            runs_on(r, wanted, ref);
            only_row(r, "milestones", two);
            seeded(r, ref, {{1, QByteArray("z"), 1000000}, {2, QByteArray("g2"), 2000000}});
            r.stop();
            QCOMPARE(r.cut().cut->head.configuration_ref, ref);
            QVERIFY(r.retained(ref + "/file", wanted));
            QCOMPARE(r.launch().status, Status::ready);
            runs_on(r, wanted, ref);
        });
    }
    // S22 for the milestones: the Start stores those of the file.
    void S29_start_before_milestones() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            TimerPorts ports(*r.program, StartRig::lookup('A'), r.session_clock);
            std::optional<tl::StartResult> started;
            ports.start(seed::start_key("\x01"), [&](auto result) { started = std::move(result); });
            const auto late = queue_section(r, save_milestones, goals, with_goals(f(), goals));
            QVERIFY(done(late) && started);
            QVERIFY(std::holds_alternative<tl::StartCommitted>(*started));
            QCOMPARE(r.count("subathon_setup_sections"), qint64(0));
            runs_on(r, f());
            seeded(r, version_of(f()),
                   {{1, QByteArray("m1"), 100000000}, {2, QByteArray("m2"), 250500000}});
            QCOMPARE(late->staging, QString("conflict"));
        });
    }
    // #1817: the saved channel with its settlement policy makes the revision 3 and replaces one
    // value of the file. Text that looks like that place stays.
    void S30_saved_streamelements() {
        row([] {
            const QByteArray in_file = R"({
      "settlement_policy": "accept_provider_settlement"
    })",
                             policy = R"("settlement_policy":"require_settlement_review"})",
                             channel = R"({"channel_id":"room-1",)" + policy;
            const auto place = "streamelements";
            {
                StartRig r;
                r.prepare();
                save(r, 1, channel, place);
                const auto wanted =
                    edit(edit(f(), in_file, channel), "\"revision\": 1", "\"revision\": 3");
                QCOMPARE(r.launch().status, Status::ready);
                runs_on(r, wanted, third_of(wanted));
                const auto *now = r.program->configuration();
                QCOMPARE(now->streamelements_channel_id.value_or(""), "room-1");
                QVERIFY(now->streamelements_settlement ==
                        core::SettlementPolicy::require_settlement_review);
                QFile disk(r.file);
                QVERIFY(disk.open(QIODevice::ReadOnly) && disk.readAll() == f());
            }
            {
                StartRig r;
                r.prepare();
                save(r, 1, channel, place);
                r.bytes = filled(f());
                const auto before = r.image();
                const auto refused = r.launch();
                QCOMPARE(refused.status, Status::invalid_file);
                QCOMPARE(refused.file_fault, "saved streamelements: resource_limit, no key");
                untouched(r, before);
            }
            for (const auto &broken : {channel.chopped(1), '{' + policy}) {
                StartRig r;
                r.prepare();
                save(r, 1, channel, place);
                save(r, 2, broken, place);
                const auto before = r.image();
                QCOMPARE(r.launch().status, Status::store_refused);
                untouched(r, before);
            }
            StartRig r;
            r.prepare();
            save(r, 1, channel, place);
            const QByteArray text = R"(\"providers\":{\"streamelements\":{}})";
            auto file = edit(f(), ",\n  \"rules\": " + file_rules, "");
            file = edit(file, "\"providers\": {",
                        "\"rules\": " + edit(file_rules, "One minute per subscription", text) +
                            ", \"providers\"\n:\t{ \"twitch\" : {\"installation_callback_url\":"
                            "\"https://example.test/" +
                            text + "\"} , ");
            file = edit(edit(file, "\"streamelements\": {", "\"streamelements\" \n:\t{"),
                        "\"revision\": 1", "\"revision\": 2");
            r.bytes = file;
            QCOMPARE(r.launch().status, Status::ready);
            const auto wanted =
                edit(edit(file, in_file, channel), "\"revision\": 2", "\"revision\": 3");
            runs_on(r, wanted, third_of(wanted));
        });
    }
};
QTEST_GUILESS_MAIN(StartTests)
#include "start_tests.moc"
