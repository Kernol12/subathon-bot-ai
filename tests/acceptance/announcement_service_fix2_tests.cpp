// SPDX-License-Identifier: GPL-3.0-or-later
// #832 implementation fix round 2 (advisor 832.85, 832.86): rows for Codex findings V832I-1..3
// on 95ee5d8c. Each cell names its contract line and oracle. Synthetic data only. This file is
// its own executable because it replaces the global allocation functions (832.86 point 2).
#include "announcement_service_fixture.hpp"

#include <cstddef>
#include <cstdlib>
#include <new>

namespace {
// V832I-3 fault: while armed, every allocation function of this executable fails (the throwing
// forms throw std::bad_alloc, the nothrow forms return nullptr). The C3 payloads are standard
// strings and containers, so allocation is the only failure they can raise inside a completion.
// A row arms it just before the completion runs; its reply disarms it first. Disarmed, every form
// forwards to std::malloc (std::aligned_alloc when over-aligned), and every delete form to
// std::free, so no new/delete pair is mismatched.
bool allocation_fault = false;

void *allocate(std::size_t size, std::size_t alignment) noexcept {
    if (allocation_fault) {
        return nullptr;
    }
    size = size == 0 ? 1 : size;
    if (alignment <= alignof(std::max_align_t)) {
        return std::malloc(size);
    }
    return std::aligned_alloc(alignment, (size + alignment - 1) / alignment * alignment);
}
void *allocate_or_throw(std::size_t size, std::size_t alignment) {
    if (void *block = allocate(size, alignment)) {
        return block;
    }
    throw std::bad_alloc{};
}
std::size_t bytes(std::align_val_t alignment) { return static_cast<std::size_t>(alignment); }
} // namespace

void *operator new(std::size_t size) { return allocate_or_throw(size, 0); }
void *operator new[](std::size_t size) { return allocate_or_throw(size, 0); }
void *operator new(std::size_t size, const std::nothrow_t &) noexcept { return allocate(size, 0); }
void *operator new[](std::size_t size, const std::nothrow_t &) noexcept {
    return allocate(size, 0);
}
void *operator new(std::size_t size, std::align_val_t al) {
    return allocate_or_throw(size, bytes(al));
}
void *operator new[](std::size_t size, std::align_val_t al) {
    return allocate_or_throw(size, bytes(al));
}
void *operator new(std::size_t size, std::align_val_t al, const std::nothrow_t &) noexcept {
    return allocate(size, bytes(al));
}
void *operator new[](std::size_t size, std::align_val_t al, const std::nothrow_t &) noexcept {
    return allocate(size, bytes(al));
}
void operator delete(void *block) noexcept { std::free(block); }
void operator delete[](void *block) noexcept { std::free(block); }
void operator delete(void *block, std::size_t) noexcept { std::free(block); }
void operator delete[](void *block, std::size_t) noexcept { std::free(block); }
void operator delete(void *block, const std::nothrow_t &) noexcept { std::free(block); }
void operator delete[](void *block, const std::nothrow_t &) noexcept { std::free(block); }
void operator delete(void *block, std::align_val_t) noexcept { std::free(block); }
void operator delete[](void *block, std::align_val_t) noexcept { std::free(block); }
void operator delete(void *block, std::size_t, std::align_val_t) noexcept { std::free(block); }
void operator delete[](void *block, std::size_t, std::align_val_t) noexcept { std::free(block); }
void operator delete(void *block, std::align_val_t, const std::nothrow_t &) noexcept {
    std::free(block);
}
void operator delete[](void *block, std::align_val_t, const std::nothrow_t &) noexcept {
    std::free(block);
}

namespace {
using namespace announcement_service_t1;

// ---- V832I-1 (C1 S7 l.212–213, C1x E13b): recovery drops every arrival a committed L2
// removed, "so a cancelled head is never restored". Recover [H1, H2] with removed {0} and K1.
// H3, an arrival the producer has not seen, follows H1 in later arrivals (T832IF2-1), so a
// filter that skips more than H1, or forgets H1 after one use, fails the row.
//
// The expected values come from the contracts, not from a run:
// - H1 absent on every later path: C1 S7 l.212–213 (in-place restart keeps the owner and its
//   Hold, l.208–209).
// - H3 after H2: arrival order, kept by admit and restart (event_announcement_producer.hpp
//   l.110–111, l.114–115; C0 l.60, a later arrival is "behind" the head).
// - H3's stuck flag: a captured observation renders it (C0 l.50–51, l.89–95). Unchecked start
//   facts never make a head stuck (C0 l.91–93), so each row captures with H3's grant withdrawn,
//   a known withdrawn grant that establishes the stuck criteria (C0 l.232–233). The flag is then
//   decided: stuck. The fixture renders H3 as "other", so the rows also compare its identity.
const auto H3 = action("h3");

// The exact next head of the captured observation, or nullopt.
std::optional<EventAnnouncementAction> next_head(const AnnouncementService &service) {
    const auto observed = service.read(Grant::current);
    const auto *held_view = std::get_if<HeldEventAnnouncementQueue>(&observed.view);
    if (held_view == nullptr || !held_view->next_head) {
        return std::nullopt;
    }
    return held_view->next_head->action;
}

// (a) Oracle: two in-place restarts given [H1, H2, H3] keep H1 removed. The queue behind K1 is
// H2, then H3: H2 is next; once H2 is resolved, H3 is next and stuck; once H3 is resolved, empty.
TEST_F(ServiceTest, V832I_1a_InPlaceRestartKeepsTheRecoveredRemoval) {
    recover({kept(H1), kept(H2)}, K1, {0});
    const std::array again{kept(H1), kept(H2), kept(H3)};
    life = "fixture lifetime two";
    svc.restart(life, again);
    life = "fixture lifetime three";
    svc.restart(life, again);
    capture({{H2, ActionAuthority::grant_withdrawn}, {H3, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
    svc.resolve(H2, RecoveryDisposition::shown);
    capture({{H3, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next other stuck"));
    EXPECT_EQ(next_head(svc), std::optional{H3});
    svc.resolve(H3, RecoveryDisposition::shown);
    capture({});
    EXPECT_EQ(seen(), held(K1));
}

// (b) Oracle: a later live admit(H1), then admit [H1, H3], admit only H3. The queue behind K1 is
// H2, then H3, then empty, as in (a).
TEST_F(ServiceTest, V832I_1b_LiveAdmitDoesNotRestoreTheRecoveredRemoval) {
    recover({kept(H1), kept(H2)}, K1, {0});
    admit(H1);
    const std::array both{arrival(H1), arrival(H3)};
    svc.admit(both);
    capture({{H2, ActionAuthority::grant_withdrawn}, {H3, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
    svc.resolve(H2, RecoveryDisposition::shown);
    capture({{H3, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next other stuck"));
    EXPECT_EQ(next_head(svc), std::optional{H3});
    svc.resolve(H3, RecoveryDisposition::shown);
    capture({});
    EXPECT_EQ(seen(), held(K1));
}

// ---- V832I-2 (C1 l.72, l.112; header l.201–203): a reply that destroys the service. The
// ScriptedStore pops each unit before running it, so the next dispatch is already queued when a
// completion runs (sqlite_writer.cpp l.1515–1519). The reply then runs that queued dispatch on
// the owner thread, as a nested event loop would. Oracle: the queued command gets exactly one
// reply, Unavailable without a payload, and no body, store or producer call follows destruction.
class ReentryTest : public ServiceTest {
  protected:
    // Retained arrivals whose retained() can run a hook first (row c).
    class HookedArrivals final : public RetainedArrivals {
      public:
        std::vector<RetainedAnnouncement> value;
        std::function<void()> hook;
        std::optional<std::vector<RetainedAnnouncement>> retained() override {
            if (hook) {
                hook();
            }
            return value;
        }
    };
    HookedArrivals hooked;
    // The service under test; svc of the base fixture is never recovered and stays unused.
    std::optional<AnnouncementService> owner{std::in_place, producer, management, store, hooked};

    void recover_owner(std::vector<RetainedAnnouncement> retained) {
        hooked.value = std::move(retained);
        store.recoveries.emplace_back(WorkAdmission::admitted, RecoveredState{});
        owner->recover(life);
        store.drain();
    }
    // Records the result, destroys the service, then runs the queued dispatch.
    std::function<void(DurableManagementResult)> destroy_then_dispatch() {
        return [this](DurableManagementResult result) {
            replies.push_back(std::move(result));
            owner.reset();
            store.drain();
        };
    }
};

// (a) From the admitted command O1's reply, with O2 queued behind it.
TEST_F(ReentryTest, V832I_2a_AdmittedReplyDestroysTheServiceWithACommandQueued) {
    recover_owner({kept(H1), kept(H2)});
    k.facts = {{H1, ActionAuthority::grant_withdrawn}, {H2, ActionAuthority::grant_withdrawn}};
    store.units.push_back({.stage = "fixture result O1"});
    store.units.push_back({.stage = "fixture result O2"});
    owner->cancel("O1", k.echo, {H1, Choice::continue_queue}, turn(), destroy_then_dispatch());
    owner->cancel("O2", k.echo, {H2, Choice::continue_queue}, turn(), reply());
    store.drain();
    ASSERT_EQ(replies.size(), 2u);
    EXPECT_EQ(replies[0].outcome, Out::applied);
    EXPECT_EQ(replies[0].retained_result, std::optional<std::string>{"fixture result O1"});
    EXPECT_EQ(replies[1].outcome, Out::unavailable);
    EXPECT_EQ(replies[1].retained_result, std::nullopt);
    EXPECT_EQ(turns, 1);
    EXPECT_EQ(store.lookups.size(), 1u);
    EXPECT_EQ(store.staged.size(), 1u);
    EXPECT_EQ(state(), "stuck H2"); // O1 applied; O2 made no producer call
}

// (b) From the rejected command O2's reply, with the admitted O1 still queued.
TEST_F(ReentryTest, V832I_2b_RejectedReplyDestroysTheServiceWithACommandQueued) {
    recover_owner({kept(H1), kept(H2)});
    k.facts = {{H1, ActionAuthority::grant_withdrawn}, {H2, ActionAuthority::grant_withdrawn}};
    store.units.push_back({.stage = "fixture result O1"});
    store.units.push_back({.admission = WorkAdmission::rejected});
    owner->cancel("O1", k.echo, {H1, Choice::continue_queue}, turn(), reply());
    owner->cancel("O2", k.echo, {H2, Choice::continue_queue}, turn(), destroy_then_dispatch());
    store.drain();
    ASSERT_EQ(replies.size(), 2u);
    EXPECT_EQ(replies[0].outcome, Out::unavailable); // O2, at once (header l.202–203)
    EXPECT_EQ(replies[0].retained_result, std::nullopt);
    EXPECT_EQ(replies[1].outcome, Out::unavailable); // O1, after destruction
    EXPECT_EQ(replies[1].retained_result, std::nullopt);
    EXPECT_EQ(turns, 0);
    EXPECT_TRUE(store.lookups.empty());
    EXPECT_TRUE(store.staged.empty());
    EXPECT_EQ(state(), "stuck H1");
}

// (c) recover, with the service destroyed inside RetainedArrivals::retained(). There is no
// command to reply to. Oracle: no recovery read is submitted and the producer keeps its first
// lifetime with an empty queue.
TEST_F(ReentryTest, V832I_2c_RecoveryWithTheServiceDestroyedInsideRetained) {
    hooked.value = {kept(H1)};
    hooked.hook = [this] { owner.reset(); };
    store.recoveries.emplace_back(WorkAdmission::admitted, RecoveredState{});
    owner->recover(life);
    store.drain();
    EXPECT_FALSE(owner.has_value());
    EXPECT_TRUE(store.recovery_reads.empty());
    EXPECT_EQ(store.recoveries.size(), 1u);
    EXPECT_TRUE(std::holds_alternative<NoCurrentEventAnnouncement>(
        producer.current({first_life, std::nullopt}, Disclosure::allowed)));
    EXPECT_EQ(state(), "no stuck");
}

// ---- V832I-3 (header l.201 "reply runs once"; C1 l.72, l.112; S5 Mismatch l.168–173): a fault
// inside the completion. The shipped writer contains an exception from a completion
// (sqlite_writer.cpp l.704–710), which drain_like_writer models. Oracle of (a) and (c): exactly
// one reply, Unavailable without a payload; then the service is fenced, so a later command is
// Unavailable at S3 step 4 with no journal lookup. (b) has its own oracle below.
class FaultTest : public ServiceTest {
  protected:
    std::function<void(DurableManagementResult)> disarming_reply() {
        return [this](DurableManagementResult result) {
            allocation_fault = false;
            replies.push_back(std::move(result));
        };
    }
    void drain_like_writer() {
        try {
            store.drain();
        } catch (const std::bad_alloc &) {
        }
        allocation_fault = false;
    }
    void submit(std::string op, Unit unit, CancelStuckEventAnnouncement request) {
        store.units.push_back(std::move(unit));
        svc.cancel(std::move(op), k.echo, std::move(request), turn(), disarming_reply());
        drain_like_writer();
    }
    void expect_fenced_after_fault(std::size_t lookups) {
        expect_reply(Out::unavailable);
        submit("O9", {.stage = "result O9"}, {H1, Choice::continue_queue});
        expect_reply(Out::unavailable);
        EXPECT_EQ(store.lookups.size(), lookups);
        expect_fenced();
    }
    static void arm() { allocation_fault = true; }
};

// (a) Acknowledged Applied: Cancel H1 with Hold and no Hold yet, so the checked application
// must issue a Hold reference. The staged bytes fit the string's inline buffer, so the store's
// copy of the value does not allocate.
TEST_F(FaultTest, V832I_3a_FaultInTheAppliedCompletionRepliesOnceAndFences) {
    recover({kept(H1), kept(H2)});
    submit("O1", {.stage = "result O1", .before_completion = arm}, {H1, Choice::hold});
    expect_fenced_after_fault(1);
}

// (b) Replay of an exact retry (C1x E07). HandOffStore moves the body's value into the
// completion, so only the service's handling of the retained bytes can allocate. fault arms the
// allocation fault between body and completion.
class HandOffStore final : public AnnouncementStore, public AnnouncementUnitSession {
  public:
    JournalLookup answer{JournalUnused{}};
    bool fault{true};
    int lookups{0};
    WorkAdmission run_unit(UnitBody body, std::function<void(UnitResult)> done) override {
        pending_ = [this, body = std::move(body), done = std::move(done)] {
            auto value = body(*this);
            allocation_fault = fault;
            done({UnitOutcome::committed, std::move(value)});
        };
        return WorkAdmission::admitted;
    }
    WorkAdmission read_recovery(std::vector<EventAnnouncementAction>,
                                std::function<void(RecoveryRead)> done) override {
        pending_ = [done = std::move(done)] { done(RecoveredState{}); };
        return WorkAdmission::admitted;
    }
    JournalLookup lookup(std::string_view, const JournalIntent &) override {
        ++lookups;
        return answer;
    }
    std::string stage(const AppliedUnit &) override { return "result O9"; }
    void run_like_writer() {
        auto next = std::exchange(pending_, {});
        try {
            next();
        } catch (const std::bad_alloc &) {
        }
        allocation_fault = false;
    }

  private:
    std::function<void()> pending_;
};

// Oracle (advisor 832.86 option A; C1 S4: a replay publishes the retained result with no
// producer call, so nothing is left unproved): exactly one reply, Replay with the exact retained
// bytes, and the service stays usable: a later fault-free command reaches its journal lookup and
// is Applied.
TEST_F(FaultTest, V832I_3b_FaultInTheReplayCompletionRepliesOnceWithTheRetainedBytes) {
    HandOffStore hand_off;
    AnnouncementService replaying{producer, management, hand_off, arrivals};
    arrivals.value = std::vector{kept(H1)};
    replaying.recover(life);
    hand_off.run_like_writer();
    hand_off.answer = used(JournalMatch::exact); // "fixture result O1": allocates if copied
    replaying.cancel("O1", k.echo, {H1, Choice::hold}, turn(), disarming_reply());
    hand_off.run_like_writer();
    expect_reply(Out::replay, "fixture result O1");
    hand_off.answer = JournalUnused{};
    hand_off.fault = false;
    replaying.cancel("O9", k.echo, {H1, Choice::continue_queue}, turn(), disarming_reply());
    hand_off.run_like_writer();
    expect_reply(Out::applied, "result O9");
    EXPECT_EQ(hand_off.lookups, 2);
    EXPECT_EQ(state(), "no stuck");
}

// (c) Draining the arrivals buffered during the S5 fence (C1 l.141–143). Cancel H1 keeps the
// existing Hold K1, whose reference fits the inline buffer; the buffered admit(H2) must allocate
// its queue entry.
TEST_F(FaultTest, V832I_3c_FaultWhileDrainingBufferedArrivalsRepliesOnceAndFences) {
    recover({kept(H1)}, K1);
    submit("O1",
           {.stage = "result O1",
            .before_completion =
                [this] {
                    admit(H2);
                    arm();
                }},
           {H1, Choice::hold});
    expect_fenced_after_fault(1);
}

} // namespace
