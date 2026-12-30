// SPDX-License-Identifier: GPL-3.0-or-later
// #1588 part C: rows C01 to C15 of sqlite-timer-adjustments-v1.md, which credit_tests.cpp runs on
// the real program. Revisions, operation references, roots and rows are laid out here from that
// contract, never from a product result.
#pragma once
#include "../storage_035/v37_sql.hpp"
#include "../support/restart_store_copy.hpp"
#include "credit_fixture.hpp"
#include "program/writer_profile.hpp"

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <set>

namespace api009a4::correction {
using Policy = core::RefundDeficitPolicy;
using Steps = std::vector<core::TimerClockStep>;
// Requested, Main, repaid, added, capped and unapplied.
using Six = std::array<qint64, 6>;
constexpr auto carry = Policy::CarryTimeDebt, stop = Policy::StopAtZero,
               review = Policy::RequireReview;

struct Timer {
    qint64 main, grace = 120000, debt = 0;
    int phase = 0, life = 1; // Main and Active
};
struct Ask {
    qint64 ms;
    std::string operation;
    std::optional<Policy> policy = {};
    std::optional<std::string> reason = {};
    std::string revision = {}; // empty: the present one
    char account = 'A';
};

inline QByteArray raw(const std::string &text) { return QByteArray::fromStdString(text); }
inline QByteArray sha(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}
inline QByteArray be64(qint64 value) {
    QByteArray out(8, 0);
    qToBigEndian(value, out.data());
    return out;
}
inline std::string text(const std::string &disposition, const Six &six) {
    auto out = disposition + " (";
    for (std::size_t i = 0; i < six.size(); ++i)
        out += (i ? "," : "") + std::to_string(six[i]);
    return out + ")";
}
// The whole answer in words. An answer with a warning is none of the expected ones.
template <class Result> std::string answer(const Result &result) {
    using D = core::TimerEditorialDisposition;
    using P = core::TimerEditorialPrerequisite;
    if (const auto *failure = std::get_if<1>(&result)) {
        using F = std::remove_cvref_t<decltype(*failure)>;
        for (const auto &[value, name] : {std::pair{F::unauthenticated, "unauthenticated"},
                                          {F::forbidden, "forbidden"},
                                          {F::invalid_command, "invalid_command"},
                                          {F::conflict, "conflict"},
                                          {F::revision_conflict, "revision_conflict"},
                                          {F::unavailable, "unavailable"},
                                          {F::outcome_unknown, "outcome_unknown"}})
            if (*failure == value)
                return name;
        return "unnamed failure";
    }
    const auto &done = std::get<0>(result);
    std::string name = "unnamed disposition";
    for (const auto &[value, known] : {std::pair{D::accepted, "accepted"},
                                       {D::prerequisite_not_ready, "prerequisite_not_ready"},
                                       {D::policy_not_ready, "policy_not_ready"},
                                       {D::timer_review_required, "timer_review_required"},
                                       {D::numeric_overflow_review, "numeric_overflow_review"}})
        if (done.disposition == value)
            name = known;
    if (done.prerequisite != P::none)
        name += done.prerequisite == P::finished_policy ? "/finished_policy"
                                                        : "/first_start_absolute_main";
    const auto &a = done.adjustment;
    return text(done.warning ? name + " with a warning" : name,
                {a.requested_ms, a.main_adjustment_ms, a.debt_repaid_ms, a.debt_added_ms,
                 a.cap_limited_ms, a.unapplied_ms});
}
template <class Ports>
void submit(Ports &ports, const Ask &ask, std::function<void(std::string)> done) {
    const core::TimerSignedDelta delta{ask.ms, ask.policy};
    if constexpr (requires {
                      ports.adjust(delta, ask.operation, ask.revision, ask.reason,
                                   [](const auto &) {});
                  })
        ports.adjust(delta, ask.operation, ask.revision, ask.reason,
                     [done](const auto &result) { done(answer(result)); });
    else
        require(false, "TimerPorts::adjust is missing");
}

struct Case {
    Credit c;
    Timer timer;      // as committed
    int mask = 0;     // the active pause reasons
    qint64 root = 0;  // of the latest correction
    qint64 graph = 4; // the permission revision
    SqlRows rows;     // every correction stored so far
    explicit Case(const QByteArray &bytes, bool start = true)
        : c(bytes, start, production_profile.writer), timer{c.file.timer.initial_main_ms} {
        timer.life = start ? 1 : 0;
    }

    std::string revision() const {
        auto bytes = "timer.adjust.rev.v1" + framed("I") + framed("main") +
                     framed(raw(c.file.configuration_ref));
        for (const auto fact : {timer.life, timer.phase, 0, mask})
            bytes.append(char(fact));
        return (QByteArray(1, char(mask)) + sha(bytes + be64(root))).toStdString();
    }
    void expect(const Ask &ask, const std::string &expected) {
        TimerPorts ports(*c.r.program, StartRig::lookup(ask.account), c.r.session_clock);
        auto replies = std::make_shared<std::vector<std::string>>();
        submit(ports, ask, [replies](std::string reply) { replies->push_back(std::move(reply)); });
        require(QTest::qWaitFor([replies] { return !replies->empty(); }, 10000), "an answer");
        QTest::qWait(20); // a second answer would arrive with the same turn of the loop
        require(replies->size() == 1 && replies->front() == expected,
                ask.operation + ": " + replies->front() + ", expected " + expected);
    }
    // A refusal or an exact repeat: the answer, and no byte of the store changes.
    void quiet(Ask ask, const std::string &expected) {
        if (ask.revision.empty())
            ask.revision = revision();
        const auto image = c.r.image();
        expect(ask, expected);
        require(c.r.image() == image, ask.operation + " left the store unchanged");
    }
    // The record of a correction at root `at`, beside every earlier one.
    void keep(const Ask &ask, const Timer &before, const Timer &after, const char *batches,
              const Six &six, qint64 at) {
        timer = after;
        root = at;
        const QVariant none = QString("null");
        const auto &cap = c.file.timer.maximum_main_ms;
        SqlRow row{at,
                   0,
                   QByteArray("I"),
                   QByteArray("main"),
                   QByteArray("A"),
                   raw(ask.operation),
                   raw(ask.revision),
                   raw(revision()),
                   be64(graph),
                   qint64(c.r.now.utc_ms),
                   ask.reason ? QVariant(raw(*ask.reason)) : none,
                   ask.ms,
                   ask.policy ? QVariant(int(*ask.policy)) : none,
                   cap ? QVariant(qint64(*cap)) : none};
        for (const auto *t : {&before, &after})
            row += SqlRow{t->main, t->grace, t->debt, t->phase, 0, t->life};
        row += QByteArray::fromHex(batches);
        for (std::size_t i = 1; i < six.size(); ++i)
            row += six[i];
        rows += row;
        require(c.r.inspect(
                    "SELECT root_revision,root_ordinal,installation_ref,timer_ref,actor_ref,"
                    "operation_ref,revision_before,revision_after,permission_revision,"
                    "observed_utc_ms,ifnull(reason,'null'),requested_ms,"
                    "ifnull(negative_policy,'null'),ifnull(cap_ms,'null'),main_ms_before,"
                    "grace_ms_before,debt_ms_before,phase_before,waiting_before,lifecycle_before,"
                    "main_ms_after,grace_ms_after,debt_ms_after,phase_after,waiting_after,"
                    "lifecycle_after,transitions,main_adjustment_ms,debt_repaid_ms,debt_added_ms,"
                    "cap_limited_ms,unapplied_ms FROM subathon_timer_adjustments "
                    "ORDER BY root_revision") == rows,
                ask.operation + ": the stored records");
    }
    // An accepted correction with everything that its transaction commits. `steps` are the
    // observed ones, by default no elapsed time.
    Ask accept(Ask ask, const Timer &before, const Timer &after, const char *batches,
               const Six &six, Steps steps = {}) {
        if (ask.revision.empty())
            ask.revision = revision();
        if (steps.empty())
            steps = {{0, c.r.now.utc_ms, mask != 0}};
        const auto o = c.head();
        const auto counters =
            c.r.inspect("SELECT generation,revision FROM subathon_clock_checkpoint").front();
        const auto g = counters[0].toLongLong(), r = counters[1].toLongLong();
        expect(ask, text("accepted", six));
        keep(ask, before, after, batches, six, r + 1);

        const auto n = c.head();
        const auto was = sd::clock_head::decode_sas1(o.envelope.document),
                   is = sd::clock_head::decode_sas1(n.envelope.document);
        const core::TimerState state{core::TimerLifecycle(after.life),
                                     core::CountdownPhase(after.phase), after.main, after.grace,
                                     false};
        const auto step = [](const auto &x, const auto &y) {
            return x.elapsed_ms == y.elapsed_ms && x.utc_now_ms == y.utc_now_ms &&
                   x.paused == y.paused;
        };
        require(was && is && is->basis == o.token && is->policy == was->policy &&
                    is->clock.clock_lineage_ref == was->clock.clock_lineage_ref &&
                    is->clock.observed_utc_ms == c.r.now.utc_ms &&
                    std::ranges::equal(is->clock.segments, steps, step) &&
                    sd::clock_head::same(is->timer, state) && sd::clock_head::same(n.timer, state),
                ask.operation + ": the new state");
        require(c.follows(after.main, 0, after.debt), ask.operation + ": balances and debt");
        const auto operation =
            sha(framed("I") + framed("main") + framed("A") + framed(raw(ask.operation)));
        const QByteArray scope = "timer.adjust.v1";
        // generated_ref: version 1, then scope and operation behind their eight-byte lengths.
        const QByteArray token =
            "timer-adjust-state-" +
            sha(be64(1) + be64(scope.size()) + scope + be64(operation.size()) + operation).toHex();
        require(raw(n.token) == token, ask.operation + ": the token of the new state");
        const auto body = QByteArray(1, 1) + framed(scope) + framed(operation) +
                          framed(raw(o.token)) + framed(token) + be64(g) + be64(r) + be64(g + 1) +
                          be64(r + 1);
        require(c.r.inspect("SELECT kind,installation_ref,timer_ref,base_token,configuration_ref,"
                            "operation_scope,operation_ref,member_count,document "
                            "FROM subathon_clock_evidence WHERE ordinal=0 AND revision=" +
                            QString::number(r + 1)) ==
                    SqlRows{{0, QByteArray("I"), QByteArray("main"), token,
                             raw(c.file.configuration_ref), scope, operation, 1,
                             QByteArray(1, 0) + framed(body)}},
                ask.operation + ": its own root");
        require(c.r.inspect("SELECT base_token,generation,revision,root_ordinal,"
                            "typeof(pending_revision),main_ms,grace_ms "
                            "FROM subathon_clock_checkpoint") ==
                    SqlRows{{token, g + 1, r + 1, 0, QString("null"), after.main, after.grace}},
                ask.operation + ": the checkpoint");
        return ask;
    }
    // A's USE becomes the six older entries of the owner and one entry for each closed interval of
    // timer.adjust.
    void grant(const std::vector<std::pair<int, int>> &intervals) {
        c.work([&](auto &s) {
            const auto trust = combined_permission_graph_trust();
            SqlitePermissionGraphUnit unit(s, "I", trust);
            auto use = std::get<StoredPermissionGraph>(unit.load()).use;
            auto &entries =
                std::ranges::find(use.accounts, "A", &core::PermissionEditableAccount::account)
                    ->individual_entries;
            std::erase_if(entries, [](const auto &e) { return e.operation == "timer.adjust"; });
            require(entries.size() == 6, "the older entries");
            for (const auto &[low, high] : intervals)
                entries.push_back(
                    {core::PermissionOrigin::individual,
                     "from-" + std::to_string(low),
                     {},
                     "timer.adjust",
                     core::PermissionEffect::allow,
                     "1",
                     {{"timer", core::PermissionResourceMode::allowed_set, {"main"}}},
                     {{"adjustment", "ms", core::PermissionQuantityMode::closed_interval,
                       core::PermissionRational{std::to_string(low), "1"},
                       core::PermissionRational{std::to_string(high), "1"}}}});
            require(unit.replace_use(std::uint64_t(graph), use) == PermissionGraphWrite::staged,
                    "replace USE");
        });
        ++graph;
    }
    void close() {
        c.rules.reset();
        c.r.stop();
    }
};

inline void C01() {
    Case k(fileFor(80000));
    const auto initial = k.revision();
    require(k.c.r.fire({5000, 6000}), "heartbeat");
    k.c.r.now = {5010, 6010};
    k.accept({5, "one", {}, {}, initial}, {74990}, {74995}, "000000", {5, 5, 0, 0, 0, 0},
             {{5000, 6000, false}, {10, 6010, false}});
    require(k.root == 2 &&
                k.c.r.inspect("SELECT generation FROM subathon_clock_checkpoint") == SqlRows{{3}},
            "root 2 and generation 3");
    require(k.c.r.call(Route::state) == state("active", "main", 74995, 120000, "[]", 6010) &&
                k.c.r.fire({10010, 11010}) &&
                k.c.r.call(Route::state) == state("active", "main", 69995, 120000, "[]", 11010),
            "the clock goes on from the correction");
}
inline void C02() {
    Case k(fileFor(100));
    const Timer grace{0, 120000, 50, 1}, paid{0, 120000, 0, 1};
    k.accept({-150, "one", carry}, {100}, grace, "00020001", {-150, -100, 0, 50, 0, 0});
    k.accept({50, "two"}, grace, paid, "0000", {50, 0, 50, 0, 0, 0});
    k.accept({8, "three"}, paid, {8}, "0000", {8, 8, 0, 0, 0, 0});
}
inline void C03() {
    Case k(fileFor(100));
    const auto old = k.revision();
    k.c.manual(true);
    k.mask = 1;
    k.c.r.now = {10, 1010};
    k.quiet({-150, "one", stop, {}, old}, "revision_conflict");
    k.accept({-150, "one", stop}, {100}, {0, 120000, 0, 1}, "00020001", {-150, -100, 0, 0, 0, -50},
             {{10, 1010, true}});
    require(k.c.r.call(Route::state) == state("active", "grace", 0, 120000, R"(["manual"])", 1010),
            "still paused");
}
inline void C04() {
    Case k(fileFor(80000, true));
    std::set<std::string> issued;
    const auto count = [&] { issued.insert(k.revision()); };
    k.accept({2000, "one"}, {80000}, {82000}, "0000", {2000, 2000, 0, 0, 0, 0});
    count();
    const auto capped = k.accept({8, "two", {}, std::string(256, 'r')}, {82000}, {82000}, "0000",
                                 {8, 0, 0, 0, 8, 0});
    count();
    k.accept({0, "three"}, {82000}, {82000}, "0000", {0, 0, 0, 0, 0, 0});
    count();
    k.accept({-10, "four", review}, {82000}, {81990}, "0000", {-10, -10, 0, 0, 0, 0});
    count();
    require(issued.size() == 4, "four distinct revisions");
    k.c.reopen();
    k.quiet(capped, text("accepted", {8, 0, 0, 0, 8, 0}));
    require(k.c.r.count("subathon_timer_adjustments") == 4 && k.c.follows(81990), "four records");
}
inline void C05() {
    Case k(fileFor(100));
    const Six one{-1, -1, 0, 0, 0, 0};
    const auto absent = k.accept({-1, "one", stop}, {100}, {99}, "0000", one);
    for (int change = 0; change < 4; ++change) {
        auto other = absent;
        if (change == 0)
            other.ms = -2;
        else if (change == 1)
            other.policy = carry;
        else if (change == 2)
            other.revision = k.revision();
        else
            other.reason = "";
        k.quiet(other, "conflict");
    }
    const auto empty = k.accept({-1, "two", stop, ""}, {99}, {98}, "0000", one);
    const auto bytes =
        k.accept({-1, "three", stop, std::string("\0\xff", 2)}, {98}, {97}, "0000", one);
    for (const auto &ask : {absent, empty, bytes})
        k.quiet(ask, text("accepted", one));
}
inline void C06() {
    Case k(fileFor(100));
    const auto shared = k.revision();
    k.accept({4, "one", {}, {}, shared}, {100}, {104}, "0000", {4, 4, 0, 0, 0, 0});
    k.quiet({3, "two", {}, {}, shared}, "revision_conflict");
    k.accept({3, "two"}, {104}, {107}, "0000", {3, 3, 0, 0, 0, 0});
}
inline void C07() {
    Case k(fileFor(81998, true));
    k.grant({{8, 8}, {2, 2}});
    k.quiet({8, "one"}, "forbidden");
    k.grant({{2, 8}});
    const auto one = k.accept({8, "one"}, {81998}, {82000}, "0000", {8, 2, 0, 0, 6, 0});
    k.grant({{8, 8}});
    k.quiet(one, "forbidden");
}
inline void C08() {
    Case k(fileFor(100));
    const auto one = k.accept({1, "one"}, {100}, {101}, "0000", {1, 1, 0, 0, 0, 0});
    k.grant({});
    auto changed = one, other = one;
    changed.ms = 2;
    other.account = 'B';
    for (const auto &ask : {one, changed, Ask{1, "two"}, other})
        k.quiet(ask, "forbidden");
    k.c.r.session_clock.now = 86401001; // the session ends at 86401000
    k.quiet(one, "unauthenticated");
    require(k.c.follows(101) &&
                k.c.r.inspect("SELECT permission_revision,(SELECT revision FROM "
                              "subathon_permission_head) FROM "
                              "subathon_timer_adjustments") == SqlRows{{be64(4), be64(5)}},
            "one record at graph 4");
}
inline void C09() {
    Case k(fileFor(100));
    Ask one{7, "one"};
    one.revision = k.revision();
    require(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                *k.c.r.writer, subathon::server::testing::WorkControlFault::lose_next_commit_ack) ==
                StorageError::none,
            "the next COMMIT answer is lost");
    k.expect(one, "outcome_unknown");
    k.close();
    k.c.r.db = restart_store::copy(k.c.r.db); // the old path stays latched in this process
    k.c.launch();
    const Six seven{7, 7, 0, 0, 0, 0};
    k.keep(one, {100}, {107}, "0000", seven, 2);
    k.quiet(one, text("accepted", seven));
    require(k.c.follows(107), "applied once");
}
inline void run(const QString &connection, const QString &sql) {
    QSqlQuery query(QSqlDatabase::database(connection, false));
    require(query.exec(sql), "fixture SQL: " + query.lastError().text().toStdString());
}
inline void C10() {
    Case k(fileFor(100));
    // Only on the connection of this writer, while it is the only one.
    const auto open = QSqlDatabase::connectionNames();
    require(open.size() == 1, "one connection");
    run(open[0], "CREATE TEMP TRIGGER lose BEFORE INSERT ON main.subathon_timer_adjustments "
                 "BEGIN SELECT RAISE(ABORT,'C10'); END");
    k.quiet({7, "one"}, "unavailable");
    run(open[0], "DROP TRIGGER temp.lose");
    k.accept({7, "one"}, {100}, {107}, "0000", {7, 7, 0, 0, 0, 0});
}
inline void C11() {
    Case k(fileFor(100));
    const auto one = k.accept({7, "one"}, {100}, {107}, "0000", {7, 7, 0, 0, 0, 0});
    k.close();
    const auto sound = k.c.r.db;
    // The last two take the record away from its timer: under another reference, and lost.
    for (const QString damage :
         {"main_adjustment_ms=-7", "cap_limited_ms=1", "main_ms_after=108", "root_revision=1",
          "revision_after=zeroblob(33)", "transitions=X'0001'", "timer_ref=X'74'", "lost"}) {
        const bool lost = damage == "lost";
        k.c.r.db = sound + '-' + damage.section('=', 0, 0);
        require(QFile::copy(sound, k.c.r.db), "disposable copy");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "damage");
            db.setDatabaseName(k.c.r.db);
            require(db.open(), "open the copy");
        }
        run("damage",
            QString("DROP TRIGGER subathon_timer_adjustments_no_") + (lost ? "delete" : "update"));
        run("damage", lost ? QString("DELETE FROM subathon_timer_adjustments")
                           : "UPDATE subathon_timer_adjustments SET " + damage);
        run("damage", QString::fromUtf8(timer_adjustments_v37::statements[lost ? 3 : 2]));
        QSqlDatabase::database("damage", false).close();
        QSqlDatabase::removeDatabase("damage");
        k.c.launch();
        k.quiet(one, "unavailable");
        const auto two = "two after " + damage.toStdString();
        k.quiet({1, two, {}, {}, one.revision}, "unavailable"); // as before any correction
        k.quiet({1, two}, "unavailable");
        require(k.c.follows(107), damage.toStdString() + ": Main stays");
        k.close();
    }
}
inline void C12() {
    const Six one{1, 0, 0, 0, 0, 1};
    const auto finished = text("prerequisite_not_ready/finished_policy", one);
    {
        Case k(fileFor(100), false);
        k.quiet({1, "one"}, text("prerequisite_not_ready/first_start_absolute_main", one));
    }
    {
        Case k(edit(fileFor(100), R"("end_mode": "grace")", R"("end_mode": "immediate")"));
        k.accept({-100, "one", stop}, {100}, {0, 120000, 0, 0, 2}, "00020005",
                 {-100, -100, 0, 0, 0, 0});
        k.quiet({1, "two"}, finished);
    }
    Case k(edit(fileFor(100), R"("hard_end_utc_ms": null)", R"("hard_end_utc_ms": 1000)"), false);
    k.c.r.now = {0, 999};
    k.c.begin();
    k.timer.life = 1;
    k.c.manual(true);
    k.mask = 1;
    k.c.r.now = {1, 1000};
    k.quiet({1, "one"}, finished);
}
inline void C13() {
    Case k(fileFor(100));
    const Six all{-101, 0, 0, 0, 0, -101};
    k.quiet({-101, "one"}, text("policy_not_ready", all));
    k.quiet({-101, "one", review}, text("timer_review_required", all));
    k.quiet({1, "one", stop}, "invalid_command");
    require(k.c.follows(100), "Main stays");
}
inline void C14() {
    using Range = std::numeric_limits<qint64>;
    Case k(fileFor(1));
    k.accept({Range::min(), "one", carry}, {1}, {0, 120000, Range::max(), 1}, "00020001",
             {Range::min(), -1, 0, Range::max(), 0, 0});
    k.quiet({-1, "two", carry}, text("numeric_overflow_review", {-1, 0, 0, 0, 0, -1}));
}
inline void C15() {
    Case k(fileFor(80000));
    const auto earlier = k.revision();
    Cheer lane(k.c);
    lane.ready();
    k.c.enter();
    require(k.c.turn(Outcome::committed) && k.c.follows(85000), "the Cheer is credited");
    k.accept({5, "one", {}, {}, earlier}, {85000}, {85005}, "0000", {5, 5, 0, 0, 0, 0});
}
} // namespace api009a4::correction
