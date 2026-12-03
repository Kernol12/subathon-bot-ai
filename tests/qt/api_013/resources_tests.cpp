// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 (#600) tests stage T1c: secrets, elapsed time, limits and copies, after advisor
// 600.13 (Q1-Q5). Same sources and timing as T1a: Q admitted at 1000 ms, edge 16000 ms.
// Synthetic, non-random secret bytes only. Admitted-path rows are simulated (R4).
#include "fixture.hpp"

#include <limits>
#include <mutex>
#include <thread>

using namespace api013;
namespace {
void read_body(AuthRig &r) {
    r.consumer->body = [](auth::AuthExecution &e, auth::StageView) {
        (void)ok(bound_read(e), "Bound read");
        return std::optional{reply("env")};
    };
}
std::vector<std::byte> owned(std::span<const std::byte> s) { return {s.begin(), s.end()}; }
bool zero(const std::vector<std::byte> &b) {
    return std::all_of(b.begin(), b.end(), [](std::byte x) { return x == std::byte{0}; });
}
} // namespace

class Api013ResourcesTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    // HC08 (C:243-248, C:598; B:142 (d)); 600.13 Q1 seam at the real enqueue_work refusal.
    // No body, completion or settle; only the unaccepted record unwinds; no hidden retry.
    void C01_writer_admission_refused_data() {
        QTest::addColumn<int>("error");
        QTest::newRow("queue_full") << int(StorageError::queue_full);
        QTest::newRow("not_open") << int(StorageError::not_open);
        QTest::newRow("shutting_down") << int(StorageError::shutting_down);
    }
    void C01_writer_admission_refused() {
        QFETCH(int, error);
        scenario([error] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            read_body(r);
            AuthAccess::refuse_next_writer_admission(*r.auth_host, StorageError(error));
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage reserved");
            require(r.inspect_auth().stage_records == 1, "Stage record reserved before posting");
            r.wait([&] { return r.inspect_auth().stage_records == 0; },
                   "Refused stage's unaccepted record released");
            require(r.consumer->bodies == 0 && r.consumer->settled.empty() &&
                        r.consumer->completions == 0,
                    "Refused admission: no body, completion or fabricated result");
            (void)ok(q.try_stage(StageKind::initial_read, payload("b")), "Explicit new stage");
            r.wait([&] { return r.consumer->completions == 1; }, "The explicit stage completes");
            require(r.consumer->bodies == 1, "No hidden retry of the refused stage");
        });
    }
    // HC32 (C:486, C:622): a 1024-byte password is size-eligible; 1025 refuses before any
    // job copy or reservation.
    void C02_password_size_data() {
        QTest::addColumn<int>("n");
        QTest::newRow("1024") << 1024;
        QTest::newRow("1025") << 1025;
    }
    void C02_password_size() {
        QFETCH(int, n);
        scenario([n] {
            AuthRig r;
            r.password = std::string(std::size_t(n), 'p');
            r.start_auth();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            if (n == 1025) {
                refused(r.begin(p), AuthFailure::resource_limit, "1025 refuses before job copy");
                return r.nothing_reserved(before, "Oversized password reserves nothing");
            }
            auto q = ok(r.begin(p), "1024 admits");
            auto job = ok(q.job(), "Job borrow");
            require(job.password().size() == 1024, "All 1024 bytes in the job");
        });
    }
    // E28 and HC33/HC34 (C:486, C:519-521, C:623-624; 600.13 Q4): the job keeps the exact
    // bytes 61 00 62 (or length 0 in a one-byte allocation); after its last borrow the whole
    // allocation is zero before free. A cancelled Q keeps it until the borrow returns.
    void C03_job_wipe_data() {
        QTest::addColumn<int>("path");
        QTest::newRow("nul") << 0;
        QTest::newRow("empty") << 1;
        QTest::newRow("cancelled") << 2;
    }
    void C03_job_wipe() {
        QFETCH(int, path);
        scenario([path] {
            AuthRig r;
            r.password = path == 1 ? std::string() : std::string("a\0b", 3);
            r.start_auth();
            auto p = r.peer();
            struct Freed { // the observer runs on the freeing thread (auth_access.hpp)
                std::mutex m;
                std::vector<std::vector<std::byte>> v;
                std::size_t size() {
                    std::lock_guard lock(m);
                    return v.size();
                }
            };
            const auto freed = std::make_shared<Freed>();
            AuthAccess::observe_job_release(*r.auth_host, [freed](auto region) {
                std::lock_guard lock(freed->m);
                freed->v.push_back(owned(region));
            });
            auto q = ok(r.begin(p), "Admit Q");
            std::optional<auth::AuthJob> job = ok(q.job(), "Job borrow");
            const std::vector<std::byte> expected =
                path == 1 ? std::vector<std::byte>{}
                          : std::vector<std::byte>{std::byte{0x61}, std::byte{0}, std::byte{0x62}};
            require(owned(job->password()) == expected, "Job holds the exact decoded bytes");
            if (path == 2) {
                r.disconnect(p);
                r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
                require(freed->size() == 0, "No free while the native borrow lives");
            } else {
                q.end_password_work();
            }
            job.reset();
            r.wait([&] { return freed->size() == 1; }, "Job freed once after its last borrow");
            std::lock_guard lock(freed->m);
            require(freed->v[0].size() == (path == 1 ? 1u : 3u) && zero(freed->v[0]),
                    "Whole job allocation wiped before free");
        });
    }
    // HC06 rest (C:433-440, C:596; 600.13 Q2: sec=-1 and nsec=1e9 are HL16's): deadline
    // overflow with a 5000 ms budget (T600-C1, so C:118's <=2000 ms refusal cannot apply), a
    // queued stage when elapsed fails, and C:423-428 through the job's AuthElapsed (600.15):
    // the job owner and the IO owner read; an earlier IO read is no regression; a same-owner
    // regression and any foreign thread answer elapsed_unavailable.
    void C04_elapsed_rest_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("overflow") << 0;
        QTest::newRow("queued") << 1;
        QTest::newRow("cross_thread") << 2;
    }
    void C04_elapsed_rest() {
        QFETCH(int, variant);
        scenario([variant] {
            AuthRig r;
            r.edge = std::numeric_limits<std::uint64_t>::max();
            r.start_auth();
            auto p = r.peer();
            if (variant == 0) {
                r.elapsed->now = std::numeric_limits<std::uint64_t>::max() - 5000 * ms;
                return refused(r.begin(p), AuthFailure::elapsed_unavailable,
                               "Deadline addition overflow refuses; no wrap or saturation");
            }
            auto q = r.admit(p, variant != 2);
            if (variant == 1) {
                (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Queued stage");
                r.elapsed->available = false;
                r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
                require(q.status().cause == AuthFailure::elapsed_unavailable &&
                            r.consumer->bodies == 0 && r.consumer->settled.empty(),
                        "Not-entered work cancelled; no body or result");
                return;
            }
            auto job = ok(q.job(), "Job borrow");
            auto e = ok(job.elapsed(), "The job's scheduling facade");
            require(ok(e.read(), "Read on the Qt test thread holding the job borrow") == 1000 * ms,
                    "The job-borrow holder on the Qt test thread reads the shared host source");
            r.elapsed->foreign_override = true;
            r.elapsed->foreign_now = 1000 * ms - 1;
            auto first = r.transport->on_io([&] { return e.read(); });
            require(ok(std::move(first), "IO-owner read") == 1000 * ms - 1,
                    "An earlier cross-thread read is not a regression");
            // T600-C9: the foreign read comes before any regression could revoke Q (C:437).
            std::optional<auth::AuthResult<std::uint64_t>> stray;
            std::thread([&] { stray = e.read(); }).join();
            refused(*stray, AuthFailure::elapsed_unavailable, "A foreign thread is no owner");
            // T600-C13 (C:423-431, C:437): a refused foreign reader observes no time.
            require(q.status().state == auth::RequestState::live && !q.status().cause,
                    "A foreign read revokes nothing");
            r.elapsed->foreign_now = 1000 * ms - 2;
            refused(r.transport->on_io([&] { return e.read(); }), AuthFailure::elapsed_unavailable,
                    "Same-owner regression refuses");
        });
    }
    // HC17 (C:234-241, C:430-431, C:607; R2; 600.15): a transaction-scoped facade tried
    // after its stage (the retained clock), from a foreign thread or re-entrantly from inside
    // the directory port answers unavailable, with no directory lookup made for it; the job's
    // AuthElapsed after revocation is elapsed_unavailable.
    void C05_scope_misuse_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("retained_clock") << 0;
        QTest::newRow("foreign_thread") << 1;
        QTest::newRow("elapsed_revoked") << 2;
        QTest::newRow("reentrant") << 3;
    }
    void C05_scope_misuse() {
        QFETCH(int, variant);
        scenario([variant] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, variant != 2);
            if (variant == 2) {
                auto job = ok(q.job(), "Job borrow");
                auto e = ok(job.elapsed(), "The job's scheduling facade");
                q.cancel();
                return refused(e.read(), AuthFailure::elapsed_unavailable,
                               "Revocation makes AuthElapsed unavailable");
            }
            std::shared_ptr<CurrentSessionClock> clock;
            std::optional<auth::AuthResult<auth::DirectoryAnswer>> foreign;
            r.consumer->body = [&](auth::AuthExecution &e, auth::StageView) {
                if (variant == 0)
                    clock = e.clock();
                else if (variant == 1)
                    std::thread([&] {
                        foreign = e.directory().resolve_original_username();
                    }).join();
                else {
                    r.directory->during = [&] {
                        foreign = e.directory().resolve_original_username();
                    };
                    (void)e.directory().resolve_original_username();
                }
                return std::optional{reply("env")};
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage");
            r.wait([&] { return r.consumer->settled.size() == 1; }, "Stage settles");
            if (variant == 0) {
                require(clock != nullptr, "The body obtained the stage clock");
                return require(
                    std::holds_alternative<SessionSourceUnavailable>(clock->sample_current()),
                    "Retained clock is inert after its stage");
            }
            require(foreign.has_value(), "The misused facade was called");
            refused(*foreign, AuthFailure::unavailable,
                    variant == 1 ? "Facade refuses a foreign thread" : "Facade refuses re-entry");
            require(r.directory->calls == (variant == 3 ? 1u : 0u),
                    "No directory lookup for the refused call");
        });
    }
    // HC09 (C:76-77, C:99-106, C:599): reduced stage limit 4 and copy pool 8. q1's command
    // (4) and reply (4) stay charged while its record completes; q2's one more byte refuses
    // before ownership; after release it fits.
    void C06_cumulative_copies() {
        scenario([] {
            AuthRig r([](host::Options &o) {
                o.auth.stage_bytes = 4;
                o.auth.stage_copy_bytes = 8;
            });
            r.start_auth();
            auto p = r.peer();
            auto q1 = r.admit(p);
            auto q2 = r.admit(p);
            r.consumer->body = [](auth::AuthExecution &e, auth::StageView) {
                (void)ok(bound_read(e), "Bound read");
                return std::optional{reply("rrrr")};
            };
            std::optional<std::uint64_t> charged;
            std::optional<auth::AuthResult<std::uint64_t>> extra;
            r.consumer->done = [&](auth::AuthCompletion &, const auth::StageResultView &) {
                if (charged)
                    return;
                charged = r.inspect_auth().stage_copy_bytes;
                extra = q2.try_stage(StageKind::initial_read, payload("x"));
            };
            (void)ok(q1.try_stage(StageKind::initial_read, payload("cccc")), "Command 4");
            r.wait([&] { return extra.has_value(); }, "q1's completion runs");
            require(*charged == 8, "Command 4 plus reply 4 charged while completing");
            refused(*extra, AuthFailure::resource_limit, "One more byte refuses before copy");
            r.wait([&] { return r.inspect_auth().stage_copy_bytes == 0; }, "Copies released");
            (void)ok(q2.try_stage(StageKind::initial_read, payload("x")), "Fits after release");
        });
    }
    // R6 with C:137-138: a zero value or a broken inequality fails start, before listening.
    void C07_invalid_options_data() {
        QTest::addColumn<bool>("zero");
        QTest::newRow("zero") << true;
        QTest::newRow("inequality") << false;
    }
    void C07_invalid_options() {
        QFETCH(bool, zero);
        scenario([zero] {
            AuthRig r([zero](host::Options &o) {
                if (zero)
                    o.auth.requests = 0;
                else
                    o.limits.associations = 16; // requests 32 > associations 16
            });
            failure(r.instance->start([](auto) {}), host::Failure::invalid_options);
            require(r.instance->inspect().state != host::State::serving, "Never serving");
        });
    }
    // R600I-2 (C:78 "at most 16384 added semantic control bytes" for 32 + 32 records of 256;
    // R:268 "control 256 per record and 16384 total"; C:137-138 and R:271-275 "invalid options
    // fail before listening"): (requests + stage_records) x control_bytes must fit control_total.
    // over: {32, 32, 256, 256} refuses start; exact: {2, 2, 256, 1024} starts; sum:
    // {2, 2, 256, 1023} refuses although each term alone fits (T600I-11; R:273-274).
    void C09_control_profile_data() {
        QTest::addColumn<bool>("over");
        QTest::addColumn<bool>("small");
        QTest::newRow("over") << true << false;
        QTest::newRow("exact") << false << true;
        QTest::newRow("sum") << true << true;
    }
    void C09_control_profile() {
        QFETCH(bool, over);
        QFETCH(bool, small);
        scenario([over, small] {
            AuthRig r([over, small](host::Options &o) {
                if (!small)
                    o.auth.control_total = 256;
                else {
                    o.auth.requests = o.auth.stage_records = 2;
                    o.auth.control_total = over ? 1023 : 1024;
                }
            });
            if (over) {
                failure(r.instance->start([](auto) {}), host::Failure::invalid_options);
                return require(r.instance->inspect().state != host::State::serving,
                               "Never serving");
            }
            r.start_auth();
            require(r.instance->inspect().state == host::State::serving, "Exact total starts");
        });
    }
    // R600I-4 / advisor 600.19 (C:422-431 "valid on its owning worker and IO/Qt owners",
    // "per-reader-owner nonregression without falsely ordering concurrent cross-thread
    // reads"; C:433-441 "can span a worker wait"): a real worker thread holding the moved job
    // reads its facade (holder: twice, nondecreasing); a thread not holding the job reads a copy
    // and gets elapsed_unavailable, revoking nothing (foreign); after cancellation the
    // worker's read is unavailable (revoked); Qt, IO and the worker read concurrently and each
    // reader's own sequence is nondecreasing, with no cross-thread order asserted (concurrent).
    void C10_worker_elapsed_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("holder") << 0;
        QTest::newRow("foreign") << 1;
        QTest::newRow("revoked") << 2;
        QTest::newRow("concurrent") << 3;
    }
    void C10_worker_elapsed() {
        QFETCH(int, variant);
        scenario([variant] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            auto job = ok(q.job(), "Job borrow on Qt");
            std::optional<auth::AuthElapsed> facade;
            std::vector<Read> reads, qt, io; // nothing asserts until the worker joined
            std::atomic<int> phase{0};
            const auto until = [&phase](int n) {
                const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
                while (phase.load() < n && std::chrono::steady_clock::now() < end)
                    std::this_thread::yield();
            };
            std::thread worker([&, held = std::move(job)]() mutable {
                auto got = held.elapsed();
                if (auto *e = std::get_if<auth::AuthElapsed>(&got)) {
                    facade = *e;
                    reads.push_back(e->read());
                    if (variant == 3) {
                        phase = 1; // T600I-14: keep reading while Qt and IO read, at least 201
                        while (reads.size() < 201 || phase.load() < 2)
                            reads.push_back(e->read());
                    } else
                        reads.push_back(e->read());
                    if (variant != 3) {
                        phase = 1;
                        until(2); // revoked: the Qt owner cancels Q here
                        reads.push_back(e->read());
                    }
                }
                phase = std::max(phase.load(), 1);
            });
            until(1);
            std::optional<Read> stray;
            if (variant == 1 && facade) // T600I-10: a different live thread, the holder alive
                std::thread([&] { stray = facade->read(); }).join();
            if (variant == 2)
                q.cancel();
            if (variant == 3 && facade)
                for (int i = 0; i < 50; ++i) {
                    r.elapsed->now += 1;
                    qt.push_back(facade->read());
                    io.push_back(r.transport->on_io([&] { return facade->read(); }));
                }
            phase = 2;
            worker.join();
            require(facade.has_value(), "The worker obtains the job's facade");
            require(variant != 1 || stray.has_value(), "The stray read was made");
            const auto values = [](std::vector<Read> &v, std::size_t n, const char *where) {
                std::vector<std::uint64_t> out;
                for (std::size_t i = 0; i < n; ++i)
                    out.push_back(ok(std::move(v[i]), where));
                require(std::is_sorted(out.begin(), out.end()), "A reader's reads never regress");
            };
            // foreign: also the holder's read after the stray one (T600I-10, revokes nothing).
            std::size_t held_reads = 2;
            if (variant == 1)
                held_reads = 3;
            else if (variant == 3)
                held_reads = reads.size();
            values(reads, held_reads, "The holding worker reads");
            if (variant == 1) {
                refused(*stray, AuthFailure::elapsed_unavailable, "A non-holder copy is foreign");
                require(q.status().state == auth::RequestState::live && !q.status().cause,
                        "A foreign read revokes nothing");
            }
            if (variant == 2)
                refused(reads[2], AuthFailure::elapsed_unavailable, "Unavailable after cancel");
            if (variant == 3) {
                require(reads.size() >= 201 && qt.size() == 50 && io.size() == 50,
                        "Every concurrent read was made");
                values(qt, 50, "Qt owner read");
                values(io, 50, "IO owner read");
            }
        });
    }
    // HC23 reachable part (C:399-403, C:613; 600.13 Q5): Q is cancelled while its stage
    // runs; the stage settles once with its actual truth and nothing is overwritten.
    void C08_stage_after_cancel() {
        scenario([] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            std::optional<auth::RequestStatus> cancelled;
            r.consumer->body = [&](auth::AuthExecution &e, auth::StageView) {
                (void)ok(bound_read(e), "Bound read");
                q.cancel();
                cancelled = q.status();
                return std::optional{reply("env")};
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage");
            r.wait([&] { return r.consumer->settled.size() == 1; }, "Old stage settles");
            r.wait([&] { return r.inspect_auth().stage_records == 0; }, "Its record drains");
            require(r.consumer->settled.size() == 1 &&
                        r.consumer->settled[0].transaction == TransactionOutcome::committed,
                    "Settled exactly once with actual truth");
            require(r.consumer->completions == 0 && r.transport->handoffs == 0 && cancelled &&
                        cancelled->state == auth::RequestState::ended &&
                        q.status().state == cancelled->state &&
                        q.status().cause == cancelled->cause,
                    "No completion or reply; the cancelled status is not overwritten");
        });
    }
};
QTEST_GUILESS_MAIN(Api013ResourcesTests)
#include "resources_tests.moc"
