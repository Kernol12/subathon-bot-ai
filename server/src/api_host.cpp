// SPDX-License-Identifier: GPL-3.0-or-later
#include "api_host_auth_peer.hpp"
#include "api_host_internal.hpp"
#include "api_host_ordered.hpp"
#include "session_clock_host_internal.hpp"
#ifdef SUBATHON_API_HOST_PRODUCTION
#include "sqlite_successor_catalog.hpp"
#endif
#include <QAbstractEventDispatcher>
#include <QBasicTimer>
#include <QCoreApplication>
#include <QThread>
#include <QTimerEvent>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <limits>
#include <mutex>
#include <subathon/server/api_host.hpp>
#include <subathon/server/api_host_elapsed.hpp>
#include <subathon/server/sqlite_reference_authority.hpp>
#include <subathon/server/testing/api_host_observers.hpp>
#include <thread>
#include <utility>

namespace subathon::server::api_host {
std::uint64_t detail::thread_serial() noexcept {
    constexpr auto last = std::numeric_limits<std::uint64_t>::max();
    static std::atomic<std::uint64_t> next{0};
    thread_local const std::uint64_t serial = [] {
        auto n = next.load();
        while (n != last && !next.compare_exchange_weak(n, n + 1)) {
        }
        return n == last ? std::uint64_t{0} : n + 1;
    }();
    return serial;
}
namespace {
using U64 = std::uint64_t;
namespace obs = testing;
using K = obs::EventKind;
using End = obs::CommandEnd;
constexpr U64 max = std::numeric_limits<U64>::max();
namespace bh = bounded_http;
// Exact enumerator spellings for the fixed diagnostic line (API-023 r4 §2).
constexpr std::array<std::string_view, 3> fatal_reasons{"sample_unavailable", "sample_regressed",
                                                        "deadline_overflow"};
constexpr std::array<std::string_view, 11> fatal_sites{"scan",
                                                       "accept_sample",
                                                       "peer_guard",
                                                       "idle_sample",
                                                       "accept_deadline",
                                                       "upgrade_deadline",
                                                       "request_deadline",
                                                       "idle_deadline",
                                                       "reply_deadline",
                                                       "control_deadline",
                                                       "listener_hold_sample"};
static_assert(fatal_reasons.size() == std::size_t(bh::FatalElapsedReason::deadline_overflow) + 1);
static_assert(fatal_sites.size() == std::size_t(bh::FatalElapsedSite::listener_hold_sample) + 1);
constexpr std::string_view fatal_prefix = "api_host.foundation_elapsed_fatal/";
constexpr std::size_t longest(const auto &names) {
    std::size_t n = 0;
    for (auto name : names)
        n = std::max(n, name.size());
    return n;
}
constexpr std::size_t fatal_line_max =
    fatal_prefix.size() + longest(fatal_reasons) + 1 + longest(fatal_sites) + 1;
static_assert(fatal_line_max == 74); // r4: at most 74 bytes including LF, no NUL
// Present bit, reason and site in one word: publication is one release store.
constexpr std::uint32_t fatal_present = 0x10000;
struct Peer {
    std::atomic<bool> live{true};
    std::thread::id owner;
    U64 owner_serial = 0; // the owner's detail::thread_serial(), for API-013's IO reader
    U64 associations = 0;
    std::array<std::byte, 1024> control{};
    // Under Engine::mutex. A submission or an auth admission happened (RC10): the peer
    // can no longer be marked ordered (corrections §1.2).
    bool submitted = false;
    // Correction 1: set once by mark_ordered on the IO owner, in its section, before any
    // submission of the peer; never reset while the Peer lives.
    std::unique_ptr<ordered::OrderedPeer> ordered;
};
struct Record {
    U64 id = 0, deadline = 0, unit = 0, pending = 0;
    std::shared_ptr<Peer> peer;
    RouteId route{};
    std::array<std::byte, 256> correlation{};
    std::size_t correlation_size = 0;
    std::unique_ptr<std::byte[]> input;
    U64 input_size = 0, input_charge = 0, reply_charge = 0;
    std::optional<OwnedReply> reply;
    bool announced = false, entered = false, terminal = false, withheld = false;
    bool input_charged = true, reply_charged = false, responding = false;
    bool body = false, callback = false, operation = false, ended = false;
    // A host-originated wake command (§1.7); counted in Engine::wake_work until it enters
    // or is released.
    bool wake = false, wake_counted = false;
    std::atomic<bool> abandoned{false};
    End end = End::idle;
    // API-013 (rebase R1): an auth stage record. It holds no association of its own (its
    // original request does), its reply deadline is capped by the original's lease (RC14),
    // `auth_reserve` is its reply copy reservation in the response pool (C:77) and
    // `auth_fault` its admission fault slot (test-only seam; production leaves it empty).
    std::shared_ptr<detail::AuthStage> auth;
    U64 reply_cap = max, auth_reserve = 0;
    std::optional<StorageError> *auth_fault = nullptr;
    CommandView view() const {
        return {
            route, {correlation.data(), correlation_size}, {input.get(), std::size_t(input_size)}};
    }
};
static_assert(sizeof(Record) <= 512);
// Shared by every charged lease of one handed-off reply. `owners` counts those
// leases under Engine::mutex; the release that brings it to zero retires the
// association exactly once, independent of when each lease's pointer drops.
struct Response {
    std::shared_ptr<Record> record;
    U64 deadline;
    bool consumed = false;
    U64 owners = 1;
};
struct Engine final : std::enable_shared_from_this<Engine>, detail::AuthEngine {
    QObject context;
    const std::thread::id owner = std::this_thread::get_id();
    const U64 owner_serial = detail::thread_serial(); // the same Qt owner (API-013, V600P-1)
    Options options;
    // Declared before transport so the relay target outlives transport threads.
    std::atomic<std::uint32_t> fatal_word{0};
    std::unique_ptr<Transport> transport;
    std::unique_ptr<CommandDispatcher> dispatcher;
    std::unique_ptr<SqliteWriter> writer;
    // EO A (#1467): production mode borrows `lent` from the writer step of start until its
    // writer barrier, where `drain` stands in for a shutdown of its own.
    bool production = false;
    SqliteWriter *lent = nullptr, *borrowed = nullptr;
    std::function<void(std::function<void()> drained)> drain;
    SqliteWriter &store() { return writer ? *writer : *borrowed; }
    obs::Hooks hooks;
    std::shared_ptr<const native_ws::ElapsedSource> elapsed;
    mutable std::mutex mutex;
    Inspection snapshot;
    std::vector<std::shared_ptr<Peer>> peers;
    std::vector<std::shared_ptr<Record>> records;
    std::shared_ptr<Record> active;
    std::shared_ptr<session_clock::detail::BindingState> clock_state;
    bool clock_claimed = false;
    U64 clock_unit = 0;
    std::atomic<bool> stop_requested{false};
    // Owner-turn wake bookkeeping; see wake() for the claim/obligation scheme.
    std::atomic<U64> wake_claim{0}, wake_tokens{0};
    std::atomic<bool> wake_owed{false};
    std::atomic<U64> ordinal{0};
    U64 next_id = 0;
    std::optional<U64> owner_time, io_time;
    std::optional<std::thread::id> io_owner;
    const native_ws::ElapsedSource *profile_source = nullptr;
    std::optional<subathon::server::testing::WorkControlFault> cold_fault;
    bool started = false, transport_started = false, writer_stopping = false, failed = false;
    bool dispatching = false, writer_open = false;
    bool fatal_consumed = false; // Qt owner only
    std::function<void(std::shared_ptr<Record>)> execute, deliver;
    StartupObserver startup;
    // Correction 1 (API-040). Bound by Host::Impl, which alone can build a ConnectionRef:
    // the close notice (§1.3) and the wake command's dispatch (§1.7). Qt owner only.
    std::function<void(std::shared_ptr<Peer>)> notice;
    std::function<void(std::shared_ptr<Record>)> wake_command;
    // Reserve pool (§1.15): every live or retiring ordered peer until its owner cleanup,
    // sized `peers` at start. Changed only under mutex.
    std::vector<std::shared_ptr<Peer>> ordered_pool;
    // Qt-only scratch for the IO wakes one section collects (stop fence, wake service),
    // sized `peers` at start, so the section itself never allocates.
    std::vector<OrderedWake> wake_posts;
    bool refuse_reserve = false; // under mutex; HostAccess::refuse_next_diagnostic_reserve
    // Armed or pending wakes plus stamped wake commands not yet entered: while nonzero the
    // owner's 10 ms tick runs the deadline check (§1.20).
    std::atomic<U64> wake_work{0};
    // API-013: the bound auth host's sweep (Qt owner only); empty without an auth host.
    std::shared_ptr<detail::AuthTurn> auth_turn;
    Engine(Options o, std::unique_ptr<Transport> t, std::unique_ptr<CommandDispatcher> d)
        : options(std::move(o)), transport(std::move(t)), dispatcher(std::move(d)) {}
    // ---- detail::AuthEngine (API-013). See api_host_internal.hpp. ----
    std::mutex &host_mutex() noexcept override { return mutex; }
    std::thread::id owner_thread() const noexcept override { return owner; }
    U64 owner_thread_serial() const noexcept override { return owner_serial; }
    const Options &host_options() const noexcept override { return options; }
    std::shared_ptr<const native_ws::ElapsedSource> elapsed_locked() noexcept override {
        return elapsed;
    }
    bool host_stopping() const noexcept override { return stopping(); }
    bool storage_active_locked() const noexcept override { return snapshot.storage_active; }
    void host_wake() noexcept override { wake(); }
    static std::shared_ptr<Peer> auth_peer_of(const detail::PeerRef &p) noexcept {
        return std::static_pointer_cast<Peer>(p);
    }
    bool peer_live(const detail::PeerRef &p) const noexcept override {
        const auto peer = auth_peer_of(p);
        return peer && peer->live.load();
    }
    U64 peer_owner_serial(const detail::PeerRef &p) const noexcept override {
        const auto peer = auth_peer_of(p);
        return peer ? peer->owner_serial : 0;
    }
    // C:78: auth control bytes join the host's control charge (in addition to its own).
    void charge_control_locked(U64 bytes) noexcept override { snapshot.control_charge += bytes; }
    void release_control_locked(U64 bytes) noexcept override { snapshot.control_charge -= bytes; }
    void release_association_locked(const detail::PeerRef &p) noexcept override {
        if (const auto peer = auth_peer_of(p)) {
            --snapshot.associations;
            snapshot.association_charge -= 512;
            --peer->associations;
        }
    }
    // Not in `peers`: no transport lookup finds it, so close_peer and handoff_peer ignore it.
    detail::PeerRef local_peer() noexcept override {
        try {
            auto peer = std::make_shared<Peer>();
            peer->owner = owner;
            return peer;
        } catch (...) {
            return nullptr;
        }
    }
    bool post_stage_locked(const detail::PeerRef &p, std::shared_ptr<detail::AuthStage> stage,
                           U64 entry, U64 reply_cap, std::span<const std::byte> payload,
                           U64 reply_reserve,
                           std::optional<StorageError> *fault) noexcept override {
        const auto peer = auth_peer_of(p);
        const auto &l = options.limits;
        const auto slot = std::find(records.begin(), records.end(), nullptr);
        if (!peer || !peer->live.load() || slot == records.end() ||
            payload.size() > l.input_capacity - snapshot.input.capacity ||
            snapshot.input.copies >= l.input_slots ||
            reply_reserve > l.response_capacity - snapshot.response.capacity ||
            snapshot.response.copies >= l.response_slots)
            return false;
        std::shared_ptr<Record> r;
        try {
            r = std::make_shared<Record>();
            r->input = std::make_unique<std::byte[]>(payload.size());
        } catch (...) {
            return false;
        }
        std::copy(payload.begin(), payload.end(), r->input.get());
        r->id = ++next_id;
        r->deadline = entry;
        r->peer = peer;
        r->route = RouteId::installation; // entry applies the installation readiness gate
        charge(snapshot.input, payload.size());
        r->input_charge = r->input_size = payload.size();
        charge(snapshot.response, reply_reserve);
        r->auth_reserve = reply_reserve;
        r->reply_cap = reply_cap;
        r->auth_fault = fault;
        r->auth = std::move(stage);
        *slot = std::move(r);
        return true;
    }
    std::shared_ptr<session_clock::detail::BindingState> clock_binding() noexcept override {
        return clock_state;
    }
    void bind_auth_turn(std::shared_ptr<detail::AuthTurn> t) noexcept override {
        auth_turn = std::move(t);
    }
    void consume_host_stop() override { consume_stop(); }
    // A FIFO reply entry owns its record, whose Peer owns the FIFO: drop entries a host
    // destroyed before its owner cleanup still holds, so that cycle cannot leak.
    ~Engine() {
        for (auto &peer : ordered_pool)
            if (peer)
                while (!peer->ordered->fifo.empty())
                    (void)peer->ordered->fifo.pop();
    }
    void event(K kind, U64 command = 0, U64 unit = 0, std::optional<Failure> refusal = {},
               std::optional<SqliteWorkResult> work = {},
               std::optional<StorageError> admission = {}, std::optional<End> end = {}) {
        if (!hooks.observe)
            return;
        obs::Event e{kind,
                     ordinal.fetch_add(1) + 1,
                     command,
                     unit,
                     std::this_thread::get_id(),
                     {},
                     refusal,
                     admission,
                     end};
        // SqliteWriter revokes its ticket before invoking ANY completion. This
        // flag describes that structural callback invariant, not a new SQL probe.
        if (work)
            e.work =
                obs::WorkObservation{work->transaction, work->error, work->value.has_value(), true};
        hooks.observe(e);
    }
    std::optional<U64> sample(bool io = false) {
        if (!elapsed)
            return {};
        auto value = elapsed->sample();
        auto *n = std::get_if<native_ws::ElapsedInstant>(&value);
        auto &last = io ? io_time : owner_time;
        if (!n || (last && n->nanoseconds < *last))
            return {};
        last = n->nanoseconds;
        return *last;
    }
    static std::optional<U64> deadline(U64 now, U64 ms) {
        if (ms > max / 1000000 || now > max - ms * 1000000)
            return {};
        return now + ms * 1000000;
    }
    // A published fatal is a stop at every existing final gate (Correction 2).
    bool stopping() const {
        return stop_requested.load(std::memory_order_acquire) || detail::signal_pending() ||
               (fatal_word.load(std::memory_order_acquire) & fatal_present);
    }
    // The relay binding: any thread, first valid value wins, store only.
    static void publish_fatal(void *owner, bh::FatalElapsed fact) noexcept {
        const auto reason = std::uint32_t(fact.reason), site = std::uint32_t(fact.site);
        if (reason >= fatal_reasons.size() || site >= fatal_sites.size())
            return; // closed sets; no arbitrary fact can be published
        std::uint32_t none = 0;
        static_cast<Engine *>(owner)->fatal_word.compare_exchange_strong(
            none, fatal_present | reason << 8 | site, std::memory_order_release,
            std::memory_order_relaxed);
    }
    detail::FatalRelay fatal_relay() noexcept { return {this, &Engine::publish_fatal}; }
    std::optional<bh::FatalElapsed> published_fatal() const noexcept {
        const auto word = fatal_word.load(std::memory_order_acquire);
        if (!(word & fatal_present))
            return {};
        return bh::FatalElapsed{bh::FatalElapsedReason((word >> 8) & 0xff),
                                bh::FatalElapsedSite(word & 0xff)};
    }
    // Once, on Qt, outside Host locks. A refusal or absent sink keeps inspection.
    void report_fatal(bh::FatalElapsed fact) noexcept {
        const auto &sink = options.fatal_diagnostic;
        if (!sink || !sink->write)
            return;
        std::array<char, 96> line{};
        static_assert(fatal_line_max <= line.size());
        std::size_t size = 0;
        for (auto part :
             {fatal_prefix, fatal_reasons[std::size_t(fact.reason)], std::string_view("/"),
              fatal_sites[std::size_t(fact.site)], std::string_view("\n")}) {
            std::copy(part.begin(), part.end(), line.begin() + size);
            size += part.size();
        }
        (void)sink->write(sink->context, {line.data(), size});
    }
    // Record a published fatal once after the stop fence, then report it.
    void consume_fatal() {
        if (fatal_consumed)
            return;
        const auto fact = published_fatal();
        if (!fact)
            return;
        {
            std::lock_guard lock(mutex);
            if (snapshot.owner_cleanup)
                return;
            snapshot.fatal_elapsed = *fact;
        }
        fatal_consumed = true;
        failed = true;
        report_fatal(*fact);
    }
    // Test-only seams (testing::HostAccess); production never sets them.
    std::atomic<unsigned> post_faults{0};
    std::atomic<bool> post_fault_raises{false};
    std::function<void()> before_writer_open; // owner, one-shot
    bool registration_refused = false;        // owner
    unsigned timer_registrations = 0;         // owner
    // The queued owner-turn post for claim `token`. An injected fault refuses or
    // throws instead; production always takes the real post below.
    bool post_turn(U64 token) {
        auto faults = post_faults.load();
        while (faults && !post_faults.compare_exchange_weak(faults, faults - 1)) {
        }
        if (faults) {
            if (post_fault_raises.load())
                throw testing::InjectedPostFault{};
            return false;
        }
        return QMetaObject::invokeMethod(
            &context,
            [this, token] {
                release_claim(token);
                turn();
            },
            Qt::QueuedConnection);
    }
    // Clears the pending claim only if it is still `token`; a newer claim stays.
    void release_claim(U64 token) noexcept {
        wake_claim.compare_exchange_strong(token, 0, std::memory_order_acq_rel,
                                           std::memory_order_relaxed);
    }
    // Any thread. Asks the Qt owner for one turn after the caller's fact; never
    // throws, never retries (r4 "Delivery and wake").
    //
    // Claims (W5): `wake_claim` is 0 when no owner-turn post is pending, else the
    // unique nonzero token of the one pending post (tokens never repeat). Every
    // wake() is an acq_rel RMW on it: the claimer swaps 0 for a fresh token and
    // posts; a coalescing waker rewrites the held token to itself. The RMW that
    // later clears that token (its delivery or its failure cleanup) therefore
    // reads from every coalesced waker through the release sequence, so their
    // facts precede the turn or obligation that follows the clear. Delivery and
    // failure clear only their own token, so a stale or uncertain delivery can at
    // most nudge the same idempotent turn and cannot erase a newer claim.
    //
    // Obligation: a refused or throwing post releases its own claim first, then
    // stores `wake_owed` (release). Only owner-side OwnerTimer::drive or a tick consumes it,
    // by exchange before its turn, so a concurrent new obligation survives. A
    // failed post changes only this bookkeeping; no fact is rolled back or invented.
    void wake() noexcept {
        auto held = wake_claim.load(std::memory_order_acquire);
        for (;;) {
            if (held) {
                if (wake_claim.compare_exchange_weak(held, held, std::memory_order_acq_rel,
                                                     std::memory_order_acquire))
                    return; // coalesced into the pending claim
                continue;
            }
            const auto token = wake_tokens.fetch_add(1, std::memory_order_relaxed) + 1;
            if (wake_claim.compare_exchange_weak(held, token, std::memory_order_acq_rel,
                                                 std::memory_order_acquire)) {
                bool posted = false;
                try {
                    posted = post_turn(token);
                } catch (...) {
                }
                if (!posted) {
                    release_claim(token);
                    wake_owed.store(true, std::memory_order_release);
                }
                return;
            }
        }
    }
    void request_stop() noexcept {
        stop_requested.store(true, std::memory_order_release);
        wake();
    }
    static void charge(PoolUsage &p, U64 bytes) {
        p.capacity += bytes;
        ++p.copies;
        p.metadata += 128;
        p.peak_charge = std::max(p.peak_charge, p.capacity + p.metadata);
    }
    static void release(PoolUsage &p, U64 bytes) {
        p.capacity -= bytes;
        --p.copies;
        p.metadata -= 128;
    }
    void release_input_locked(const std::shared_ptr<Record> &r) {
        if (r->auth_reserve) { // an auth stage's reply copy reservation ends with its input
            release(snapshot.response, r->auth_reserve);
            r->auth_reserve = 0;
        }
        if (!r->input_charged)
            return;
        release(snapshot.input, r->input_charge);
        r->input.reset();
        r->input_size = r->input_charge = 0;
        r->input_charged = false;
    }
    void release_record_locked(const std::shared_ptr<Record> &r) {
        auto it = std::find(records.begin(), records.end(), r);
        if (it == records.end())
            return;
        release_input_locked(r);
        if (r->auth) { // an auth stage: its original request holds the association (R1)
            it->reset();
            r->auth->released_locked();
            return;
        }
        --snapshot.associations;
        snapshot.association_charge -= 512;
        --r->peer->associations;
        if (!r->entered && r->route == RouteId::diagnostic)
            --snapshot.queued_diagnostics;
        if (std::exchange(r->wake_counted, false))
            --wake_work;
        it->reset();
    }
    void end(const std::shared_ptr<Record> &r, End reason) {
        if (clock_state && active == r)
            session_clock::detail::HostBindingAccess::leave_scope(*clock_state);
        r->terminal = true;
        r->end = reason;
        if (r->reply_charged) {
            std::lock_guard lock(mutex);
            release(snapshot.response, r->reply_charge);
            r->reply_charge = 0;
            r->reply_charged = false;
        }
        r->reply.reset();
    }
    // ---- Correction 1 (API-040): ordered peers. ----
    // Every fence section below is one Engine::mutex scope. Inside one nothing allocates,
    // touches SQL or the network, or calls out, except IO's bounded NativeAdmission::admit;
    // IO wakes (OrderedWake::post) and Qt wakes (wake()) follow the release.
    using OP = ordered::OrderedPeer;
    static void post(const OrderedWake &w) noexcept {
        if (w.post)
            w.post(w.context);
    }
    // Locked. The first cause wins (§1.6); returns whether this call latched it.
    static bool latch(OP &o, LatchCause cause, const CloseFrame *body = nullptr) noexcept {
        if (o.cause)
            return false;
        o.cause = cause;
        if (body)
            o.requested_close.assign(*body);
        return true;
    }
    // Outside the section: the Close the latched cause carries (§1.6 Wake). The requested
    // body is written once, in the latching section, so reading it later is race-free.
    std::optional<CloseFrame> close_of(LatchCause cause, const OP &o) const {
        switch (cause) {
        case LatchCause::requested:
            return o.requested_close.frame();
        case LatchCause::stop:
            return CloseFrame{}; // the base §5 server Close (no status)
        case LatchCause::missed:
            return options.ordered_close; // §1.8
        case LatchCause::transport:
            break;
        }
        return std::nullopt;
    }
    // Locked: one FIFO entry's charges, released exactly once (§1.4, §1.5). Its storage
    // is freed by the caller after the section.
    void release_entry_locked(Peer &peer, ordered::Entry &x) {
        release(snapshot.response, x.charge);
        if (x.record)
            release_record_locked(std::static_pointer_cast<Record>(x.record));
        else {
            --snapshot.associations;
            snapshot.association_charge -= 512;
            --peer.associations;
        }
    }
    // Qt: cancels the peer's armed or pending wake.
    void cancel_wake(OP &o) {
        if (o.wake_at) {
            o.wake_at.reset();
            --wake_work;
        }
    }
    // mark_ordered on the peer's IO owner (§1.2, §1.12). R600C-30 and RC15: the live,
    // stopping and submitted checks, the reserve and the mark are ONE section; the stop
    // fence latches in consume_stop's section and latch_auth's check-and-set in its own,
    // both under this same mutex, so exactly one order holds against each.
    Result<Admitted> mark(const std::shared_ptr<Peer> &peer, OrderedWake wake) {
        std::unique_ptr<OP> state; // preallocated: the section only moves it in
        try {
            state = std::make_unique<OP>(std::size_t(options.limits.per_peer), wake);
        } catch (...) {
            return Failure::resource_limit;
        }
        std::lock_guard lock(mutex); // released before `state` is freed on a refusal
        if (!peer->live.load())
            return Failure::disconnected;
        // At or after the stop fence, read from the fence's own count (V1020I-3); a request
        // not yet consumed refuses nothing, and the fence will latch this peer.
        if (snapshot.stop_fences != 0)
            return Failure::stopping;
        if (peer->submitted || peer->ordered)
            return Failure::invalid_completion;
        if (!options.ordered_close)
            return Failure::unavailable;
        const auto slot = std::find(ordered_pool.begin(), ordered_pool.end(), nullptr);
        if (std::exchange(refuse_reserve, false) || slot == ordered_pool.end())
            return Failure::resource_limit;
        peer->ordered = std::move(state);
        *slot = peer;
        ++snapshot.diagnostic_reserves;
        return Admitted{};
    }
    // RC10/RC15 auth admission latch (detail::latch_auth_submission), Qt owner: one section.
    // With API-013's step, the rest of try_begin_auth's gates, the association charge and
    // its reservation join this section; a refusing step leaves the latch clear.
    detail::AuthSubmission latch_auth(const std::shared_ptr<Peer> &peer,
                                      detail::AuthAdmissionStep *step) {
        std::lock_guard lock(mutex);
        if (peer->ordered)
            return detail::AuthSubmission::ordered_peer;
        if (!peer->live.load())
            return detail::AuthSubmission::disconnected;
        if (step) {
            const auto &l = options.limits;
            const bool room =
                snapshot.associations < l.associations && peer->associations < l.per_peer;
            if (!step->check(stopping(), snapshot.storage_active, room))
                return detail::AuthSubmission::refused;
            ++snapshot.associations;
            snapshot.association_charge += 512;
            ++peer->associations;
        }
        peer->submitted = true;
        if (step)
            step->commit();
        return detail::AuthSubmission::admitted;
    }
    // ConnectionRef::push on Qt (§1.4, §1.5, §1.12). Every check and every charge happen in
    // one section before the payload, already owned by the caller, moves into the FIFO.
    Result<Admitted> push(const std::shared_ptr<Peer> &peer, OwnedReply reply) {
        auto &o = *peer->ordered;
        const auto &l = options.limits;
        const auto now = sample();
        const auto until = now ? deadline(*now, l.handoff_ms) : std::nullopt;
        const U64 c = reply.bytes.capacity(); // charged capacity C (§1.19)
        ordered::Entry x{OutputKind::push, until.value_or(0), c, std::move(reply.bytes), {}, {}};
        std::optional<Failure> f;
        bool latched = false;
        {
            std::lock_guard lock(mutex);
            if (snapshot.stop_fences != 0) // at or after the stop fence (V1020I-3)
                f = Failure::stopping;
            else if (!o.open() || o.notified || o.cleaned)
                f = Failure::disconnected;
            else if (active && active->body) // a running writer body: provisional state
                f = Failure::invalid_completion;
            else if (x.bytes.size() > l.response_bytes ||
                     c > l.response_capacity - snapshot.response.capacity ||
                     snapshot.response.copies >= l.response_slots ||
                     snapshot.associations >= l.associations || peer->associations >= l.per_peer ||
                     o.fifo.full())
                f = Failure::resource_limit;
            else if (!until)
                f = Failure::elapsed_unavailable;
            if (f && *f != Failure::stopping && *f != Failure::disconnected)
                latched = latch(o, LatchCause::missed);
            if (!f) {
                charge(snapshot.response, c);
                ++snapshot.associations;
                snapshot.association_charge += 512;
                ++peer->associations;
                o.fifo.push(std::move(x));
            }
        }
        if (!f || latched)
            post(o.wake);
        if (latched)
            wake();
        if (f)
            return *f;
        return Admitted{};
    }
    // ConnectionRef::fence on Qt (§1.6, §1.12, §1.15, §1.16): latch and D in one section.
    Result<Admitted> fence(const std::shared_ptr<Peer> &peer, std::optional<CloseFrame> close,
                           std::optional<U64> cutoff_ms,
                           std::optional<std::span<const std::byte>> diagnostic) {
        auto &o = *peer->ordered;
        {
            std::lock_guard lock(mutex);
            if (o.cleaned)
                return Failure::disconnected;
        }
        if ((!close && !cutoff_ms && !diagnostic) || (close && !ordered::valid_close(*close)) ||
            (diagnostic && !close))
            return Failure::invalid_options;
        if (diagnostic && diagnostic->size() > ordered::diagnostic_bytes)
            return Failure::resource_limit;
        std::optional<U64> d;
        bool timeless = false;
        if (cutoff_ms) {
            const auto now = sample();
            d = now ? deadline(*now, *cutoff_ms) : std::nullopt;
            timeless = !d;
        }
        bool latched = false;
        {
            std::lock_guard lock(mutex);
            if (o.cleaned)
                return Failure::disconnected;
            if (timeless) // requested with its body and no diagnostic, else missed; D kept
                latched =
                    close ? latch(o, LatchCause::requested, &*close) : latch(o, LatchCause::missed);
            else {
                if (close && latch(o, LatchCause::requested, &*close)) {
                    latched = true;
                    if (diagnostic) { // the reserve's one slot: free -> held (§1.15)
                        std::copy(diagnostic->begin(), diagnostic->end(), o.diagnostic.begin());
                        o.diagnostic_size = diagnostic->size();
                        o.held = true;
                    }
                }
                if (d)
                    o.cutoff = o.cutoff ? std::min(*o.cutoff, *d) : *d;
            }
        }
        post(o.wake); // a latch or cutoff set by Qt wakes the IO owner (§1.6 Wake)
        if (latched)
            wake();
        if (timeless)
            return Failure::elapsed_unavailable;
        return Admitted{};
    }
    // ConnectionRef::arm_wake on Qt (§1.7, §1.12). The wake fields are Qt-only.
    Result<Admitted> arm_wake(const std::shared_ptr<Peer> &peer, U64 ms) {
        auto &o = *peer->ordered;
        {
            std::lock_guard lock(mutex);
            if (o.cleaned || !o.open() || o.notified)
                return Failure::disconnected;
        }
        const auto now = sample();
        const auto at = now ? deadline(*now, ms) : std::nullopt;
        if (!at) {
            cancel_wake(o);
            bool latched;
            {
                std::lock_guard lock(mutex);
                latched = latch(o, LatchCause::missed);
            }
            post(o.wake);
            if (latched)
                wake();
            return Failure::elapsed_unavailable;
        }
        if (!o.wake_record) {
            try { // stamping later moves this record in, so the entry section never allocates
                o.wake_record = std::make_shared<Record>();
            } catch (...) {
                return Failure::resource_limit;
            }
        }
        if (!o.wake_at)
            ++wake_work;
        o.wake_at = *at; // replaces an armed or pending wake (§1.12 Wake replacement)
        return Admitted{};
    }
    // Qt, at the top of every turn: §1.7 wake service, run by the §1.20 tick while any wake
    // is armed or pending, or stamped and not yet entered (its queue deadline is checked
    // at entry, as for every command). One owner sample; a due wake is stamped into its
    // peer's sequence as a command with its own queue deadline if an association is
    // free, else it stays pending. It only compares the sample with deadlines and never
    // extends one.
    void service_wakes() {
        if (!wake_work.load())
            return;
        bool armed = false;
        {
            std::lock_guard lock(mutex);
            for (auto &slot : ordered_pool) {
                if (!slot || !slot->ordered->wake_at)
                    continue;
                auto &o = *slot->ordered;
                // A latch cancels the wake (§1.6); the stop fence latches stop (§1.8).
                if (!o.open() || o.notified || o.cleaned)
                    cancel_wake(o);
                else
                    armed = true;
            }
        }
        const auto now = sample();
        if (!armed)
            return;
        std::size_t n = 0;
        {
            std::lock_guard lock(mutex);
            const auto &l = options.limits;
            for (auto &slot : ordered_pool) {
                if (!slot || !slot->ordered->wake_at)
                    continue;
                auto &o = *slot->ordered;
                // Rechecked in the stamping section: IO may have latched since the check
                // above (V1020I-1). A latch cancels the wake and nothing is consumed (§1.6).
                if (!o.open() || o.notified || o.cleaned) {
                    cancel_wake(o);
                    continue;
                }
                const auto until = now ? deadline(*now, l.queue_ms) : std::nullopt;
                if (now && *now < *o.wake_at)
                    continue; // never before its elapsed deadline
                if (now &&
                    (snapshot.associations >= l.associations || slot->associations >= l.per_peer))
                    continue; // pending until an association is free
                const auto free = std::find(records.begin(), records.end(), nullptr);
                if (until && free != records.end() && o.wake_record) {
                    auto r = std::static_pointer_cast<Record>(std::move(o.wake_record));
                    r->id = ++next_id; // the per-peer stamp (§1.3)
                    r->deadline = *until;
                    r->peer = slot;
                    r->route = RouteId::installation; // unused: a wake command has no route
                    r->wake = r->wake_counted = true; // it now counts instead of wake_at
                    r->input_charged = false;
                    o.wake_at.reset();
                    *free = std::move(r);
                    ++snapshot.associations;
                    snapshot.association_charge += 512;
                    ++slot->associations;
                    continue;
                }
                if (until)
                    continue;
                // An elapsed failure while a wake is armed or pending latches missed (§1.7).
                cancel_wake(o);
                if (latch(o, LatchCause::missed))
                    wake_posts[n++] = o.wake;
            }
        }
        for (std::size_t i = 0; i < n; ++i)
            post(wake_posts[i]);
        if (n)
            wake();
    }
    // Qt with no command active: close notices, then per-peer owner cleanup.
    // Notice (§1.3): once per latched peer, after its entered command ended and once no
    // command of it is left to enter (a latch cancels those first).
    // Owner cleanup (§1.15, §1.16): after the notice and native retirement, which is the
    // peer's base disconnected or, at stop, the host's network barrier (no IO section can
    // start). It frees a held diagnostic slot, discards the FIFO, returns the reserve and
    // makes every ConnectionRef of the peer inert.
    void settle_ordered() {
        if (active || dispatching || !dispatcher)
            return;
        for (;;) {
            std::shared_ptr<Peer> peer;
            {
                std::lock_guard lock(mutex);
                for (auto &slot : ordered_pool) {
                    if (!slot || slot->ordered->open() || slot->ordered->notified)
                        continue;
                    if (std::any_of(records.begin(), records.end(), [&](const auto &r) {
                            return r && r->peer == slot && !r->entered;
                        }))
                        continue;
                    slot->ordered->notified = true;
                    peer = slot;
                    break;
                }
            }
            if (!peer)
                break;
            cancel_wake(*peer->ordered);
            dispatching = true;
            try {
                notice(peer);
            } catch (...) { // a throwing notice still counts as delivered
            }
            dispatching = false;
        }
        for (;;) {
            std::shared_ptr<Peer> peer;
            {
                std::lock_guard lock(mutex);
                const bool barrier = snapshot.network_barrier;
                for (auto &slot : ordered_pool) {
                    if (!slot || !slot->ordered->notified || !(slot->ordered->retired || barrier))
                        continue;
                    auto &o = *slot->ordered;
                    o.cleaned = true;
                    o.held = false; // owner cleanup frees a held slot (§1.15)
                    o.discard([&](ordered::Entry &x) { release_entry_locked(*slot, x); });
                    --snapshot.diagnostic_reserves;
                    peer = slot; // keeps the Peer alive past the pool slot's reset
                    slot.reset();
                    break;
                }
            }
            if (!peer)
                break;
            auto &o = *peer->ordered;
            o.drain_scrap();
            cancel_wake(o);
            o.wake_record.reset();
            wake(); // released charges may let pending work proceed
        }
    }
    // Deliver of an ordered peer's reply (§1.4): into the FIFO at its handoff point, or,
    // with the fence latched, discarded silently with its charge released once.
    void queue_reply(const std::shared_ptr<Record> &r, U64 until) {
        auto &o = *r->peer->ordered;
        ordered::Entry x;
        x.kind = OutputKind::reply;
        x.deadline = until;
        x.charge = r->reply_charge;
        x.bytes = std::move(r->reply->bytes);
        x.record = r;
        x.correlation = {r->correlation.data(), r->correlation_size};
        bool queued = false, latched = false;
        {
            std::lock_guard lock(mutex);
            if (o.open() && !o.fifo.full()) {
                r->responding = true;
                o.fifo.push(std::move(x));
                queued = true;
            } else {
                release(snapshot.response, r->reply_charge);
                latched = latch(o, LatchCause::missed); // a full FIFO never skips (unreachable)
            }
            r->reply_charged = false;
            r->reply_charge = 0;
        }
        r->reply.reset();
        if (queued || latched)
            post(o.wake);
        if (latched)
            wake();
    }
    void consume_stop() {
        if (!stopping())
            return;
        bool first = false;
        std::size_t n = 0;
        {
            std::lock_guard lock(mutex);
            if (snapshot.state != State::stopping && !snapshot.owner_cleanup) {
                snapshot.state = State::stopping;
                snapshot.storage_active = false;
                ++snapshot.stop_fences;
                first = true;
                // §1.8 Stop, in the stop fence's own section (R600C-30): latch stop on every
                // open ordered peer and free each held diagnostic slot (§1.15 discard);
                // pushes refuse from here on. Their IO wakes follow the release.
                for (auto &slot : ordered_pool) {
                    if (!slot || slot->ordered->cleaned)
                        continue;
                    auto &o = *slot->ordered;
                    (void)latch(o, LatchCause::stop);
                    o.held = false;
                    wake_posts[n++] = o.wake;
                }
            }
        }
        for (std::size_t i = 0; i < n; ++i)
            post(wake_posts[i]);
        if (first)
            fence_stop();
        consume_fatal();
    }
    void fence_stop() {
        if (clock_state)
            session_clock::detail::HostBindingAccess::revoke(*clock_state);
        started = true; // A consumed cold stop also consumes this process's attempt.
        // Fatal first: immediate closure, no elapsed read and no deadline (r4 §2).
        const auto now = published_fatal() ? std::nullopt : sample();
        const auto until = now ? deadline(*now, options.limits.drain_ms) : std::nullopt;
        {
            std::lock_guard lock(mutex);
            snapshot.drain_deadline = until;
        }
        event(K::stop_consumed);
        // A stop revokes forwarding/reply authority, not the handle's once-only
        // end. Accepted completions may still finish(nullopt) after this turn.
        if (transport_started) {
            transport->stop({until.value_or(0)}, [weak = weak_from_this()](NetworkBarrier b) {
                if (auto self = weak.lock())
                    QMetaObject::invokeMethod(
                        &self->context,
                        [self, b] {
                            if (!(b.callbacks_revoked && b.sockets_removed && b.framework_joined &&
                                  b.io_joined))
                                return;
                            self->event(K::callbacks_revoked);
                            self->event(K::sockets_removed);
                            self->event(K::framework_joined);
                            self->event(K::io_joined);
                            {
                                std::lock_guard lock(self->mutex);
                                self->snapshot.network_barrier = true;
                            }
                            self->event(K::network_ack);
                            self->wake();
                        },
                        Qt::QueuedConnection);
            });
        } else {
            std::lock_guard lock(mutex);
            snapshot.network_barrier = true;
        }
    }
    Failure fail_start(Failure failure = Failure::unavailable) {
        failed = true;
        stop_requested.store(true, std::memory_order_release);
        consume_stop();
        cleanup();
        return failure;
    }
    void cleanup() {
        if (!stopping() || active || dispatching)
            return;
        {
            std::lock_guard lock(mutex);
            if (std::any_of(records.begin(), records.end(),
                            [](const auto &r) { return r && !r->entered; }))
                return;
        }
        // Close notices run before the dispatcher's owner cleanup; after the network
        // barrier every ordered peer is retired and its FIFO charges are released (§1.8).
        settle_ordered();
        if (writer && !writer_open)
            writer.reset();
        if (borrowed && !writer_stopping) {
            // EO A: the program's drain is this writer barrier; the writer stays the program's.
            writer_stopping = true;
            std::exchange(drain, {})([this] {
                borrowed = nullptr;
                {
                    std::lock_guard lock(mutex);
                    snapshot.writer_barrier = true;
                }
                event(K::writer_removed);
                event(K::writer_ack);
                wake();
            });
        } else if (writer && !writer_stopping) {
            writer_stopping = true;
            const auto accepted = writer->shutdown([this] {
                writer.reset();
                {
                    std::lock_guard lock(mutex);
                    snapshot.writer_barrier = true;
                }
                event(K::writer_removed);
                event(K::writer_ack);
                wake();
            });
            if (accepted != StorageError::none)
                failed = true;
        } else if (!writer && !borrowed && !writer_stopping) {
            std::lock_guard lock(mutex);
            snapshot.writer_barrier = true;
        }
        bool ready;
        {
            std::lock_guard lock(mutex);
            ready = snapshot.network_barrier && snapshot.writer_barrier &&
                    !snapshot.owner_cleanup && snapshot.associations == 0;
        }
        if (!ready)
            return;
        // r4 §3.3: Qt consumes any published fatal before terminal cleanup.
        consume_fatal();
        dispatcher.reset();
        event(K::dispatcher_destroyed);
        profile_source = nullptr;
        elapsed.reset();
        hooks.elapsed.reset();
        event(K::source_destroyed);
        std::optional<bh::FatalElapsed> late;
        {
            std::lock_guard lock(mutex);
            for (auto &p : peers) {
                if (p)
                    p->live.store(false);
                p.reset();
            }
            // A fatal published after the check above still decides the state here.
            if (!fatal_consumed && (late = published_fatal())) {
                snapshot.fatal_elapsed = *late;
                fatal_consumed = true;
                failed = true;
            }
            snapshot.control_charge = 0;
            snapshot.owner_cleanup = true;
            snapshot.state = failed ? State::failed : State::stopped;
        }
        if (late)
            report_fatal(*late);
        event(K::owner_cleanup);
        event(K::stopped);
    }
    // http-api-v1 §5 (#1694): tells the client of a protected command that ended without a
    // reply, once per record and outside the lock. If nothing of the command ran it is refused
    // with 503, else its connection closes. Shutdown and a client that has left need neither.
    void end_unanswered(const std::shared_ptr<Record> &r, bool nothing_ran) {
        if (r->route != RouteId::protected_route || r->auth || r->wake || r->peer->ordered ||
            r->responding || stopping() || !r->peer->live.load())
            return;
        auto *composition = dynamic_cast<detail::TransportComposition *>(transport.get());
        if (!composition)
            return;
        if (nothing_ran)
            composition->refuse_peer(r->peer.get());
        else
            composition->close_peer(r->peer.get());
    }
    void after_callback(const std::shared_ptr<Record> &r) {
        if (r->abandoned.load() && !r->terminal)
            end(r, End::abandoned);
        if (!r->terminal && !r->pending)
            end(r, stopping() ? End::stopping : End::idle);
        if (r->pending || r->callback || r->body)
            return;
        // A chosen reply becomes transport-owned only after normal callback return.
        if (r->reply) {
            if (stopping())
                end(r, End::stopping);
            else {
                try {
                    deliver(r);
                } catch (...) {
                    end(r, End::callback_exception);
                }
            }
        }
        const bool ends = !r->ended;
        if (ends) {
            r->ended = true;
            event(K::command_ended, r->id, 0, {}, {}, {}, r->end);
        }
        {
            std::lock_guard lock(mutex);
            release_input_locked(r);
            if (!r->responding)
                release_record_locked(r);
        }
        if (active == r)
            active.reset();
        // Only a refusal of the first unit proves that nothing ran. A later one can follow
        // work that the command started on the writer itself.
        if (ends)
            end_unanswered(r, r->end == End::writer_refused && r->unit == 1);
        wake();
    }
    void turn() {
        consume_stop();
        if (const auto t = auth_turn) // API-013: end, release and drain auth requests
            t->turn();
        service_wakes();
        // Announce retained admissions on Qt outside the lock, before entry.
        // Slot traversal is not a FIFO-order promise; dispatch selects by id.
        for (auto &slot : records) {
            std::shared_ptr<Record> r;
            {
                std::lock_guard lock(mutex);
                r = slot;
                if (!r || r->announced)
                    continue;
                r->announced = true;
            }
            event(r->route == RouteId::diagnostic ? K::diagnostic_queued : K::command_admitted,
                  r->id);
        }
        if (active) {
            if (!active->callback && !active->body)
                after_callback(active);
            cleanup();
            return;
        }
        settle_ordered();
        // Ordered execution (§1.3) needs no second queue: the id assigned in the
        // admission section is the per-peer stamp, the lowest id enters first and one
        // command is active at a time until its units drained and its reply was handed.
        std::shared_ptr<Record> r;
        {
            std::lock_guard lock(mutex);
            for (auto &candidate : records)
                if (candidate && !candidate->entered && (!r || candidate->id < r->id))
                    r = candidate;
        }
        if (!r) {
            cleanup();
            return;
        }
        consume_stop();
        std::optional<Failure> denied;
        const bool skipped = stopping(); // no sample under any stop request
        const auto now = skipped ? std::nullopt : sample();
        bool elapsed_failed = false, latched = false, deferred = false;
        auto *o = r->peer->ordered.get(); // set before the record's admission
        {
            // This is the entry linearization point, shared with IO disconnect.
            // Sampling/callbacks happen outside this lock; all current gates are
            // rechecked before committing entry and diagnostic counter transfer.
            // An ordered peer's latch is read in this same section (§1.6 Qt side).
            std::lock_guard lock(mutex);
            const bool retained = std::find(records.begin(), records.end(), r) != records.end();
            // One stop observation decides this section (V1020I-11, advisor 1020.32). For an
            // ordered peer it includes the pre-lock read that skipped the sample, so `!now`
            // below can never stand for a stop; unordered peers keep the v1 read here.
            const bool stop = (o && skipped) || stopping();
            // An ordered command is decided at the consumed stop fence (advisor 1020.31): a
            // request not yet consumed neither enters nor cancels it, and nothing is sampled
            // or latched; the next turn's consume_stop() fences and latches stop first.
            if (o && stop && snapshot.stop_fences == 0 && !snapshot.owner_cleanup)
                deferred = true;
            else if (stop)
                denied = Failure::stopping;
            else if (!retained || !r->peer->live.load() || (o && !o->open()))
                denied = Failure::disconnected;
            else if (!now) {
                denied = Failure::elapsed_unavailable;
                elapsed_failed = true;
                r->peer->live.store(false);
            } else if (*now >= r->deadline)
                denied = Failure::expired;
            else if (!r->wake && r->route != RouteId::diagnostic &&
                     (!snapshot.storage_active ||
                      (r->route != RouteId::installation && r->route != RouteId::protected_route)))
                denied = Failure::unavailable; // H1: protected_route as installation (#560)
            if (!deferred && !denied) {
                r->entered = true;
                if (r->route == RouteId::diagnostic && !r->wake)
                    --snapshot.queued_diagnostics;
                if (std::exchange(r->wake_counted, false))
                    --wake_work;
            } else if (denied && o) // an ordered peer never skips a command (§1.3); after the
                                    // fence a stopping denial finds stop already latched
                latched = latch(*o, LatchCause::missed);
        }
        if (deferred) {
            wake(); // the next turn begins with consume_stop(), which fences
            return;
        }
        if (latched)
            post(o->wake);
        if (elapsed_failed)
            revoke_peer(r->peer);
        if (denied) {
            event(r->route == RouteId::diagnostic ? K::diagnostic_cancelled : K::command_cancelled,
                  r->id, 0, denied);
            {
                std::lock_guard lock(mutex);
                release_record_locked(r);
            }
            if (r->auth) // no unit, body, settle or completion (R1 Refused admission)
                r->auth->denied(*denied);
            if (*denied == Failure::unavailable || *denied == Failure::expired)
                end_unanswered(r, true);
            wake();
            return;
        }
        active = r;
        r->callback = true;
        dispatching = true;
        if (r->route == RouteId::diagnostic && !r->wake) {
            event(K::diagnostic_entered, r->id);
            try {
                auto reply = dispatcher->diagnostic(r->view());
                if (auto f = choose_reply(r, std::move(reply)))
                    event(K::operation_refused, r->id, 0, f);
            } catch (...) {
                end(r, End::callback_exception);
            }
        } else {
            event(K::command_entered, r->id);
            try {
                if (r->wake)
                    wake_command(r);
                else
                    execute(r);
            } catch (...) {
                end(r, End::callback_exception);
            }
        }
        r->callback = false;
        dispatching = false;
        consume_stop();
        after_callback(r);
        cleanup();
    }
    // Base §4 elapsed failure; on an ordered peer it also latches missed (§1.3).
    void revoke_peer(const std::shared_ptr<Peer> &peer) {
        auto *o = peer->ordered.get();
        bool latched = false;
        {
            std::lock_guard lock(mutex);
            peer->live.store(false);
            latched = o && latch(*o, LatchCause::missed);
        }
        if (latched) {
            post(o->wake);
            wake();
        }
        if (auto *composition = dynamic_cast<detail::TransportComposition *>(transport.get()))
            composition->close_peer(peer.get());
    }
    std::optional<Failure> response_gate(const std::shared_ptr<Record> &r) {
        if (stopping())
            return Failure::stopping;
        if (!r->peer->live.load())
            return Failure::disconnected;
        if (!sample()) {
            revoke_peer(r->peer);
            return Failure::elapsed_unavailable;
        }
        return {};
    }
    std::optional<Failure> choose_reply(const std::shared_ptr<Record> &r, OwnedReply reply) {
        if (auto f = response_gate(r))
            return f;
        if (r->withheld)
            return Failure::invalid_completion;
        {
            std::lock_guard lock(mutex);
            if (stopping())
                return Failure::stopping;
            if (!r->peer->live.load())
                return Failure::disconnected;
            const auto size = reply.bytes.capacity();
            // An auth stage's reply draws on its own reply reservation (C:211, R600I-1): the
            // reservation's bytes and slot count as free for this reply and are released in
            // this same section when the reply is charged. A refusal leaves it in place.
            const U64 reserved = r->auth_reserve, reserved_slot = reserved ? 1 : 0;
            if (reply.bytes.size() > options.limits.response_bytes ||
                size > options.limits.response_capacity - snapshot.response.capacity + reserved ||
                snapshot.response.copies - reserved_slot >= options.limits.response_slots)
                return Failure::resource_limit;
            if (reserved) {
                release(snapshot.response, reserved);
                r->auth_reserve = 0;
            }
            charge(snapshot.response, size);
            r->reply_charge = size;
            r->reply_charged = true;
        }
        r->reply = std::move(reply);
        r->terminal = true;
        r->end = End::finished;
        return {};
    }
    // The writer's admission of one unit, or an auth stage's one-shot admission fault
    // (test-only seam, advisor 600.13 Q1) in its place; every refusal then takes the same
    // path in forward.
    StorageError enqueue_unit(SqliteWriter::Work body, SqliteWriter::WorkCompletion done,
                              const std::shared_ptr<Record> &r) {
        if (r->auth_fault && *r->auth_fault)
            return *std::exchange(*r->auth_fault, std::nullopt);
        return store().enqueue_work(std::move(body), std::move(done));
    }
    ForwardResult forward(const std::shared_ptr<Record> &r, SqliteWriter::Work body,
                          SqliteWriter::WorkCompletion done) {
        if (r->operation)
            return Failure::invalid_completion;
        if (r->terminal) {
            event(K::forward_refused, r->id, 0, Failure::invalid_completion);
            return Failure::invalid_completion;
        }
        if (r->body) {
            end(r, End::premature_finish);
            event(K::forward_refused, r->id, 0, Failure::invalid_completion);
            return Failure::invalid_completion;
        }
        consume_stop();
        if (stopping()) {
            end(r, End::stopping);
            event(K::forward_refused, r->id, 0, Failure::stopping);
            return Failure::stopping;
        }
        if (!r->callback)
            return Failure::invalid_completion;
        r->operation = true;
        const U64 unit = ++r->unit;
        const auto error = enqueue_unit(
            [this, r, unit, body = std::move(body)](auto c) {
                r->body = true;
                event(K::unit_entered, r->id, unit);
                clock_unit = unit;
                if (clock_state)
                    session_clock::detail::HostBindingAccess::enter_body(*clock_state, r.get(),
                                                                         unit, c);
                try {
                    auto value = body(c);
                    if (clock_state)
                        session_clock::detail::HostBindingAccess::leave_scope(*clock_state);
                    clock_unit = 0;
                    r->body = false;
                    return value;
                } catch (...) {
                    if (clock_state)
                        session_clock::detail::HostBindingAccess::leave_scope(*clock_state);
                    clock_unit = 0;
                    r->body = false;
                    throw;
                }
            },
            [this, r, unit, done = std::move(done)](SqliteWorkResult result) {
                --r->pending;
                {
                    std::lock_guard lock(mutex);
                    --snapshot.accepted_units;
                    if (result.transaction == TransactionOutcome::outcome_unknown)
                        snapshot.storage_active = false;
                }
                if (result.transaction == TransactionOutcome::outcome_unknown ||
                    (result.transaction == TransactionOutcome::committed &&
                     (result.error != WorkError::none || !result.value)))
                    r->withheld = true;
                r->callback = true;
                event(K::writer_completed, r->id, unit, {}, result);
                clock_unit = unit;
                if (clock_state)
                    session_clock::detail::HostBindingAccess::enter_completion(
                        *clock_state, r.get(), unit, result);
                try {
                    done(std::move(result));
                } catch (...) {
                    end(r, End::callback_exception);
                }
                if (clock_state)
                    session_clock::detail::HostBindingAccess::leave_scope(*clock_state);
                clock_unit = 0;
                r->callback = false;
                consume_stop();
                after_callback(r);
                cleanup();
            },
            r);
        r->operation = false;
        if (error == StorageError::none) {
            ++r->pending;
            std::lock_guard lock(mutex);
            ++snapshot.accepted_units;
        } else {
            end(r, End::writer_refused);
            event(K::forward_refused, r->id, unit, {}, {}, error);
        }
        return error;
    }
    Result<Admitted> finish(const std::shared_ptr<Record> &r, std::optional<OwnedReply> reply) {
        if (r->operation)
            return Failure::invalid_completion;
        if (r->terminal) {
            event(K::finish_refused, r->id, 0, Failure::invalid_completion);
            return Failure::invalid_completion;
        }
        if (r->body || r->pending) {
            end(r, End::premature_finish);
            event(K::finish_refused, r->id, 0, Failure::invalid_completion);
            return Failure::invalid_completion;
        }
        if (reply && r->wake) { // a wake command has no correlation and no reply (§1.7)
            end(r, End::reply_withheld);
            event(K::finish_refused, r->id, 0, Failure::invalid_completion);
            return Failure::invalid_completion;
        }
        r->operation = true;
        struct Leave {
            bool &flag;
            ~Leave() { flag = false; }
        } leave{r->operation};
        consume_stop();
        if (reply) {
            if (auto f = choose_reply(r, std::move(*reply))) {
                end(r, End::reply_withheld);
                event(K::finish_refused, r->id, 0, f);
                return *f;
            }
        } else {
            r->terminal = true;
            r->end = End::finished;
        }
        if (clock_state && active == r)
            session_clock::detail::HostBindingAccess::leave_scope(*clock_state);
        return Admitted{};
    }
};
} // namespace
struct PeerLease::Impl {
    std::weak_ptr<Engine> engine;
    std::shared_ptr<Peer> peer;
};
struct Ingress::Impl {
    std::shared_ptr<Engine> engine;
    // The peer a lease names if it belongs to engine `e`. Ingress::Impl is a member of
    // PeerLease's friend Ingress, so it may read the lease; Host::Impl reaches it here.
    static std::shared_ptr<Peer> peer_of(const Engine &e, const PeerLease &p) {
        if (!p.impl_ || p.impl_->engine.lock().get() != &e)
            return {};
        return p.impl_->peer;
    }
};
// Qt-owner reference to one ordered peer (§1.3). It keeps the Peer's memory, never the
// host: every call rechecks the owner, then the Engine, then the peer's state.
struct ConnectionRef::Impl {
    std::weak_ptr<Engine> engine;
    std::shared_ptr<Peer> peer;
    std::thread::id owner;
};
struct CommandHandle::Impl {
    std::weak_ptr<Engine> engine;
    std::weak_ptr<Record> record;
    std::thread::id owner;
    ~Impl() {
        if (auto r = record.lock())
            r->abandoned.store(true);
    }
};
struct ResponseLease::Impl {
    std::weak_ptr<Engine> engine;
    std::shared_ptr<Response> response;
    std::vector<std::byte> bytes;
    std::unique_ptr<std::byte[]> copy;
    U64 copy_size = 0, byte_charge = 0;
    bool charged = false;
    std::span<const std::byte> payload() const {
        return copy ? std::span<const std::byte>(copy.get(), std::size_t(copy_size))
                    : std::span<const std::byte>(bytes);
    }
    ~Impl() {
        if (charged)
            if (auto e = engine.lock()) {
                {
                    std::lock_guard lock(e->mutex);
                    Engine::release(e->snapshot.response, byte_charge);
                    if (--response->owners == 0)
                        e->release_record_locked(response->record);
                }
                e->wake();
            }
    }
};
// Qt owner timer (r4 §2 "Delivery and wake"). The fatal relay never posts and a
// failed wake post leaves only an obligation, so one repeating 10 ms tick drives
// the existing owner turn for a pending obligation or while a published fatal
// persists; idle ticks do no lifecycle work. Host::Impl owns it so it is armed,
// stopped and destroyed on the owner, before the Engine it borrows.
//
// Cold setup arms it when the owner's dispatcher exists. Otherwise setup()
// queues one bootstrap event to this receiver on the owner's posted-event queue
// (Qt drops it if the receiver dies first). Its delivery consumes a pending stop
// first, else arms once if still unarmed and not cleaned up. start() arms at
// prelaunch if it gets there first; arm() never registers twice.
struct OwnerTimer final : QObject {
    Engine &engine;
    QBasicTimer timer;
    bool bootstrap_pending = false; // owner
    explicit OwnerTimer(Engine &e) : engine(e) {}
    static QEvent::Type bootstrap_type() {
        static const auto type = QEvent::Type(QEvent::registerEventType());
        return type;
    }
    void setup() {
        if (QAbstractEventDispatcher::instance()) {
            (void)arm(); // start() refuses if it is still unarmed
            return;
        }
        QCoreApplication::postEvent(this, new QEvent(bootstrap_type()));
        bootstrap_pending = true;
    }
    bool arm() {
        if (!timer.isActive() && !engine.registration_refused &&
            QAbstractEventDispatcher::instance()) {
            timer.start(std::chrono::milliseconds(10), this);
            if (timer.isActive())
                ++engine.timer_registrations;
        }
        return timer.isActive();
    }
    // Whether a failed wake post would still reach an owner turn.
    bool backs_wake() const { return timer.isActive() || bootstrap_pending; }
    bool cleaned() const {
        std::lock_guard lock(engine.mutex);
        return engine.snapshot.owner_cleanup;
    }
    // Consume the obligation before the turn; one set during the turn survives.
    void drive() {
        engine.wake_owed.exchange(false, std::memory_order_acq_rel);
        engine.turn();
    }
    void customEvent(QEvent *event) override {
        if (event->type() != bootstrap_type())
            return QObject::customEvent(event);
        bootstrap_pending = false;
        if (engine.stopping())
            drive();
        else if (!cleaned())
            (void)arm();
    }
    // §1.20 (advisor 1020.16): while an ordered peer's wake is armed or pending, the tick
    // also runs the turn, whose wake service samples the elapsed source once. An idle tick
    // (no obligation, fatal or wake) does no lifecycle work; no tick extends a deadline.
    void timerEvent(QTimerEvent *event) override {
        if (event->id() != timer.id())
            return QObject::timerEvent(event);
        if (cleaned())
            timer.stop();
        else if (engine.wake_owed.exchange(false, std::memory_order_acq_rel) ||
                 engine.published_fatal() || engine.wake_work.load())
            engine.turn();
    }
};
struct Host::Impl {
    std::shared_ptr<Engine> engine;
    Ingress ingress;
    OwnerTimer timer{*engine};
    ConnectionRef ref(std::shared_ptr<Peer> peer) const {
        return ConnectionRef(std::make_shared<ConnectionRef::Impl>(
            ConnectionRef::Impl{engine, std::move(peer), engine->owner}));
    }
    static detail::AuthSubmission latch_auth(Host &h, const PeerLease &p,
                                             detail::AuthAdmissionStep *step) noexcept {
        auto &e = *h.impl_->engine;
        if (e.owner != std::this_thread::get_id())
            return detail::AuthSubmission::wrong_thread; // before any host state
        const auto peer = Ingress::Impl::peer_of(e, p);
        if (!peer)
            return detail::AuthSubmission::disconnected;
        return e.latch_auth(peer, step);
    }
    Impl(Options o, std::unique_ptr<Transport> t, std::unique_ptr<CommandDispatcher> d)
        : engine(std::make_shared<Engine>(std::move(o), std::move(t), std::move(d))),
          ingress(std::make_unique<Ingress::Impl>(Ingress::Impl{engine})) {
        timer.setup(); // cold setup: arm now, or queue the one bootstrap event
        engine->execute = [this](auto r) {
            auto h = std::make_unique<CommandHandle::Impl>();
            h->engine = engine;
            h->record = r;
            h->owner = engine->owner;
            if (r->auth) // API-013 stage: the auth host forwards its one unit (R1)
                return r->auth->enter(CommandHandle(std::move(h)));
            engine->dispatcher->execute(CommandHandle(std::move(h)), r->view());
        };
        engine->wake_command = [this](std::shared_ptr<Record> r) {
            auto h = std::make_unique<CommandHandle::Impl>();
            h->engine = engine;
            h->record = r;
            h->owner = engine->owner;
            engine->dispatcher->wake(CommandHandle(std::move(h)), ref(r->peer));
        };
        engine->notice = [this](std::shared_ptr<Peer> peer) {
            engine->dispatcher->connection_closed(ref(std::move(peer)));
        };
        engine->deliver = [this](auto r) {
            auto &e = *engine;
            if (auto f = e.response_gate(r)) {
                e.event(K::operation_refused, r->id, 0, f);
                e.end(r, End::reply_withheld);
                return;
            }
            auto now = e.sample();
            // An auth reply uses the shorter of the host and auth handoff limits (C:83, R6).
            const auto handoff =
                r->auth ? std::min(e.options.limits.handoff_ms, e.options.auth.handoff_ms)
                        : e.options.limits.handoff_ms;
            auto until = now ? Engine::deadline(*now, handoff) : std::nullopt;
            if (until) // an auth reply never outlives its original's lease (C:458, RC14)
                until = std::min(*until, r->reply_cap);
            if (!until) {
                e.revoke_peer(r->peer);
                e.event(K::operation_refused, r->id, 0, Failure::elapsed_unavailable);
                e.end(r, End::elapsed_unavailable);
                return;
            }
            if (r->peer->ordered) // ordered replies go through the peer's FIFO (§1.4)
                return e.queue_reply(r, *until);
            auto lease = std::make_unique<ResponseLease::Impl>();
            lease->engine = engine;
            lease->response = std::make_shared<Response>(Response{r, *until});
            lease->bytes = std::move(r->reply->bytes);
            lease->byte_charge = r->reply_charge;
            lease->charged = true;
            {
                std::lock_guard lock(e.mutex);
                r->responding = true;
                r->reply_charged = false;
                r->reply_charge = 0;
            }
            r->reply.reset();
            if (auto *composition = dynamic_cast<detail::TransportComposition *>(e.transport.get()))
                composition->handoff_peer(r->peer.get(), ResponseLease(std::move(lease)));
            else
                e.transport->handoff(ResponseLease(std::move(lease)));
        };
    }
};
Host::Host(Options o, std::unique_ptr<Transport> t, std::unique_ptr<CommandDispatcher> d)
    : impl_(std::make_unique<Impl>(std::move(o), std::move(t), std::move(d))) {}
Host::Host(Options o, std::unique_ptr<Transport> t, std::unique_ptr<CommandDispatcher> d,
           ProductionStore store)
    : Host(std::move(o), std::move(t), std::move(d)) {
    auto &e = *impl_->engine;
    e.production = true;
    e.lent = &store.writer;
    e.drain = std::move(store.drain);
}
Host::~Host() {
    if (impl_->engine->clock_state)
        session_clock::detail::HostBindingAccess::revoke(*impl_->engine->clock_state);
}
Result<StartAccepted> Host::start(StartupObserver observer) {
    auto &e = *impl_->engine;
    if (e.owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (e.started)
        return Failure::already_started;
    e.started = true;
    const auto &l = e.options.limits;
    // EO A: production mode takes no store path and needs its lent writer and drain.
    bool valid = e.transport && e.dispatcher && !e.options.installation.empty() &&
                 (e.production ? e.options.store_path.empty() && e.lent && e.drain
                               : !e.options.store_path.empty());
    for (auto n : {l.associations, l.per_peer, l.peers, l.envelope_bytes, l.input_capacity,
                   l.response_bytes, l.response_capacity, l.input_slots, l.response_slots,
                   l.queue_ms, l.handoff_ms, l.drain_ms})
        valid = valid && n && n <= U64(PTRDIFF_MAX) / 2048;
    // §1.8: the startup ordered Close passes the §1.12 server Close predicate.
    valid = valid && (!e.options.ordered_close || ordered::valid_close(*e.options.ordered_close));
    valid = valid && l.per_peer <= l.associations && l.envelope_bytes <= l.input_capacity &&
            l.response_bytes <= l.response_capacity &&
            e.options.writer_limits.pending_batches > 0 &&
            U64(e.options.writer_limits.pending_batches) >= l.associations;
    // API-013 rebase R6 (C:137-138): no zero auth value, auth requests within associations,
    // and auth wrappers (one per request, at most one per stage record) plus the ordinary
    // wrappers of the remaining associations within the writer's pending batches (C:74).
    const auto &al = e.options.auth;
    for (auto n : {al.requests, al.stage_records, al.stage_attempts, al.stage_bytes,
                   al.stage_copy_bytes, al.control_bytes, al.control_total, al.password_bytes,
                   al.pipeline_ms, al.lease_ms, al.margin_ms, al.entry_ms, al.handoff_ms})
        valid = valid && n && n <= U64(PTRDIFF_MAX) / 2048;
    // The wrapper inequality is R6's wording; given requests <= associations it is already
    // implied by the check above (pending_batches >= associations), so it never refuses alone.
    valid = valid && al.requests <= l.associations &&
            std::min(al.requests, al.stage_records) + (l.associations - al.requests) <=
                U64(e.options.writer_limits.pending_batches);
    // C:78, R:268, C:137-138: (requests + stage_records) x control_bytes <= control_total,
    // compared by division so nothing can overflow (each value is nonzero and capped above).
    valid = valid && al.requests + al.stage_records <= al.control_total / al.control_bytes;
    if (!valid)
        return Failure::invalid_options;
    if (!impl_->timer.arm())
        return e.fail_start();
    try {
        e.elapsed = e.hooks.elapsed;
        if (!e.elapsed) {
            auto source = make_linux_monotonic_elapsed();
            if (auto *p = std::get_if<std::shared_ptr<const native_ws::ElapsedSource>>(&source))
                e.elapsed = *p;
            else
                return e.fail_start(Failure::elapsed_unavailable);
        }
        auto profile = native_ws::create_profile(e.options.native, e.elapsed);
        if (!std::holds_alternative<std::unique_ptr<native_ws::Profile>>(profile))
            return e.fail_start(std::holds_alternative<native_ws::InvalidConfiguration>(profile)
                                    ? Failure::invalid_options
                                    : Failure::unavailable);
        e.profile_source = e.elapsed.get();
        e.peers.resize(std::size_t(l.peers));
        e.records.resize(std::size_t(l.associations));
        e.ordered_pool.resize(std::size_t(l.peers));
        e.wake_posts.resize(std::size_t(l.peers));
        e.startup = std::move(observer);
        {
            std::lock_guard lock(e.mutex);
            e.snapshot.state = State::starting;
        }
        if (auto *composition = dynamic_cast<detail::TransportComposition *>(e.transport.get())) {
            composition->configure(e.elapsed, l, e.options.public_routes);
            composition->bind_fatal(e.fatal_relay());
        }
        if (auto hook = std::exchange(e.before_writer_open, {}))
            hook();
        // Early stop before writer open or transport start: keep StartAccepted.
        // Re-wake only when the timer or a pending bootstrap backs a failed post;
        // otherwise this owner consumes the stop itself after releasing the
        // unstarted profile, without a post. With today's prelaunch refusal on a
        // failed arm the timer is always active here, so the direct path is
        // unreachable and untested; keep it if the prelaunch arm ever moves.
        if (e.stopping()) {
            if (impl_->timer.backs_wake())
                e.wake();
            else {
                std::get<std::unique_ptr<native_ws::Profile>>(profile).reset();
                impl_->timer.drive();
            }
            return StartAccepted{};
        }
        if (e.production) {
#ifndef SUBATHON_API_HOST_PRODUCTION
            return e.fail_start(); // this build has no compiled successor catalog
#endif
            e.borrowed = e.lent;
        } else {
            e.writer = std::make_unique<SqliteWriter>();
            if (e.writer->open(QString::fromStdString(e.options.store_path),
                               e.options.writer_limits) != StorageError::none) {
                return e.fail_start();
            }
            e.writer_open = true;
        }
        if (e.cold_fault) {
            (void)subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                e.store(), *e.cold_fault);
            e.cold_fault.reset();
        }
        e.transport_started = true;
        auto accepted = e.transport->start(
            impl_->ingress, std::move(std::get<std::unique_ptr<native_ws::Profile>>(profile)),
            [weak = e.weak_from_this()](auto result) {
                if (auto s = weak.lock())
                    QMetaObject::invokeMethod(
                        &s->context,
                        [s, result] {
                            s->consume_stop();
                            if (s->stopping())
                                return;
                            if (!std::holds_alternative<StartAccepted>(result)) {
                                try {
                                    if (s->startup)
                                        s->startup(Failure::unavailable);
                                } catch (...) {
                                }
                                s->failed = true;
                                s->request_stop();
                                return;
                            }
                            s->event(K::listener_ready);
                            try {
                                if (s->startup)
                                    s->startup(StartAccepted{});
                            } catch (...) {
                                s->failed = true;
                                s->request_stop();
                                return;
                            }
                            if (!s->stopping()) {
                                std::lock_guard lock(s->mutex);
                                s->snapshot.state = State::serving;
                            }
                        },
                        Qt::QueuedConnection);
            });
        if (!std::holds_alternative<StartAccepted>(accepted))
            return e.fail_start();
        // Reference mode inspects the reference manifest on its own writer. Production mode
        // verifies the compiled successor head N on the lent writer and never applies a step:
        // verify-only at N; heads 1..N-1 refuse after the head inspection; at head 0 the fresh
        // run's bootstrap statements run and the before_statement cancel then rolls the
        // transaction back before the first step statement. Any refusal stops the program.
        auto inspected = [&e](qint32 head) {
            return [&e, head](MigrationResult r) {
                const bool current = r.work.transaction == TransactionOutcome::committed &&
                                     r.work.error == WorkError::none && r.work.value &&
                                     r.reason == MigrationReason::none && r.report &&
                                     r.report->state == CatalogState::current &&
                                     r.report->version == head &&
                                     r.report->target_version == head && r.report->applied == 0;
                e.event(K::inspection_completed, 0, 0,
                        current ? std::nullopt : std::optional{Failure::unavailable}, r.work);
                e.consume_stop();
                if (e.stopping())
                    return;
                if (!current) {
                    e.event(K::operation_refused, 0, 0, Failure::unavailable);
                    if (e.production) // the program cannot serve without its store
                        e.request_stop();
                    return;
                }
                const auto a = e.store().enqueue_work(
                    [&e](auto context) -> QVariant {
                        auto session = context.begin();
                        try {
                            SqliteAccountSessionUnit unit(session, {}, e.options.store_limits);
                            auto facts = unit.read_installation(e.options.installation);
                            if (!std::holds_alternative<StoredInstallationFacts>(facts)) {
                                session.rollback();
                                return false;
                            }
                            const auto &f = std::get<StoredInstallationFacts>(facts);
                            if (f.current.installation_ref != e.options.installation ||
                                f.current.session_epoch_ref.empty() || f.revision_ref.empty()) {
                                session.rollback();
                                return false;
                            }
                            session.commit();
                            return true;
                        } catch (...) {
                            (void)session.cleanup();
                            throw;
                        }
                    },
                    [&e](SqliteWorkResult result) {
                        const bool installation_ok =
                            result.transaction == TransactionOutcome::committed &&
                            result.error == WorkError::none && result.value &&
                            result.value->toBool();
                        e.event(K::installation_read_completed, 0, 0,
                                installation_ok ? std::nullopt
                                                : std::optional{Failure::unavailable},
                                result);
                        e.consume_stop();
                        if (!e.stopping() && installation_ok) {
                            {
                                std::lock_guard lock(e.mutex);
                                e.snapshot.storage_active = true;
                            }
                            e.event(K::activated);
                        } else if (!e.stopping()) {
                            e.event(K::operation_refused, 0, 0, Failure::unavailable);
                            if (e.production)
                                e.request_stop();
                        }
                    });
                if (a == StorageError::none)
                    e.event(K::installation_read_enqueued);
                else {
                    e.event(K::operation_refused, 0, 0, Failure::unavailable);
                    if (e.production)
                        e.request_stop();
                }
            };
        };
        MigrationAdmission admission{};
        if (!e.production) {
            const auto manifest = reference_authority_repository_manifest();
            admission = SqliteMigrationRunner::enqueue(e.store(),
                                                       {MigrationMode::inspect, manifest, {}, {}},
                                                       inspected(manifest.steps.back().version));
        } else {
#ifdef SUBATHON_API_HOST_PRODUCTION
            const auto *catalog = std::get_if<server::detail::CompiledSuccessorCatalog>(
                &server::detail::compiled_successor_catalog());
            if (!catalog)
                return e.fail_start();
            admission = server::detail::enqueue_fresh_store(
                e.store(),
                [](const MigrationProgress &p) {
                    return p.checkpoint == MigrationCheckpoint::before_statement;
                },
                // The fresh-store fence owns the writer through its completion (program
                // startup does the same): the installation read is enqueued from the owner loop.
                [&e, next = inspected(qint32(catalog->manifest.steps.size()))](MigrationResult r) {
                    QMetaObject::invokeMethod(
                        &e.context, [next, r = std::move(r)]() mutable { next(std::move(r)); },
                        Qt::QueuedConnection);
                });
#endif
        }
        if (admission.error == StorageError::none)
            e.event(K::inspection_enqueued);
        else
            e.event(K::operation_refused, 0, 0, Failure::unavailable);
        return StartAccepted{};
    } catch (...) {
        return e.fail_start();
    }
}
void Host::request_stop() noexcept { impl_->engine->request_stop(); }
Inspection Host::inspect() const {
    auto &e = *impl_->engine;
    std::lock_guard lock(e.mutex);
    return e.snapshot;
}
Ingress::Ingress(std::unique_ptr<Impl> p) : impl_(std::move(p)) {}
Ingress::~Ingress() = default;
Result<PeerLease> Ingress::connected() {
    auto &e = *impl_->engine;
    if (e.stopping())
        return Failure::stopping;
    std::shared_ptr<Peer> peer;
    std::unique_ptr<PeerLease::Impl> lease;
    {
        std::lock_guard lock(e.mutex);
        if (e.io_owner && *e.io_owner != std::this_thread::get_id())
            return Failure::wrong_thread;
        if (e.stopping())
            return Failure::stopping;
        if (e.snapshot.state != State::serving)
            return Failure::unavailable;
        auto it = std::find(e.peers.begin(), e.peers.end(), nullptr);
        if (it == e.peers.end())
            return Failure::resource_limit;
        try {
            peer = std::make_shared<Peer>();
            peer->owner = std::this_thread::get_id();
            peer->owner_serial = detail::thread_serial();
            lease = std::make_unique<PeerLease::Impl>(PeerLease::Impl{e.weak_from_this(), peer});
        } catch (...) {
            return Failure::resource_limit;
        }
        e.io_owner = peer->owner;
        *it = peer;
        e.snapshot.control_charge += 1024;
    }
    if (auto *composition = dynamic_cast<detail::TransportComposition *>(e.transport.get()))
        composition->peer_connected(peer.get());
    return PeerLease(std::move(lease));
}
Result<Admitted> Ingress::try_submit(const PeerLease &p, std::span<const std::byte> correlation,
                                     RouteId route, std::span<const std::byte> bytes) {
    auto &e = *impl_->engine;
    if (!p.impl_ || p.impl_->peer->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (p.impl_->engine.lock().get() != &e)
        return Failure::unavailable;
    auto peer = p.impl_->peer;
    auto *o = peer->ordered.get(); // written only on this IO owner, by mark_ordered
    std::optional<Failure> refusal;
    // v1 refuses on the stop request; an ordered peer only at or after the consumed stop
    // fence, read in the section below (V1020I-5; base §5 l.237-238, corrections §1.3).
    if (!o && e.stopping())
        refusal = Failure::stopping;
    else if (!peer->live.load())
        refusal = Failure::disconnected;
    std::optional<U64> until;
    if (!refusal) {
        auto now = e.sample(true);
        until = now ? Engine::deadline(*now, e.options.limits.queue_ms) : std::nullopt;
        if (!until) {
            refusal = Failure::elapsed_unavailable;
            e.revoke_peer(peer);
        }
    }
    bool latched = false;
    // The record and its input copy are allocated before the section (R1020I-1): the
    // section is a fence section on an ordered peer and allocates nothing (§1.6). A failed
    // allocation is a resource_limit refusal in its usual place in the order, so on an
    // ordered peer it latches missed like any other (§1.3). Unused objects are freed
    // after the section, when `r` leaves scope.
    std::shared_ptr<Record> r;
    bool allocation_failed = false;
    if (!refusal && correlation.size() <= 256 && bytes.size() <= e.options.limits.envelope_bytes) {
        try {
            r = std::make_shared<Record>();
            r->input = std::make_unique<std::byte[]>(bytes.size());
            std::copy(bytes.begin(), bytes.end(), r->input.get());
        } catch (...) {
            allocation_failed = true;
        }
    }
    if (!refusal) {
        std::lock_guard lock(e.mutex);
        const auto &l = e.options.limits;
        peer->submitted = true; // the mark window closes at the first submission (§1.2)
        if (o ? e.snapshot.stop_fences != 0 : e.stopping()) // the fence latched stop on o
            refusal = Failure::stopping;
        else if (!peer->live.load() || (o && !o->open())) // latched: later ones refuse
            refusal = Failure::disconnected;
        else if (e.snapshot.state != State::serving ||
                 (route != RouteId::diagnostic &&
                  (!e.snapshot.storage_active ||
                   (route != RouteId::installation && route != RouteId::protected_route))))
            refusal = Failure::unavailable; // H1: protected_route as installation (#560)
        else if (correlation.size() > 256 || bytes.size() > l.envelope_bytes ||
                 bytes.size() > l.input_capacity - e.snapshot.input.capacity ||
                 e.snapshot.input.copies >= l.input_slots ||
                 e.snapshot.associations >= l.associations || peer->associations >= l.per_peer ||
                 allocation_failed || !r)
            refusal = Failure::resource_limit;
        else {
            r->id = ++e.next_id;
            r->deadline = *until;
            r->peer = peer;
            r->route = route;
            r->correlation_size = correlation.size();
            std::copy(correlation.begin(), correlation.end(), r->correlation.begin());
            Engine::charge(e.snapshot.input, bytes.size());
            r->input_charge = r->input_size = bytes.size();
            auto it = std::find(e.records.begin(), e.records.end(), nullptr);
            *it = std::move(r);
            ++e.snapshot.associations;
            e.snapshot.association_charge += 512;
            ++peer->associations;
            if (route == RouteId::diagnostic)
                ++e.snapshot.queued_diagnostics;
        }
        // An ordered peer never skips a command: an admission refusal latches missed in
        // this section (§1.3); stopping and disconnected find the latch already set.
        if (o && refusal && *refusal != Failure::stopping && *refusal != Failure::disconnected)
            latched = Engine::latch(*o, LatchCause::missed);
    }
    if (latched)
        e.wake(); // a latch set by IO posts a Qt wake (§1.6)
    if (refusal) {
        e.event(K::ingress_refused, 0, 0, refusal);
        return *refusal;
    }
    e.wake();
    return Admitted{};
}
void Ingress::disconnected(const PeerLease &p) noexcept {
    if (!p.impl_ || p.impl_->peer->owner != std::this_thread::get_id())
        return;
    auto &e = *impl_->engine;
    const auto peer = p.impl_->peer;
    if (p.impl_->engine.lock().get() != &e)
        return;
    {
        std::lock_guard lock(e.mutex);
        peer->live.store(false);
        if (auto *o = peer->ordered.get()) { // §1.13: latches transport once; retired
            (void)Engine::latch(*o, LatchCause::transport);
            o->retired = true;
        }
        for (auto &slot : e.records) {
            auto r = slot;
            // An auth stage stays for its own entry refusal on Qt, which tells its request.
            if (r && r->peer == peer && !r->entered && !r->auth)
                e.release_record_locked(r);
        }
        for (auto &slot : e.peers)
            if (slot == peer) {
                slot.reset();
                e.snapshot.control_charge -= 1024;
            }
    }
    e.wake();
}
// Correction 1 IO operations, all on the peer's IO owner.
Result<Admitted> Ingress::mark_ordered(const PeerLease &p, OrderedWake wake) {
    auto &e = *impl_->engine;
    if (!p.impl_ || p.impl_->peer->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (p.impl_->engine.lock().get() != &e)
        return Failure::unavailable;
    return e.mark(p.impl_->peer, wake);
}
void Ingress::transport_closed(const PeerLease &p) noexcept {
    if (!p.impl_ || p.impl_->peer->owner != std::this_thread::get_id())
        return;
    auto &e = *impl_->engine;
    if (p.impl_->engine.lock().get() != &e)
        return;
    auto *o = p.impl_->peer->ordered.get();
    if (!o)
        return; // an unordered peer has no fence
    bool latched;
    {
        std::lock_guard lock(e.mutex);
        latched = !o->cleaned && Engine::latch(*o, LatchCause::transport);
    }
    if (latched)
        e.wake();
}
// One IO fence section (§1.4, §1.6, §1.14, §1.15). The latch, D, the head's deadline and
// at most one bounded native admission are one atomic decision; the write path never
// runs here (P-OC61-section: write_gate has its own section).
Result<OrderedStep> Ingress::ordered_step(const PeerLease &p, NativeAdmission &native) {
    auto &e = *impl_->engine;
    if (!p.impl_ || p.impl_->peer->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (p.impl_->engine.lock().get() != &e)
        return Failure::unavailable;
    const auto peer = p.impl_->peer;
    auto *o = peer->ordered.get();
    if (!o)
        return Failure::invalid_completion; // not an ordered peer
    const auto now = e.sample(true);
    if (!now) { // IO cannot obtain time: missed if open, and the base §4 force-close
        e.revoke_peer(peer);
        return Failure::elapsed_unavailable;
    }
    OrderedStep out;
    std::optional<ordered::Entry> taken; // freed after the section
    bool latched = false, released = false;
    {
        std::lock_guard lock(e.mutex);
        if (o->cleaned)
            return Failure::disconnected;
        out.cutoff = o->cutoff;
        const bool before_d = !o->cutoff || *now < *o->cutoff; // equality refuses
        if (o->open()) {
            if (o->fifo.empty())
                return out; // idle
            auto &head = o->fifo.front();
            // Recheck expiry and D, then the admission-only native step (§1.14).
            if (before_d && *now < head.deadline &&
                native.admit(head.kind, head.correlation, head.bytes)) {
                e.release_entry_locked(*peer, head);
                taken.emplace(o->fifo.pop());
                out.kind = OrderedStep::Kind::admitted;
                released = true;
            } else // a refused head, or one at D or past its deadline: no gap (§1.4)
                latched = Engine::latch(*o, LatchCause::missed);
        }
        if (out.kind != OrderedStep::Kind::admitted) {
            out.cause = o->cause;
            if (o->reported)
                out.kind = OrderedStep::Kind::closed;
            else {
                // IO's first turn after the latch discards every unadmitted lease.
                released = !o->fifo.empty();
                o->discard([&](ordered::Entry &x) { e.release_entry_locked(*peer, x); });
                // The diagnostic slot is freed exactly once, here or in the stop fence's or
                // owner cleanup's section (§1.15, P-V040P2B-4-slot). Before D, a requested
                // latch's diagnostic is tried once, ahead of its Close; a refusal drops it.
                const bool held = std::exchange(o->held, false);
                if (held && before_d && o->cause == LatchCause::requested &&
                    native.admit(OutputKind::diagnostic, {},
                                 {o->diagnostic.data(), o->diagnostic_size})) {
                    out.kind = OrderedStep::Kind::admitted;
                    out.cause.reset();
                } else {
                    o->reported = true;
                    out.kind = OrderedStep::Kind::close;
                }
            }
        }
    }
    o->drain_scrap();
    taken.reset();
    if (out.kind == OrderedStep::Kind::close && out.cause)
        out.close = e.close_of(*out.cause, *o);
    if (latched || released)
        e.wake(); // a latch set by IO posts a Qt wake; released charges may free capacity
    return out;
}
// Each kernel handoff's own fence section (§1.9, §1.17; native corrections §C6).
Result<WriteGate> Ingress::write_gate(const PeerLease &p, const NativeWriteState &state) {
    auto &e = *impl_->engine;
    if (!p.impl_ || p.impl_->peer->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (p.impl_->engine.lock().get() != &e)
        return Failure::unavailable;
    const auto peer = p.impl_->peer;
    auto *o = peer->ordered.get();
    if (!o)
        return Failure::invalid_completion; // not an ordered peer
    const auto now = e.sample(true);
    WriteGate gate;
    std::optional<LatchCause> carried; // close_only hands this cause's Close
    bool timeless = false;
    {
        std::lock_guard lock(e.mutex);
        if (o->cleaned)
            return Failure::disconnected; // no gate after owner cleanup (1020.25 Q5)
        // Sticky (native corrections §C6, E9), also over an unavailable or regressing
        // sample (V1020I-2): a terminal decision needs no time.
        if (o->gate == ordered::GateMemo::abort || o->gate == ordered::GateMemo::teardown) {
            gate.action = o->gate == ordered::GateMemo::abort ? WriteGate::Action::abort
                                                              : WriteGate::Action::teardown;
            return gate;
        }
        timeless = !now;
        if (!timeless) {
            if (!o->cutoff || *now < *o->cutoff)
                return gate; // write
            const bool carries = o->cause && *o->cause != LatchCause::transport;
            gate.action = ordered::decide_at_cutoff(o->gate, carries, state);
            o->gate = ordered::remember(gate.action);
            if (gate.action == WriteGate::Action::close_only && !state.close_requested &&
                !state.frame_partial)
                carried = o->cause;
        }
    }
    if (timeless) { // base §4: IO cannot obtain time
        e.revoke_peer(peer);
        return Failure::elapsed_unavailable;
    }
    if (carried)
        gate.close = e.close_of(*carried, *o);
    return gate;
}
PeerLease::PeerLease(std::unique_ptr<Impl> p) : impl_(std::move(p)) {}
PeerLease::PeerLease(PeerLease &&) noexcept = default;
PeerLease &PeerLease::operator=(PeerLease &&) noexcept = default;
PeerLease::~PeerLease() = default;
CommandHandle::CommandHandle(std::unique_ptr<Impl> p) : impl_(std::move(p)) {}
CommandHandle::CommandHandle(CommandHandle &&) noexcept = default;
CommandHandle &CommandHandle::operator=(CommandHandle &&) noexcept = default;
CommandHandle::~CommandHandle() = default;
std::optional<ConnectionRef> CommandHandle::connection() const {
    if (!impl_ || impl_->owner != std::this_thread::get_id())
        return std::nullopt;
    auto r = impl_->record.lock();
    auto e = impl_->engine.lock();
    if (!r || !e || !r->peer->ordered) // marked before the record was admitted
        return std::nullopt;
    return ConnectionRef(
        std::make_shared<ConnectionRef::Impl>(ConnectionRef::Impl{e, r->peer, e->owner}));
}
ConnectionRef::ConnectionRef(std::shared_ptr<Impl> impl) : impl_(std::move(impl)) {}
ConnectionRef::ConnectionRef(const ConnectionRef &) = default;
ConnectionRef &ConnectionRef::operator=(const ConnectionRef &) = default;
ConnectionRef::~ConnectionRef() = default;
// Each call: wrong_thread before any host access, then an inert reference once the host
// is gone (any later call refuses), then the Engine's own checks.
Result<Admitted> ConnectionRef::push(OwnedReply reply) {
    if (!impl_ || impl_->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    const auto e = impl_->engine.lock();
    if (!e)
        return Failure::disconnected;
    return e->push(impl_->peer, std::move(reply));
}
Result<Admitted> ConnectionRef::fence(std::optional<CloseFrame> close,
                                      std::optional<std::uint64_t> cutoff_ms,
                                      std::optional<std::span<const std::byte>> diagnostic) {
    if (!impl_ || impl_->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    const auto e = impl_->engine.lock();
    if (!e)
        return Failure::disconnected;
    return e->fence(impl_->peer, std::move(close), cutoff_ms, diagnostic);
}
Result<Admitted> ConnectionRef::arm_wake(std::uint64_t milliseconds) {
    if (!impl_ || impl_->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    const auto e = impl_->engine.lock();
    if (!e)
        return Failure::disconnected;
    return e->arm_wake(impl_->peer, milliseconds);
}
Result<CommandView> CommandHandle::input() const {
    if (!impl_)
        return Failure::invalid_completion;
    if (impl_->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    auto r = impl_->record.lock();
    auto e = impl_->engine.lock();
    if (!r || !e || (!r->callback && !r->body))
        return Failure::invalid_completion;
    return r->view();
}
ForwardResult CommandHandle::forward(SqliteWriter::Work w, SqliteWriter::WorkCompletion c) {
    if (!impl_)
        return Failure::invalid_completion;
    if (impl_->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    auto r = impl_->record.lock();
    auto e = impl_->engine.lock();
    if (!r || !e)
        return Failure::invalid_completion;
    return e->forward(r, std::move(w), std::move(c));
}
Result<Admitted> CommandHandle::finish(std::optional<OwnedReply> reply) {
    if (!impl_)
        return Failure::invalid_completion;
    if (impl_->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    auto r = impl_->record.lock();
    auto e = impl_->engine.lock();
    if (!r || !e)
        return Failure::invalid_completion;
    return e->finish(r, std::move(reply));
}
ResponseLease::ResponseLease(std::unique_ptr<Impl> p) : impl_(std::move(p)) {}
ResponseLease::ResponseLease(ResponseLease &&) noexcept = default;
ResponseLease &ResponseLease::operator=(ResponseLease &&) noexcept = default;
ResponseLease::~ResponseLease() = default;
Result<CommandView> ResponseLease::take() {
    if (!impl_)
        return Failure::invalid_completion;
    auto &r = *impl_->response;
    auto e = impl_->engine.lock();
    if (r.record->peer->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (!e)
        return Failure::unavailable;
    if (r.consumed)
        return Failure::invalid_completion;
    // Correction 3: under a published fatal the lease refuses and changes nothing;
    // its normal owner still releases it. Ordinary stop keeps the output window.
    if (e->published_fatal())
        return Failure::stopping;
    if (!r.record->peer->live.load())
        return Failure::disconnected;
    auto now = e->sample(true);
    if (!now) {
        e->revoke_peer(r.record->peer);
        return Failure::elapsed_unavailable;
    }
    if (*now >= r.deadline)
        return Failure::expired;
    {
        std::lock_guard lock(e->mutex);
        if (r.consumed)
            return Failure::invalid_completion;
        if (e->published_fatal())
            return Failure::stopping;
        if (!r.record->peer->live.load())
            return Failure::disconnected;
        r.consumed = true;
    }
    e->event(K::local_handoff, r.record->id);
    return CommandView{r.record->route,
                       {r.record->correlation.data(), r.record->correlation_size},
                       impl_->payload()};
}
Result<ResponseLease> ResponseLease::try_copy() const {
    if (!impl_)
        return Failure::invalid_completion;
    auto e = impl_->engine.lock();
    auto &r = *impl_->response;
    if (r.record->peer->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (!e || r.consumed)
        return Failure::invalid_completion;
    if (e->published_fatal()) // Correction 3, as in take()
        return Failure::stopping;
    if (!r.record->peer->live.load())
        return Failure::disconnected;
    auto now = e->sample(true);
    if (!now) {
        e->revoke_peer(r.record->peer);
        return Failure::elapsed_unavailable;
    }
    if (*now >= r.deadline)
        return Failure::expired;
    const auto payload = impl_->payload();
    const auto byte_charge = U64(payload.size());
    {
        std::lock_guard lock(e->mutex);
        auto &pool = e->snapshot.response;
        if (e->published_fatal())
            return Failure::stopping;
        if (!r.record->peer->live.load())
            return Failure::disconnected;
        if (r.consumed)
            return Failure::invalid_completion;
        if (byte_charge > e->options.limits.response_capacity - pool.capacity ||
            pool.copies >= e->options.limits.response_slots)
            return Failure::resource_limit;
        Engine::charge(pool, byte_charge);
        ++r.owners;
    }
    std::unique_ptr<Impl> p;
    try {
        p = std::make_unique<Impl>();
        p->engine = e;
        p->response = impl_->response;
        p->byte_charge = p->copy_size = byte_charge;
        p->charged = true;
        p->copy = std::make_unique<std::byte[]>(std::size_t(byte_charge));
        std::copy(payload.begin(), payload.end(), p->copy.get());
    } catch (...) {
        if (!p) {
            // The live source still owns the association, so this never retires.
            std::lock_guard lock(e->mutex);
            Engine::release(e->snapshot.response, byte_charge);
            --r.owners;
        }
        return Failure::resource_limit;
    }
    return ResponseLease(std::move(p));
}
void ResponseLease::reset() noexcept { impl_.reset(); }
std::unique_ptr<Host> testing::HostAccess::create(Options o, std::unique_ptr<Transport> t,
                                                  std::unique_ptr<CommandDispatcher> d, Hooks h) {
    auto p = std::make_unique<Host>(std::move(o), std::move(t), std::move(d));
    p->impl_->engine->hooks = std::move(h);
    return p;
}
Result<Connected>
testing::HostAccess::inject_next_control_ack_loss(Host &h,
                                                  subathon::server::testing::WorkControlFault f) {
    auto &e = *h.impl_->engine;
    if (e.owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (!e.started) {
        if (e.cold_fault)
            return Failure::invalid_completion;
        e.cold_fault = f;
        return Connected{};
    }
    if ((!e.writer && !e.borrowed) || e.active)
        return Failure::unavailable;
    return subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
               e.store(), f) == StorageError::none
               ? Result<Connected>{Connected{}}
               : Result<Connected>{Failure::invalid_completion};
}
void testing::HostAccess::inject_post_faults(Host &h, PostFault fault, unsigned count) noexcept {
    auto &e = *h.impl_->engine;
    e.post_fault_raises.store(fault == PostFault::raise);
    e.post_faults.store(count);
}
unsigned testing::HostAccess::pending_post_faults(const Host &h) noexcept {
    return h.impl_->engine->post_faults.load();
}
Result<Connected> testing::HostAccess::refuse_timer_registration(Host &h) {
    auto &e = *h.impl_->engine;
    if (e.owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (e.started)
        return Failure::already_started;
    h.impl_->timer.timer.stop();
    e.registration_refused = true;
    return Connected{};
}
Result<Connected> testing::HostAccess::before_writer_open(Host &h, std::function<void()> hook) {
    auto &e = *h.impl_->engine;
    if (e.owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (e.started)
        return Failure::already_started;
    if (e.before_writer_open || !hook)
        return Failure::invalid_completion;
    e.before_writer_open = std::move(hook);
    return Connected{};
}
Result<Connected> testing::HostAccess::refuse_next_diagnostic_reserve(Host &h) {
    auto &e = *h.impl_->engine;
    if (e.owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    std::lock_guard lock(e.mutex);
    e.refuse_reserve = true;
    return Connected{};
}
// Host's friend; Host::Impl reaches both the Engine and the lease (Host is Ingress's
// friend, Ingress is PeerLease's).
detail::AuthSubmission detail::AuthLatchAccess::latch(Host &h, const PeerLease &p,
                                                      AuthAdmissionStep *step) noexcept {
    return Host::Impl::latch_auth(h, p, step);
}
std::shared_ptr<detail::AuthEngine> detail::AuthLatchAccess::engine(Host &h) noexcept {
    return h.impl_->engine;
}
detail::AuthSubmission detail::latch_auth_submission(Host &h, const PeerLease &p,
                                                     AuthAdmissionStep *step) noexcept {
    return AuthLatchAccess::latch(h, p, step);
}
// API-013 rebase R5 (IO owner of the peer only): an inert token naming one live peer.
Result<AuthPeer> Ingress::auth_peer(const PeerLease &p) {
    auto &e = *impl_->engine;
    if (!p.impl_ || p.impl_->peer->owner != std::this_thread::get_id())
        return Failure::wrong_thread;
    if (p.impl_->engine.lock().get() != &e)
        return Failure::disconnected; // names no peer of this host
    if (e.stopping())
        return Failure::stopping;
    if (!p.impl_->peer->live.load())
        return Failure::disconnected;
    try {
        return AuthPeer(std::make_unique<AuthPeer::Impl>(
            AuthPeer::Impl{PeerLease(std::make_unique<PeerLease::Impl>(*p.impl_)), p.impl_->peer,
                           p.impl_->peer->owner}));
    } catch (...) {
        return Failure::resource_limit;
    }
}
AuthPeer::AuthPeer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
AuthPeer::AuthPeer(AuthPeer &&) noexcept = default;
AuthPeer &AuthPeer::operator=(AuthPeer &&) noexcept = default;
AuthPeer::~AuthPeer() = default;
testing::AuthLatch testing::HostAccess::admit_auth_submission(Host &h, const PeerLease &p) {
    switch (detail::latch_auth_submission(h, p)) {
    case detail::AuthSubmission::admitted:
        return AuthLatch::admitted;
    case detail::AuthSubmission::ordered_peer:
        return AuthLatch::ordered_peer;
    case detail::AuthSubmission::disconnected:
    case detail::AuthSubmission::wrong_thread: // off the Qt owner: nothing read or changed
    case detail::AuthSubmission::refused:      // only with an API-013 step, never here
        break;
    }
    return AuthLatch::disconnected;
}
testing::OwnerTimerObservation testing::HostAccess::owner_timer(const Host &h) {
    return {h.impl_->timer.timer.isActive(), h.impl_->engine->timer_registrations};
}
void testing::HostAccess::publish_fatal(Host &h, bh::FatalElapsed fact) noexcept {
    const auto relay = h.impl_->engine->fatal_relay();
    relay.publish(relay.owner, fact);
}
testing::ElapsedIdentity testing::HostAccess::elapsed_identity(const Host &h) {
    const auto *source = h.impl_->engine->elapsed.get();
    // Profile identity is the actual create_profile argument recorded at construction,
    // not a sampled clock observation or a query of a fabricated profile facade.
    return {source, h.impl_->engine->profile_source};
}
} // namespace subathon::server::api_host

namespace subathon::server::session_clock::detail {
bool HostBindingAccess::attach(api_host::Host &host, const std::shared_ptr<BindingState> &state) {
    auto engine = host.impl_->engine;
    if (engine->owner != std::this_thread::get_id() || !state || state->owner != engine->owner ||
        engine->clock_claimed || engine->stopping())
        return false;
    // No native factory/monitor is constructed here, including for a second service.
    // The lambda borrows no Host and cannot keep Engine alive after destruction.
    state->eligible = [weak = std::weak_ptr(engine)](const void *record, std::uint64_t unit,
                                                     ScopeKind kind) {
        auto e = weak.lock();
        if (!e || e->owner != std::this_thread::get_id() || e->stopping() ||
            !e->snapshot.storage_active || !e->active || e->active.get() != record ||
            e->clock_unit != unit)
            return false;
        const auto &r = *e->active;
        if (r.terminal || r.abandoned.load())
            return false;
        return kind == ScopeKind::body
                   ? r.body && r.pending > 0
                   : r.callback && !r.body && r.pending == 0 && unit == r.unit && !r.withheld;
    };
    engine->clock_claimed = true;
    engine->clock_state = state;
    return true;
}
void HostBindingAccess::leave_scope(BindingState &state) noexcept {
    if (state.scope)
        state.scope->live.store(false);
    state.scope.reset();
}
void HostBindingAccess::revoke(BindingState &state) noexcept {
    state.alive.store(false);
    leave_scope(state);
    state.source.reset();
}
void HostBindingAccess::enter_body(BindingState &state, const void *record, std::uint64_t unit,
                                   const SqliteWorkContext &context) {
    leave_scope(state);
    try {
        if (state.owner != std::this_thread::get_id() || !state.alive.load() ||
            !state.eligible(record, unit, ScopeKind::body) || context.state_.expired())
            return;
        auto scope = std::make_shared<ScopeState>(ScopeKind::body, record, unit);
        scope->work = context.state_;
        state.scope = std::move(scope);
    } catch (...) { /* Clock resource failure cannot change the writer's outcome. */
    }
}
void HostBindingAccess::enter_completion(BindingState &state, const void *record,
                                         std::uint64_t unit, const SqliteWorkResult &result) {
    leave_scope(state);
    try {
        if (state.owner != std::this_thread::get_id() || !state.alive.load() ||
            result.transaction != TransactionOutcome::committed ||
            result.error != WorkError::none || !result.value ||
            !state.eligible(record, unit, ScopeKind::completion))
            return;
        state.scope = std::make_shared<ScopeState>(ScopeKind::completion, record, unit);
    } catch (...) { /* No publication authority on failed allocation. */
    }
}
std::weak_ptr<ScopeState> HostBindingAccess::body(const BindingState &state,
                                                  const SqliteWorkContext &context) {
    if (state.owner != std::this_thread::get_id() || !state.alive.load() || state.sampling)
        return {};
    const auto &scope = state.scope;
    if (!scope || !scope->live.load() || scope->kind != ScopeKind::body ||
        context.state_.expired() || scope->work.expired() ||
        context.state_.owner_before(scope->work) || scope->work.owner_before(context.state_) ||
        !state.eligible(scope->record, scope->unit, scope->kind))
        return {};
    return scope;
}
std::weak_ptr<ScopeState> HostBindingAccess::completion(const BindingState &state,
                                                        const api_host::CommandHandle &command) {
    if (state.owner != std::this_thread::get_id() || !state.alive.load() || state.sampling)
        return {};
    const auto &scope = state.scope;
    if (!scope || !scope->live.load() || scope->kind != ScopeKind::completion || !command.impl_ ||
        command.impl_->owner != state.owner)
        return {};
    const auto record = command.impl_->record.lock();
    const auto engine = command.impl_->engine.lock();
    if (!record || !engine || record.get() != scope->record ||
        engine->clock_state.get() != &state ||
        !state.eligible(scope->record, scope->unit, scope->kind))
        return {};
    return scope;
}
} // namespace subathon::server::session_clock::detail
