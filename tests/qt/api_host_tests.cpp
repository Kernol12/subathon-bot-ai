// SPDX-License-Identifier: GPL-3.0-or-later
#include "support/api_host_fixture.hpp"
#include <cstdio>
#include <limits>

using namespace api_host_fixture;
using K = hooks::EventKind;
namespace {
// API-027 r3 profile: handoff 5 ms (deadline 5,000,000 ns), reply limit 4,
// response capacity 12 and 3 slots unless a row overrides them.
std::function<void(host::Options &)> lease_profile(std::uint64_t capacity = 12,
                                                   std::uint64_t slot_count = 3,
                                                   std::uint64_t associations = 128,
                                                   std::uint64_t per_peer = 8) {
    return [=](host::Options &o) {
        o.limits.handoff_ms = 5;
        o.limits.response_bytes = 4;
        o.limits.response_capacity = capacity;
        o.limits.response_slots = slot_count;
        o.limits.associations = associations;
        o.limits.per_peer = per_peer;
        o.auth.requests = std::min(o.auth.requests, o.limits.associations); // R6, 600.18
    };
}
// Literal response tuple (capacity, copies, metadata) from the contract ledger.
void response_tuple(const host::Inspection &s, std::uint64_t capacity, std::uint64_t copies,
                    std::uint64_t metadata, const char *where) {
    require(s.response.capacity == capacity && s.response.copies == copies &&
                s.response.metadata == metadata,
            where);
}
// Literal (global count, association charge); peer counts are not inspectable.
void association_ledger(const host::Inspection &s, std::uint64_t count, std::uint64_t charge,
                        const char *where) {
    require(s.associations == count && s.association_charge == charge, where);
}
// Admit installation command `id` on `p`, wait for its n-th retained IO handoff and
// for the completing Qt turn to settle input, queued diagnostics and accepted units.
void retain_reply(Rig &r, const host::PeerLease &p, std::string_view id, unsigned n) {
    success(r.submit(p, id), "Admit installation command");
    r.completed(n);
    require(QTest::qWaitFor([&] { return r.transport->handoffs == n; }, wait_ms),
            "Reply lease retained on IO");
    require(QTest::qWaitFor(
                [&] {
                    const auto s = r.instance->inspect();
                    return s.input.capacity == 0 && s.input.copies == 0 && s.input.metadata == 0 &&
                           s.queued_diagnostics == 0 && s.accepted_units == 0;
                },
                wait_ms),
            "Completing Qt turn settles input and units");
}
// Input tuple, queued diagnostics and accepted units stay settled after the work ended.
void require_settled(const host::Inspection &s, const char *where) {
    require(s.input.capacity == 0 && s.input.copies == 0 && s.input.metadata == 0 &&
                s.queued_diagnostics == 0 && s.accepted_units == 0,
            where);
}
// Starting state after one retained 4-byte original A on a connected peer.
void require_single_original(const Rig &r) {
    const auto s = r.instance->inspect();
    response_tuple(s, 4, 1, 128, "Original A tuple (4,1,128)");
    require(s.response.peak_charge == 132, "Original A peak 132");
    association_ledger(s, 1, 512, "A association (1,512)");
    require(s.control_charge == 1024, "Connected peer control reserve");
}
// Borrowed view of a retained installation reply: route, correlation and payload.
void require_reply_view(const host::CommandView &v, char correlation) {
    const auto done = bytes("done");
    require(v.route == host::RouteId::installation, "Installation route");
    require(v.correlation.size() == 1 && v.correlation[0] == std::byte(correlation),
            "Original correlation");
    require(std::equal(v.bytes.begin(), v.bytes.end(), done.begin(), done.end()),
            "Reply payload done");
}
// A test harness failure carries no ledger verdict. Test threads may still borrow
// locals, so the process ends instead of unwinding; the external watchdog remains
// the cleanup backstop.
[[noreturn]] void harness_failure(const char *what, unsigned first, unsigned second) {
    std::fprintf(stderr, "API027-HARNESS %s first=%u second=%u\n", what, first, second);
    std::fflush(stderr);
    std::terminate();
}
// Completion signals published by the two release threads.
struct ReleaseSignals {
    bool first = false, second = false;
};
// Destroys two separately owned leases on two test threads started from one gate
// (98A). Readiness at the gate and destructor completion are each bounded by the
// fixture wait, anchored before its phase: readiness before the threads start and
// completion before the gate opens. A signal counts only when the clock, sampled
// after the signal was observed, is still before the deadline; a ready future seen
// at or after it is a harness failure. Each completion signal is published only
// after that destructor returned. Both threads are joined before the ledger is
// inspected.
ReleaseSignals release_concurrently(std::optional<host::ResponseLease> &first,
                                    std::optional<host::ResponseLease> &second) {
    using clock = std::chrono::steady_clock;
    const auto bound = std::chrono::milliseconds(wait_ms);
    std::atomic<bool> first_ready{false}, second_ready{false}, open{false};
    std::promise<void> first_done, second_done;
    auto first_signal = first_done.get_future(), second_signal = second_done.get_future();
    const auto release = [&](std::optional<host::ResponseLease> &owner, std::atomic<bool> &ready,
                             std::promise<void> &done) {
        ready.store(true, std::memory_order_release);
        while (!open.load(std::memory_order_acquire))
            std::this_thread::yield();
        owner.reset();
        done.set_value();
    };
    const auto ready_by = clock::now() + bound;
    std::thread one(release, std::ref(first), std::ref(first_ready), std::ref(first_done));
    std::thread two(release, std::ref(second), std::ref(second_ready), std::ref(second_done));
    for (;;) {
        const bool one_ready = first_ready.load(std::memory_order_acquire);
        const bool two_ready = second_ready.load(std::memory_order_acquire);
        if (clock::now() >= ready_by)
            harness_failure("missing gate readiness", one_ready, two_ready);
        if (one_ready && two_ready)
            break;
        std::this_thread::yield();
    }
    const auto done_by = clock::now() + bound;
    open.store(true, std::memory_order_release);
    ReleaseSignals out;
    out.first = first_signal.wait_until(done_by) == std::future_status::ready;
    out.second = second_signal.wait_until(done_by) == std::future_status::ready;
    // wait_until reports an already-ready future as ready after the deadline.
    if (clock::now() >= done_by || !out.first || !out.second)
        harness_failure("missing completion signal", out.first, out.second);
    one.join();
    two.join();
    return out;
}
// Bounded Qt owner checkpoint: a queued marker posted on this (Qt owner) thread after
// the release. Reaching it shows the owner loop delivered events posted before it;
// it is delivery progress only. Release wake posting/coalescing is source evidence.
void owner_turn() {
    QObject context; // destroying it cancels a marker still queued after a timeout
    bool reached = false;
    QMetaObject::invokeMethod(&context, [&] { reached = true; }, Qt::QueuedConnection);
    require(QTest::qWaitFor([&] { return reached; }, wait_ms), "Bounded Qt owner turn");
}
// Pre-assertion ledger record for a concurrent trial, taken on Qt after both joins.
host::Inspection record_ledger(const Rig &r, const char *row, int trial, ReleaseSignals done) {
    const auto s = r.instance->inspect();
    std::fprintf(stderr,
                 "API027-LEDGER row=%s trial=%02d first_signal=%d second_signal=%d "
                 "response=(%llu,%llu,%llu) associations=%llu association_charge=%llu\n",
                 row, trial, done.first, done.second,
                 static_cast<unsigned long long>(s.response.capacity),
                 static_cast<unsigned long long>(s.response.copies),
                 static_cast<unsigned long long>(s.response.metadata),
                 static_cast<unsigned long long>(s.associations),
                 static_cast<unsigned long long>(s.association_charge));
    std::fflush(stderr);
    return s;
}
void trial_rows() {
    QTest::addColumn<int>("trial");
    for (int n = 1; n <= 32; ++n)
        QTest::newRow(qPrintable(QString::asprintf("trial%02d", n))) << n;
}
} // namespace
class ApiHostTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void ordinary_current_catalog_activation_HL06() {
        scenario([] {
            Rig r;
            const auto before = r.store.sessions();
            const auto history = r.store.history();
            const auto schema = r.store.catalog();
            require(!history.isEmpty() && history.back()[0].toInt() == 10,
                    "Literal current catalog head10");
            r.start();
            auto p = r.peer();
            success(r.submit(p), "Admit real work");
            r.completed();
            const auto w = r.log->last(K::writer_completed).work;
            require(w && w->transaction == TransactionOutcome::committed &&
                        w->error == WorkError::none && w->has_value && w->ticket_revoked,
                    "Actual matched completion, ticket already revoked");
            require(r.log->position(K::inspection_completed) <
                            r.log->position(K::installation_read_completed) &&
                        r.log->position(K::installation_read_completed) <
                            r.log->position(K::activated),
                    "Actual startup chain order");
            require(r.store.facts() == SqlRows{{QString("49"), QString("45"), QString("4A")}},
                    "No startup epoch rotation");
            require(r.store.sessions() == before,
                    "All session bindings/digest/state/times unchanged");
            require(r.store.history() == history && r.store.catalog() == schema,
                    "Activation never advances or changes schema");
            require(QTest::qWaitFor([&] { return r.transport->takes == 1; }, wait_ms),
                    "One nonsecret reply after actual activation");
            r.stop();
        });
    }
    void activation_refusal_data() {
        QTest::addColumn<QString>("store");
        for (auto s : {"fresh", "old", "previous_head", "future", "wrong", "malformed_catalog",
                       "missing", "malformed", "wrong_selector"})
            QTest::newRow(s) << QString(s);
    }
    void activation_refusal() {
        QFETCH(QString, store);
        scenario([&] {
            Rig r(store.toStdString());
            account_sessions_fixture::Observer reader(r.store.path);
            const auto schema =
                reader.rows("SELECT type,name,tbl_name,sql FROM sqlite_schema ORDER BY type,name");
            const auto history =
                store == "fresh"
                    ? SqlRows{}
                    : reader.rows("SELECT * FROM subathon_migration_history ORDER BY version");
            const auto facts_before =
                (store == "fresh" || store == "old") ? SqlRows{} : r.store.facts();
            const auto sessions_before =
                (store == "fresh" || store == "old") ? SqlRows{} : r.store.sessions();
            r.start(false);
            r.refused_activation();
            auto p = r.peer();
            // Diagnostic success proves listener serving despite refused activation.
            success(r.submit(p, "D", host::RouteId::diagnostic), "Diagnostic admission");
            require(QTest::qWaitFor([&] { return r.transport->takes.load() == 1; }, wait_ms),
                    "Diagnostic before activation");
            require(!r.instance->inspect().storage_active && r.dispatch->diagnostics == 1 &&
                        r.dispatch->executions == 0,
                    "Diagnostics need no source/UTC");
            const auto protected_admission = r.submit(p, "P");
            if (std::holds_alternative<host::Admitted>(protected_admission)) {
                require(QTest::qWaitFor([&] { return r.instance->inspect().associations == 0; },
                                        wait_ms),
                        "Refused work settles");
            } else
                failure(protected_admission, host::Failure::unavailable);
            require(r.dispatch->executions == 0, "Protected entry refused");
            require(reader.rows(
                        "SELECT type,name,tbl_name,sql FROM sqlite_schema ORDER BY type,name") ==
                        schema,
                    "No DDL/setup/repair");
            if (store != "fresh")
                require(reader.rows("SELECT * FROM subathon_migration_history ORDER BY version") ==
                            history,
                        "No advance/truncate");
            if (store != "fresh" && store != "old") {
                require(r.store.facts() == facts_before && r.store.sessions() == sessions_before,
                        "Refusal never rotates epochs or changes sessions");
            }
            r.stop();
        });
    }
    void global_association_limit_HL01_data() {
        QTest::addColumn<int>("cap");
        QTest::newRow("reduced2") << 2;
        QTest::newRow("reference128") << 128;
    }
    void global_association_limit_HL01() {
        QFETCH(int, cap);
        scenario([&] {
            Rig r("current", [&](auto &o) {
                o.limits.associations = cap;
                o.limits.per_peer = std::min(cap, 8);
                o.auth.requests = std::min(o.auth.requests, o.limits.associations); // R6, 600.18
            });
            r.start();
            std::vector<host::PeerLease> peers;
            // A owns just one; B and later peers retain all other reservations.
            for (int n = 0; n < 1 + (cap - 1 + 7) / 8; ++n)
                peers.push_back(r.peer());
            auto spare = r.peer(); // no per-peer saturation can explain the global refusal
            for (int n = 0; n < cap; ++n)
                success(r.submit(peers[n == 0 ? 0 : 1 + (n - 1) / 8], std::string(1, char(n + 1))),
                        "Fill global capacity");
            const auto before = r.instance->inspect();
            failure(r.submit(spare, "overflow"), host::Failure::resource_limit);
            const auto after = r.instance->inspect();
            require(after.associations == std::uint64_t(cap) &&
                        after.input.capacity == before.input.capacity &&
                        after.input.copies == before.input.copies && r.dispatch->executions == 0,
                    "Refuse before copy/body");
            r.disconnect(peers[0]);
            r.disconnect(peers[0]);
            const auto released = r.instance->inspect();
            require(released.associations == std::uint64_t(cap - 1) &&
                        released.input.capacity + 4 == before.input.capacity &&
                        released.input.copies + 1 == before.input.copies &&
                        r.dispatch->executions == 0,
                    "Only A released once; B remains outstanding before owner dispatch");
            success(r.submit(spare, "D"), "D eligible with B still outstanding");
            require(r.instance->inspect().associations == std::uint64_t(cap),
                    "D reuses exactly A's slot");
            r.completed(cap);
            r.stop();
        });
    }
    void per_peer_limit_HL02_data() {
        QTest::addColumn<int>("cap");
        QTest::newRow("reduced2") << 2;
        QTest::newRow("reference8") << 8;
    }
    void per_peer_limit_HL02() {
        QFETCH(int, cap);
        scenario([&] {
            Rig r("current", [&](auto &o) {
                o.limits.per_peer = cap;
                o.limits.associations = cap + 2;
                o.auth.requests = std::min(o.auth.requests, o.limits.associations); // R6, 600.18
            });
            r.start();
            auto p = r.peer();
            auto q = r.peer();
            for (int i = 0; i < cap; ++i)
                success(r.submit(p, std::string(1, char(i + 1))), "P admitted");
            failure(r.submit(p, "overflow"), host::Failure::resource_limit);
            success(r.submit(q, "Q"), "Other peer eligible");
            require(r.instance->inspect().associations == std::uint64_t(cap + 1),
                    "Per-peer does not consume Q");
            r.disconnect(p);
            r.disconnect(p);
            r.completed();
            require(r.dispatch->executions == 1, "Only Q body enters");
            r.stop();
        });
    }
    void elapsed_queue_equality_HL03_HL15_data() {
        QTest::addColumn<qulonglong>("start");
        QTest::addColumn<qulonglong>("entry");
        QTest::addColumn<bool>("eligible");
        QTest::newRow("4999") << qulonglong(0) << qulonglong(4999000000) << true;
        QTest::newRow("5000") << qulonglong(0) << qulonglong(5000000000) << false;
        QTest::newRow("5001") << qulonglong(0) << qulonglong(5001000000) << false;
        QTest::newRow("5999") << qulonglong(1000000000) << qulonglong(5999000000) << true;
        QTest::newRow("6000") << qulonglong(1000000000) << qulonglong(6000000000) << false;
        QTest::newRow("6001") << qulonglong(1000000000) << qulonglong(6001000000) << false;
    }
    void elapsed_queue_equality_HL03_HL15() {
        QFETCH(qulonglong, start);
        QFETCH(qulonglong, entry);
        QFETCH(bool, eligible);
        scenario([&] {
            Rig r;
            r.elapsed->now = start;
            r.start();
            auto p = r.peer();
            success(r.submit(p), "Queued");
            require(r.dispatch->executions == 0, "No domain work during queue wait");
            r.elapsed->now = entry;
            if (eligible)
                r.completed();
            else {
                require(QTest::qWaitFor([&] { return r.instance->inspect().associations == 0; },
                                        wait_ms),
                        "Expired wrapper settles");
                require(r.dispatch->executions == 0 && r.log->count(K::writer_completed) == 0,
                        "Equality no body/BEGIN/sample");
                require(r.log->count(K::writer_completed) == 0 &&
                            r.log->count(K::unit_entered) == 0,
                        "Expired command submits no unit or fabricated writer result");
            }
            r.stop();
        });
    }
    void disconnect_before_entry_HL04() {
        scenario([] {
            Rig r;
            r.start();
            auto p = r.peer();
            success(r.submit(p), "Queued");
            r.disconnect(p);
            require(
                QTest::qWaitFor([&] { return r.instance->inspect().associations == 0; }, wait_ms),
                "Cancelled completion");
            require(r.dispatch->executions == 0 && r.log->count(K::writer_completed) == 0,
                    "Disconnect wins");
            r.stop();
        });
    }
    void disconnect_after_commit_HL04_HL13() {
        scenario([] {
            Rig r;
            r.start();
            auto p = r.peer();
            r.log->set_observer([&](const auto &e) {
                if (e.kind == K::writer_completed)
                    r.disconnect(p);
            });
            success(r.submit(p), "Queued");
            require(
                QTest::qWaitFor([&] { return r.log->count(K::writer_completed) == 1; }, wait_ms),
                "Actual completion");
            const auto w = r.log->last(K::writer_completed).work;
            require(w && w->transaction == TransactionOutcome::committed &&
                        w->error == WorkError::none,
                    "Disconnect never undoes COMMIT");
            require(r.transport->handoffs == 0 && r.dispatch->executions == 1,
                    "No replay or response revival");
            r.stop();
        });
    }

    void commit_then_throw_HL07() {
        scenario([] {
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->body = [](auto context) -> QVariant {
                const auto t = context.begin();
                t.commit();
                throw std::runtime_error("after commit");
            };
            r.dispatch->completion = [](auto &command, const auto &result) {
                require(result.transaction == TransactionOutcome::committed &&
                            result.error == WorkError::work_exception && !result.value,
                        "Supplied completion receives committed/work_exception/no-value unchanged");
                success(command.finish(), "No reply after abnormal commit");
            };
            success(r.submit(p), "Admit");
            require(
                QTest::qWaitFor([&] { return r.log->count(K::writer_completed) == 1; }, wait_ms),
                "Completion");
            const auto w = r.log->last(K::writer_completed).work;
            require(w && w->transaction == TransactionOutcome::committed &&
                        w->error == WorkError::work_exception && !w->has_value,
                    "Committed exception unchanged");
            require(r.transport->handoffs == 0, "No normal envelope reconstructed");
            r.stop();
        });
    }

    void lost_ack_and_fail_closed_fifo_HL07_HL14() {
        scenario([] {
            unsigned accepted = 0, completed = 0;
            Rig r;
            r.start();
            auto p = r.peer();
            success(
                hooks::HostAccess::inject_next_control_ack_loss(
                    *r.instance, subathon::server::testing::WorkControlFault::lose_next_commit_ack),
                "Actual writer fault");
            r.dispatch->execution = [&](auto &command, auto) {
                for (unsigned i = 0; i != 3; ++i) {
                    admitted(command.forward(
                        [&](auto context) {
                            require(accepted == 3, "All three admissions precede first body");
                            return read_installation(context);
                        },
                        [&](auto result) {
                            require(accepted == 3, "Execute prequeued three actual admissions");
                            const auto events = r.log->matching(K::writer_completed);
                            require(events.size() == completed + 1,
                                    "Actual observation precedes callback");
                            require(events.back().work && events.back().work->ticket_revoked &&
                                        events.back().work->transaction == result.transaction &&
                                        events.back().work->error == result.error &&
                                        events.back().work->has_value == result.value.has_value(),
                                    "Unchanged actual writer result after ticket revocation");
                            if (++completed == 3)
                                failure(r.dispatch->command->finish(reply("done")),
                                        host::Failure::invalid_completion);
                        }));
                    ++accepted;
                }
            };
            success(r.submit(p, "1"), "One command, three units");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return completed == 3;
                        },
                        wait_ms),
                    "Drain all");
            const auto results = r.log->matching(K::writer_completed);
            require(results[0].work->transaction == TransactionOutcome::outcome_unknown &&
                        results[0].work->error == WorkError::uncertain_outcome,
                    "Lost commit ack");
            for (unsigned i = 1; i != 3; ++i)
                require(results[i].work->transaction == TransactionOutcome::not_started &&
                            results[i].work->error == WorkError::writer_unavailable &&
                            !results[i].work->has_value,
                        "Actual fail-closed FIFO");
            require(r.dispatch->executions == 1 && r.transport->handoffs == 0 &&
                        !r.instance->inspect().storage_active,
                    "No replay/reply or active storage");
            r.stop();
            for (const auto &e : results)
                require(e.ordinal < r.log->last(K::writer_ack).ordinal,
                        "Completion before writer ack");
        });
    }

    void stop_fifo_truth_HL14() {
        scenario([] {
            Rig r;
            r.start();
            auto p = r.peer();
            r.log->set_observer([&](const auto &e) {
                if (e.kind == K::writer_completed)
                    r.instance->request_stop();
            });
            success(r.submit(p, "1"), "W1");
            success(r.submit(p, "2"), "W2");
            success(r.submit(p, "3"), "W3");
            require(r.log->count(K::stop_consumed) == 0,
                    "All three actual ingress admissions precede stop");
            require(
                QTest::qWaitFor([&] { return r.instance->inspect().state == host::State::stopped; },
                                wait_ms),
                "Shutdown");
            const auto cancelled = r.log->matching(K::command_cancelled);
            const auto admissions = r.log->matching(K::command_admitted);
            require(admissions.size() == 3 && cancelled.size() == 2 &&
                        r.dispatch->executions == 1 && r.log->count(K::writer_completed) == 1 &&
                        r.log->count(K::unit_entered) == 1,
                    "Only W1 enters; waiting commands have no writer item");
            require(r.log->last(K::writer_completed).work->transaction ==
                        TransactionOutcome::committed,
                    "W1 truth");
            const auto stop = r.log->last(K::stop_consumed).ordinal;
            // Each command's owner admission observation precedes its cancellation.
            // Ingress was synchronously accepted for all three before Qt was pumped.
            // Actual W3 ingress admission was acknowledged above before stop;
            // no ordering of its queued Qt observation against A dispatch is assumed.
            for (const auto &e : cancelled)
                require(stop < e.ordinal && !e.work,
                        "Stop before cancellation, no fake SQL result");
            require(r.log->last(K::writer_completed).ordinal < r.log->last(K::writer_ack).ordinal &&
                        stop < r.log->last(K::writer_ack).ordinal,
                    "Drain and stop before writer ack");
            r.stop();
        });
    }

    void busy_begin_is_actual_failure() {
        scenario([] {
            Rig r;
            r.start();
            account_sessions_fixture::Observer lock(r.store.path);
            (void)lock.rows("BEGIN IMMEDIATE");
            auto p = r.peer();
            r.dispatch->completion = [](auto &command, const auto &) {
                success(command.finish(reply("deny")), "Busy BEGIN permits a refusal reply");
            };
            success(r.submit(p), "Admitted while external lock held");
            require(
                QTest::qWaitFor([&] { return r.log->count(K::writer_completed) == 1; }, wait_ms),
                "Busy completion while lock stays held");
            const auto w = r.log->last(K::writer_completed).work;
            require(w && w->transaction == TransactionOutcome::not_started &&
                        w->error == WorkError::busy && !w->has_value,
                    "BEGIN throws SqliteWorkFailure(busy), not generic exception");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.transport->takes == 1;
                        },
                        wait_ms),
                    "Supplied busy-BEGIN reply handed off while lock remains held");
            (void)lock.rows("ROLLBACK");
            require(r.dispatch->executions == 1 && r.dispatch->completions == 1 &&
                        r.log->count(K::writer_completed) == 1 &&
                        r.log->count(K::local_handoff) == 1 && r.transport->handoffs == 1,
                    "One actual refusal reply and no implicit replay");
            r.stop();
        });
    }
    void diagnostic_still_queued_at_stop_HL17_HL12() {
        scenario([] {
            Rig r("future");
            r.start(false);
            r.refused_activation();
            auto p = r.peer();
            success(r.submit(p, "D", host::RouteId::diagnostic), "Diagnostic queued");
            require(r.instance->inspect().queued_diagnostics == 1 && r.dispatch->diagnostics == 0,
                    "Observe actual queued dependency before ANY event pumping");
            r.instance->request_stop();
            r.stop();
            require(r.dispatch->diagnostics == 0 && r.transport->handoffs == 0 &&
                        r.log->count(K::diagnostic_cancelled) == 1,
                    "Stop cancels data-only callback");
            require(r.log->count(K::unit_entered) == 0 && r.log->count(K::writer_completed) == 0,
                    "Diagnostic invents no writer result");
        });
    }
    void credentials_and_accounts_refuse_absent_sources_HL17() {
        scenario([] {
            Rig r;
            r.start();
            auto p = r.peer();
            for (auto route : {host::RouteId::credential, host::RouteId::account}) {
                auto result = r.submit(p, route == host::RouteId::credential ? "C" : "A", route);
                if (std::holds_alternative<host::Admitted>(result))
                    require(QTest::qWaitFor([&] { return r.instance->inspect().associations == 0; },
                                            wait_ms),
                            "Unavailable source settles");
                else
                    failure(result, host::Failure::unavailable);
            }
            require(r.dispatch->executions == 0 && r.transport->handoffs == 0,
                    "No invented account/UTC/authentication");
            r.stop();
        });
    }
    void input_capacity_metadata_and_move() {
        scenario([] {
            Rig r("current", [](auto &o) {
                o.limits.envelope_bytes = 4;
                o.limits.input_capacity = 8;
                o.limits.input_slots = 2;
            });
            r.start();
            auto p = r.peer();
            auto q = r.peer();
            success(r.submit(p, "A"), "4 fits");
            success(r.submit(q, "B"), "Second4 fits");
            auto s = r.instance->inspect();
            require(s.input.capacity == 8 && s.input.copies == 2 && s.input.metadata == 256 &&
                        s.input.peak_charge == 264,
                    "Capacity+128 per copy");
            failure(r.submit(p, "C", host::RouteId::installation, "x"),
                    host::Failure::resource_limit);
            failure(r.submit(p, "E", host::RouteId::installation, "12345"),
                    host::Failure::resource_limit);
            require(r.instance->inspect().input.peak_charge == 264, "No refusal copy");
            r.disconnect(p);
            s = r.instance->inspect();
            require(s.input.capacity == 4 && s.input.copies == 1 && s.input.metadata == 128,
                    "Release A once leaves charge132");
            success(r.submit(q, "D"), "Another4 eligible after release");
            r.stop();
        });
    }
    void copy_slots_exhaust_even_with_payload_capacity() {
        scenario([] {
            Rig r("current", [](auto &o) {
                o.limits.envelope_bytes = 4;
                o.limits.input_capacity = 12;
                o.limits.input_slots = 2;
            });
            r.start();
            auto p = r.peer();
            success(r.submit(p, "A"), "First4");
            success(r.submit(p, "B"), "Second4");
            failure(r.submit(p, "C", host::RouteId::installation, "x"),
                    host::Failure::resource_limit);
            require(r.instance->inspect().input.peak_charge == 264,
                    "Two slots independent of remaining bytes");
            r.stop();
        });
    }
    void response_copy_move_release_and_expiry() {
        scenario([] {
            Rig r("current", [](auto &o) {
                o.limits.response_bytes = 4;
                o.limits.response_capacity = 8;
                o.limits.response_slots = 2;
                o.limits.handoff_ms = 5;
            });
            r.transport->retain_replies = true;
            r.start();
            auto p = r.peer();
            success(r.submit(p), "Admit");
            r.completed();
            require(QTest::qWaitFor([&] { return r.transport->handoffs == 1; }, wait_ms),
                    "IO lease retained");
            r.transport->on_io([&] {
                auto extra = success(r.transport->replies[0]->try_copy(), "Account another copy4");
                auto moved = std::move(extra); // transfer charge, no duplicate ownership
                failure(r.transport->replies[0]->try_copy(), host::Failure::resource_limit);
                moved.reset();
                moved.reset();
            });
            auto s = r.instance->inspect();
            require(s.response.capacity == 4 && s.response.copies == 1 &&
                        s.response.metadata == 128 && s.response.peak_charge == 264,
                    "Release once to132; move adds0");
            r.elapsed->now = 5000000;
            r.transport->on_io([&] {
                failure(r.transport->replies[0]->take(), host::Failure::expired);
                r.transport->replies[0].reset();
            });
            require(r.log->count(K::local_handoff) == 0,
                    "No expired lease consumed by delayed IO continuation");
            r.stop();
        });
    }
    void retained_response_disconnect_denies_late_io_take_HL04_HL13() {
        scenario([] {
            Rig r;
            r.transport->retain_replies = true;
            r.start();
            auto p = r.peer();
            success(r.submit(p), "Admit");
            r.completed();
            require(QTest::qWaitFor([&] { return r.transport->handoffs == 1; }, wait_ms),
                    "Actual response lease retained before disconnect");
            require(r.instance->inspect().response.copies == 1,
                    "Lease still outstanding, not previously reset");
            r.disconnect(p);
            r.transport->on_io([&] {
                failure(r.transport->replies[0]->take(), host::Failure::disconnected);
                r.transport->replies[0]->reset();
                r.transport->replies[0]->reset();
                r.transport->replies[0].reset();
            });
            const auto s = r.instance->inspect();
            require(r.log->count(K::local_handoff) == 0 && r.transport->takes == 0 &&
                        s.response.capacity == 0 && s.response.copies == 0 &&
                        s.response.metadata == 0 && s.associations == 0,
                    "Late IO inert; disconnect/reset releases reservations once to zero");
            const auto work = r.log->last(K::writer_completed).work;
            require(work && work->transaction == TransactionOutcome::committed &&
                        r.log->count(K::writer_completed) == 1,
                    "Disconnect preserves actual commit without replay");
            r.stop();
        });
    }
    void response_once_only_and_correlation_HL13() {
        scenario([] {
            Rig r;
            r.transport->retain_replies = true;
            r.start();
            auto p = r.peer();
            success(r.submit(p, "A"), "A");
            r.completed();
            require(QTest::qWaitFor([&] { return r.transport->handoffs == 1; }, wait_ms),
                    "Handoff once");
            r.transport->on_io([&] {
                auto copy = success(r.transport->replies[0]->try_copy(), "Retained response copy");
                const auto v = success(r.transport->replies[0]->take(), "First local handoff");
                require(v.correlation.size() == 1 && v.correlation[0] == std::byte{'A'},
                        "Original correlation");
                failure(copy.take(), host::Failure::invalid_completion);
                copy.reset();
                failure(r.transport->replies[0]->take(), host::Failure::invalid_completion);
                r.transport->replies[0].reset();
            });
            r.disconnect(p);
            require(r.dispatch->executions == 1 && r.log->count(K::writer_completed) == 1,
                    "No delivery claim/replay");
            r.stop();
        });
    }
    // API-027 r3 rows. Ledger literals: each retained 4-byte owner adds (4,1,128);
    // each unretired command adds (1,512). Payload capacity b = 4 (frozen control).
    void response_lease_serial_release_move_and_quota_data() {
        QTest::addColumn<int>("capacity");
        QTest::addColumn<int>("slot_count");
        QTest::newRow("bytes8") << 8 << 3;
        QTest::newRow("slots2") << 12 << 2;
    }
    void response_lease_serial_release_move_and_quota() {
        QFETCH(int, capacity);
        QFETCH(int, slot_count);
        scenario([&] {
            Rig r("current", lease_profile(capacity, slot_count));
            std::optional<host::ResponseLease> copy, moved, again;
            r.transport->retain_replies = true;
            r.start();
            auto p = r.peer();
            retain_reply(r, p, "A", 1);
            require_single_original(r);
            // Each serial operation is inspected on its own so that a release is
            // attributed to the operation that made it.
            const auto require_pair = [&](const char *where) {
                const auto s = r.instance->inspect();
                response_tuple(s, 8, 2, 256, where);
                require(s.response.peak_charge == 264, "Peak 264 with original and copy");
                association_ledger(s, 1, 512, "One shared A association");
            };
            const auto require_one = [&](const char *where) {
                const auto s = r.instance->inspect();
                response_tuple(s, 4, 1, 128, where);
                require(s.response.peak_charge == 264, "Historical peak stays 264");
                association_ledger(s, 1, 512, "A remains associated");
            };
            r.transport->on_io(
                [&] { copy.emplace(success(r.transport->replies[0]->try_copy(), "Copy A once")); });
            require_pair("Copy reserves (4,1,128)");
            r.transport->on_io([&] { moved.emplace(std::move(*copy)); });
            require_pair("Move transfers the copy's charge");
            r.transport->on_io([&] { copy->reset(); });
            require_pair("Reset of the moved-from object adds nothing");
            r.transport->on_io([&] {
                failure(r.transport->replies[0]->try_copy(), host::Failure::resource_limit);
            });
            require_pair("Refused copy retains no charge or association");
            r.transport->on_io([&] { moved->reset(); });
            require_one("First reset of the moved copy releases once");
            r.transport->on_io([&] { moved->reset(); });
            require_one("Repeated reset changes nothing");
            r.transport->on_io([&] {
                again.emplace(
                    success(r.transport->replies[0]->try_copy(), "Copy with freed quota"));
            });
            require_pair("Freed quota admits a new copy");
            r.transport->on_io([&] { r.transport->replies[0].reset(); }); // destroy, no reset()
            require_one("Destroying the original releases its reservation");
            r.transport->on_io([&] {
                host::ResponseLease last = std::move(*again);
            }); // normal scope exit of the final owner
            auto s = r.instance->inspect();
            response_tuple(s, 0, 0, 0, "Final owner releases response tuple");
            association_ledger(s, 0, 0, "Final release retires A association");
            require(s.response.peak_charge == 264, "Historical peak 264");
            require_settled(s, "Release leaves input, diagnostics and units settled");
            r.transport->on_io([&] {
                copy.reset();
                moved.reset();
                again.reset();
            });
            s = r.instance->inspect();
            response_tuple(s, 0, 0, 0, "Inert destruction changes no ledger");
            association_ledger(s, 0, 0, "Inert destruction retires nothing again");
            // The peer count has no accessor (N5): its decrement here is source evidence.
            r.stop();
        });
    }
    void response_lease_move_assign_over_live_destination_data() {
        QTest::addColumn<bool>("same_response");
        QTest::newRow("other_response") << false;
        QTest::newRow("same_response") << true;
    }
    void response_lease_move_assign_over_live_destination() {
        QFETCH(bool, same_response);
        scenario([&] {
            Rig r("current", lease_profile());
            std::optional<host::ResponseLease> copy;
            r.transport->retain_replies = true;
            r.start();
            auto p = r.peer();
            retain_reply(r, p, "A", 1);
            require_single_original(r);
            if (same_response) {
                r.transport->on_io(
                    [&] { copy.emplace(success(r.transport->replies[0]->try_copy(), "Copy A")); });
                auto s = r.instance->inspect();
                response_tuple(s, 8, 2, 256, "Original and copy before assignment");
                association_ledger(s, 1, 512, "One shared A association");
                r.transport->on_io([&] { *r.transport->replies[0] = std::move(*copy); });
                s = r.instance->inspect();
                response_tuple(s, 4, 1, 128, "Assignment disposes one A reservation");
                association_ledger(s, 1, 512, "A association stays with the survivor");
                r.transport->on_io([&] { copy->reset(); });
                s = r.instance->inspect();
                response_tuple(s, 4, 1, 128, "Moved-from source adds no release");
                association_ledger(s, 1, 512, "Inert source keeps A association");
                r.transport->on_io([&] { r.transport->replies[0]->reset(); });
            } else {
                retain_reply(r, p, "B", 2);
                auto s = r.instance->inspect();
                response_tuple(s, 8, 2, 256, "A and B before assignment");
                association_ledger(s, 2, 1024, "A and B associations");
                r.transport->on_io(
                    [&] { *r.transport->replies[1] = std::move(*r.transport->replies[0]); });
                s = r.instance->inspect();
                response_tuple(s, 4, 1, 128, "Assignment releases B's reservation");
                association_ledger(s, 1, 512, "Assignment retires B association");
                r.transport->on_io([&] {
                    const auto v = success(r.transport->replies[1]->take(), "Take destination");
                    require_reply_view(v, 'A');
                }); // borrow ends with the lambda
                require(r.log->count(K::local_handoff) == 1, "One local handoff");
                r.transport->on_io([&] { r.transport->replies[0]->reset(); });
                s = r.instance->inspect();
                response_tuple(s, 4, 1, 128, "Moved-from source adds no release");
                association_ledger(s, 1, 512, "Inert source keeps A association");
                r.transport->on_io([&] { r.transport->replies[1]->reset(); });
            }
            const auto s = r.instance->inspect();
            response_tuple(s, 0, 0, 0, "All response reservations released");
            association_ledger(s, 0, 0, "Remaining association retired once");
            r.stop();
        });
    }
    void response_lease_shared_authority_and_original_deadline_data() {
        QTest::addColumn<bool>("expired");
        QTest::newRow("consumed") << false;
        QTest::newRow("expired") << true;
    }
    void response_lease_shared_authority_and_original_deadline() {
        QFETCH(bool, expired);
        scenario([&] {
            Rig r("current", lease_profile());
            std::optional<host::ResponseLease> copy;
            r.transport->retain_replies = true;
            r.start();
            auto p = r.peer();
            retain_reply(r, p, "A", 1);
            require_single_original(r);
            r.elapsed->now = 4999999;
            r.transport->on_io([&] {
                copy.emplace(success(r.transport->replies[0]->try_copy(), "Copy at 4999999"));
            });
            if (expired) {
                r.elapsed->now = 5000000; // equality expires the original deadline
                r.transport->on_io([&] {
                    failure(r.transport->replies[0]->take(), host::Failure::expired);
                    failure(r.transport->replies[0]->try_copy(), host::Failure::expired);
                    failure(copy->take(), host::Failure::expired);
                    failure(copy->try_copy(), host::Failure::expired);
                });
                require(r.log->count(K::local_handoff) == 0, "No local handoff after expiry");
            } else {
                r.transport->on_io([&] {
                    {
                        const auto v = success(copy->take(), "Take copy at 4999999");
                        require_reply_view(v, 'A');
                    }
                    failure(r.transport->replies[0]->take(), host::Failure::invalid_completion);
                    failure(r.transport->replies[0]->try_copy(), host::Failure::invalid_completion);
                });
                require(r.log->count(K::local_handoff) == 1, "Exactly one local handoff");
            }
            auto s = r.instance->inspect();
            response_tuple(s, 8, 2, 256, "Both charges remain until release");
            require(s.response.peak_charge == 264, "No new charge");
            association_ledger(s, 1, 512, "A association retained");
            r.transport->on_io([&] { copy.reset(); });
            s = r.instance->inspect();
            response_tuple(s, 4, 1, 128, "Copy release leaves the original's charge");
            association_ledger(s, 1, 512, "Original keeps A association");
            r.transport->on_io([&] { r.transport->replies[0].reset(); });
            s = r.instance->inspect();
            response_tuple(s, 0, 0, 0, "Release clears response charges");
            association_ledger(s, 0, 0, "Release retires A association");
            require_settled(s, "Release leaves input, diagnostics and units settled");
            r.stop();
        });
    }
    void response_lease_concurrent_last_two_unrelated_survivor_data() { trial_rows(); }
    void response_lease_concurrent_last_two_unrelated_survivor() {
        QFETCH(int, trial);
        scenario([&] {
            Rig r("current", lease_profile(12, 3, 3, 2));
            std::optional<host::ResponseLease> original, copy;
            r.transport->retain_replies = true;
            r.start();
            auto p = r.peer();
            retain_reply(r, p, "A", 1);
            require_single_original(r);
            r.transport->on_io([&] {
                copy.emplace(success(r.transport->replies[0]->try_copy(), "IO copy of A"));
            });
            retain_reply(r, p, "B", 2);
            auto s = r.instance->inspect();
            response_tuple(s, 12, 3, 384, "A, copy and B tuple");
            require(s.response.peak_charge == 396, "Peak 396");
            association_ledger(s, 2, 1024, "A and B associations");
            failure(r.submit(p, "C"), host::Failure::resource_limit); // peer cap 2 only
            require(r.dispatch->executions == 2, "Refused C runs no work");
            r.transport->on_io([&] { original.emplace(std::move(*r.transport->replies[0])); });
            const auto done = release_concurrently(original, copy);
            s = record_ledger(r, "concurrent_last_two_unrelated_survivor", trial, done);
            response_tuple(s, 4, 1, 128, "Only B's reservation remains");
            require(s.response.peak_charge == 396, "Peak stays 396");
            association_ledger(s, 1, 512, "A association retired exactly once");
            require_settled(s, "Release leaves input, diagnostics and units settled");
            // Admission of C is the observation that A's peer slot was recovered (N5).
            retain_reply(r, p, "C", 3);
            s = r.instance->inspect();
            response_tuple(s, 8, 2, 256, "B and C reservations");
            association_ledger(s, 2, 1024, "B and C associations");
            r.transport->on_io([&] {
                {
                    const auto v = success(r.transport->replies[1]->take(), "Take B");
                    require_reply_view(v, 'B');
                }
                {
                    const auto v = success(r.transport->replies[2]->take(), "Take C");
                    require_reply_view(v, 'C');
                }
            });
            r.transport->on_io([&] { r.transport->replies[1].reset(); });
            s = r.instance->inspect();
            response_tuple(s, 4, 1, 128, "B retired, C's reservation remains");
            association_ledger(s, 1, 512, "C association remains");
            r.transport->on_io([&] { r.transport->replies[2].reset(); });
            s = r.instance->inspect();
            response_tuple(s, 0, 0, 0, "No response charge after B and C retire");
            require(s.response.peak_charge == 396, "Historical peak 396");
            association_ledger(s, 0, 0, "No association after B and C retire");
            require_settled(s, "Input, diagnostics and units settled after B and C");
            require(r.dispatch->executions == 3 && r.log->count(K::writer_completed) == 3 &&
                        r.log->count(K::local_handoff) == 2,
                    "Only A, B and admitted C ran a unit");
            r.stop();
        });
    }
    void response_lease_concurrent_last_two_during_stop_data() { trial_rows(); }
    void response_lease_concurrent_last_two_during_stop() {
        QFETCH(int, trial);
        scenario([&] {
            Rig r("current", lease_profile());
            std::optional<host::ResponseLease> original, copy;
            r.transport->retain_replies = true;
            r.transport->hold_network = true;
            r.start();
            auto p = r.peer();
            retain_reply(r, p, "A", 1);
            require_single_original(r);
            r.transport->on_io([&] {
                copy.emplace(success(r.transport->replies[0]->try_copy(), "IO copy of A"));
                original.emplace(std::move(*r.transport->replies[0]));
            });
            response_tuple(r.instance->inspect(), 8, 2, 256, "A and copy before stop");
            r.instance->request_stop();
            require(QTest::qWaitFor(
                        [&] {
                            return r.log->count(K::stop_consumed) == 1 &&
                                   r.instance->inspect().writer_barrier;
                        },
                        wait_ms),
                    "Stop fence and writer barrier");
            auto s = r.instance->inspect();
            require(s.state == host::State::stopping && s.stop_fences == 1 && !s.network_barrier &&
                        !s.owner_cleanup && !r.transport->joined() &&
                        r.log->count(K::network_ack) == 0,
                    "Network acknowledgment held, owner cleanup pending");
            response_tuple(s, 8, 2, 256, "A still charged at writer barrier");
            association_ledger(s, 1, 512, "A association at writer barrier");
            const auto done = release_concurrently(original, copy);
            s = record_ledger(r, "concurrent_last_two_during_stop", trial, done);
            response_tuple(s, 0, 0, 0, "Both A reservations released");
            association_ledger(s, 0, 0, "A association retired exactly once");
            require_settled(s, "Release leaves input, diagnostics and units settled");
            owner_turn(); // the owner loop may reconsider cleanup after the release
            s = r.instance->inspect();
            require(s.state == host::State::stopping && s.writer_barrier && !s.network_barrier &&
                        !s.owner_cleanup && s.stop_fences == 1 && s.control_charge == 1024,
                    "Association zero alone never certifies cleanup");
            response_tuple(s, 0, 0, 0, "No response charge while network is held");
            association_ledger(s, 0, 0, "No association while network is held");
            require_settled(s, "Settled while network is held");
            require(!r.transport->joined() && r.log->count(K::callbacks_revoked) == 0 &&
                        r.log->count(K::sockets_removed) == 0 &&
                        r.log->count(K::framework_joined) == 0 && r.log->count(K::io_joined) == 0 &&
                        r.log->count(K::network_ack) == 0,
                    "Network acknowledgment still absent");
            require(r.log->count(K::dispatcher_destroyed) == 0 &&
                        r.log->count(K::source_destroyed) == 0 &&
                        r.log->count(K::owner_cleanup) == 0 && r.log->count(K::stopped) == 0,
                    "No disposal, cleanup or stopped before network acknowledgment");
            r.transport->acknowledge();
            require(QTest::qWaitFor(
                        [&] {
                            const auto i = r.instance->inspect();
                            return i.state == host::State::stopped && i.owner_cleanup;
                        },
                        wait_ms),
                    "Stopped after both acknowledgments");
            r.transport->check();
            r.check_callbacks();
            s = r.instance->inspect();
            require(s.writer_barrier && s.network_barrier && s.control_charge == 0 &&
                        s.stop_fences == 1 && r.transport->joined(),
                    "Both barriers, transport joined, control charge released");
            response_tuple(s, 0, 0, 0, "No response reservation at stop");
            association_ledger(s, 0, 0, "No association at stop");
            require_settled(s, "Settled at stop");
            // The peer count has no accessor (N5): its decrement here is source evidence.
            require(r.log->count(K::stop_consumed) == 1 && r.log->count(K::owner_cleanup) == 1 &&
                        r.log->count(K::stopped) == 1 &&
                        r.log->count(K::dispatcher_destroyed) == 1 &&
                        r.log->count(K::source_destroyed) == 1,
                    "One fence, disposal, cleanup and stopped");
            require(r.log->position(K::writer_removed) < r.log->position(K::writer_ack),
                    "Writer removal before writer ack");
            for (auto k :
                 {K::callbacks_revoked, K::sockets_removed, K::framework_joined, K::io_joined})
                require(r.log->position(k) < r.log->position(K::network_ack),
                        "Network constituents before network ack");
            for (auto ack : {K::writer_ack, K::network_ack})
                for (auto later : {K::dispatcher_destroyed, K::source_destroyed})
                    require(r.log->position(ack) < r.log->position(later),
                            "Disposal follows both acknowledgments");
            for (auto k : {K::dispatcher_destroyed, K::source_destroyed})
                require(r.log->position(k) < r.log->position(K::owner_cleanup),
                        "Disposal before owner cleanup");
            require(r.log->position(K::owner_cleanup) < r.log->position(K::stopped),
                    "Owner cleanup before stopped");
            for (auto k :
                 {K::dispatcher_destroyed, K::source_destroyed, K::owner_cleanup, K::stopped})
                require(r.log->last(k).thread == std::this_thread::get_id(),
                        "Disposal, cleanup and stopped on Qt");
            require(r.log->count(K::local_handoff) == 0 && r.transport->handoffs == 1 &&
                        r.transport->takes == 0 && r.dispatch->executions == 1 &&
                        r.log->count(K::writer_completed) == 1,
                    "Teardown adds no borrow, handoff, execution or writer completion");
        });
    }
    void invalid_configuration_data() {
        QTest::addColumn<int>("which");
        for (int n = 0; n < 5; ++n)
            QTest::newRow(qPrintable(QString::number(n))) << n;
    }
    void invalid_configuration() {
        QFETCH(int, which);
        scenario([&] {
            Rig r("current", [&](auto &o) {
                if (which == 0)
                    o.limits.queue_ms = 0;
                if (which == 1)
                    o.limits.per_peer = 129;
                if (which == 2)
                    o.limits.envelope_bytes = 8388609;
                if (which == 3)
                    o.limits.drain_ms = UINT64_MAX;
                if (which == 4)
                    o.limits.response_slots = 0;
            });
            failure(r.instance->start([](auto) {}), host::Failure::invalid_options);
            require(r.transport->ingress == nullptr, "No framework activation");
        });
    }

    void reference_bookkeeping_control_and_correlation_budget() {
        scenario([] {
            Rig r;
            r.start();
            auto p = r.peer();
            require(r.instance->inspect().control_charge == 1024,
                    "One preallocated peer control reserve");
            success(r.submit(p, std::string(256, 'x')), "Exact256 correlation");
            require(r.instance->inspect().association_charge == 512,
                    "Inline256 correlation+256 metadata");
            const auto before = r.instance->inspect().input.capacity;
            failure(r.submit(p, std::string(257, 'x')), host::Failure::resource_limit);
            require(r.instance->inspect().input.capacity == before &&
                        r.instance->inspect().associations == 1,
                    "257 refuses before copy");
            r.completed();
            r.stop();
            require(r.instance->inspect().control_charge == 0 &&
                        r.instance->inspect().association_charge == 0,
                    "Control/association slots released once");
        });
    }
    void elapsed_failure_data() {
        QTest::addColumn<int>("which");
        QTest::newRow("addition_overflow") << 0;
        QTest::newRow("unavailable") << 1;
        QTest::newRow("regression100to99") << 2;
    }
    void elapsed_failure() {
        QFETCH(int, which);
        scenario([&] {
            Rig r;
            r.elapsed->now = 100;
            r.start();
            auto warm = r.peer();
            success(r.submit(warm, "warm", host::RouteId::diagnostic), "Same IO sample100");
            r.disconnect(warm);
            auto p = r.peer();
            if (which == 0)
                r.elapsed->now = UINT64_MAX;
            if (which == 1)
                r.elapsed->available = false;
            if (which == 2)
                r.elapsed->now = 99;
            failure(r.submit(p), host::Failure::elapsed_unavailable);
            require(r.dispatch->executions == 0 && r.log->count(K::writer_completed) == 0,
                    "No wrapped deadline or invented SQL");
            r.elapsed->available = true;
            r.elapsed->now = 100;
            r.stop();
        });
    }
    void pure_production_converter_data() {
        QTest::addColumn<qlonglong>("sec");
        QTest::addColumn<qlonglong>("nsec");
        QTest::addColumn<bool>("valid");
        QTest::addColumn<qulonglong>("expected");
        QTest::newRow("zero") << qlonglong(0) << qlonglong(0) << true << qulonglong(0);
        QTest::newRow("one") << qlonglong(1) << qlonglong(1) << true << qulonglong(1000000001);
        QTest::newRow("MAX") << qlonglong(18446744073LL) << qlonglong(709551615) << true
                             << qulonglong(UINT64_MAX);
        QTest::newRow("overflow1")
            << qlonglong(18446744073LL) << qlonglong(709551616) << false << qulonglong(0);
        QTest::newRow("negative_sec") << qlonglong(-1) << qlonglong(0) << false << qulonglong(0);
        QTest::newRow("negative_nsec") << qlonglong(0) << qlonglong(-1) << false << qulonglong(0);
        QTest::newRow("nonnormalized")
            << qlonglong(0) << qlonglong(1000000000) << false << qulonglong(0);
    }
    void pure_production_converter() {
        QFETCH(qlonglong, sec);
        QFETCH(qlonglong, nsec);
        QFETCH(bool, valid);
        QFETCH(qulonglong, expected);
        scenario([&] {
            auto r = host::convert_monotonic_observation(sec, nsec);
            if (valid)
                require(success(std::move(r), "Production converter unimplemented") == expected,
                        "Independent exact literal ns");
            else
                failure(r, host::Failure::elapsed_unavailable);
        });
    }
    void shared_elapsed_identity_HL15() {
        scenario([] {
            Rig r;
            r.start();
            const auto id = hooks::HostAccess::elapsed_identity(*r.instance);
            require(id.host == r.elapsed.get() && id.profile == r.elapsed.get(),
                    "ONE shared raw source host and native profile");
            // FakeTransport retains but never calls the real profile. These
            // attributable owner/IO reads prove host gates only; N tests expiry.
            const auto owner_reads = r.elapsed->owner_reads.load();
            const auto io_reads = r.elapsed->foreign_reads.load();
            auto p = r.peer();
            success(r.submit(p), "Admit");
            r.completed();
            require(r.transport->takes == 1 && r.elapsed->owner_reads > owner_reads &&
                        r.elapsed->foreign_reads > io_reads,
                    "Actual Qt host entry and IO host lease reads wired");
            r.stop();
        });
    }
    void fixed_stop_deadline_and_actual_barriers_HL10_HL12() {
        scenario([] {
            Rig r;
            r.elapsed->now = 1000000000;
            r.transport->hold_network = true;
            r.start();
            r.instance->request_stop();
            require(QTest::qWaitFor([&] { return r.log->count(K::stop_consumed) == 1; }, wait_ms),
                    "First consumed stop");
            require(r.instance->inspect().drain_deadline == 6000000000ULL,
                    "Literal original drain6000ms");
            for (auto now : {1999000000ULL, 5999000000ULL}) {
                r.elapsed->now = now;
                r.instance->request_stop();
                QCoreApplication::processEvents();
                require(r.instance->inspect().drain_deadline == 6000000000ULL,
                        "Repeated stop never resets");
            }
            require(r.instance->inspect().state != host::State::stopped &&
                        !r.instance->inspect().network_barrier,
                    "Deadline alone no ack");
            r.transport->acknowledge();
            r.stop();
            for (auto k :
                 {K::callbacks_revoked, K::sockets_removed, K::writer_removed, K::writer_ack,
                  K::network_ack, K::io_joined, K::framework_joined, K::owner_cleanup})
                require(r.log->position(k) < r.log->position(K::stopped),
                        "Real owner barriers before stopped");
            failure(r.instance->start({}), host::Failure::already_started);
        });
    }
    void startup_stop_data() {
        QTest::addColumn<int>("phase");
        for (int n = 0; n < 4; ++n)
            QTest::newRow(qPrintable(QString::number(n))) << n;
    }
    void startup_stop() {
        QFETCH(int, phase);
        scenario([&] {
            Rig r;
            r.transport->delay_ready = true;
            r.transport->hold_network = true;
            if (phase == 0)
                r.instance->request_stop();
            if (phase == 1)
                r.log->set_observer([&](const auto &e) {
                    if (e.kind == K::inspection_enqueued)
                        r.instance->request_stop();
                });
            if (phase == 2)
                r.log->set_observer([&](const auto &e) {
                    if (e.kind == K::installation_read_enqueued)
                        r.instance->request_stop();
                });
            auto result = r.instance->start([&](auto) {
                if (phase == 3)
                    throw std::runtime_error("startup observer");
            });
            require(!std::holds_alternative<host::NotImplemented>(result),
                    "UNIMPLEMENTED production host start");
            if (phase == 3) {
                require(QTest::qWaitFor([&] { return bool(r.transport->startup); }, wait_ms),
                        "Actual transport callback installed");
                r.transport->fire_ready();
            }
            if (phase == 0 || phase == 1 || phase == 2) {
                require(
                    QTest::qWaitFor([&] { return r.log->count(K::stop_consumed) == 1; }, wait_ms),
                    "Startup stop consumed");
                if (r.transport->startup)
                    r.transport->fire_ready(); // deliberately late actual transport event
                if (r.transport->ingress)
                    r.transport->on_io([&] {
                        failure(r.transport->ingress->connected(), host::Failure::stopping);
                    });
            }
            require(QTest::qWaitFor(
                        [&] {
                            const auto s = r.instance->inspect();
                            return bool(r.transport->barrier) || s.network_barrier;
                        },
                        wait_ms),
                    "Actual network cleanup requested");
            if (r.transport->barrier && !r.transport->joined())
                r.transport->acknowledge();
            r.stop(phase == 3);
            const auto fences = r.log->count(K::stop_consumed);
            require(r.dispatch->executions == 0 && r.log->count(K::owner_cleanup) == 1 &&
                        ((phase == 3 && r.instance->inspect().state == host::State::failed)
                             ? fences <= 1
                             : fences == 1),
                    "No transient admission, one actual cleanup; failed startup need not serve");
            failure(r.instance->start({}), host::Failure::already_started);
        });
    }
    void late_ready_after_stop_cannot_admit() {
        scenario([] {
            Rig r;
            r.transport->delay_ready = true;
            r.transport->hold_network = true;
            success(r.instance->start([](auto) {}), "Start accepted, readiness pending");
            require(QTest::qWaitFor([&] { return bool(r.transport->startup); }, wait_ms),
                    "Actual transport readiness callback installed");
            r.instance->request_stop();
            require(QTest::qWaitFor([&] { return r.log->count(K::stop_consumed) == 1; }, wait_ms),
                    "Stop before readiness");
            r.transport->fire_ready();
            r.transport->on_io(
                [&] { failure(r.transport->ingress->connected(), host::Failure::stopping); });
            require(r.instance->inspect().state != host::State::serving &&
                        r.dispatch->executions == 0,
                    "Late ready creates no serving admission");
            require(QTest::qWaitFor([&] { return bool(r.transport->barrier); }, wait_ms),
                    "Actual cleanup requested");
            r.transport->acknowledge();
            r.stop();
        });
    }

    void known_rollback_preserves_source() {
        scenario([] {
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->body = [](auto context) -> QVariant {
                const auto t = context.begin();
                account_sessions_fixture::Cleanup cleanup{t};
                SqliteAccountSessionUnit unit(t, {});
                const auto f = unit.read_installation("I");
                require(unit.replace_installation_epoch(std::get<StoredInstallationFacts>(f), "F",
                                                        "N") == LifecycleWriteResult::staged,
                        "Stage real mutation");
                t.rollback();
                return 1;
            };
            r.dispatch->completion = [](auto &command, const auto &) {
                success(command.finish(reply("deny")), "Known rollback permits a refusal reply");
            };
            success(r.submit(p), "Admit rollback");
            require(
                QTest::qWaitFor([&] { return r.log->count(K::writer_completed) == 1; }, wait_ms),
                "Actual rollback completion");
            const auto w = r.log->last(K::writer_completed).work;
            require(w && w->transaction == TransactionOutcome::rolled_back &&
                        w->error == WorkError::not_committed && !w->has_value,
                    "Known rollback truth");
            require(r.store.facts() == SqlRows{{QString("49"), QString("45"), QString("4A")}},
                    "Previous committed source retained");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.transport->takes == 1;
                        },
                        wait_ms),
                    "Supplied staged-rollback reply handed off");
            require(r.dispatch->executions == 1 && r.dispatch->completions == 1 &&
                        r.log->count(K::writer_completed) == 1 &&
                        r.log->count(K::local_handoff) == 1 && r.transport->handoffs == 1,
                    "One actual rollback refusal reply and no replay");
            r.stop();
        });
    }

    void startup_lost_commit_ack_stops_activation_chain() {
        scenario([] {
            Rig r;
            const auto facts = r.store.facts();
            const auto sessions = r.store.sessions();
            success(
                hooks::HostAccess::inject_next_control_ack_loss(
                    *r.instance, subathon::server::testing::WorkControlFault::lose_next_commit_ack),
                "Cold arm forwarded once to actual idle writer before inspection");
            r.start(false);
            r.refused_activation();
            const auto inspection = r.log->last(K::inspection_completed);
            require(inspection.work &&
                        inspection.work->transaction == TransactionOutcome::outcome_unknown &&
                        inspection.work->error == WorkError::uncertain_outcome &&
                        !inspection.work->has_value && inspection.work->ticket_revoked,
                    "Actual STARTUP inspection COMMIT acknowledgment lost, no forged result");
            require(
                !r.instance->inspect().storage_active && r.log->count(K::activated) == 0 &&
                    r.log->count(K::inspection_enqueued) == 1 &&
                    r.log->count(K::installation_read_enqueued) == 0 &&
                    r.log->count(K::installation_read_completed) == 0,
                "Unknown first step stops chain, no replay or downstream read on failed writer");
            auto p = r.peer();
            const auto result = r.submit(p, "P");
            if (std::holds_alternative<host::Admitted>(result))
                require(QTest::qWaitFor([&] { return r.instance->inspect().associations == 0; },
                                        wait_ms),
                        "Protected refusal settles");
            else
                failure(result, host::Failure::unavailable);
            success(r.submit(p, "D", host::RouteId::diagnostic), "Diagnostic remains possible");
            require(QTest::qWaitFor([&] { return r.transport->takes == 1; }, wait_ms),
                    "Diagnostic consumed despite startup uncertainty");
            r.check_callbacks();
            require(
                r.dispatch->diagnostics == 1 && r.dispatch->executions == 0 &&
                    r.dispatch->completions == 0 && r.log->count(K::unit_entered) == 0 &&
                    r.log->count(K::writer_completed) == 0 &&
                    r.log->count(K::inspection_completed) == 1 &&
                    !r.instance->inspect().storage_active && r.store.facts() == facts &&
                    r.store.sessions() == sessions,
                "No protected publication/sample or invented command result; SQL facts unchanged");
            r.stop();
        });
    }
    void startup_inspection_budget_refusal_still_serves_diagnostics() {
        scenario([] {
            Rig r("current", [](auto &o) { o.writer_limits.statements_per_batch = 1; });
            r.start(false);
            r.refused_activation();
            auto p = r.peer();
            success(r.submit(p, "D", host::RouteId::diagnostic),
                    "Diagnostic independent of SQL inspection failure");
            require(QTest::qWaitFor([&] { return r.transport->takes == 1; }, wait_ms),
                    "Diagnostic handoff");
            require(!r.instance->inspect().storage_active && r.dispatch->executions == 0,
                    "Failed inspection cannot activate");
            r.stop();
        });
    }
    void completion_throw_without_replay_HL07() {
        scenario([] {
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->completion = [](auto &, const auto &) {
                throw std::runtime_error("completion exception");
            };
            success(r.submit(p), "Admit");
            require(
                QTest::qWaitFor([&] { return r.instance->inspect().associations == 0; }, wait_ms),
                "Exception cleanup");
            require(r.dispatch->completions == 1 && r.dispatch->executions == 1 &&
                        r.transport->handoffs == 0 &&
                        r.log->last(K::writer_completed).work->transaction ==
                            TransactionOutcome::committed,
                    "Actual committed truth, one supplied callback, no reply/replay");
            r.stop();
        });
    }

    void body_stop_then_commit_retains_truth_HL07() {
        scenario([] {
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->body = [&](auto context) -> QVariant {
                const auto tx = context.begin();
                r.instance->request_stop();
                tx.commit();
                return 1;
            };
            success(r.submit(p), "Admit");
            require(
                QTest::qWaitFor([&] { return r.log->count(K::writer_completed) == 1; }, wait_ms),
                "Truth completes");
            r.stop();
            require(r.log->last(K::writer_completed).work->transaction ==
                            TransactionOutcome::committed &&
                        r.transport->handoffs == 0,
                    "Stop never preempts commit, forbids subsequent publication");
        });
    }

    void oversized_response_uses_control_or_close() {
        scenario([] {
            Rig r("current", [](auto &o) { o.limits.response_bytes = 4; });
            r.start();
            auto p = r.peer();
            r.dispatch->completion = [](auto &command, const auto &) {
                failure(command.finish(reply("12345")), host::Failure::resource_limit);
            };
            success(r.submit(p), "Admit");
            require(
                QTest::qWaitFor([&] { return r.instance->inspect().associations == 0; }, wait_ms),
                "Oversized response settles");
            require(r.log->has_refusal(host::Failure::resource_limit) &&
                        r.instance->inspect().response.capacity == 0,
                    "Bounded control refusal or close, no payload lease");
            r.stop();
        });
    }
    void first_io99_after_owner100_is_valid() {
        scenario([] {
            Rig r;
            r.elapsed->now = 100;
            r.elapsed->foreign_now = 99;
            r.elapsed->foreign_override = true;
            r.start();
            const auto owner_reads = r.elapsed->owner_reads.load();
            const auto io_reads = r.elapsed->foreign_reads.load();
            auto p = r.peer();
            success(r.submit(p, "D", host::RouteId::diagnostic),
                    "First IO sample99 is not owner regression");
            require(QTest::qWaitFor([&] { return r.transport->takes == 1; }, wait_ms),
                    "Diagnostic actually enters Qt100 and is consumed on IO99");
            r.transport->check();
            r.check_callbacks();
            require(r.elapsed->owner_reads > owner_reads && r.elapsed->owner_last == 100 &&
                        r.elapsed->foreign_reads > io_reads && r.elapsed->foreign_last == 99 &&
                        r.dispatch->diagnostics == 1 && r.log->count(K::local_handoff) == 1,
                    "Both owner observations and actual response consumption, no global ordering");
            const auto second_reads = r.elapsed->foreign_reads.load();
            success(r.submit(p, "D2", host::RouteId::diagnostic), "Same IO99 accepted again");
            require(QTest::qWaitFor([&] { return r.transport->takes == 2; }, wait_ms),
                    "Second IO99 consumed");
            r.transport->check();
            require(r.elapsed->foreign_reads > second_reads && r.elapsed->foreign_last == 99 &&
                        r.dispatch->diagnostics == 2 && r.log->refusal_count() == 0,
                    "Equal same-owner time allowed; cross-owner100 never poisons IO99");
            r.stop();
        });
    }
    void elapsed_failure_at_entry_and_io_handoff_HL16_data() {
        QTest::addColumn<bool>("handoff");
        QTest::newRow("entry") << false;
        QTest::newRow("handoff") << true;
    }
    void elapsed_failure_at_entry_and_io_handoff_HL16() {
        QFETCH(bool, handoff);
        scenario([&] {
            Rig r;
            r.transport->retain_replies = true;
            r.start();
            auto p = r.peer();
            success(r.submit(p), "Queued while elapsed valid");
            if (handoff) {
                r.completed();
                require(QTest::qWaitFor([&] { return r.transport->handoffs == 1; }, wait_ms),
                        "Retained for IO gate");
            }
            r.elapsed->available = false;
            if (handoff)
                r.transport->on_io([&] {
                    failure(r.transport->replies[0]->take(), host::Failure::elapsed_unavailable);
                    r.transport->replies[0].reset();
                });
            else
                require(QTest::qWaitFor([&] { return r.instance->inspect().associations == 0; },
                                        wait_ms),
                        "Entry refuses");
            require(r.log->count(K::writer_completed) == unsigned(handoff) &&
                        r.dispatch->executions == unsigned(handoff),
                    "Entry no SQL; handoff retains executed truth");
            r.elapsed->available = true;
            r.transport->on_io([&] {
                failure(r.transport->ingress->try_submit(p, bytes("late"),
                                                         host::RouteId::diagnostic, bytes("")),
                        host::Failure::disconnected);
            });
            r.stop();
        });
    }
    void exact_max_deadline_then_overflow_HL16() {
        scenario([] {
            Rig r("current", [](auto &o) { o.limits.queue_ms = 1; });
            r.start();
            auto p = r.peer();
            r.elapsed->now = UINT64_MAX - 1000000;
            success(r.submit(p, "exact", host::RouteId::diagnostic), "Deadline exactly MAX valid");
            r.elapsed->now = UINT64_MAX - 999999;
            failure(r.submit(p, "overflow", host::RouteId::diagnostic),
                    host::Failure::elapsed_unavailable);
            r.stop();
        });
    }
    void owner_thread_and_destruction() {
        scenario([] {
            Rig r;
            const auto owner = std::this_thread::get_id();
            r.start();
            auto p = r.peer();
            success(r.submit(p), "IO submit");
            r.completed();
            r.stop();
            for (auto k : {K::command_entered, K::unit_entered, K::writer_completed,
                           K::writer_removed, K::dispatcher_destroyed, K::owner_cleanup})
                require(r.log->last(k).thread == owner,
                        "Actual SQL/source/facade/cleanup on Qt owner");
            require(r.dispatch->body_thread == owner && r.dispatch->completion_thread == owner,
                    "Unit body and supplied completion on owner");
            require(r.log->last(K::local_handoff).thread == r.transport->io_thread,
                    "Actual handoff on IO");
        });
    }
    void prepared_units_serial_once_and_next_command() {
        scenario([] {
            unsigned bodies = 0, callbacks = 0;
            bool callback_returned = false;
            std::function<void(host::CommandHandle &)> next;
            Rig r;
            r.start();
            auto p = r.peer();
            next = [&](auto &command) {
                admitted(command.forward(
                    [&](auto context) {
                        require(r.dispatch->executions == 1 && r.dispatch->diagnostics == 0,
                                "No command or diagnostic interleaves units");
                        ++bodies;
                        return read_installation(context);
                    },
                    [&](auto result) {
                        ++callbacks;
                        require(result.transaction == TransactionOutcome::committed &&
                                    result.error == WorkError::none && result.value,
                                "Independent normal unit oracle");
                        const auto events = r.log->matching(K::writer_completed);
                        require(events.size() == callbacks && events.back().work->ticket_revoked,
                                "Actual completion observation after ticket revocation precedes "
                                "supplied callback");
                        if (callbacks < 3)
                            next(*r.dispatch->command);
                        else {
                            success(r.dispatch->command->finish(reply("done")), "Finish once");
                            failure(r.dispatch->command->finish(reply("evil")),
                                    host::Failure::invalid_completion);
                            require(r.transport->handoffs == 0 && r.dispatch->diagnostics == 0,
                                    "Handoff and next entry wait for normal completion return");
                            callback_returned = true;
                        }
                    }));
            };
            r.dispatch->execution = [&](auto &command, auto) { next(command); };
            r.dispatch->diagnostic_body = [&](auto) {
                require(callback_returned && bodies == 3 && callbacks == 3,
                        "Next command after finish/drain");
                return reply("diag");
            };
            success(r.submit(p, "A"), "Protected command");
            success(r.submit(p, "D", host::RouteId::diagnostic), "Waiting diagnostic");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.transport->takes == 2;
                        },
                        wait_ms),
                    "Two replies");
            require(r.log->count(K::unit_entered) == 3 && r.dispatch->executions == 1 &&
                        r.dispatch->diagnostics == 1 && r.log->count(K::finish_refused) == 1,
                    "Three units, once-only command reply plus next diagnostic");
            r.stop();
        });
    }
    void body_and_pending_finish_terminal_data() {
        QTest::addColumn<int>("kind");
        QTest::newRow("body_forward") << 0;
        QTest::newRow("body_finish") << 1;
        QTest::newRow("pending_finish") << 2;
    }
    void body_and_pending_finish_terminal() {
        QFETCH(int, kind);
        scenario([&] {
            unsigned completed = 0, forbidden = 0;
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->execution = [&](auto &command, auto) {
                admitted(command.forward(
                    [&](auto context) {
                        const auto input =
                            success(r.dispatch->command->input(), "Accepted body input");
                        require(input.bytes.size() == 4,
                                "Input remains charged through terminal drain");
                        if (kind == 0) {
                            const auto refused = r.dispatch->command->forward(
                                [&](auto) -> QVariant {
                                    ++forbidden;
                                    return 0;
                                },
                                [&](auto) { ++forbidden; });
                            require(std::holds_alternative<host::Failure>(refused) &&
                                        std::get<host::Failure>(refused) ==
                                            host::Failure::invalid_completion,
                                    "Forward from body terminal invalid_completion");
                        } else if (kind == 1)
                            failure(r.dispatch->command->finish(reply("bad")),
                                    host::Failure::invalid_completion);
                        return read_installation(context);
                    },
                    [&](auto result) {
                        ++completed;
                        require(result.transaction == TransactionOutcome::committed &&
                                    result.error == WorkError::none && result.value,
                                "Terminal refusal does not preempt accepted unit");
                        require(success(r.dispatch->command->input(), "Accepted completion input")
                                        .bytes.size() == 4,
                                "Terminal input lives through accepted completion");
                        failure(r.dispatch->command->finish(reply("late")),
                                host::Failure::invalid_completion);
                    }));
                if (kind == 2)
                    failure(command.finish(reply("early")), host::Failure::invalid_completion);
            };
            success(r.submit(p), "Admit");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.instance->inspect().associations == 0;
                        },
                        wait_ms),
                    "Terminal drain");
            require(completed == 1 && forbidden == 0 && r.log->count(K::writer_completed) == 1 &&
                        r.transport->handoffs == 0 && r.instance->inspect().input.capacity == 0,
                    "Drain once, no fabricated extra writer work, release input");
            r.stop();
        });
    }
    void reply_revocation_allows_later_unit_data() {
        QTest::addColumn<bool>("disconnect");
        QTest::newRow("disconnect") << true;
        QTest::newRow("elapsed_unavailable") << false;
    }
    void reply_revocation_allows_later_unit() {
        QFETCH(bool, disconnect);
        scenario([&] {
            unsigned completed = 0;
            const std::byte *input = nullptr;
            std::optional<host::PeerLease> peer;
            Rig r;
            r.start();
            peer.emplace(r.peer());
            auto &p = *peer;
            r.dispatch->execution = [&](auto &command, auto view) {
                input = view.bytes.data(); // borrow only; no copied payload
                admitted(command.forward(read_installation, [&](auto first) {
                    require(first.transaction == TransactionOutcome::committed,
                            "First unit commits");
                    ++completed;
                    if (disconnect)
                        r.disconnect(*peer);
                    else
                        r.elapsed->available = false;
                    admitted(r.dispatch->command->forward(
                        [&](auto context) {
                            const auto retained = success(r.dispatch->command->input(),
                                                          "Borrow after reply revocation");
                            require(retained.bytes.data() == input && retained.bytes.size() == 4 &&
                                        r.instance->inspect().input.capacity == 4 &&
                                        r.instance->inspect().input.copies == 1,
                                    "Same charged host payload survives accepted drain");
                            return read_installation(context);
                        },
                        [&](auto last) {
                            ++completed;
                            require(last.transaction == TransactionOutcome::committed,
                                    "Later unit still commits");
                            failure(r.dispatch->command->finish(reply("done")),
                                    disconnect ? host::Failure::disconnected
                                               : host::Failure::elapsed_unavailable);
                        }));
                }));
            };
            success(r.submit(p), "Admit");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.instance->inspect().associations == 0;
                        },
                        wait_ms),
                    "Drain after reply revocation");
            require(completed == 2 && r.log->count(K::writer_completed) == 2 &&
                        r.transport->handoffs == 0 && r.instance->inspect().input.capacity == 0,
                    "No active-handle timer or payload pin");
            r.elapsed->available = true;
            r.stop();
        });
    }
    void foreign_handle_calls_preserve_owner_command() {
        scenario([] {
            unsigned forbidden = 0;
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->execution = [&](auto &command, auto) {
                const auto before = r.instance->inspect();
                const auto reads = r.elapsed->reads.load();
                std::exception_ptr problem;
                std::thread foreign([&] {
                    try {
                        failure(command.input(), host::Failure::wrong_thread);
                        failure(command.finish(reply("evil")), host::Failure::wrong_thread);
                        const auto result = command.forward(
                            [&](auto) -> QVariant {
                                ++forbidden;
                                return 0;
                            },
                            [&](auto) { ++forbidden; });
                        require(std::holds_alternative<host::Failure>(result) &&
                                    std::get<host::Failure>(result) == host::Failure::wrong_thread,
                                "Foreign forward refuses before owner access");
                    } catch (...) {
                        problem = std::current_exception();
                    }
                });
                foreign.join(); // no owner event pump, no accepted unit yet
                if (problem)
                    std::rethrow_exception(problem);
                const auto after = r.instance->inspect();
                require(after.associations == before.associations &&
                            after.input.capacity == before.input.capacity &&
                            after.accepted_units == before.accepted_units &&
                            r.elapsed->reads == reads && forbidden == 0,
                        "Foreign calls do not consume response, mutate owner, sample time or "
                        "enqueue work");
                success(command.finish(reply("done")), "Owner response still eligible");
            };
            success(r.submit(p), "Admit");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.transport->takes == 1;
                        },
                        wait_ms),
                    "Owner reply");
            require(r.log->count(K::writer_completed) == 0, "Zero-unit reply has no writer result");
            r.stop();
        });
    }
    void actual_writer_refusal_drains_accepted_unit() {
        scenario([] {
            unsigned forbidden = 0, completed = 0;
            Rig r("current", [](auto &o) {
                o.limits.associations = o.limits.per_peer = 1;
                o.writer_limits.pending_batches = 1;
                o.auth.requests = std::min(o.auth.requests, o.limits.associations); // R6, 600.18
            });
            r.start();
            auto p = r.peer();
            r.dispatch->execution = [&](auto &command, auto) {
                admitted(command.forward(read_installation, [&](auto result) {
                    ++completed;
                    require(result.transaction == TransactionOutcome::committed,
                            "Accepted unit still commits");
                }));
                const auto result = command.forward(
                    [&](auto) -> QVariant {
                        ++forbidden;
                        return 0;
                    },
                    [&](auto) { ++forbidden; });
                require(std::holds_alternative<StorageError>(result) &&
                            std::get<StorageError>(result) == StorageError::queue_full,
                        "Actual writer admission, not host prediction");
            };
            success(r.submit(p), "Admit");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.instance->inspect().associations == 0;
                        },
                        wait_ms),
                    "Refused writer drain");
            const auto refused = r.log->last(K::forward_refused);
            require(refused.admission == StorageError::queue_full && !refused.work &&
                        completed == 1 && forbidden == 0 &&
                        r.log->count(K::writer_completed) == 1 && r.transport->handoffs == 0,
                    "No completion for unaccepted unit");
            r.stop();
        });
    }
    void idle_and_abandoned_handles_release_data() {
        QTest::addColumn<int>("kind");
        QTest::newRow("idle_retained") << 0;
        QTest::newRow("owner_abandon") << 1;
        QTest::newRow("foreign_abandon") << 2;
    }
    void idle_and_abandoned_handles_release() {
        QFETCH(int, kind);
        scenario([&] {
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->execution = [&](auto &, auto) {
                if (kind == 1)
                    r.dispatch->command.reset();
                if (kind == 2) {
                    std::thread foreign([handle = std::move(*r.dispatch->command)] {});
                    foreign.join();
                    r.dispatch->command.reset();
                }
            };
            success(r.submit(p), "Admit");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.instance->inspect().associations == 0;
                        },
                        wait_ms),
                    "Idle/abandon owner cleanup");
            require(r.instance->inspect().input.capacity == 0 && r.transport->handoffs == 0 &&
                        r.log->count(K::writer_completed) == 0,
                    "No pin or fabricated writer completion");
            if (kind == 0) {
                const auto late = r.dispatch->command->forward(read_installation, [](auto) {});
                require(std::holds_alternative<host::Failure>(late) &&
                            std::get<host::Failure>(late) == host::Failure::invalid_completion,
                        "Inert handle cannot revive work");
                failure(r.dispatch->command->finish(reply("late")),
                        host::Failure::invalid_completion);
            }
            r.stop();
        });
    }
    void known_noncommits_and_zero_unit_may_reply_data() {
        QTest::addColumn<int>("kind");
        QTest::newRow("no_units") << 0;
        QTest::newRow("rollback") << 1;
        QTest::newRow("body_throw_before_commit") << 2;
        QTest::newRow("no_begin") << 3;
    }
    void known_noncommits_and_zero_unit_may_reply() {
        QFETCH(int, kind);
        scenario([&] {
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->execution = [&](auto &command, auto) {
                if (kind == 0) {
                    success(command.finish(reply("deny")), "Zero-unit reply");
                    return;
                }
                admitted(command.forward(
                    [&](auto context) -> QVariant {
                        if (kind == 3)
                            return 0;
                        const auto session = context.begin();
                        account_sessions_fixture::Cleanup cleanup{session};
                        if (kind == 2)
                            throw std::runtime_error("before commit");
                        session.rollback();
                        return 0;
                    },
                    [&](auto result) {
                        require(!result.value && result.transaction ==
                                                     (kind == 3 ? TransactionOutcome::not_started
                                                                : TransactionOutcome::rolled_back),
                                "Actual known noncommit, never success");
                        require(result.error == (kind == 1   ? WorkError::not_committed
                                                 : kind == 2 ? WorkError::work_exception
                                                             : WorkError::missing_transaction),
                                "Independently derived actual writer error");
                        success(r.dispatch->command->finish(reply("deny")),
                                "Known noncommit may return dispatcher refusal");
                    }));
            };
            success(r.submit(p), "Admit");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.transport->takes == 1;
                        },
                        wait_ms),
                    "Nonsecret refusal reply");
            require(r.log->count(K::writer_completed) == unsigned(kind != 0),
                    "No invented zero-unit completion");
            r.stop();
        });
    }
    void entered_command_outlives_queue_deadline() {
        scenario([] {
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->completion = [&](auto &command, const auto &result) {
                require(result.transaction == TransactionOutcome::committed, "First normal unit");
                r.elapsed->now = 6000000000; // original entry budget5s has passed
                admitted(command.forward(read_installation, [&](auto final) {
                    require(final.transaction == TransactionOutcome::committed,
                            "No entered-handle timeout");
                    success(r.dispatch->command->finish(reply("done")),
                            "Reply uses current handoff anchor");
                }));
            };
            success(r.submit(p), "Admit before entry deadline");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.transport->takes == 1;
                        },
                        wait_ms),
                    "Entered work completes");
            require(r.dispatch->executions == 1 && r.log->count(K::writer_completed) == 2,
                    "No replay/expiry of entered handle");
            r.stop();
        });
    }
    void callback_exception_drains_and_withholds_data() {
        QTest::addColumn<bool>("execute_throw");
        QTest::newRow("execute_after_accept") << true;
        QTest::newRow("completion_after_finish") << false;
    }
    void callback_exception_drains_and_withholds() {
        QFETCH(bool, execute_throw);
        scenario([&] {
            unsigned completed = 0;
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->execution = [&](auto &command, auto) {
                admitted(command.forward(read_installation, [&](auto result) {
                    ++completed;
                    require(result.transaction == TransactionOutcome::committed &&
                                result.error == WorkError::none && result.value,
                            "Actual accepted work drains despite callback error");
                    if (!execute_throw) {
                        success(r.dispatch->command->finish(reply("done")),
                                "Tentative once-only finish");
                        throw std::runtime_error("completion after chosen reply");
                    }
                }));
                if (execute_throw)
                    throw std::runtime_error("execute after accepted unit");
            };
            success(r.submit(p), "Admit");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.instance->inspect().associations == 0;
                        },
                        wait_ms),
                    "Exception drains");
            require(completed == 1 && r.log->count(K::writer_completed) == 1 &&
                        r.transport->handoffs == 0,
                    "No reply before normal callback return, no replay");
            r.stop();
        });
    }
    void actual_ticket_revoked_before_supplied_completion() {
        scenario([] {
            SqliteWorkSession ticket;
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->body = [&](auto context) -> QVariant {
                ticket = context.begin();
                ticket.commit();
                return 17;
            };
            r.dispatch->completion = [&](auto &command, const auto &result) {
                const auto observed = r.log->last(K::writer_completed).work;
                require(observed && observed->ticket_revoked &&
                            observed->transaction == result.transaction &&
                            observed->error == result.error && result.value &&
                            result.value->toInt() == 17,
                        "Actual result observed before supplied completion, value unmodified");
                bool stale = false;
                try {
                    (void)ticket.execute({"SELECT 1", {}});
                } catch (const SqliteWorkFailure &error) {
                    stale = error.error() == WorkError::stale_session;
                }
                require(stale, "Real ticket is already revoked, no observer boolean substitute");
                success(command.finish(reply("done")), "Finish after actual result");
            };
            success(r.submit(p), "Admit");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.transport->takes == 1;
                        },
                        wait_ms),
                    "Normal reply");
            r.stop();
        });
    }
    void abnormal_commit_withholding_latches_across_normal_unit() {
        scenario([] {
            unsigned completed = 0;
            Rig r;
            r.start();
            auto p = r.peer();
            r.dispatch->execution = [&](auto &command, auto) {
                admitted(command.forward(
                    [](auto context) -> QVariant {
                        const auto session = context.begin();
                        session.commit();
                        throw std::runtime_error("after commit");
                    },
                    [&](auto first) {
                        ++completed;
                        require(first.transaction == TransactionOutcome::committed &&
                                    first.error == WorkError::work_exception && !first.value,
                                "Actual abnormal commit");
                        admitted(r.dispatch->command->forward(read_installation, [&](auto last) {
                            ++completed;
                            require(last.transaction == TransactionOutcome::committed &&
                                        last.error == WorkError::none && last.value,
                                    "Later normal commit does not erase withholding");
                            failure(r.dispatch->command->finish(reply("done")),
                                    host::Failure::invalid_completion);
                        }));
                    }));
            };
            success(r.submit(p), "Admit");
            require(QTest::qWaitFor(
                        [&] {
                            r.check_callbacks();
                            return r.instance->inspect().associations == 0;
                        },
                        wait_ms),
                    "Withheld cleanup");
            require(completed == 2 && r.log->count(K::writer_completed) == 2 &&
                        r.transport->handoffs == 0,
                    "True results unchanged, latch suppresses reply, no replay");
            r.stop();
        });
    }
};
QTEST_GUILESS_MAIN(ApiHostTests)
#include "api_host_tests.moc"
