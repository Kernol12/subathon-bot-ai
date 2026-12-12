// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 (#600) tests stage T1c: secrets, elapsed time, limits and copies, after advisor
// 600.13 (Q1-Q5). Same sources and timing as T1a: Q admitted at 1000 ms, edge 16000 ms.
// Synthetic, non-random secret bytes only. Admitted-path rows are simulated (R4).
#include "fixture.hpp"

#include <array>
#include <condition_variable>
#include <deque>
#include <functional>
#include <limits>
#include <mutex>
#include <sstream>
#include <thread>
#include <tuple>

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
// One real thread running one posted task at a time; run() returns once the task ran. C11
// uses it so every worker step happens on the same live thread, with no id reuse involved.
class Lane {
  public:
    Lane() : thread_([this] { loop(); }) {}
    ~Lane() {
        {
            std::lock_guard lock(mutex_);
            quit_ = true;
        }
        cv_.notify_all();
        thread_.join();
    }
    void run(std::function<void()> task) {
        std::unique_lock lock(mutex_);
        task_ = std::move(task);
        done_ = false;
        cv_.notify_all();
        cv_.wait(lock, [&] { return done_; });
    }

  private:
    void loop() {
        std::unique_lock lock(mutex_);
        for (;;) {
            cv_.wait(lock, [&] { return quit_ || task_; });
            if (!task_)
                return;
            auto task = std::move(task_);
            task_ = nullptr;
            lock.unlock();
            task();
            lock.lock();
            done_ = true;
            cv_.notify_all();
        }
    }
    std::mutex mutex_;
    std::condition_variable cv_;
    std::function<void()> task_;
    bool done_ = false, quit_ = false;
    std::thread thread_;
};
// Obtains the job borrow's AuthElapsed on the calling thread; `out` stays empty on refusal.
void obtain(auth::AuthJob &j, std::optional<auth::AuthElapsed> &out) {
    auto got = j.elapsed();
    if (auto *e = std::get_if<auth::AuthElapsed>(&got))
        out = *e;
}
bool q_live(const auth::AuthRequestHandle &q) {
    return q.status().state == auth::RequestState::live && !q.status().cause;
}
// C32: one thread_local per thread that runs `at_exit` from its destructor at thread exit.
// Thread-storage objects are destroyed in reverse order of construction ([basic.start.term]),
// so when a thread builds it before its first AuthElapsed::read(), it is destroyed after any
// per-thread storage that read creates.
struct ExitRead {
    std::function<void()> at_exit;
    ~ExitRead() {
        if (at_exit)
            at_exit();
    }
};
ExitRead &exit_read() {
    thread_local ExitRead late;
    return late;
}
// A pending revocation shows in status() only after the next owner turn. try_stage runs Q's
// owner-side gates at once, the revocation first (C:223-225), so an accepted stage that
// completes shows nothing was revoked without waiting for a turn.
void stage_passes(AuthRig &r, auth::AuthRequestHandle &q, const char *where) {
    read_body(r);
    const auto n = r.consumer->completions + 1;
    (void)ok(q.try_stage(StageKind::initial_read, payload("a")), where);
    r.wait([&] { return r.consumer->completions == n; }, "The stage completes");
}
// The four readers of C15-C16: the Qt owner, the peer's IO owner, worker W (obtained fa from
// its borrow A) and worker X (obtained fc from its own borrow C).
enum Reader { qt_reader, io_reader, w_reader, x_reader };
// C23-C24 (600.34): Q's job is lent to workers W, X and Y, one borrow each, and each obtains
// one facade from it on its own Lane in the row's obtaining order (0 wxy, 1 xyw, 2 ywx, as in
// C22). Readers: 0 Qt owner, 1 IO owner (both read W's facade), 2 W, 3 X, 4 Y. With
// foreign_override the Qt owner samples `now` and every other thread `foreign_now`.
struct FloorRig {
    AuthRig r;
    host::PeerLease p = (r.start_auth(), r.peer());
    auth::AuthRequestHandle q = r.admit(p, false);
    std::optional<auth::AuthJob> b[3];
    std::optional<auth::AuthElapsed> f[3];
    Lane lanes[3]; // W, X, Y
    explicit FloorRig(int order) {
        for (auto &j : b)
            j.emplace(ok(q.job(), "One borrow per worker"));
        for (int i = 0; i < 3; ++i) { // the order starts at worker `order`
            const int k = (order + i) % 3;
            lanes[k].run([this, k] { obtain(*b[k], f[k]); });
            require(f[k].has_value(), "The worker obtains its facade");
        }
        r.elapsed->foreign_override = true;
    }
    // Both samples become 1000 ms + ns.
    void at(std::uint64_t ns) { r.elapsed->now = r.elapsed->foreign_now = 1000 * ms + ns; }
    auth::AuthResult<std::uint64_t> read(int who) {
        if (who < 2)
            return who == 0 ? f[0]->read() : r.transport->on_io([&] { return f[0]->read(); });
        auth::AuthResult<std::uint64_t> out{AuthFailure::unavailable};
        lanes[who - 2].run([&] { out = f[who - 2]->read(); });
        return out;
    }
    // A reader reads 1000 ms + ns: allowed with that value, or refused with Q ended (C:437-438).
    void allowed(int who, std::uint64_t ns, const char *where) {
        require(ok(read(who), where) == 1000 * ms + ns, where);
    }
    void refused_ends_q(int who, const char *where) {
        refused(read(who), AuthFailure::elapsed_unavailable, where);
        r.wait([&] { return q.status().state == auth::RequestState::ended; },
               "A same-reader regression ends Q");
        require(q.status().cause == AuthFailure::elapsed_unavailable,
                "Q ends with elapsed_unavailable");
    }
};
// C26 (600.36): event names (C24's, plus yreturn) and the runs of 2-4 events between a floor
// and its next read: repeated and mixed borrow events (0-7), stray reads (8) and copies (9).
const char *const floor_event_names[] = {"wobtain", "xobtain", "qtobtain", "ioobtain", "take",
                                         "xreturn", "yreturn", "work_end", "stray",    "copy"};
const std::vector<int> floor_event_runs[] = {
    {0, 0},       {4, 4},       {5, 6}, {4, 5}, {0, 4, 5}, {4, 4, 4}, {2, 3, 4, 7},
    {1, 5, 4, 0}, {0, 0, 0, 0}, {9, 9}, {8, 8}, {8, 8, 8}, {8, 4, 8}};
// C27 (round 11, T600I-43 to -46): the cases of the round-11 case table, generated by its
// rows11.py; steps joined by "_". fl: F's floor read. Reads: oo (the other owner reader), xrd,
// wrd (allowed); srd (stray), m3 / wm3 (X / W after its facade's borrow returned), xfac / wfac
// (X / W through the other's facade): refused before sampling. <a> is the acting thread (q Qt,
// i IO, w W, x X, s a stray thread): <a>obt (from X's borrow; wobt: W from its own), take /
// <a>take (non-owner calls are not asserted), xret / wret0 (X / W returns its first borrow),
// wnew (W obtains from a new borrow), <a>tret (returns the newest taken borrow), work /
// <a>work, <a>cpy<k> (copies facade k), cend (the newest copy ends on its maker), <a>asg
// (assigns f1 into a copy of f0), <a>end<k> (facade k's last copy ends).
const char *const floor_cases[] = {
    "srd",
    "xret_fl_m3",
    "xret_fl_m3_m3",
    "xrd_xret_fl_m3",
    "fl_wret0_wm3_wnew",
    "fl_xfac",
    "xrd_fl_xfac",
    "fl_wfac",
    "wrd_fl_wfac",
    "xret_fl_srd_m3_xfac",
    "xret_fl_xfac_m3_srd",
    "fl_oo_wobt",
    "fl_wobt_oo",
    "fl_xrd_wobt",
    "fl_wobt_xrd",
    "fl_oo_xobt",
    "fl_xobt_oo",
    "fl_xrd_xobt",
    "fl_xobt_xrd",
    "fl_oo_qobt",
    "fl_qobt_oo",
    "fl_xrd_qobt",
    "fl_qobt_xrd",
    "fl_oo_iobt",
    "fl_iobt_oo",
    "fl_xrd_iobt",
    "fl_iobt_xrd",
    "fl_oo_take",
    "fl_take_oo",
    "fl_xrd_take",
    "fl_take_xrd",
    "fl_oo_xret",
    "fl_xret_oo",
    "fl_xrd_xret",
    "fl_oo_work",
    "fl_work_oo",
    "fl_xrd_work",
    "fl_work_xrd",
    "fl_oo_qcpy0",
    "fl_qcpy0_oo",
    "fl_xrd_qcpy0",
    "fl_qcpy0_xrd",
    "fl_oo_qend1",
    "fl_qend1_oo",
    "fl_xrd_qend1",
    "fl_qobt",
    "fl_iobt",
    "fl_wobt",
    "fl_xobt",
    "fl_sobt",
    "fl_take",
    "fl_itake",
    "fl_wtake",
    "fl_xtake",
    "fl_stake",
    "take_fl_qtret",
    "take_fl_itret",
    "take_fl_wtret",
    "take_fl_xtret",
    "take_fl_stret",
    "fl_take_qtret",
    "fl_take_itret",
    "fl_take_wtret",
    "fl_take_xtret",
    "fl_take_stret",
    "fl_wret0_wnew",
    "fl_work",
    "fl_iwork",
    "fl_wwork",
    "fl_xwork",
    "fl_swork",
    "fl_qcpy0_cend",
    "fl_qcpy1_cend",
    "fl_icpy0_cend",
    "fl_icpy1_cend",
    "fl_wcpy0_cend",
    "fl_wcpy1_cend",
    "fl_xcpy0_cend",
    "fl_xcpy1_cend",
    "fl_scpy0_cend",
    "fl_scpy1_cend",
    "fl_qasg",
    "fl_iasg",
    "fl_wasg",
    "fl_xasg",
    "fl_sasg",
    "fl_wobt_qend0",
    "fl_wobt_iend0",
    "fl_wobt_wend0",
    "fl_wobt_xend0",
    "fl_wobt_send0",
    "fl_qend1",
    "fl_iend1",
    "fl_wend1",
    "fl_xend1",
    "fl_send1",
    "fl_srd_take",
    "fl_take_srd",
    "fl_srd_wobt",
    "fl_wobt_srd",
    "fl_srd_qcpy0",
    "fl_qcpy0_srd",
    "fl_srd_qend1",
    "fl_qend1_srd",
    "xret_fl_m3_take",
    "xret_fl_take_m3",
    "xret_fl_m3_wobt",
    "xret_fl_wobt_m3",
    "xret_fl_m3_qcpy0",
    "xret_fl_qcpy0_m3",
    "xret_fl_m3_qend1",
    "fl_xfac_take",
    "fl_take_xfac",
    "fl_xfac_wobt",
    "fl_wobt_xfac",
    "fl_xfac_qcpy0",
    "fl_qcpy0_xfac",
    "fl_xfac_qend1",
    "fl_qend1_xfac",
};
// One C27 case on a FloorRig. Threads: 0 Qt owner, 1 IO owner, 2 W, 3 X, 5 a fresh stray
// thread. Qt and IO read through f0 (f1 once f0 has ended), W through its newest own facade.
struct FloorCase {
    FloorRig &g;
    explicit FloorCase(FloorRig &rig) : g(rig) {}
    std::optional<auth::AuthElapsed> wh;
    std::deque<std::optional<auth::AuthElapsed>> got;
    std::deque<std::pair<int, std::optional<auth::AuthElapsed>>> copies;
    std::deque<std::optional<auth::AuthJob>> taken;
    std::optional<auth::AuthElapsed> xh;           // C28: X's facade from a moved borrow (xobth)
    std::deque<std::optional<auth::AuthJob>> held; // C28: borrows moved out (<a>mv<j>)
    void on(int t, const std::function<void()> &fn) {
        if (t == 0)
            fn();
        else if (t == 1)
            g.r.transport->on_io([&] { fn(); });
        else if (t < 5)
            g.lanes[t - 2].run(fn);
        else
            std::thread(fn).join();
    }
    auth::AuthElapsed &via(int who) {
        if (who == 2 && wh)
            return *wh;
        if (who == 3 && xh)
            return *xh;
        if (who < 2)
            return g.f[0] ? *g.f[0] : *g.f[1];
        return *g.f[who - 2];
    }
    auth::AuthResult<std::uint64_t> read(int who) {
        auth::AuthResult<std::uint64_t> out{AuthFailure::unavailable};
        auto &e = via(who);
        on(who, [&] { out = e.read(); });
        return out;
    }
    void unsampled(int who, const auth::AuthElapsed &e, const char *where) {
        const auto n = g.r.elapsed->reads.load();
        auth::AuthResult<std::uint64_t> out{AuthFailure::unavailable};
        on(who, [&] { out = e.read(); });
        refused(out, AuthFailure::elapsed_unavailable, where);
        require(g.r.elapsed->reads.load() == n, "The refused read sampled nothing");
    }
    // One step at 1000 ms + ns; f is F (0 Qt, 1 IO, 2 W).
    void step(const std::string &t, int f, std::uint64_t ns) {
        const int a = t[0] == 'q' ? 0 : t[0] == 'i' ? 1 : t[0] == 'w' ? 2 : t[0] == 'x' ? 3 : 5;
        const int k = t.back() - '0';
        const auto rest = t.substr(1);
        if (t == "oo" || t == "xrd" || t == "wrd") {
            const int o = t != "oo" ? a : f == 0 ? 1 : 0;
            require(ok(read(o), "Another reader reads") == 1000 * ms + ns,
                    "Another reader reads (no order across readers)");
        } else if (t == "srd")
            unsampled(5, via(0), "A stray thread is no reader");
        else if (t == "m3" || t == "wm3")
            unsampled(t == "m3" ? 3 : 2, *g.f[t == "m3"], "M3: the facade's borrow returned");
        else if (t == "xfac" || t == "wfac")
            unsampled(a, *g.f[a == 2], "A worker is no reader of another worker's facade");
        else if (t == "wobt" || t == "wnew") {
            if (t == "wnew")
                taken.push_back(ok(g.q.job(), "A new borrow for W"));
            auto &j = t == "wnew" ? *taken.back() : *g.b[0];
            on(2, [&] { obtain(j, wh); });
            require(wh.has_value(), "W obtains a facade from its live borrow");
        } else if (rest == "obt") {
            auto &h = got.emplace_back();
            on(a, [&] { obtain(*g.b[1], h); });
            require(a == 5 || h.has_value(), "The holder obtains a facade");
        } else if (t == "take")
            taken.push_back(ok(g.q.job(), "The Qt owner takes a borrow"));
        else if (rest == "take")
            on(a, [&] { (void)g.q.job(); });
        else if (t == "xret" || t == "wret0")
            on(a, [&] { g.b[a - 2].reset(); });
        else if (rest == "tret") {
            auto j = std::move(taken.back());
            taken.pop_back();
            on(a, [&] { j.reset(); });
        } else if (t == "work")
            g.q.end_password_work();
        else if (rest == "work")
            on(a, [&] { g.q.end_password_work(); });
        else if (rest.starts_with("cpy")) {
            auto &c = copies.emplace_back(a, std::nullopt);
            on(a, [&] { c.second = *g.f[k]; });
        } else if (t == "cend") {
            auto &c = copies.back();
            on(c.first, [&] { c.second.reset(); });
        } else if (rest == "asg") {
            auto &c = copies.emplace_back(a, *g.f[0]);
            on(a, [&] { *c.second = *g.f[1]; });
        } else if (rest.starts_with("end"))
            on(a, [&] { g.f[k].reset(); });
        else if (t == "hmv") {
            auto moved = std::move(g.q);
            g.q = std::move(moved);
        } else if (rest.starts_with("mva")) { // slot T = std::move(slot S); slots 0, 1, t
            const auto slot = [&](char c) -> std::optional<auth::AuthJob> & {
                return c == 't' ? taken.back() : g.b[c - '0'];
            };
            auto &to = slot(t[4]);
            auto &from = slot(t[5]);
            on(a, [&] { *to = std::move(*from); });
        } else if (rest.starts_with("mv")) {
            auto &h = held.emplace_back();
            on(a, [&] { h.emplace(std::move(*g.b[k])); });
        } else if (rest == "hret") {
            auto j = std::move(held.back());
            held.pop_back();
            on(a, [&] { j.reset(); });
        } else if (rest.starts_with("mfend"))
            on(a, [&] { g.b[k].reset(); });
        else if (rest == "obth") {
            on(a, [&] { obtain(*held.back(), xh); });
            require(xh.has_value(), "The new holder obtains its own facade");
        } else if (rest.starts_with("pw"))
            on(a, [&] { (void)g.b[k]->password(); });
        else if (rest == "stat")
            on(a, [&] { (void)g.q.status(); });
        else if (rest == "asgs0") {
            auto &c = copies.emplace_back(a, *g.f[1]);
            on(a, [&] { *c.second = *g.f[0]; });
        } else if (rest == "asgself")
            on(a, [&] {
                const auto &self = *g.f[0];
                *g.f[0] = self;
            });
        else if (rest == "asgl0" || rest == "asgl1")
            on(a, [&] { *g.f[k] = *g.f[1 - k]; });
        else if (rest == "tmv") { // round 13: the newest taken borrow moves to a new holder
            auto &h = held.emplace_back();
            on(a, [&] { h.emplace(std::move(*taken.back())); });
        } else if (rest == "cdrop") { // the newest copy ends on thread a and leaves the list
            auto c = std::move(copies.back());
            copies.pop_back();
            on(a, [&] { c.second.reset(); });
        } else if (rest == "gend") { // the newest obtained facade ends on thread a
            auto h = std::move(got.back());
            got.pop_back();
            on(a, [&] { h.reset(); });
        } else if (rest.starts_with("asgc")) { // a copy of f<k> = f<k>: same facade, other object
            auto &c = copies.emplace_back(a, *g.f[k]);
            on(a, [&] { *c.second = *g.f[k]; });
        } else if (t == "hempty") { // handle moves with an empty source and an empty target
            auto moved = std::move(g.q);
            auth::AuthRequestHandle empty(std::move(g.q));
            g.q = std::move(empty);
            g.q = std::move(moved);
        } else if (t == "stg") { // Q4 (600.44): an owner try_stage samples the Qt reader
            const auto n = g.r.consumer->completions + 1;
            (void)ok(g.q.try_stage(StageKind::initial_read, payload("a")), "The owner stages");
            g.r.wait([&] { return g.r.consumer->completions == n; }, "The stage completes");
        } else if (rest.starts_with("bret")) // thread a returns b<k>
            on(a, [&] { g.b[k].reset(); });
        else
            require(false, "A known C27 step");
        require(q_live(g.q), "The step revokes nothing");
    }
};
// C28 (round 12, T600I-47 to -50): the cases of the round-12 matrix (case-table-r12.md),
// generated by its rows12.py, with the C27 steps plus: <a>mv<j> (moves b<j> to a new holder),
// <a>hret (the holder returns it), <a>mfend<j> (the moved-from b<j> ends), xobth (X obtains
// from the holder and reads through it), <a>mva<T><S> (slot T = std::move(slot S); 0, 1, t),
// <a>pw<j> (password view), <a>stat (status()), hmv (handle move), <a>asgl0 (f0 = f1),
// <a>asgl1 (f1 = f0), <a>asgs0 (a copy of f1 = f0), <a>asgself (f0 = f0).
const char *const floor_op_cases[] = {
    "fl_qmv0",
    "fl_qmv0_qhret_wnew",
    "fl_qmv0_qmfend0",
    "fl_qmv1",
    "fl_qmv1_qhret",
    "fl_qmv1_qmfend1",
    "take_fl_qmvat0",
    "take_fl_qmvat1",
    "take_fl_qmva0t_wnew",
    "take_fl_qmva1t",
    "fl_qmva01_wnew",
    "fl_qmva10",
    "fl_imv0",
    "fl_imv0_ihret_wnew",
    "fl_imv0_imfend0",
    "fl_imv1",
    "fl_imv1_ihret",
    "fl_imv1_imfend1",
    "take_fl_imvat0",
    "take_fl_imvat1",
    "take_fl_imva0t_wnew",
    "take_fl_imva1t",
    "fl_imva01_wnew",
    "fl_imva10",
    "fl_wmv0",
    "fl_wmv0_whret_wnew",
    "fl_wmv0_wmfend0",
    "fl_wmv1",
    "fl_wmv1_whret",
    "fl_wmv1_wmfend1",
    "take_fl_wmvat0",
    "take_fl_wmvat1",
    "take_fl_wmva0t_wnew",
    "take_fl_wmva1t",
    "fl_wmva01_wnew",
    "fl_wmva10",
    "fl_xmv0",
    "fl_xmv0_xhret_wnew",
    "fl_xmv0_xmfend0",
    "fl_xmv1",
    "fl_xmv1_xhret",
    "fl_xmv1_xmfend1",
    "take_fl_xmvat0",
    "take_fl_xmvat1",
    "take_fl_xmva0t_wnew",
    "take_fl_xmva1t",
    "fl_xmva01_wnew",
    "fl_xmva10",
    "fl_smv0",
    "fl_smv0_shret_wnew",
    "fl_smv0_smfend0",
    "fl_smv1",
    "fl_smv1_shret",
    "fl_smv1_smfend1",
    "take_fl_smvat0",
    "take_fl_smvat1",
    "take_fl_smva0t_wnew",
    "take_fl_smva1t",
    "fl_smva01_wnew",
    "fl_smva10",
    "fl_xmv0_xfac",
    "fl_xmv0_xobth_xrd",
    "fl_srd_srd",
    "fl_srd_srd_srd",
    "xret_fl_m3_m3_m3",
    "xrd_xret_fl_m3_m3",
    "xrd_xret_fl_m3_m3_m3",
    "fl_xfac_xfac",
    "fl_xfac_xfac_xfac",
    "xrd_fl_xfac_xfac",
    "xrd_fl_xfac_xfac_xfac",
    "fl_wret0_wm3_wm3_wnew",
    "fl_wret0_wm3_wm3_wm3_wnew",
    "wrd_fl_wret0_wm3_wnew",
    "wrd_fl_wret0_wm3_wm3_wnew",
    "wrd_fl_wret0_wm3_wm3_wm3_wnew",
    "fl_wfac_wfac",
    "fl_wfac_wfac_wfac",
    "wrd_fl_wfac_wfac",
    "wrd_fl_wfac_wfac_wfac",
    "fl_wobt_qasgl0",
    "fl_qasgs0",
    "fl_qasgl1",
    "fl_qasgself",
    "fl_wobt_iasgl0",
    "fl_iasgs0",
    "fl_iasgl1",
    "fl_iasgself",
    "fl_wobt_wasgl0",
    "fl_wasgs0",
    "fl_wasgl1",
    "fl_wasgself",
    "fl_wobt_xasgl0",
    "fl_xasgs0",
    "fl_xasgl1",
    "fl_xasgself",
    "fl_wobt_sasgl0",
    "fl_sasgs0",
    "fl_sasgl1",
    "fl_sasgself",
    "fl_qcpy0_oo_cend",
    "fl_qcpy0_cend_oo",
    "fl_qcpy0_xrd_cend",
    "fl_qcpy0_cend_xrd",
    "fl_oo_qasg",
    "fl_qasg_oo",
    "fl_xrd_qasg",
    "fl_qasg_xrd",
    "fl_wobt_oo_qasgl0",
    "fl_wobt_qasgl0_oo",
    "fl_wobt_xrd_qasgl0",
    "fl_wobt_qasgl0_xrd",
    "fl_oo_qasgs0",
    "fl_qasgs0_oo",
    "fl_xrd_qasgs0",
    "fl_qasgs0_xrd",
    "fl_oo_qasgl1",
    "fl_qasgl1_oo",
    "fl_xrd_qasgl1",
    "fl_oo_qasgself",
    "fl_qasgself_oo",
    "fl_xrd_qasgself",
    "fl_qasgself_xrd",
    "fl_wobt_oo_qend0",
    "fl_wobt_qend0_oo",
    "fl_wobt_xrd_qend0",
    "fl_wobt_qend0_xrd",
    "take_fl_oo_qtret",
    "take_fl_qtret_oo",
    "take_fl_xrd_qtret",
    "take_fl_qtret_xrd",
    "fl_oo_itake",
    "fl_itake_oo",
    "fl_xrd_itake",
    "fl_itake_xrd",
    "fl_oo_iwork",
    "fl_iwork_oo",
    "fl_xrd_iwork",
    "fl_iwork_xrd",
    "fl_oo_istat",
    "fl_istat_oo",
    "fl_xrd_istat",
    "fl_istat_xrd",
    "fl_oo_wpw0",
    "fl_wpw0_oo",
    "fl_xrd_wpw0",
    "fl_wpw0_xrd",
    "fl_oo_qmv1",
    "fl_qmv1_oo",
    "fl_xrd_qmv1",
    "fl_qmv1_xrd",
    "fl_qmv1_oo_qhret",
    "fl_qmv1_qhret_oo",
    "fl_qmv1_xrd_qhret",
    "fl_qmv1_oo_qmfend1",
    "fl_qmv1_qmfend1_oo",
    "fl_qmv1_xrd_qmfend1",
    "fl_qmv1_qmfend1_xrd",
    "take_fl_oo_qmvat1",
    "take_fl_qmvat1_oo",
    "take_fl_xrd_qmvat1",
    "take_fl_qmvat1_xrd",
    "fl_oo_hmv",
    "fl_hmv_oo",
    "fl_xrd_hmv",
    "fl_hmv_xrd",
    "fl_qasg_qasg",
    "fl_qasg_qasg_qasg",
    "fl_qmv1_qmv0",
    "fl_qcpy0_cend_qcpy1_cend",
    "fl_qasgs0_qmv1_istat",
    "fl_qmv1_qasg_qcpy0_cend",
    "take_fl_qtret_qmv1_qhret",
    "fl_wpw0_xpw1",
    // Round 13 (T600I-51 to -53; case-table-r13.md, rows13.py): per-kind counts 2 and 3, every
    // allowed actor, every operand state; bret<k>, tmv, cdrop, gend, asgc<k>, hempty as in step().
    "fl_qobt_qobt",
    "fl_qobt_qobt_qobt",
    "fl_take_take",
    "fl_take_take_take",
    "take_take_fl_qtret_qtret",
    "take_take_take_fl_qtret_qtret_qtret",
    "fl_qmv0_qmv1_qmv2",
    "take_fl_qmvat0_qmva1t",
    "take_fl_qmvat0_qmva1t_qmvat1",
    "fl_qmv1_qmv2_qmfend1_qmfend2",
    "fl_qmv0_qmv1_qmv2_qmfend0_qmfend1_qmfend2",
    "fl_qmv1_qmv2_qhret_qhret",
    "fl_qmv0_qmv1_qmv2_qhret_qhret_qhret_wnew",
    "fl_qmv1_qobth_qobth",
    "fl_qmv1_qobth_qobth_qobth",
    "fl_qpw0_qpw0",
    "fl_qpw0_qpw0_qpw0",
    "fl_work_work",
    "fl_work_work_work",
    "fl_qcpy0_qcpy0",
    "fl_qcpy0_qcpy0_qcpy0",
    "fl_qcpy0_qcpy0_qcdrop_qcdrop",
    "fl_qcpy0_qcpy0_qcpy0_qcdrop_qcdrop_qcdrop",
    "fl_qend1_qend2",
    "fl_qobt_qend1_qend2_qgend",
    "fl_itake_itake",
    "fl_itake_itake_itake",
    "fl_iwork_iwork",
    "fl_iwork_iwork_iwork",
    "fl_istat_istat",
    "fl_istat_istat_istat",
    "fl_hmv_hmv",
    "fl_hmv_hmv_hmv",
    "fl_qpw0",
    "fl_qpw1",
    "fl_qstat",
    "fl_qmv1_qobth",
    "fl_qbret0_wnew",
    "fl_qbret1",
    "fl_qcpy0_qcdrop",
    "fl_qcpy1_qcdrop",
    "fl_ipw0",
    "fl_ipw1",
    "fl_istat",
    "fl_imv1_iobth",
    "fl_qmv1_iobth",
    "fl_ibret0_wnew",
    "fl_ibret1",
    "fl_qcpy0_icdrop",
    "fl_qcpy1_icdrop",
    "fl_wpw0",
    "fl_wpw1",
    "fl_wstat",
    "fl_wmv1_wobth",
    "fl_qmv1_wobth",
    "fl_wbret0_wnew",
    "fl_wbret1",
    "fl_qcpy0_wcdrop",
    "fl_qcpy1_wcdrop",
    "fl_xpw0",
    "fl_xpw1",
    "fl_xstat",
    "fl_xmv1_xobth",
    "fl_qmv1_xobth",
    "fl_xbret0_wnew",
    "fl_xbret1",
    "fl_qcpy0_xcdrop",
    "fl_qcpy1_xcdrop",
    "fl_spw0",
    "fl_spw1",
    "fl_sstat",
    "fl_smv1_sobth",
    "fl_qmv1_sobth",
    "fl_sbret0_wnew",
    "fl_sbret1",
    "fl_qcpy0_scdrop",
    "fl_qcpy1_scdrop",
    "take_fl_qtmv",
    "fl_qmv1_qmv1",
    "fl_qmv0_qmv0",
    "take_fl_qmv0_qmva0t",
    "take_fl_qmv1_qmva1t",
    "fl_qmv0_qmva01",
    "fl_qmv1_qmva10",
    "take_fl_qtmv_qmvat0",
    "take_fl_qtmv_qmvat1",
    "fl_qmv1_qmva01_wnew",
    "fl_qmv0_qmva10",
    "take_fl_qmv1_qmvat1",
    "take_fl_qtmv_qmva0t_wnew",
    "take_fl_qtmv_qmva1t",
    "fl_qmv0_qmv1_qmva01",
    "fl_qmv0_qmv1_qmva10",
    "fl_qmv1_qmv1_qhret",
    "fl_hempty",
    "fl_qcpy1_qcpy1",
    "fl_wobt_qcpy1_qasgl0",
    "fl_qcpy0_qasgl1",
    "fl_qcpy1_qasg",
    "fl_qcpy0_qasgs0",
    "fl_qasgc0",
    "fl_qasgc1",
    "fl_qmv1_oo_xobth",
    "fl_qmv1_xobth_oo",
    "fl_qmv1_xrd_xobth",
    "fl_qmv1_xobth_xrd",
};
// C29 (Q4, 600.44): the round-13 rows in which an owner try_stage (stg) takes the place of a Qt
// read, generated by rows13.py. F is IO or W only (case-table-r13.md section 5).
const char *const floor_stage_cases[] = {
    "fl_stg",
    "stg_fl",
    "fl_stg_stg",
    "fl_stg_stg_stg",
    "fl_oo_stg",
    "fl_stg_oo",
    "fl_xrd_stg",
    "fl_stg_xrd",
    "fl_stg_wobt",
    "fl_wobt_stg",
    "fl_stg_xobt",
    "fl_xobt_stg",
    "fl_stg_qobt",
    "fl_qobt_stg",
    "fl_stg_iobt",
    "fl_iobt_stg",
    "fl_stg_take",
    "fl_take_stg",
    "fl_stg_xret",
    "fl_xret_stg",
    "fl_stg_work",
    "fl_work_stg",
    "fl_stg_qcpy0",
    "fl_qcpy0_stg",
    "fl_stg_qend1",
    "fl_qend1_stg",
    "fl_qcpy0_stg_cend",
    "fl_qcpy0_cend_stg",
    "fl_stg_qasg",
    "fl_qasg_stg",
    "fl_wobt_stg_qasgl0",
    "fl_wobt_qasgl0_stg",
    "fl_stg_qasgs0",
    "fl_qasgs0_stg",
    "fl_stg_qasgl1",
    "fl_qasgl1_stg",
    "fl_stg_qasgself",
    "fl_qasgself_stg",
    "fl_wobt_stg_qend0",
    "fl_wobt_qend0_stg",
    "take_fl_stg_qtret",
    "take_fl_qtret_stg",
    "fl_stg_itake",
    "fl_itake_stg",
    "fl_stg_iwork",
    "fl_iwork_stg",
    "fl_stg_istat",
    "fl_istat_stg",
    "fl_stg_wpw0",
    "fl_wpw0_stg",
    "fl_stg_qmv1",
    "fl_qmv1_stg",
    "fl_qmv1_stg_qhret",
    "fl_qmv1_qhret_stg",
    "fl_qmv1_stg_qmfend1",
    "fl_qmv1_qmfend1_stg",
    "take_fl_stg_qmvat1",
    "take_fl_qmvat1_stg",
    "fl_stg_hmv",
    "fl_hmv_stg",
    "fl_qmv1_stg_xobth",
    "fl_qmv1_xobth_stg",
};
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
    // Reader lifetime (V600I-1, V600I-2, advisor 600.21; table reader-lifetime-*.md). C:423-426
    // "valid on its owning worker and IO/Qt owners ... Check host lifetime, job membership/
    // cancellation before forwarding, and per-reader-owner nonregression"; C:430 "Revocation
    // makes it unavailable"; C:437-438 a regression cancels Q; 600.19: the worker reader is the
    // thread that holds the job. Variants:
    // - returned_same: the worker returns its borrow and reads on the SAME thread: unavailable,
    //   nothing revoked; the Qt and IO owners still read.
    // - holder_exited: the holding thread exits (the borrow outlives it elsewhere); a new thread
    //   reads: unavailable, nothing revoked; the Qt and IO owners still read.
    // - second_worker: a copy read below the floor its original set is refused and cancels Q
    //   (T600I-20). second_facade_worker: a copy reads the worker's value, and a second facade
    //   of the same job keeps the floor: a read below it is refused and cancels Q.
    // - second_qt / second_io: the same across facades for the Qt and the IO owner (second_qt
    //   and job_freed obtain their facades on the Lane and read them on Qt, T600I-22).
    // - work_ended: password work ended while the worker still holds the job: it, the Qt and
    //   the IO owner still read.
    // - job_freed (advisor 600.22, Q-RL1 (i)): password work ended and the last borrow returned,
    //   so the job is freed: Qt and IO reads are unavailable, nothing revoked, Q stays live.
    // - cancelled / host_revoked (a policy change seen at the next use) / peer_closed: Qt, IO
    //   and worker reads are all unavailable.
    void C11_reader_lifetime_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("returned_same") << 0;
        QTest::newRow("holder_exited") << 1;
        QTest::newRow("second_worker") << 2;
        QTest::newRow("second_qt") << 3;
        QTest::newRow("work_ended") << 4;
        QTest::newRow("cancelled") << 5;
        QTest::newRow("host_revoked") << 6;
        QTest::newRow("peer_closed") << 7;
        QTest::newRow("second_io") << 8;
        QTest::newRow("job_freed") << 9;
        QTest::newRow("second_facade_worker") << 10;
    }
    void C11_reader_lifetime() {
        QFETCH(int, variant);
        scenario([variant] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> held;
            held.emplace(ok(q.job(), "Job borrow on Qt"));
            const auto live = [&] {
                return q.status().state == auth::RequestState::live && !q.status().cause;
            };
            const auto ended = [&](AuthFailure cause, const char *where) {
                r.wait([&] { return q.status().state == auth::RequestState::ended; }, where);
                require(q.status().cause == cause, where);
            };
            if (variant == 8) { // two facades, both read on the peer's IO owner
                auto f1 = ok(held->elapsed(), "First facade");
                r.elapsed->now = 1000 * ms + 100;
                require(ok(r.transport->on_io([&] { return f1.read(); }),
                           "IO read, first facade") == 1000 * ms + 100,
                        "IO value");
                auto f2 = ok(held->elapsed(), "Second facade of the same job");
                r.elapsed->now = 1000 * ms + 99;
                refused(r.transport->on_io([&] { return f2.read(); }),
                        AuthFailure::elapsed_unavailable,
                        "The IO floor holds across facades of the job");
                return ended(AuthFailure::elapsed_unavailable, "An IO regression cancels Q");
            }
            std::optional<auth::AuthElapsed> f, f2;
            std::vector<Read> worker;
            std::optional<Lane> lane;
            lane.emplace();
            lane->run([&] {
                auto got = held->elapsed();
                if (auto *e = std::get_if<auth::AuthElapsed>(&got))
                    f = *e;
                worker.push_back(f ? f->read() : Read{AuthFailure::unavailable});
            });
            require(f.has_value(), "The holding worker obtains the facade");
            const auto first = ok(std::move(worker[0]), "The holding worker reads");
            const auto all_refused = [&](const char *where) {
                refused(f->read(), AuthFailure::elapsed_unavailable, where);
                refused(r.transport->on_io([&] { return f->read(); }),
                        AuthFailure::elapsed_unavailable, where);
                lane->run([&] { worker.push_back(f->read()); });
                refused(worker.back(), AuthFailure::elapsed_unavailable, where);
            };
            switch (variant) {
            case 0:
                lane->run([&] {
                    held.reset(); // the borrow returns on the worker thread
                    worker.push_back(f->read());
                });
                refused(worker[1], AuthFailure::elapsed_unavailable,
                        "Same thread after its borrow returned: no longer a reader");
                require(live(), "The refused read revokes nothing");
                (void)ok(f->read(), "The Qt owner still reads");
                (void)ok(r.transport->on_io([&] { return f->read(); }), "The IO owner still reads");
                return;
            case 1: {
                lane.reset(); // the holding thread exits; the borrow lives on in this scope
                std::optional<Read> stray;
                std::thread([&] { stray = f->read(); }).join();
                refused(*stray, AuthFailure::elapsed_unavailable,
                        "A thread after the holder exited is no reader");
                require(live(), "The refused read revokes nothing");
                (void)ok(f->read(), "The Qt owner still reads");
                (void)ok(r.transport->on_io([&] { return f->read(); }), "The IO owner still reads");
                return;
            }
            case 2: { // T600I-20: the copy is read below the floor the original set
                r.elapsed->now = 1000 * ms + 100;
                std::optional<auth::AuthElapsed> copy;
                lane->run([&] {
                    worker.push_back(f->read());
                    copy = *f;
                });
                require(ok(std::move(worker[1]), "Worker read") == 1000 * ms + 100, "Worker value");
                r.elapsed->now = 1000 * ms + 99;
                lane->run([&] { worker.push_back(copy->read()); });
                refused(worker[2], AuthFailure::elapsed_unavailable,
                        "A copy shares the worker's floor");
                return ended(AuthFailure::elapsed_unavailable, "A worker regression cancels Q");
            }
            case 3: // T600I-22: obtained on the Lane, read on Qt: the Qt floor alone
                lane->run([&] {
                    auto got = held->elapsed();
                    if (auto *e = std::get_if<auth::AuthElapsed>(&got))
                        f2 = *e;
                });
                require(f2.has_value(), "Second facade of the same job");
                r.elapsed->now = 1000 * ms + 100;
                require(ok(f->read(), "Qt read, first facade") == 1000 * ms + 100, "Qt value");
                r.elapsed->now = 1000 * ms + 99;
                refused(f2->read(), AuthFailure::elapsed_unavailable,
                        "The Qt floor holds across facades of the job");
                return ended(AuthFailure::elapsed_unavailable, "A Qt regression cancels Q");
            case 9: // T600I-22: obtained on the Lane; the job freed when the Lane's borrow returns
                (void)ok(f->read(), "Qt read while the job exists");
                q.end_password_work();
                (void)ok(f->read(), "Qt read: work ended, the borrow still out");
                (void)ok(r.transport->on_io([&] { return f->read(); }),
                         "IO read, borrow still out");
                lane->run([&] { held.reset(); }); // the last borrow returns
                r.wait([&] { return !r.inspect_auth().permit_held; }, "The job is freed");
                refused(f->read(), AuthFailure::elapsed_unavailable, "Qt read after the job freed");
                refused(r.transport->on_io([&] { return f->read(); }),
                        AuthFailure::elapsed_unavailable, "IO read after the job freed");
                require(live(), "Nothing revoked; Q stays live");
                return stage_passes(r, q, "The membership refusals revoked nothing (gates)");
            case 10:
                r.elapsed->now = 1000 * ms + 100;
                lane->run([&] {
                    worker.push_back(f->read());
                    auto copy = *f;
                    worker.push_back(copy.read());
                    auto got = held->elapsed();
                    if (auto *e = std::get_if<auth::AuthElapsed>(&got))
                        f2 = *e;
                });
                require(ok(std::move(worker[1]), "Worker read") == 1000 * ms + 100 &&
                            ok(std::move(worker[2]), "Read through a copy") == 1000 * ms + 100,
                        "A copy reads the worker's value");
                require(f2.has_value(), "Second facade of the same job");
                r.elapsed->now = 1000 * ms + 99;
                lane->run([&] { worker.push_back(f2->read()); });
                refused(worker[3], AuthFailure::elapsed_unavailable,
                        "The worker floor holds across facades of the job");
                return ended(AuthFailure::elapsed_unavailable, "A worker regression cancels Q");
            case 4:
                q.end_password_work(); // the worker still holds the job (C:329-332)
                lane->run([&] { worker.push_back(f->read()); });
                require(ok(std::move(worker[1]), "The holding worker still reads") >= first,
                        "Nondecreasing");
                (void)ok(f->read(), "The Qt owner still reads");
                (void)ok(r.transport->on_io([&] { return f->read(); }), "The IO owner still reads");
                return require(live(), "Q stays live");
            case 5:
                q.cancel();
                return all_refused("After cancellation no reader reads");
            case 6: // a host revocation, observed at the next use (C:309-313, as B02 before_post)
                r.publish_g2();
                refused(q.try_stage(StageKind::initial_read, payload("a")),
                        AuthFailure::unavailable, "The use sees the superseded pin");
                ended(AuthFailure::unavailable, "Q revoked by the policy change");
                return all_refused("After host revocation no reader reads");
            default:
                r.disconnect(p);
                ended(AuthFailure::disconnected, "Q ends at the peer's close");
                return all_refused("After the peer closed no reader reads");
            }
        });
    }
    // V600P-1 (advisor 600.51, 600.53 Q2; table identity.md): the IO owner retires inside the
    // host's stop, before the auth sweep ends Q (fence_stop, then the sweep, in one turn). In
    // that window a thread carrying the joined IO thread's recycled id is not the IO owner's
    // reader (600.24: the Qt owner, the IO owner, or the obtainer while its borrow is live;
    // C:423-428):
    // - value / failed / regression: it reads W's facade (source available; source failing; IO
    //   floor 1000 ms+100, source at +99): refused, no source sample, and Q's revocation is
    //   unchanged, so the stop ends Q with stopping (C:215, as B08).
    // - obtain: it obtains its own facade from live borrow A and reads at +99, below the IO
    //   floor. The window lies after the consumed stop (api_host.cpp:918) and before the sweep:
    //   the stop cancels Q (C:530-532) and the facade checks cancellation (C:426-427, C:430),
    //   so the contract serves or refuses this read (advisor 600.55 Q1; neither is pinned).
    //   Exactly one holds: served under its own floor (600.24, 600.27 F7): +99, 1 sample; or
    //   refused with 0 samples (advisor 600.57 Q1): at the read, elapsed_unavailable (C:422-423,
    //   C:430, 600.15 C3); at the obtain, exactly elapsed_unavailable or stopping (C:422; the
    //   post-fence stopping of lifecycle corrections-2 l.25 and of AuthRequestHandle::job(),
    //   api_host_auth.cpp:950-951).
    //   Never judged against the retired IO owner's floor (a sampled refusal), and nothing is
    //   revoked: Q ends stopping.
    void C30_retired_io_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("value") << 0;
        QTest::newRow("failed") << 1;
        QTest::newRow("regression") << 2;
        QTest::newRow("obtain") << 3;
    }
    void C30_retired_io() {
        QFETCH(int, variant);
        scenario([variant] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> a;
            a.emplace(ok(q.job(), "Borrow A on Qt"));
            Lane w;
            std::optional<auth::AuthElapsed> f;
            w.run([&] { obtain(*a, f); });
            require(f.has_value(), "W obtains f from A");
            if (variant >= 2) {
                r.elapsed->now = 1000 * ms + 100;
                require(ok(r.transport->on_io([&] { return f->read(); }), "IO owner read") ==
                            1000 * ms + 100,
                        "The IO floor is 1000 ms+100");
            }
            const auto io = r.transport->io_thread;
            struct {
                bool ran = false, live = false, matched = false, obtain_refused = false;
                std::optional<Read> got;
                std::uint64_t samples = 0;
            } seen;
            // On the Qt owner, with the IO thread joined and before the auth sweep. It asserts
            // nothing itself (it runs inside the host's turn); the row checks what it saw.
            r.transport->retire_in_stop = [&] {
                seen.ran = true;
                seen.live = q_live(q);
                r.elapsed->available = variant != 1;
                if (variant >= 2)
                    r.elapsed->now = 1000 * ms + 99;
                const auto before = r.elapsed->reads.load();
                for (int i = 0; i < 64 && !seen.matched; ++i) // forces the recycled id
                    std::thread([&] {
                        if (std::this_thread::get_id() != io)
                            return;
                        seen.matched = true;
                        std::optional<auth::AuthElapsed> own;
                        auto why = AuthFailure::unavailable; // the obtain's own refusal, if any
                        if (variant == 3) {
                            auto got = a->elapsed();
                            if (auto *e = std::get_if<auth::AuthElapsed>(&got))
                                own = *e;
                            else if (auto *x = std::get_if<AuthFailure>(&got)) {
                                why = *x;
                                seen.obtain_refused = true;
                            }
                        }
                        const auto &g = variant == 3 ? own : f;
                        seen.got = g ? g->read() : Read{why};
                    }).join();
                seen.samples = r.elapsed->reads.load() - before;
                r.elapsed->available = true;
            };
            r.instance->request_stop();
            r.wait([&] { return seen.ran && q.status().state == auth::RequestState::ended; },
                   "The stop retires the IO owner, then ends Q");
            require(seen.matched && seen.live, "A recycled IO id reads while Q is still live");
            if (variant == 3) { // 600.55 Q1: exactly one branch holds
                const auto *value = std::get_if<std::uint64_t>(&*seen.got);
                const auto *why = std::get_if<AuthFailure>(&*seen.got);
                const bool served = value && *value == 1000 * ms + 99 && seen.samples == 1;
                // 600.57 Q1: a refused read says elapsed_unavailable; a refused obtain says
                // exactly elapsed_unavailable or stopping, and any other token fails the row.
                const bool token = why && (*why == AuthFailure::elapsed_unavailable ||
                                           (seen.obtain_refused && *why == AuthFailure::stopping));
                const bool denied = token && seen.samples == 0;
                require(served != denied,
                        "Its own floor (+99, 1 sample) or refused with 0 samples (read: "
                        "elapsed_unavailable; obtain: elapsed_unavailable or stopping)");
            } else {
                refused(*seen.got, AuthFailure::elapsed_unavailable,
                        "A recycled IO id is no reader");
                require(seen.samples == 0, "Refused before the source was sampled");
            }
            require(q.status().cause == AuthFailure::stopping, "Nothing revoked: the stop ends Q");
            f.reset();
            a.reset();
            r.stop();
        });
    }
    // V600P-2 (advisor 600.51, 600.53 Q1; table storage.md): a job keeps only the floors of its
    // living, eligible workers (C:78, 600.20, R600I-2(c); 600.24; 600.27 F7), as counted by
    // AuthInspection::worker_floors:
    // - bound: 8 workers pass one at a time on borrow A (obtain, read, exit): 1 while each lives,
    //   0 after the last exited.
    // - job_retired: 4 living workers obtained and read: 4; work ends and A returns, so the job
    //   is freed while Q stays live and the 4 still live: 0.
    // - f7: W1 reads fa (from A) at 1000 ms+100 and drops it; 3 workers pass on A; W1 obtains fb
    //   from borrow B: 1; W1 reads fb at +99: refused, and the regression cancels Q (C:437-438).
    void C31_worker_floors_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("bound") << 0;
        QTest::newRow("job_retired") << 1;
        QTest::newRow("f7") << 2;
    }
    void C31_worker_floors() {
        QFETCH(int, variant);
        scenario([variant] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> a, b;
            a.emplace(ok(q.job(), "Borrow A"));
            const auto floors = [&] { return r.inspect_auth().worker_floors; };
            r.elapsed->now = 1000 * ms + 100;
            // One worker on its own thread: obtains from A and reads; `alive` runs while it
            // lives; the Lane's destructor ends and joins the thread.
            const auto pass = [&](const std::function<void()> &alive) {
                Lane w;
                std::optional<auth::AuthElapsed> f;
                Read got{AuthFailure::unavailable};
                w.run([&] {
                    obtain(*a, f);
                    if (f)
                        got = f->read();
                });
                require(ok(got, "The worker reads") == 1000 * ms + 100, "Worker value");
                if (alive)
                    alive();
                w.run([&] { f.reset(); });
            };
            if (variant == 0) {
                for (int i = 0; i < 8; ++i)
                    pass([&] { require(floors() == 1, "One floor: the living worker's"); });
                return require(floors() == 0, "No floor after every worker exited");
            }
            if (variant == 1) {
                std::array<Lane, 4> w;
                std::array<std::optional<auth::AuthElapsed>, 4> f;
                for (std::size_t i = 0; i < w.size(); ++i) {
                    Read got{AuthFailure::unavailable};
                    w[i].run([&] {
                        obtain(*a, f[i]);
                        if (f[i])
                            got = f[i]->read();
                    });
                    (void)ok(got, "A living worker reads");
                }
                require(floors() == 4, "Each living worker keeps its floor");
                q.end_password_work();
                a.reset();
                r.wait([&] { return !r.inspect_auth().permit_held; }, "The job is freed");
                require(q_live(q), "Q stays live");
                return require(floors() == 0, "No floor once the job is freed");
            }
            b.emplace(ok(q.job(), "Borrow B"));
            Lane w1;
            std::optional<auth::AuthElapsed> fa, fb;
            Read got{AuthFailure::unavailable};
            w1.run([&] {
                obtain(*a, fa);
                if (fa)
                    got = fa->read();
                fa.reset();
            });
            require(ok(got, "W1 reads fa") == 1000 * ms + 100, "W1 value");
            for (int i = 0; i < 3; ++i)
                pass({});
            w1.run([&] { obtain(*b, fb); });
            require(fb.has_value(), "W1 obtains fb from B");
            require(floors() == 1, "Only W1's floor remains");
            r.elapsed->now = 1000 * ms + 99;
            w1.run([&] { got = fb->read(); });
            refused(got, AuthFailure::elapsed_unavailable,
                    "W1's floor holds across its facades and borrows");
            r.wait([&] { return q.status().state == auth::RequestState::ended; },
                   "The regression ends Q");
            require(q.status().cause == AuthFailure::elapsed_unavailable,
                    "Q ends with elapsed_unavailable");
        });
    }
    // T600A-1 (advisor 600.59 Q2; an2-tests lifetime.md L1): worker W builds its ExitRead, then
    // obtains f from live borrow A and reads it once (its floor storage now exists). At W's
    // exit that storage is destroyed first, then ExitRead reads f, with A and Q's job still
    // live: refused with exactly elapsed_unavailable, 0 samples, no value (C:422-423; 600.24 a
    // worker reads only while it lives; 600.57 Q1 token). Revocation is not pinned (C:438, as
    // 600.55): Q's state is only logged, after a bounded drain.
    void C32_thread_exit_read() {
        scenario([] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> a;
            a.emplace(ok(q.job(), "Borrow A"));
            r.elapsed->now = 1000 * ms + 100;
            std::optional<auth::AuthElapsed> f;
            Read first{AuthFailure::unavailable};
            struct {
                bool ran = false;
                std::optional<Read> got;
                std::uint64_t samples = 0;
            } seen;
            {
                Lane w;
                w.run([&] {
                    exit_read().at_exit = [&] { // built before W's first read
                        const auto before = r.elapsed->reads.load();
                        seen.got = f->read();
                        seen.samples = r.elapsed->reads.load() - before;
                        seen.ran = true;
                    };
                    obtain(*a, f);
                    if (f)
                        first = f->read();
                });
                require(ok(first, "W reads f while it lives") == 1000 * ms + 100, "W's value");
            } // W exits and is joined: its floor storage goes, then ExitRead reads f
            if (seen.got) { // logged first: a later teardown crash would hide the assertion
                const auto *v = std::get_if<std::uint64_t>(&*seen.got);
                const auto *x = std::get_if<AuthFailure>(&*seen.got);
                qInfo("C32 exit read: value=%lld token=%d samples=%llu", v ? (long long)*v : -1LL,
                      x ? int(*x) : -1, (unsigned long long)seen.samples);
            }
            require(seen.ran && seen.got.has_value(), "W read f from its exit");
            refused(*seen.got, AuthFailure::elapsed_unavailable,
                    "A read after W's floor storage is gone is refused");
            require(seen.samples == 0, "Refused before the source was sampled");
            QTest::qWait(200); // bounded drain: a pending revocation would show here
            const auto s = q.status();
            qInfo("C32 observed: Q state=%d cause=%d", int(s.state), s.cause ? int(*s.cause) : -1);
            f.reset();
            a.reset();
        });
    }
    // #1225 (V600AN-1; C:78, 600.20, 600.27 F7, 600.53 Q1): one long-lived worker W reads four
    // jobs in turn; each job is freed (borrow returned, Q dropped and drained) before the next
    // is admitted. A worker keeps the floors linked at its last new floor plus that one (#1225).
    // Every earlier job was freed before W's read of job k, so right after that read only job
    // k's control may live: no facade is left, and the freed jobs' requests are gone.
    void C33_worker_prune() {
        scenario([] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            r.elapsed->now = 1000 * ms + 100;
            Lane w; // W, the same thread for every job
            std::vector<std::weak_ptr<const void>> controls;
            for (int k = 0; k < 4; ++k) {
                std::optional<auth::AuthRequestHandle> q;
                q.emplace(r.admit(p, false));
                std::optional<auth::AuthJob> a;
                a.emplace(ok(q->job(), "Borrow"));
                controls.push_back(AuthAccess::elapsed_control(*q));
                auth::AuthResult<std::uint64_t> got{AuthFailure::unavailable};
                w.run([&] {
                    std::optional<auth::AuthElapsed> f;
                    obtain(*a, f);
                    if (f)
                        got = f->read();
                });
                require(ok(got, "W reads the job") == 1000 * ms + 100, "W's value");
                require(!controls.back().expired(), "The live job's control is observed");
                std::size_t alive = 0;
                for (const auto &c : controls)
                    alive += c.expired() ? 0 : 1;
                require(alive <= 1, "W keeps no floor of an earlier, freed job");
                a.reset();
                q.reset();
                r.wait(
                    [&] {
                        const auto i = r.inspect_auth();
                        return i.requests == 0 && i.jobs == 0 && !i.permit_held;
                    },
                    "The job is freed and Q drains");
            }
        });
    }
    // #1225 (V1225-1; C:79, C:329-332): W's prune keys on the floor being unlinked, not on the
    // request being gone. Each earlier Q is kept: it ends its password work and returns its
    // borrow, so its job is freed while Q stays live and in scope (as A13_permit_exclusion:live).
    // W reads the next job after `kept` such requests; then, with W idle, the kept requests are
    // cancelled, dropped and drained. W pruned their floors at its later new floors, so their
    // controls expire: one kept request catches a wrong prune that keeps 1 shell, two one that
    // keeps 2 (3 controls, above #1225's 2).
    void C34_kept_request_data() {
        QTest::addColumn<int>("kept");
        QTest::newRow("one") << 1;
        QTest::newRow("two") << 2;
    }
    void C34_kept_request() {
        QFETCH(int, kept);
        scenario([kept] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            r.elapsed->now = 1000 * ms + 100;
            Lane w; // W, the same thread for every job
            std::vector<std::weak_ptr<const void>> controls;
            std::deque<auth::AuthRequestHandle> held; // the kept requests
            std::optional<auth::AuthRequestHandle> q;
            std::optional<auth::AuthJob> a;
            for (int k = 0; k <= kept; ++k) {
                q.emplace(r.admit(p, false));
                a.emplace(ok(q->job(), "Borrow"));
                controls.push_back(AuthAccess::elapsed_control(*q));
                auth::AuthResult<std::uint64_t> got{AuthFailure::unavailable};
                w.run([&] {
                    std::optional<auth::AuthElapsed> f;
                    obtain(*a, f);
                    if (f)
                        got = f->read();
                });
                require(ok(got, "W reads the job") == 1000 * ms + 100, "W's value");
                require(!controls.back().expired(), "The live job's control is observed");
                if (k == kept)
                    break; // the current job stays live, with its borrow held
                q->end_password_work();
                a.reset();
                r.wait([&] { return r.inspect_auth().jobs == 0 && !r.inspect_auth().permit_held; },
                       "The job is freed while Q stays");
                require(q_live(*q), "The kept Q stays live after its job was freed");
                held.push_back(std::move(*q));
                q.reset();
            }
            for (auto &h : held)
                h.cancel();
            held.clear();
            r.wait([&] { return r.inspect_auth().requests == 1; }, "The kept requests drain");
            for (int k = 0; k < kept; ++k)
                require(controls[k].expired(), "A drained, kept request leaves no control alive");
            std::size_t alive = 0;
            for (const auto &c : controls)
                alive += c.expired() ? 0 : 1;
            require(!controls.back().expired() && alive == 1, "Only the live job's control lives");
            a.reset();
            q.reset();
            r.wait([&] { return r.inspect_auth().requests == 0; }, "The current Q drains");
        });
    }
    // #1225 (V1225-2; C:437-439): the prune is tied to floor creation, not to a successful
    // sample. W reads three jobs with a value, each freed and drained in turn (as C33). Then W
    // reads job 4 while the source is unavailable: refused. With job 4's borrow held and before
    // any other W read, the linked floors show whether that read made W's floor. If it did, the
    // prune ran before it, so no earlier job's control is alive.
    // R1225TR-1, R1225TR2-1 (1225.1): a failing read may leave no linked floor, which skips
    // that check, and a prune that waits for a recent success escapes a short outage. So jobs
    // 5-8 are read unavailable in turn, each after the one before was freed and drained, and
    // each also asserts #1225's bound without any condition: the current control and at most
    // one earlier one live (<= 2 controls). A prune deferred by d new floors after the last
    // success, with the failing read's floor retired, keeps 3 controls at job 5+d: the loop
    // catches d <= 3; no finite loop catches every d.
    void C35_unavailable_floor() {
        scenario([] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            r.elapsed->now = 1000 * ms + 100;
            Lane w; // W, the same thread for every job
            std::vector<std::weak_ptr<const void>> controls;
            for (int k = 0; k < 4; ++k) {
                const bool last = k == 3;
                std::optional<auth::AuthRequestHandle> q;
                q.emplace(r.admit(p, false));
                std::optional<auth::AuthJob> a;
                a.emplace(ok(q->job(), "Borrow"));
                controls.push_back(AuthAccess::elapsed_control(*q));
                auth::AuthResult<std::uint64_t> got{AuthFailure::unavailable};
                r.elapsed->available = !last;
                w.run([&] {
                    std::optional<auth::AuthElapsed> f;
                    obtain(*a, f);
                    if (f)
                        got = f->read();
                });
                r.elapsed->available = true;
                if (!last) {
                    require(ok(got, "W reads the job") == 1000 * ms + 100, "W's value");
                } else {
                    refused(got, AuthFailure::elapsed_unavailable, "W's read: the source failed");
                    const auto floors = r.inspect_auth().worker_floors;
                    qInfo("C35 linked floors after the unavailable read: %llu",
                          (unsigned long long)floors);
                    require(floors <= 1, "At most W's own floor for job 4");
                    require(!controls.back().expired(), "The live job's control is observed");
                    if (floors == 1)
                        for (int i = 0; i < 3; ++i)
                            require(controls[i].expired(),
                                    "W's new floor pruned every floor of an earlier, freed job");
                }
                a.reset();
                q.reset();
                r.wait(
                    [&] {
                        const auto i = r.inspect_auth();
                        return i.requests == 0 && i.jobs == 0 && !i.permit_held;
                    },
                    "The job is freed and Q drains");
            }
            // Jobs 5-8 (k = 4..7): read with the source unavailable again, each with its borrow
            // held through the checks, then freed and drained before the next.
            for (int k = 4; k < 8; ++k) {
                std::optional<auth::AuthRequestHandle> q;
                q.emplace(r.admit(p, false));
                std::optional<auth::AuthJob> a;
                a.emplace(ok(q->job(), "Borrow"));
                controls.push_back(AuthAccess::elapsed_control(*q));
                auth::AuthResult<std::uint64_t> got{AuthFailure::unavailable};
                r.elapsed->available = false;
                w.run([&] {
                    std::optional<auth::AuthElapsed> f;
                    obtain(*a, f);
                    if (f)
                        got = f->read();
                });
                r.elapsed->available = true;
                refused(got, AuthFailure::elapsed_unavailable,
                        "W's read in the outage: the source failed");
                const auto floors = r.inspect_auth().worker_floors;
                qInfo("C35 job %d: linked floors after the unavailable read: %llu", k + 1,
                      (unsigned long long)floors);
                require(floors <= 1, "At most W's own floor for the outage job");
                require(!controls.back().expired(), "The live job's control is observed");
                if (floors == 1)
                    for (int i = 0; i < k; ++i)
                        require(controls[i].expired(),
                                "The new floor pruned every floor of an earlier, freed job");
                std::size_t alive = 0;
                for (const auto &c : controls)
                    alive += c.expired() ? 0 : 1;
                require(!controls.back().expired() && alive <= 2,
                        "W keeps at most one earlier job's control beside the live one");
                a.reset();
                q.reset();
                r.wait(
                    [&] {
                        const auto i = r.inspect_auth();
                        return i.requests == 0 && i.jobs == 0 && !i.permit_held;
                    },
                    "The job is freed and Q drains");
            }
        });
    }
    // #1225 (V1225R-1, advisor 1225.3; 600.27 F7): W's prune keys on W's own floors, not on the
    // job's other workers. As C33, long-lived W reads three jobs in turn, each freed and drained
    // before the next. On job k, k other workers X (fresh threads, each on its own borrow) read
    // first and stay alive through W's read, so W's first read of a job is never the job's
    // first worker read, and 1, 2, then 3 floors are already linked at it. After every floor is
    // seen linked and the X threads are joined, only job k's control may live. A prune that runs
    // only while at most N floors are linked before W's (N = 0: W is the job's first worker)
    // first keeps an earlier control alive at job max(2, N + 1): the loop catches N <= 2.
    void C36_worker_order() {
        scenario([] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            r.elapsed->now = 1000 * ms + 100;
            Lane w; // W, the same thread for every job
            std::vector<std::weak_ptr<const void>> controls;
            for (int k = 1; k <= 3; ++k) {
                std::optional<auth::AuthRequestHandle> q;
                q.emplace(r.admit(p, false));
                std::optional<auth::AuthJob> a;
                a.emplace(ok(q->job(), "Borrow"));
                std::deque<auth::AuthJob> xb; // one borrow per X
                for (int i = 0; i < k; ++i)
                    xb.push_back(ok(q->job(), "X's borrow"));
                controls.push_back(AuthAccess::elapsed_control(*q));
                std::deque<Lane> x; // the X threads, alive through W's read
                for (auto &b : xb) {
                    auth::AuthResult<std::uint64_t> got{AuthFailure::unavailable};
                    x.emplace_back().run([&] {
                        std::optional<auth::AuthElapsed> f;
                        obtain(b, f);
                        if (f)
                            got = f->read();
                    });
                    require(ok(got, "X reads the job before W") == 1000 * ms + 100, "X's value");
                }
                auth::AuthResult<std::uint64_t> got{AuthFailure::unavailable};
                w.run([&] {
                    std::optional<auth::AuthElapsed> f;
                    obtain(*a, f);
                    if (f)
                        got = f->read();
                });
                require(ok(got, "W reads the job after X") == 1000 * ms + 100, "W's value");
                require(r.inspect_auth().worker_floors == xb.size() + 1,
                        "Every X floor and W's floor are linked");
                x.clear(); // the X threads exit and are joined
                require(!controls.back().expired(), "The live job's control is observed");
                for (int i = 0; i + 1 < k; ++i)
                    require(controls[i].expired(),
                            "W keeps no floor of an earlier job read after X");
                a.reset();
                xb.clear();
                q.reset();
                r.wait(
                    [&] {
                        const auto i = r.inspect_auth();
                        return i.requests == 0 && i.jobs == 0 && !i.permit_held;
                    },
                    "The job is freed and Q drains");
            }
        });
    }
    // Borrow count (T600I-19, advisor 600.23): job() lends several borrows at once, so a worker
    // reader is bound to ITS borrow, not to "Q has some borrow". Borrow A's worker obtains its
    // facade (two for second_facades), a second borrow B stays out on the Qt owner (_qt) or on a
    // second worker (_worker), then A's own borrow ends: returned on the same thread
    // (returned_same, second_facades) or its holder thread exits while A lives on
    // (holder_exited, the extra thread-id row, T600I-21). Each read through A's facade by its
    // former worker, or by any later thread, is elapsed_unavailable; nothing is revoked, Q stays
    // live; B's holder still reads through B's facade; and because the job still exists (B is
    // out), the Qt and IO owners still read through A's facade (C:423-428, 600.19, 600.22).
    void C12_other_borrow_data() {
        QTest::addColumn<int>("event");
        QTest::addColumn<bool>("on_worker");
        const std::pair<const char *, int> events[] = {
            {"returned_same", 0}, {"holder_exited", 1}, {"second_facades", 2}};
        for (const auto &[name, e] : events)
            for (const bool w : {false, true})
                QTest::newRow((std::string(name) + (w ? "_worker" : "_qt")).c_str()) << e << w;
    }
    void C12_other_borrow() {
        QFETCH(int, event);
        QFETCH(bool, on_worker);
        scenario([event, on_worker] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> a, b;
            a.emplace(ok(q.job(), "Borrow A"));
            b.emplace(ok(q.job(), "Borrow B, out at the same time"));
            std::optional<Lane> la, lb;
            la.emplace();
            if (on_worker)
                lb.emplace();
            std::optional<auth::AuthElapsed> fa, fa2, fb;
            std::vector<Read> wa, wb;
            const auto facade = [](auth::AuthJob &j, std::optional<auth::AuthElapsed> &out) {
                auto got = j.elapsed();
                if (auto *e = std::get_if<auth::AuthElapsed>(&got))
                    out = *e;
            };
            la->run([&] {
                facade(*a, fa);
                wa.push_back(fa ? fa->read() : Read{AuthFailure::unavailable});
                if (event == 2) {
                    facade(*a, fa2);
                    wa.push_back(fa2 ? fa2->read() : Read{AuthFailure::unavailable});
                }
            });
            const auto b_reads = [&] {
                facade(*b, fb);
                wb.push_back(fb ? fb->read() : Read{AuthFailure::unavailable});
            };
            if (on_worker)
                lb->run(b_reads);
            else
                b_reads();
            require(fa && fb && (event != 2 || fa2), "Each holder obtains its facade");
            for (auto &w : wa)
                (void)ok(std::move(w), "A's holder reads while A is out");
            (void)ok(std::move(wb[0]), "B's holder reads");
            std::vector<Read> after;
            if (event == 1) {
                la.reset(); // A's holder exits; borrow A lives on in this scope
                std::thread([&] { after.push_back(fa->read()); }).join();
            } else
                la->run([&] {
                    a.reset(); // A's own borrow returns on its worker thread
                    after.push_back(fa->read());
                    if (event == 2)
                        after.push_back(fa2->read());
                });
            require(!after.empty(), "A's facade was read after A's borrow ended");
            for (const auto &x : after)
                refused(x, AuthFailure::elapsed_unavailable,
                        "A's facade has no worker reader once A's borrow ended");
            require(q.status().state == auth::RequestState::live && !q.status().cause,
                    "Nothing revoked; Q stays live");
            if (on_worker)
                lb->run([&] { wb.push_back(fb->read()); });
            else
                wb.push_back(fb->read());
            (void)ok(std::move(wb[1]), "B's holder still reads");
            (void)ok(fa->read(), "The Qt owner still reads through A's facade");
            (void)ok(r.transport->on_io([&] { return fa->read(); }),
                     "The IO owner still reads through A's facade");
        });
    }
    // Oracle predicate (advisor 600.24): a read through facade f on thread t is allowed iff Q is
    // live, not revoked, f's job has not been freed, and (t is the Qt owner, t is the peer's IO
    // owner, or t obtained f and the borrow f was obtained from is still live); otherwise
    // elapsed_unavailable, revoking nothing. T600I-23: worker W holds borrows A and B and
    // obtains fa and fb; after A returns on W, fa on W is refused and fb still reads
    // (returned_a). W returns A and later receives a new borrow B: the old fa on W is still
    // refused (later_borrow). In both, the Qt and IO owners read fa (the job is live) and
    // another worker X holding its own live borrow C reads fa: refused (not the obtainer).
    // T600I-27: X, holding live C and having obtained fc, also reads fa while A is still out,
    // so only "t obtained f" refuses it: refused, nothing revoked.
    void C13_same_worker_borrow_data() {
        QTest::addColumn<bool>("later");
        QTest::newRow("returned_a") << false;
        QTest::newRow("later_borrow") << true;
    }
    void C13_same_worker_borrow() {
        QFETCH(bool, later);
        scenario([later] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> a, b, c;
            a.emplace(ok(q.job(), "Borrow A"));
            if (!later)
                b.emplace(ok(q.job(), "Borrow B, out with A"));
            c.emplace(ok(q.job(), "Borrow C, for another worker X"));
            Lane w, x;
            std::optional<auth::AuthElapsed> fa, fb, fc;
            std::vector<Read> reads;
            const auto facade = [](auth::AuthJob &j, std::optional<auth::AuthElapsed> &out) {
                auto got = j.elapsed();
                if (auto *e = std::get_if<auth::AuthElapsed>(&got))
                    out = *e;
            };
            const auto take = [&](std::optional<auth::AuthElapsed> &f) {
                reads.push_back(f ? f->read() : Read{AuthFailure::unavailable});
            };
            w.run([&] {
                facade(*a, fa);
                take(fa);
                if (b) {
                    facade(*b, fb);
                    take(fb);
                }
            });
            x.run([&] {
                facade(*c, fc);
                take(fc);
            });
            require(fa && fc && (later || fb), "Each holder obtains its facade");
            for (auto &v : reads)
                (void)ok(std::move(v), "Each holder reads while its borrow is out");
            reads.clear();
            x.run([&] { take(fa); });
            refused(reads[0], AuthFailure::elapsed_unavailable,
                    "X holds live C and obtained fc; A is still out: X is no reader of fa");
            require(q_live(q), "X's refused read of fa revokes nothing");
            reads.clear();
            w.run([&] { a.reset(); }); // A returns on W
            if (later) {
                b.emplace(ok(q.job(), "A new borrow B for W after A returned"));
                w.run([&] { facade(*b, fb); });
                require(fb.has_value(), "W obtains fb from its new borrow");
            }
            w.run([&] {
                take(fa);
                take(fb);
            });
            refused(reads[0], AuthFailure::elapsed_unavailable,
                    "fa on W after A returned: refused although W holds another live borrow");
            (void)ok(std::move(reads[1]), "fb on W still reads");
            x.run([&] { take(fa); });
            refused(reads[2], AuthFailure::elapsed_unavailable,
                    "Another worker holding its own borrow is no reader of fa");
            require(q.status().state == auth::RequestState::live && !q.status().cause,
                    "Nothing revoked; Q stays live");
            (void)ok(fa->read(), "The Qt owner reads fa: the job is live");
            (void)ok(r.transport->on_io([&] { return fa->read(); }), "The IO owner reads fa");
        });
    }
    // T600I-24 (600.22, 600.24): password work ended and A returned while B is still out: the
    // job is not freed, so the Qt and IO owners still read fa, W (A's former holder) does not,
    // and Q stays live. Once B returns too the job is freed and the Qt and IO reads of fa are
    // refused, revoking nothing. B is held on the Qt owner (_qt) or on a second worker.
    void C14_work_ended_other_borrow_data() {
        QTest::addColumn<bool>("on_worker");
        QTest::newRow("other_qt") << false;
        QTest::newRow("other_worker") << true;
    }
    void C14_work_ended_other_borrow() {
        QFETCH(bool, on_worker);
        scenario([on_worker] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> a, b;
            a.emplace(ok(q.job(), "Borrow A"));
            b.emplace(ok(q.job(), "Borrow B"));
            Lane w;
            std::optional<Lane> wb;
            if (on_worker)
                wb.emplace();
            std::optional<auth::AuthElapsed> fa;
            std::vector<Read> reads;
            w.run([&] {
                auto got = a->elapsed();
                if (auto *e = std::get_if<auth::AuthElapsed>(&got))
                    fa = *e;
                reads.push_back(fa ? fa->read() : Read{AuthFailure::unavailable});
            });
            require(fa.has_value(), "W obtains fa");
            (void)ok(std::move(reads[0]), "W reads fa while A is out");
            if (wb) // B moves to the second worker
                wb->run([&] {
                    auto moved = std::move(*b);
                    b.reset();
                    b.emplace(std::move(moved));
                });
            q.end_password_work();
            w.run([&] {
                a.reset(); // A returns; B is still out, so the job is not freed
                reads.push_back(fa->read());
            });
            refused(reads[1], AuthFailure::elapsed_unavailable, "W after A returned: refused");
            (void)ok(fa->read(), "Work ended, A returned, B out: the Qt owner reads fa");
            (void)ok(r.transport->on_io([&] { return fa->read(); }),
                     "Work ended, A returned, B out: the IO owner reads fa");
            require(q.status().state == auth::RequestState::live && !q.status().cause,
                    "Nothing revoked; Q stays live");
            if (wb)
                wb->run([&] { b.reset(); }); // the last borrow returns
            else
                b.reset();
            r.wait([&] { return !r.inspect_auth().permit_held; }, "The job is freed");
            refused(fa->read(), AuthFailure::elapsed_unavailable, "Qt read after the job freed");
            refused(r.transport->on_io([&] { return fa->read(); }),
                    AuthFailure::elapsed_unavailable, "IO read after the job freed");
            require(q.status().state == auth::RequestState::live && !q.status().cause,
                    "Nothing revoked after the free; Q stays live");
            stage_passes(r, q, "The membership refusals revoked nothing (gates)");
        });
    }
    // T600I-26 (600.24 "Q is live ∧ not revoked"; C:430 "Revocation makes it unavailable";
    // C:437-438 a failure or regression cancels Q): Q is revoked but not yet ended. A reader's
    // failure only sets the revocation and posts; Q ends on the next owner turn. Lanes and
    // on_io block without running the Qt event loop, so no owner turn runs until r.wait. W
    // holds A with fa, X holds C with fc. The revocation comes from W's regression
    // (worker_regression), the IO owner's regression (io_regression) or a failed source
    // (source_failed). Then, at a value above every floor and with the source available, the
    // Qt and IO owners reading fa, W reading fa and X reading fc are all elapsed_unavailable
    // while Q's state is still live: only "not revoked" refuses. After the owner turn Q ends
    // with elapsed_unavailable and the same reads stay refused.
    void C15_revoked_pending_data() {
        QTest::addColumn<int>("cause");
        QTest::newRow("worker_regression") << 0;
        QTest::newRow("io_regression") << 1;
        QTest::newRow("source_failed") << 2;
    }
    void C15_revoked_pending() {
        QFETCH(int, cause);
        scenario([cause] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> a, c;
            a.emplace(ok(q.job(), "Borrow A for W"));
            c.emplace(ok(q.job(), "Borrow C for X"));
            Lane w, x;
            std::optional<auth::AuthElapsed> fa, fc;
            w.run([&] { obtain(*a, fa); });
            x.run([&] { obtain(*c, fc); });
            require(fa && fc, "W and X obtain their facades");
            Read got{AuthFailure::unavailable};
            const auto on_w = [&] {
                w.run([&] { got = fa->read(); });
                return got;
            };
            const auto on_io = [&] { return r.transport->on_io([&] { return fa->read(); }); };
            r.elapsed->foreign_override = true; // W, X and IO sample foreign_now
            r.elapsed->foreign_now = 1000 * ms + 100;
            if (cause == 2) {
                r.elapsed->available = false;
                refused(on_w(), AuthFailure::elapsed_unavailable, "W read: the source failed");
                r.elapsed->available = true;
            } else {
                require(ok(cause == 0 ? on_w() : on_io(), "First read") == 1000 * ms + 100,
                        "First value");
                r.elapsed->foreign_now = 1000 * ms + 99;
                refused(cause == 0 ? on_w() : on_io(), AuthFailure::elapsed_unavailable,
                        "Same-reader regression refused");
            }
            require(q.status().state == auth::RequestState::live,
                    "Revoked, not yet ended: no owner turn has run");
            r.elapsed->now = r.elapsed->foreign_now = 1000 * ms + 200;
            const auto all_refused = [&](const char *qt, const char *io, const char *wr,
                                         const char *xr) {
                refused(fa->read(), AuthFailure::elapsed_unavailable, qt);
                refused(on_io(), AuthFailure::elapsed_unavailable, io);
                refused(on_w(), AuthFailure::elapsed_unavailable, wr);
                x.run([&] { got = fc->read(); });
                refused(got, AuthFailure::elapsed_unavailable, xr);
            };
            all_refused("Revoked, not ended: Qt read of fa", "Revoked, not ended: IO read of fa",
                        "Revoked, not ended: W read of fa (own borrow live)",
                        "Revoked, not ended: X read of fc (own borrow live)");
            require(q.status().state == auth::RequestState::live,
                    "Still not ended: the refused reads ran no owner turn");
            r.wait([&] { return q.status().state == auth::RequestState::ended; },
                   "The next owner turn ends Q");
            require(q.status().cause == AuthFailure::elapsed_unavailable,
                    "Q ends with elapsed_unavailable");
            all_refused("Ended: Qt read of fa", "Ended: IO read of fa", "Ended: W read of fa",
                        "Ended: X read of fc");
        });
    }
    // T600I-28 (C:427-428 "per-reader-owner nonregression without falsely ordering concurrent
    // cross-thread reads"; 600.21 "history is kept per job and reader"): one floor per job and
    // reader. With foreign_override the Qt owner samples `now` and every other thread
    // `foreign_now`. A first reader reads 1000 ms+100, then a DIFFERENT reader of the same job
    // reads 1000 ms+99: allowed with value 99, Q live. W reads fa, X reads fc (its own borrow
    // C), the Qt and IO owners read fa. Qt then IO is C04 cross_thread.
    void C16_floor_pairs_data() {
        QTest::addColumn<int>("first");
        QTest::addColumn<int>("second");
        QTest::newRow("w_x") << int(w_reader) << int(x_reader);
        QTest::newRow("io_w") << int(io_reader) << int(w_reader);
        QTest::newRow("qt_w") << int(qt_reader) << int(w_reader);
        QTest::newRow("w_io") << int(w_reader) << int(io_reader);
        QTest::newRow("w_qt") << int(w_reader) << int(qt_reader);
        QTest::newRow("io_qt") << int(io_reader) << int(qt_reader);
    }
    void C16_floor_pairs() {
        QFETCH(int, first);
        QFETCH(int, second);
        scenario([first, second] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> a, c;
            a.emplace(ok(q.job(), "Borrow A for W"));
            c.emplace(ok(q.job(), "Borrow C for X"));
            Lane w, x;
            std::optional<auth::AuthElapsed> fa, fc;
            w.run([&] { obtain(*a, fa); });
            x.run([&] { obtain(*c, fc); });
            require(fa && fc, "W and X obtain their facades");
            const auto read = [&](int who) -> Read {
                Read out{AuthFailure::unavailable};
                if (who == qt_reader)
                    out = fa->read();
                else if (who == io_reader)
                    out = r.transport->on_io([&] { return fa->read(); });
                else if (who == w_reader)
                    w.run([&] { out = fa->read(); });
                else
                    x.run([&] { out = fc->read(); });
                return out;
            };
            r.elapsed->foreign_override = true;
            r.elapsed->now = r.elapsed->foreign_now = 1000 * ms + 100;
            require(ok(read(first), "First reader") == 1000 * ms + 100, "First value");
            r.elapsed->now = r.elapsed->foreign_now = 1000 * ms + 99;
            require(ok(read(second), "A different reader reads lower") == 1000 * ms + 99,
                    "No order across readers (C:427-428)");
            require(q_live(q), "Nothing revoked; Q stays live");
        });
    }
    // T600I-28, floor scope (600.21 "per job and reader"; C:427 "per-reader-owner"). With
    // foreign_override as in C16:
    // - w_two_borrows: W is one reader across its borrows. W holds A and B and obtains fa and
    //   fb; W reads fa at 1000 ms+100, then fb at 1000 ms+99: refused, and the same-reader
    //   regression cancels Q (C:437-438).
    // - other_job: the floors are per job. W, the Qt owner and the IO owner read Q1's job at
    //   1000 ms+100; Q1's job is freed; the same three threads read a second request Q2's job at
    //   1000 ms+99: each allowed with value 99, Q2 live.
    void C17_floor_scope_data() {
        QTest::addColumn<bool>("other_job");
        QTest::newRow("w_two_borrows") << false;
        QTest::newRow("other_job") << true;
    }
    void C17_floor_scope() {
        QFETCH(bool, other_job);
        scenario([other_job] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> a, b;
            a.emplace(ok(q.job(), "Borrow A for W"));
            if (!other_job)
                b.emplace(ok(q.job(), "Borrow B, also for W"));
            Lane w;
            std::optional<auth::AuthElapsed> fa, fb;
            Read got{AuthFailure::unavailable};
            r.elapsed->foreign_override = true;
            r.elapsed->now = r.elapsed->foreign_now = 1000 * ms + 100;
            w.run([&] {
                obtain(*a, fa);
                if (b)
                    obtain(*b, fb);
                if (fa)
                    got = fa->read();
            });
            require(fa && (other_job || fb), "W obtains its facades");
            require(ok(got, "W reads fa") == 1000 * ms + 100, "W value");
            if (!other_job) {
                r.elapsed->foreign_now = 1000 * ms + 99;
                w.run([&] { got = fb->read(); });
                refused(got, AuthFailure::elapsed_unavailable,
                        "W's floor holds across its borrows of the job");
                r.wait([&] { return q.status().state == auth::RequestState::ended; },
                       "A worker regression ends Q");
                return require(q.status().cause == AuthFailure::elapsed_unavailable,
                               "Q ends with elapsed_unavailable");
            }
            require(ok(fa->read(), "Qt reads Q1's job") == 1000 * ms + 100, "Qt value");
            require(ok(r.transport->on_io([&] { return fa->read(); }), "IO reads Q1's job") ==
                        1000 * ms + 100,
                    "IO value");
            q.end_password_work();
            w.run([&] { a.reset(); });
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Q1's job is freed");
            auto q2 = r.admit(p, false);
            b.emplace(ok(q2.job(), "Q2's job borrow for W"));
            w.run([&] { obtain(*b, fb); });
            require(fb.has_value(), "W obtains Q2's facade");
            r.elapsed->now = r.elapsed->foreign_now = 1000 * ms + 99;
            w.run([&] { got = fb->read(); });
            require(ok(got, "W reads Q2's job lower") == 1000 * ms + 99,
                    "The worker floor is per job");
            require(ok(fb->read(), "Qt reads Q2's job lower") == 1000 * ms + 99,
                    "The Qt floor is per job");
            require(ok(r.transport->on_io([&] { return fb->read(); }), "IO reads Q2's job lower") ==
                        1000 * ms + 99,
                    "The IO floor is per job");
            require(q_live(q2), "Nothing revoked; Q2 stays live");
        });
    }
    // Moved borrow (advisor 600.27 MB; 600.24 "t is the thread that obtained f ∧ the borrow f
    // was obtained from is still live", superseding 600.19's "holds the job"; AuthJob is
    // move-only): W obtains f from J, then J moves to T2. W still reads f; T2 reading a copy of
    // f is refused and revokes nothing; T2 obtains its own facade g from J and reads it with its
    // own floor (W read +100, T2 then reads +99: allowed). Kills holder-based eligibility.
    void C18_moved_borrow() {
        scenario([] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> j;
            j.emplace(ok(q.job(), "Borrow J"));
            Lane w, t2;
            std::optional<auth::AuthElapsed> f, copy, g;
            Read got{AuthFailure::unavailable};
            w.run([&] { obtain(*j, f); });
            require(f.has_value(), "W obtains f from J");
            t2.run([&] { // J moves to T2; it stays live
                auto moved = std::move(*j);
                j.reset();
                j.emplace(std::move(moved));
            });
            r.elapsed->foreign_override = true; // W and T2 sample foreign_now
            r.elapsed->foreign_now = 1000 * ms + 100;
            w.run([&] { got = f->read(); });
            require(ok(got, "W reads f after J moved") == 1000 * ms + 100, "W value");
            require(q_live(q), "Q live after W's read");
            t2.run([&] {
                copy = *f;
                got = copy->read();
            });
            refused(got, AuthFailure::elapsed_unavailable,
                    "T2 holds J but did not obtain f: a copy of f is refused");
            require(q_live(q), "T2's refused read revokes nothing");
            r.elapsed->foreign_now = 1000 * ms + 99;
            t2.run([&] {
                obtain(*j, g);
                if (g)
                    got = g->read();
            });
            require(g.has_value(), "T2 obtains its own facade from J");
            require(ok(got, "T2 reads its own facade") == 1000 * ms + 99,
                    "T2's floor is its own, independent of W's");
            require(q_live(q), "Nothing revoked; Q stays live");
            // T600I-31: obtaining g from J makes T2 g's reader only. W stays f's reader, and T2
            // stays no reader of f (kills "the borrow's last obtainer is its reader").
            r.elapsed->foreign_now = 1000 * ms + 150;
            w.run([&] { got = f->read(); });
            require(ok(got, "W reads f after T2 obtained g") == 1000 * ms + 150,
                    "W's value after T2 obtained g");
            t2.run([&] { got = copy->read(); });
            refused(got, AuthFailure::elapsed_unavailable,
                    "T2 obtained g from J: a copy of f is still refused");
            require(q_live(q), "Nothing revoked after g; Q stays live");
        });
    }
    // T600I-34 (C:426-427 "Check host lifetime, job membership/cancellation before forwarding";
    // 600.22 "under the host lock, before the source is sampled"). W holds A with fa; X is a
    // stray thread. Each variant makes the reads a check refuses, first with the source failing
    // (a sampled read would then revoke Q), then with it available, and asserts each time that
    // the source's sample count did not change:
    // - host_gone: A returns, the host stops (Q ends) and is destroyed; Qt, W and X (the
    //   stop joins the IO owner);
    // - job_freed: work ended and A returned, so the job is freed; Qt, IO, W and X;
    // - own_returned: A returns while B is out on the Qt owner; W and X;
    // - foreign: A is out; X;
    // - cancelled: Q cancelled while A is out; Qt, IO, W and X;
    // - revoked_pending: W's read of the failing source revokes Q; then Qt, IO, W and X, before
    //   any owner turn;
    // - host_destroyed_live (T600I-36; 600.31: destroying the Host without stop() is in
    //   contract): with A still out on W and no stop, the Host is destroyed, so Q has not been
    //   ended by a stop; Qt, IO, W and X. The IO owner outlives the Host here (T600I-40; 600.31,
    //   600.33: only a stop joins it, and the Rig keeps the transport). The host-lifetime check
    //   alone refuses, whatever Q's own state says (kills a host-gone read that lets Q's state
    //   stand in, for any reader). A returns afterwards.
    // Where Q stays live, an accepted stage shows nothing was revoked.
    void C19_before_forwarding_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("host_gone") << 0;
        QTest::newRow("job_freed") << 1;
        QTest::newRow("own_returned") << 2;
        QTest::newRow("foreign") << 3;
        QTest::newRow("cancelled") << 4;
        QTest::newRow("revoked_pending") << 5;
        QTest::newRow("host_destroyed_live") << 6;
    }
    void C19_before_forwarding() {
        QFETCH(int, variant);
        scenario([variant] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> a, b;
            a.emplace(ok(q.job(), "Borrow A for W"));
            if (variant == 2)
                b.emplace(ok(q.job(), "Borrow B, out on the Qt owner"));
            Lane w, x;
            std::optional<auth::AuthElapsed> fa;
            Read got{AuthFailure::unavailable};
            const auto on = [&](Lane &lane) {
                lane.run([&] { got = fa->read(); });
                return got;
            };
            const auto on_io = [&] { return r.transport->on_io([&] { return fa->read(); }); };
            w.run([&] { obtain(*a, fa); });
            require(fa.has_value(), "W obtains fa");
            (void)ok(on(w), "W reads fa");
            if (variant == 0 || variant == 1 || variant == 2) {
                if (variant == 1)
                    q.end_password_work();
                w.run([&] { a.reset(); }); // A returns on W
            }
            if (variant == 0) {
                r.stop();
                require(q.status().state == auth::RequestState::ended, "The host's stop ends Q");
                r.instance.reset();
            }
            if (variant == 6)
                r.instance.reset(); // no stop: A is out on W
            if (variant == 1)
                r.wait([&] { return !r.inspect_auth().permit_held; }, "The job is freed");
            if (variant == 4)
                q.cancel();
            const auto refusals = [&](const char *where) {
                const auto sampled = r.elapsed->reads.load();
                if (variant < 2 || variant >= 4)
                    refused(fa->read(), AuthFailure::elapsed_unavailable, "Qt read refused");
                if (variant == 1 || variant >= 4) // host_gone: the stop joined the IO owner
                    refused(on_io(), AuthFailure::elapsed_unavailable, "IO read refused");
                if (variant != 3)
                    refused(on(w), AuthFailure::elapsed_unavailable, "W read refused");
                refused(on(x), AuthFailure::elapsed_unavailable, "Stray X read refused");
                require(r.elapsed->reads.load() == sampled, where);
            };
            r.elapsed->available = false;
            if (variant == 5) {
                refused(on(w), AuthFailure::elapsed_unavailable, "W read: the source failed");
                require(q.status().state == auth::RequestState::live, "Revoked, not yet ended");
            }
            refusals("Refused before the source was sampled (source failing)");
            r.elapsed->available = true;
            refusals("Refused before the source was sampled (source available)");
            if (variant == 6)
                w.run([&] { a.reset(); }); // A returns after the host is gone
            if (variant == 0 || variant >= 4)
                return;
            require(q_live(q), "Nothing revoked; Q stays live");
            stage_passes(r, q, "The refusals revoked nothing (gates)");
        });
    }
    // T600I-32 and reader order (600.26, 600.30; C:427-428 "per-reader-owner nonregression
    // without falsely ordering concurrent cross-thread reads"). Workers W, X and Y each hold two
    // borrows and obtain, in the row's order (wxy, xyw or ywx), two facades from the first and
    // one from the second. With foreign_override as in C16, a first reader reads 1000 ms+100,
    // then a second reads 1000 ms+99. A different reader (Qt and IO read W's facade): allowed
    // with value 99, Q live. The same reader, through the same facade, a copy, its other facade
    // of the same borrow or its facade of its other borrow (Qt and IO: the same facade or X's):
    // refused, and the regression ends Q (C:437-438).
    void C20_floor_order_data() {
        QTest::addColumn<int>("first");
        QTest::addColumn<int>("second");
        QTest::addColumn<int>("via");
        QTest::addColumn<int>("order");
        const char *readers[] = {"qt", "io", "w", "x", "y"};
        const char *vias[] = {"same", "copy", "facade", "borrow"};
        const char *orders[] = {"wxy", "xyw", "ywx"};
        for (int o = 0; o < 3; ++o)
            for (int a = 0; a < 5; ++a)
                for (int b = 0; b < 5; ++b)
                    for (int v = 0; v < 4; ++v) {
                        if ((a != b && v) || (a == b && a < 2 && (v == 1 || v == 3)))
                            continue;
                        auto tag = std::string(readers[a]) + "_" + readers[b] + "_";
                        if (a == b)
                            tag += std::string(vias[v]) + "_";
                        QTest::newRow((tag + orders[o]).c_str()) << a << b << v << o;
                    }
    }
    void C20_floor_order() {
        QFETCH(int, first);
        QFETCH(int, second);
        QFETCH(int, via);
        QFETCH(int, order);
        scenario([first, second, via, order] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> b[3][2];
            std::optional<auth::AuthElapsed> f[3][3];
            Lane lanes[3]; // W, X, Y
            for (auto &k : b)
                for (auto &j : k)
                    j.emplace(ok(q.job(), "Two borrows per worker"));
            for (int i = 0; i < 3; ++i) { // the order starts at worker `order`
                const int k = (order + i) % 3;
                lanes[k].run([&b, &f, k] {
                    obtain(*b[k][0], f[k][0]);
                    obtain(*b[k][0], f[k][1]);
                    obtain(*b[k][1], f[k][2]);
                });
                require(f[k][0] && f[k][1] && f[k][2], "The worker obtains its three facades");
            }
            const auto read = [&](int who, int path) {
                Read out{AuthFailure::unavailable};
                auto &g = f[path == 2 && who < 2 ? 1 : 0][0];
                if (who < 2)
                    return who == 0 ? g->read() : r.transport->on_io([&] { return g->read(); });
                auto &own = f[who - 2];
                lanes[who - 2].run([&] {
                    if (path == 1) {
                        const auto copy = *own[0];
                        out = copy.read();
                    } else
                        out = own[path == 0 ? 0 : path == 2 ? 1 : 2]->read();
                });
                return out;
            };
            r.elapsed->foreign_override = true;
            r.elapsed->now = r.elapsed->foreign_now = 1000 * ms + 100;
            require(ok(read(first, 0), "First reader") == 1000 * ms + 100, "First value");
            r.elapsed->now = r.elapsed->foreign_now = 1000 * ms + 99;
            if (first != second) {
                require(ok(read(second, 0), "A different reader reads lower") == 1000 * ms + 99,
                        "No order across readers (C:427-428)");
                return require(q_live(q), "Nothing revoked; Q stays live");
            }
            refused(read(second, via), AuthFailure::elapsed_unavailable,
                    "The same reader reads lower");
            r.wait([&] { return q.status().state == auth::RequestState::ended; },
                   "A same-reader regression ends Q");
            require(q.status().cause == AuthFailure::elapsed_unavailable,
                    "Q ends with elapsed_unavailable");
        });
    }
    // Reader cells (600.24 predicate, 600.26 collapse rule, reader order 600.30): each row builds
    // one cell of reader-lifetime-r7-*.md and makes one read through f, O's facade from borrow J.
    // Tag tokens, whole: the reader (qt, io, o = O, x = T if J moved, else peer P, else a stray
    // thread); ret: J returned; pbl, pbr, pal, par: P obtained a facade from its own borrow
    // before/after O obtained f, that borrow live/returned; mv: J moved to T after f; mvo: then
    // T obtained its own facade from J; ob: T obtained from J first, then J moved to O; newo: O
    // got a new borrow after J returned and obtained from it; copy: a copy of f is read; wend:
    // password work ended; fail: the source fails. Expected, from the predicate: A allowed; R
    // refused with nothing sampled or revoked; V refused, and Q ends (C:437-438).
    void C21_reader_cells_data() {
        QTest::addColumn<char>("expected");
        const std::pair<const char *, char> rows[] = {{"io_ret_pal_wend_fail", 'V'},
                                                      {"o_copy_fail", 'V'},
                                                      {"o_mv_copy", 'A'},
                                                      {"o_mv_copy_fail", 'V'},
                                                      {"o_mv_fail", 'V'},
                                                      {"o_mvo_copy", 'A'},
                                                      {"o_mvo_copy_fail", 'V'},
                                                      {"o_mvo_fail", 'V'},
                                                      {"o_ob_copy", 'A'},
                                                      {"o_ob_copy_fail", 'V'},
                                                      {"o_ob_fail", 'V'},
                                                      {"o_pal_copy", 'A'},
                                                      {"o_pal_copy_fail", 'V'},
                                                      {"o_pal_mv", 'A'},
                                                      {"o_pal_mv_copy", 'A'},
                                                      {"o_pal_mv_copy_fail", 'V'},
                                                      {"o_pal_mv_fail", 'V'},
                                                      {"o_pal_ob", 'A'},
                                                      {"o_pal_ob_copy", 'A'},
                                                      {"o_pal_ob_copy_fail", 'V'},
                                                      {"o_pal_ob_fail", 'V'},
                                                      {"o_pbl_copy", 'A'},
                                                      {"o_pbl_copy_fail", 'V'},
                                                      {"o_pbl_fail", 'V'},
                                                      {"o_pbl_mv", 'A'},
                                                      {"o_pbl_mv_copy", 'A'},
                                                      {"o_pbl_mv_copy_fail", 'V'},
                                                      {"o_pbl_mv_fail", 'V'},
                                                      {"o_pbl_mvo", 'A'},
                                                      {"o_pbl_mvo_copy", 'A'},
                                                      {"o_pbl_mvo_copy_fail", 'V'},
                                                      {"o_pbl_mvo_fail", 'V'},
                                                      {"o_ret_newo_fail", 'R'},
                                                      {"qt_ret_fail", 'V'},
                                                      {"x_mv_fail", 'R'},
                                                      {"x_mvo_fail", 'R'},
                                                      {"x_ob", 'R'},
                                                      {"x_ob_fail", 'R'},
                                                      {"x_pal_fail", 'R'},
                                                      {"x_par", 'R'},
                                                      {"x_par_fail", 'R'},
                                                      {"x_pbl", 'R'},
                                                      {"x_pbl_fail", 'R'},
                                                      {"x_pbl_ob", 'R'},
                                                      {"x_pbl_ob_fail", 'R'},
                                                      {"x_pbr", 'R'},
                                                      {"x_pbr_fail", 'R'}};
        for (const auto &[tag, expected] : rows)
            QTest::newRow(tag) << expected;
    }
    void C21_reader_cells() {
        QFETCH(char, expected);
        const std::string tag = std::string("_") + QTest::currentDataTag() + "_";
        scenario([expected, tag] {
            const auto has = [&](const char *t) {
                return tag.find(std::string("_") + t + "_") != std::string::npos;
            };
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> j, pb, n;
            j.emplace(ok(q.job(), "Borrow J"));
            const bool peer = has("pbl") || has("pbr") || has("pal") || has("par");
            const bool moved = has("mv") || has("mvo");
            if (peer)
                pb.emplace(ok(q.job(), "P's own borrow"));
            Lane o, t, pl, stray;
            std::optional<auth::AuthElapsed> f, g, fp, fn;
            const auto move_to = [&](Lane &lane) {
                lane.run([&] {
                    auto m = std::move(*j);
                    j.reset();
                    j.emplace(std::move(m));
                });
            };
            const auto peer_obtains = [&] {
                pl.run([&] { obtain(*pb, fp); });
                require(fp.has_value(), "P obtains a facade from its borrow");
            };
            if (has("pbl") || has("pbr"))
                peer_obtains();
            if (has("ob")) {
                t.run([&] { obtain(*j, g); });
                require(g.has_value(), "T obtains g from J first");
                move_to(o);
            }
            o.run([&] { obtain(*j, f); });
            require(f.has_value(), "O obtains f from J");
            if (has("pal") || has("par"))
                peer_obtains();
            if (moved)
                move_to(t);
            if (has("mvo")) {
                t.run([&] { obtain(*j, g); });
                require(g.has_value(), "T obtains its own g from J");
            }
            if (has("pbr") || has("par"))
                pl.run([&] { pb.reset(); });
            if (has("ret"))
                (moved ? t : o).run([&] { j.reset(); });
            if (has("newo")) {
                n.emplace(ok(q.job(), "A new borrow for O"));
                o.run([&] { obtain(*n, fn); });
                require(fn.has_value(), "O obtains a facade from its new borrow");
            }
            if (has("wend"))
                q.end_password_work();
            if (has("fail"))
                r.elapsed->available = false;
            const auto sampled = r.elapsed->reads.load();
            auth::AuthResult<std::uint64_t> got{AuthFailure::unavailable};
            const std::function<void()> through = [&] {
                if (has("copy")) {
                    const auto copy = *f;
                    got = copy.read();
                } else
                    got = f->read();
            };
            if (has("qt"))
                through();
            else if (has("io"))
                r.transport->on_io(through);
            else
                (has("o") ? o : moved || has("ob") ? t : peer ? pl : stray).run(through);
            if (expected == 'A') {
                (void)ok(std::move(got), "Allowed read");
                return require(q_live(q), "Nothing revoked; Q stays live");
            }
            refused(got, AuthFailure::elapsed_unavailable, "Refused read");
            r.elapsed->available = true; // the owner turn's own sample succeeds
            if (expected == 'V') {
                r.wait([&] { return q.status().state == auth::RequestState::ended; },
                       "The read's revocation ends Q");
                return require(q.status().cause == AuthFailure::elapsed_unavailable,
                               "Q ends with elapsed_unavailable");
            }
            require(r.elapsed->reads.load() == sampled, "Refused before the source was sampled");
            require(q_live(q), "Nothing revoked; Q stays live");
            stage_passes(r, q, "The refusal revoked nothing (gates)");
        });
    }
    // T600I-37, read order (600.30; C:427-428 "per-reader-owner nonregression without falsely
    // ordering concurrent cross-thread reads"; 600.26 and 600.27 F7: one floor per job ×
    // reader-owner thread). Read order is its own dimension, independent of obtaining order:
    // W, X and Y each obtain one facade from their own borrow in the row's order (wxy, xyw or
    // ywx), and three reads follow (Qt and IO read W's facade), so the first reading worker is
    // often not the first obtaining worker. With foreign_override as in C16:
    // - up rows (W reads 1000 ms+50, a second reader +100, a third +99): a third reader that is
    //   not the second (w_qt_x, w_io_x, w_x_y) is allowed with value 99, Q live; the second
    //   reader again (w_x_x) is refused, and the regression ends Q (C:437-438);
    // - dn rows (a first reader reads +100, a different reader +50, a third +99): a third reader
    //   that is not the first (w_x_y_dn) is allowed with value 99, Q live; the first reader again
    //   (w_x_w_dn, w_qt_w_dn, w_io_w_dn, qt_x_qt_dn, qt_io_qt_dn, io_x_io_dn, io_qt_io_dn) is
    //   refused, and the regression ends Q: its floor holds across another reader's read, in
    //   both directions of every pair of reader classes (T600I-41).
    void C22_floor_read_order_data() {
        QTest::addColumn<int>("first");
        QTest::addColumn<int>("second");
        QTest::addColumn<int>("third");
        QTest::addColumn<bool>("down");
        QTest::addColumn<int>("order");
        const char *readers[] = {"qt", "io", "w", "x", "y"};
        const char *orders[] = {"wxy", "xyw", "ywx"};
        const std::tuple<int, int, int, bool> reads[] = {
            {2, 0, 3, false}, {2, 1, 3, false}, {2, 3, 4, false}, {2, 3, 3, false},
            {2, 3, 4, true},  {2, 3, 2, true},  {2, 0, 2, true},  {0, 3, 0, true},
            {0, 1, 0, true},  {1, 3, 1, true},  {2, 1, 2, true},  {1, 0, 1, true}};
        for (int o = 0; o < 3; ++o)
            for (const auto &[a, b, c, down] : reads) {
                auto tag = std::string(readers[a]) + "_" + readers[b] + "_" + readers[c] + "_";
                if (down)
                    tag += "dn_";
                QTest::newRow((tag + orders[o]).c_str()) << a << b << c << down << o;
            }
    }
    void C22_floor_read_order() {
        QFETCH(int, first);
        QFETCH(int, second);
        QFETCH(int, third);
        QFETCH(bool, down);
        QFETCH(int, order);
        scenario([first, second, third, down, order] {
            using Read = auth::AuthResult<std::uint64_t>;
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> b[3];
            std::optional<auth::AuthElapsed> f[3];
            Lane lanes[3]; // W, X, Y
            for (auto &j : b)
                j.emplace(ok(q.job(), "One borrow per worker"));
            for (int i = 0; i < 3; ++i) { // the order starts at worker `order`
                const int k = (order + i) % 3;
                lanes[k].run([&b, &f, k] { obtain(*b[k], f[k]); });
                require(f[k].has_value(), "The worker obtains its facade");
            }
            const auto read = [&](int who) { // 0 Qt, 1 IO, 2 W, 3 X, 4 Y
                Read out{AuthFailure::unavailable};
                if (who < 2)
                    return who == 0 ? f[0]->read()
                                    : r.transport->on_io([&] { return f[0]->read(); });
                lanes[who - 2].run([&] { out = f[who - 2]->read(); });
                return out;
            };
            const auto at = [&](std::uint64_t v) { r.elapsed->now = r.elapsed->foreign_now = v; };
            r.elapsed->foreign_override = true;
            at(1000 * ms + (down ? 100 : 50));
            require(ok(read(first), "The first reader") == 1000 * ms + (down ? 100 : 50),
                    "First value");
            at(1000 * ms + (down ? 50 : 100));
            require(ok(read(second), "A second, different reader") == 1000 * ms + (down ? 50 : 100),
                    "Second value");
            at(1000 * ms + 99);
            if (third != (down ? first : second)) {
                require(ok(read(third), "A third reader reads below an earlier read") ==
                            1000 * ms + 99,
                        "No order across readers (C:427-428)");
                return require(q_live(q), "Nothing revoked; Q stays live");
            }
            refused(read(third), AuthFailure::elapsed_unavailable,
                    "A reader reads below its own earlier read");
            r.wait([&] { return q.status().state == auth::RequestState::ended; },
                   "A same-reader regression ends Q");
            require(q.status().cause == AuthFailure::elapsed_unavailable,
                    "Q ends with elapsed_unavailable");
        });
    }
    // V600I-6 and the floor sweep (600.34; C:427-428 "per-reader-owner nonregression without
    // falsely ordering concurrent cross-thread reads"; 600.26 and 600.27 F7: one floor per job ×
    // reader-owner thread; C:437-438: a refused regression ends Q). FloorRig readers and
    // orders. A first reader F reads 1000 ms+50, its floor; a different reader I reads lower
    // (lo, +40), equal (eq, +50) or higher (hi, +100); then a reader N reads +t, where N is F
    // again, I again or a third reader, and t takes every place relative to +50 and I's value.
    // Expected from the floors alone: N's read is allowed with its value iff N has not read
    // before or t is at least N's own earlier value; otherwise it is refused and Q ends.
    // Tags: <F>_<I>_<N>_<lo|eq|hi>_t<t>_<order>, e.g. w_io_w_hi_t49_wxy (W +50, IO +100, W +49).
    void C23_floor_interleave_data() {
        QTest::addColumn<int>("first");
        QTest::addColumn<int>("second");
        QTest::addColumn<int>("third");
        QTest::addColumn<int>("height");
        QTest::addColumn<int>("value");
        QTest::addColumn<int>("order");
        const char *readers[] = {"qt", "io", "w", "x", "y"};
        const char *heights[] = {"lo", "eq", "hi"};
        const char *orders[] = {"wxy", "xyw", "ywx"};
        // Every ordered pair of reader classes (F, I) as in C22's dn rows, with every reader of
        // a third class, or a third worker, as the other N.
        const std::tuple<int, int, std::vector<int>> pairs[] = {
            {2, 3, {0, 1, 4}}, {2, 0, {1, 3}}, {2, 1, {0, 3}}, {0, 3, {1, 2}},
            {0, 1, {2}},       {1, 3, {0, 2}}, {1, 0, {2}}};
        const std::vector<int> values[] = {
            {39, 40, 45, 50, 51}, {49, 50, 51}, {49, 50, 99, 100, 101}};
        for (int o = 0; o < 3; ++o)
            for (const auto &[a, b, others] : pairs)
                for (int h = 0; h < 3; ++h) {
                    auto next = std::vector<int>{a, b};
                    next.insert(next.end(), others.begin(), others.end());
                    for (const int n : next)
                        for (const int t : values[h]) {
                            const auto tag = std::string(readers[a]) + "_" + readers[b] + "_" +
                                             readers[n] + "_" + heights[h] + "_t" +
                                             std::to_string(t) + "_" + orders[o];
                            QTest::newRow(tag.c_str()) << a << b << n << h << t << o;
                        }
                }
    }
    void C23_floor_interleave() {
        QFETCH(int, first);
        QFETCH(int, second);
        QFETCH(int, third);
        QFETCH(int, height);
        QFETCH(int, value);
        QFETCH(int, order);
        scenario([first, second, third, height, value, order] {
            FloorRig g(order);
            const std::uint64_t i = height == 0 ? 40 : height == 1 ? 50 : 100;
            g.at(50);
            g.allowed(first, 50, "F reads its floor");
            g.at(i);
            g.allowed(second, i, "A different reader I reads (no order across readers)");
            g.at(value);
            using Floor = std::optional<std::uint64_t>;
            const Floor own = third == first ? Floor{50} : third == second ? Floor{i} : Floor{};
            if (!own || std::uint64_t(value) >= *own) {
                g.allowed(third, value, "N reads at or above its own floor, or has none");
                return require(q_live(g.q), "Nothing revoked; Q stays live");
            }
            g.refused_ends_q(third, "N reads below its own floor across another reader's read");
        });
    }
    // Floors across borrow and host events (600.34 sweep; C:427-428; 600.26, 600.27 F7;
    // C:437-438). FloorRig readers and orders. F (Qt, IO or W) reads 1000 ms+100; at +200 one
    // event happens; F reads again through the same facade: +99 (drop) is refused and Q ends;
    // +150 (kept) is allowed, Q live. Events: wobtain / xobtain (W / X obtains a second facade
    // from its borrow), qtobtain / ioobtain (the Qt / IO owner obtains a facade from X's
    // borrow), take (the Qt owner takes a fourth borrow), xreturn (X returns its borrow),
    // work_end (password work ends, the borrows stay out), stray (a stray thread reads W's
    // facade: refused, nothing sampled), copy (the Qt owner copies W's facade).
    void C24_floor_events_data() {
        QTest::addColumn<int>("reader");
        QTest::addColumn<int>("event");
        QTest::addColumn<bool>("drop");
        QTest::addColumn<int>("order");
        const char *readers[] = {"qt", "io", "w"};
        const char *events[] = {"wobtain", "xobtain",  "qtobtain", "ioobtain", "take",
                                "xreturn", "work_end", "stray",    "copy"};
        const char *orders[] = {"wxy", "xyw", "ywx"};
        for (int o = 0; o < 3; ++o)
            for (int a = 0; a < 3; ++a)
                for (int e = 0; e < 9; ++e)
                    for (const bool d : {true, false}) {
                        const auto tag = std::string(readers[a]) + "_" + events[e] +
                                         (d ? "_drop_" : "_kept_") + orders[o];
                        QTest::newRow(tag.c_str()) << a << e << d << o;
                    }
    }
    void C24_floor_events() {
        QFETCH(int, reader);
        QFETCH(int, event);
        QFETCH(bool, drop);
        QFETCH(int, order);
        scenario([reader, event, drop, order] {
            FloorRig g(order);
            g.at(100);
            g.allowed(reader, 100, "F reads its floor");
            g.at(200);
            std::optional<auth::AuthElapsed> h;
            std::optional<auth::AuthJob> extra;
            switch (event) {
            case 0:
                g.lanes[0].run([&] { obtain(*g.b[0], h); });
                break;
            case 1:
                g.lanes[1].run([&] { obtain(*g.b[1], h); });
                break;
            case 2:
                obtain(*g.b[1], h);
                break;
            case 3:
                g.r.transport->on_io([&] { obtain(*g.b[1], h); });
                break;
            case 4:
                extra.emplace(ok(g.q.job(), "A fourth borrow"));
                break;
            case 5:
                g.lanes[1].run([&] { g.b[1].reset(); });
                break;
            case 6:
                g.q.end_password_work();
                break;
            case 7: {
                const auto sampled = g.r.elapsed->reads.load();
                std::optional<auth::AuthResult<std::uint64_t>> stray;
                std::thread([&] { stray = g.f[0]->read(); }).join();
                refused(*stray, AuthFailure::elapsed_unavailable, "A stray thread is no reader");
                require(g.r.elapsed->reads.load() == sampled, "The stray read sampled nothing");
                break;
            }
            default:
                h = *g.f[0];
            }
            require(event > 3 || h.has_value(), "The event's facade is obtained");
            require(q_live(g.q), "The event revokes nothing");
            if (!drop) {
                g.at(150);
                g.allowed(reader, 150, "F reads above its floor after the event");
                return require(q_live(g.q), "Nothing revoked; Q stays live");
            }
            g.at(99);
            g.refused_ends_q(reader, "F's floor holds across the event");
        });
    }
    // D8 of the round-10 sweep (600.34): several other reads between F's floor and F's next
    // read. FloorRig readers and orders. F reads 1000 ms+50; then k = 2, 3 or 4 other reads at
    // +40 (lo) or +100 (hi): by the first k other readers in the order Qt, IO, W, X, Y
    // (others), or by one other reader k times (repeat); then F reads +49: refused, and Q
    // ends (C:427-428; 600.26, 600.27 F7: F's floor is its own; C:437-438).
    // Tags: <F>_<others|repeat><k>_<lo|hi>_<order>.
    void C25_floor_crowd_data() {
        QTest::addColumn<int>("first");
        QTest::addColumn<bool>("repeat");
        QTest::addColumn<int>("count");
        QTest::addColumn<bool>("high");
        QTest::addColumn<int>("order");
        const char *readers[] = {"qt", "io", "w", "x", "y"};
        const char *orders[] = {"wxy", "xyw", "ywx"};
        for (int o = 0; o < 3; ++o)
            for (int a = 0; a < 5; ++a)
                for (const bool rep : {false, true})
                    for (int k = 2; k <= 4; ++k)
                        for (const bool hi : {false, true}) {
                            const auto tag = std::string(readers[a]) +
                                             (rep ? "_repeat" : "_others") + std::to_string(k) +
                                             (hi ? "_hi_" : "_lo_") + orders[o];
                            QTest::newRow(tag.c_str()) << a << rep << k << hi << o;
                        }
    }
    void C25_floor_crowd() {
        QFETCH(int, first);
        QFETCH(bool, repeat);
        QFETCH(int, count);
        QFETCH(bool, high);
        QFETCH(int, order);
        scenario([first, repeat, count, high, order] {
            FloorRig g(order);
            g.at(50);
            g.allowed(first, 50, "F reads its floor");
            g.at(high ? 100 : 40);
            std::vector<int> others;
            for (int r = 0; r < 5; ++r)
                if (r != first)
                    others.push_back(r);
            for (int j = 0; j < count; ++j)
                g.allowed(repeat ? others[0] : others[j], high ? 100 : 40,
                          "Another reader reads (no order across readers)");
            g.at(49);
            g.refused_ends_q(first, "F reads below its own floor after several other reads");
        });
    }
    // K3/K4 of the round-10 count check (600.36; C:427-428; 600.26, 600.27 F7; C:437-438):
    // several events between F's floor and its next read. FloorRig readers and orders. F (Qt,
    // IO or W) reads 1000 ms+100; at +200 a run of 2-4 events happens, mixed or repeated; F
    // reads again through the same facade: +99 (drop) is refused and Q ends; +150 (kept) is
    // allowed, Q live. Events as in C24, plus yreturn (Y returns its borrow); stray reads are
    // refused and sample nothing. Tags: <F>_<run>_<drop|kept>_<order>, the run's events
    // joined by "_".
    void C26_floor_event_runs_data() {
        QTest::addColumn<int>("reader");
        QTest::addColumn<int>("run");
        QTest::addColumn<bool>("drop");
        QTest::addColumn<int>("order");
        const char *readers[] = {"qt", "io", "w"};
        const char *orders[] = {"wxy", "xyw", "ywx"};
        for (int o = 0; o < 3; ++o)
            for (int a = 0; a < 3; ++a)
                for (int run = 0; run < int(std::size(floor_event_runs)); ++run)
                    for (const bool d : {true, false}) {
                        std::string tag = readers[a];
                        for (const int e : floor_event_runs[run])
                            tag += std::string("_") + floor_event_names[e];
                        tag += std::string(d ? "_drop_" : "_kept_") + orders[o];
                        QTest::newRow(tag.c_str()) << a << run << d << o;
                    }
    }
    void C26_floor_event_runs() {
        QFETCH(int, reader);
        QFETCH(int, run);
        QFETCH(bool, drop);
        QFETCH(int, order);
        scenario([reader, run, drop, order] {
            FloorRig g(order);
            g.at(100);
            g.allowed(reader, 100, "F reads its floor");
            g.at(200);
            std::deque<std::optional<auth::AuthElapsed>> facades;
            std::deque<auth::AuthJob> extra;
            for (const int e : floor_event_runs[run]) {
                auto &h = facades.emplace_back();
                switch (e) {
                case 0:
                    g.lanes[0].run([&] { obtain(*g.b[0], h); });
                    break;
                case 1:
                    g.lanes[1].run([&] { obtain(*g.b[1], h); });
                    break;
                case 2:
                    obtain(*g.b[1], h);
                    break;
                case 3:
                    g.r.transport->on_io([&] { obtain(*g.b[1], h); });
                    break;
                case 4:
                    extra.push_back(ok(g.q.job(), "A further borrow"));
                    break;
                case 5:
                    g.lanes[1].run([&] { g.b[1].reset(); });
                    break;
                case 6:
                    g.lanes[2].run([&] { g.b[2].reset(); });
                    break;
                case 7:
                    g.q.end_password_work();
                    break;
                case 8: {
                    const auto sampled = g.r.elapsed->reads.load();
                    std::optional<auth::AuthResult<std::uint64_t>> stray;
                    std::thread([&] { stray = g.f[0]->read(); }).join();
                    refused(*stray, AuthFailure::elapsed_unavailable,
                            "A stray thread is no reader");
                    require(g.r.elapsed->reads.load() == sampled, "The stray read sampled nothing");
                    break;
                }
                default:
                    h = *g.f[0];
                }
                require(e > 3 || h.has_value(), "The event's facade is obtained");
            }
            require(q_live(g.q), "The events revoke nothing");
            if (!drop) {
                g.at(150);
                g.allowed(reader, 150, "F reads above its floor after the events");
                return require(q_live(g.q), "Nothing revoked; Q stays live");
            }
            g.at(99);
            g.refused_ends_q(reader, "F's floor holds across several events");
        });
    }
    // Round-11 case table (T600I-43 to -46; C:427-428; 600.26, 600.27 F7; C:437-438; 600.24,
    // 600.33): every borrow event, copy, assignment and facade end by every thread, on F's own
    // facade or another, mixed with other readers' reads and with refused reads of each kind
    // (stray, M3, cross-facade). F (Qt, IO or W) reads 1000 ms+100 at fl; steps before it run at
    // +100, steps after it at +200 (hi) or +50 (lo). None changes F's floor: F's next read at
    // +99 (drop) is refused and Q ends; at +150 (kept) it is allowed, Q live.
    // Tags: <F>_<case>_<hi|lo>_<drop|kept>_<order>.
    void C27_floor_cases_data() {
        QTest::addColumn<int>("reader");
        QTest::addColumn<int>("item");
        QTest::addColumn<bool>("high");
        QTest::addColumn<bool>("drop");
        QTest::addColumn<int>("order");
        const char *readers[] = {"qt", "io", "w"};
        const char *orders[] = {"wxy", "xyw", "ywx"};
        for (int o = 0; o < 3; ++o)
            for (int a = 0; a < 3; ++a)
                for (int c = 0; c < int(std::size(floor_cases)); ++c)
                    for (const bool hi : {true, false})
                        for (const bool d : {true, false}) {
                            const auto tag = std::string(readers[a]) + "_" + floor_cases[c] +
                                             (hi ? "_hi" : "_lo") + (d ? "_drop_" : "_kept_") +
                                             orders[o];
                            QTest::newRow(tag.c_str()) << a << c << hi << d << o;
                        }
    }
    void C27_floor_cases() {
        QFETCH(int, reader);
        QFETCH(int, item);
        QFETCH(bool, high);
        QFETCH(bool, drop);
        QFETCH(int, order);
        scenario([reader, item, high, drop, order] {
            FloorRig g(order);
            FloorCase k(g);
            std::vector<std::string> steps;
            std::stringstream in(floor_cases[item]);
            for (std::string s; std::getline(in, s, '_');)
                steps.push_back(s);
            if (std::find(steps.begin(), steps.end(), "fl") == steps.end())
                steps.insert(steps.begin(), "fl");
            std::uint64_t now = 100;
            g.at(now);
            for (const auto &s : steps) {
                if (s != "fl") {
                    k.step(s, reader, now);
                    continue;
                }
                require(ok(k.read(reader), "F reads its floor") == 1000 * ms + 100,
                        "F reads its floor");
                g.at(now = high ? 200 : 50);
            }
            g.at(drop ? 99 : 150);
            if (!drop) {
                require(ok(k.read(reader), "F reads above its floor") == 1000 * ms + 150,
                        "F reads above its floor after the steps");
                return require(q_live(g.q), "Nothing revoked; Q stays live");
            }
            refused(k.read(reader), AuthFailure::elapsed_unavailable,
                    "F's floor holds across the steps");
            g.r.wait([&] { return g.q.status().state == auth::RequestState::ended; },
                     "A same-reader regression ends Q");
            require(g.q.status().cause == AuthFailure::elapsed_unavailable,
                    "Q ends with elapsed_unavailable");
        });
    }
    // Round-12 matrix (T600I-47 to -50; C:427-428; 600.26, 600.27 F7 and MB; C:437-438;
    // 600.24, 600.33): every header operation of AuthJob, AuthElapsed and the non-owner handle
    // calls, on every operand direction, mixed with other readers' reads, with per-kind refusal
    // counts. As C27: F reads +100 at fl; steps before it run at +100, after it at +200 (hi) or
    // +50 (lo); F's next read at +99 (drop) is refused and Q ends; at +150 (kept) it is allowed.
    // Tags: <F>_<case>_<hi|lo>_<drop|kept>_<order>.
    void C28_floor_ops_data() {
        QTest::addColumn<int>("reader");
        QTest::addColumn<int>("item");
        QTest::addColumn<bool>("high");
        QTest::addColumn<bool>("drop");
        QTest::addColumn<int>("order");
        const char *readers[] = {"qt", "io", "w"};
        const char *orders[] = {"wxy", "xyw", "ywx"};
        for (int o = 0; o < 3; ++o)
            for (int a = 0; a < 3; ++a)
                for (int c = 0; c < int(std::size(floor_op_cases)); ++c)
                    for (const bool hi : {true, false})
                        for (const bool d : {true, false}) {
                            const auto tag = std::string(readers[a]) + "_" + floor_op_cases[c] +
                                             (hi ? "_hi" : "_lo") + (d ? "_drop_" : "_kept_") +
                                             orders[o];
                            QTest::newRow(tag.c_str()) << a << c << hi << d << o;
                        }
    }
    void C28_floor_ops() {
        QFETCH(int, reader);
        QFETCH(int, item);
        QFETCH(bool, high);
        QFETCH(bool, drop);
        QFETCH(int, order);
        scenario([reader, item, high, drop, order] {
            FloorRig g(order);
            FloorCase k(g);
            std::vector<std::string> steps;
            std::stringstream in(floor_op_cases[item]);
            for (std::string s; std::getline(in, s, '_');)
                steps.push_back(s);
            std::uint64_t now = 100;
            g.at(now);
            for (const auto &s : steps) {
                if (s != "fl") {
                    k.step(s, reader, now);
                    continue;
                }
                require(ok(k.read(reader), "F reads its floor") == 1000 * ms + 100,
                        "F reads its floor");
                g.at(now = high ? 200 : 50);
            }
            require(now != 100, "Every C28 case has its floor read");
            g.at(drop ? 99 : 150);
            if (!drop) {
                require(ok(k.read(reader), "F reads above its floor") == 1000 * ms + 150,
                        "F reads above its floor after the operations");
                return require(q_live(g.q), "Nothing revoked; Q stays live");
            }
            refused(k.read(reader), AuthFailure::elapsed_unavailable,
                    "F's floor holds across the operations");
            g.r.wait([&] { return g.q.status().state == auth::RequestState::ended; },
                     "A same-reader regression ends Q");
            require(g.q.status().cause == AuthFailure::elapsed_unavailable,
                    "Q ends with elapsed_unavailable");
        });
    }
    // Q4 (600.44; C:427-428; 600.26, 600.27 F7; C:437-438): an owner try_stage samples the Qt
    // elapsed reader (sample_qt), so it is a read by an existing reader other than F. F (IO or W)
    // reads +100 at fl; steps before it run at +100, after it at +200 (hi) or +50 (lo); each
    // stage is accepted and completes; F's next read at +99 (drop) is refused and Q ends; at +150
    // (kept) it is allowed. Tags: <F>_<case>_<hi|lo>_<drop|kept>_<order>.
    void C29_floor_stage_data() {
        QTest::addColumn<int>("reader");
        QTest::addColumn<int>("item");
        QTest::addColumn<bool>("high");
        QTest::addColumn<bool>("drop");
        QTest::addColumn<int>("order");
        const char *readers[] = {"qt", "io", "w"};
        const char *orders[] = {"wxy", "xyw", "ywx"};
        for (int o = 0; o < 3; ++o)
            for (int a = 1; a < 3; ++a)
                for (int c = 0; c < int(std::size(floor_stage_cases)); ++c)
                    for (const bool hi : {true, false})
                        for (const bool d : {true, false}) {
                            const auto tag = std::string(readers[a]) + "_" + floor_stage_cases[c] +
                                             (hi ? "_hi" : "_lo") + (d ? "_drop_" : "_kept_") +
                                             orders[o];
                            QTest::newRow(tag.c_str()) << a << c << hi << d << o;
                        }
    }
    void C29_floor_stage() {
        QFETCH(int, reader);
        QFETCH(int, item);
        QFETCH(bool, high);
        QFETCH(bool, drop);
        QFETCH(int, order);
        scenario([reader, item, high, drop, order] {
            FloorRig g(order);
            FloorCase k(g);
            std::vector<std::string> steps;
            std::stringstream in(floor_stage_cases[item]);
            for (std::string s; std::getline(in, s, '_');)
                steps.push_back(s);
            std::uint64_t now = 100;
            g.at(now);
            for (const auto &s : steps) {
                if (s != "fl") {
                    k.step(s, reader, now);
                    continue;
                }
                require(ok(k.read(reader), "F reads its floor") == 1000 * ms + 100,
                        "F reads its floor");
                g.at(now = high ? 200 : 50);
            }
            require(now != 100, "Every C29 case has its floor read");
            g.at(drop ? 99 : 150);
            if (!drop) {
                require(ok(k.read(reader), "F reads above its floor") == 1000 * ms + 150,
                        "F reads above its floor after the stages");
                return require(q_live(g.q), "Nothing revoked; Q stays live");
            }
            refused(k.read(reader), AuthFailure::elapsed_unavailable,
                    "F's floor holds across the stages");
            g.r.wait([&] { return g.q.status().state == auth::RequestState::ended; },
                     "A same-reader regression ends Q");
            require(g.q.status().cause == AuthFailure::elapsed_unavailable,
                    "Q ends with elapsed_unavailable");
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
