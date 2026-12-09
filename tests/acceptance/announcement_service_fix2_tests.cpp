// SPDX-License-Identifier: GPL-3.0-or-later
// #832 implementation fix rounds 2–4: rows for the Codex findings V832I-1..3 on 95ee5d8c (round
// 2, advisor 832.85, 832.86), the re-check findings R832IF2-1..3 (round 3, 832.91) and the Codex
// findings V832I2-1, V832I2-2 on 509729b4 (round 4, 832.94). Each cell names its contract line
// and oracle. Synthetic data only. This file is its own executable because it replaces the
// global allocation functions (832.86 point 2).
#include "announcement_service_fixture.hpp"

#include <cstddef>
#include <cstdlib>
#include <new>
#include <ostream>

namespace {
// V832I-3 fault: while armed, every allocation function of this executable fails (the throwing
// forms throw std::bad_alloc, the nothrow forms return nullptr). The C3 payloads are standard
// strings and containers, so allocation is the only failure they can raise inside a completion.
// A row arms it just before the completion runs; its reply disarms it first. Disarmed, every form
// forwards to std::malloc (std::aligned_alloc when over-aligned), and every delete form to
// std::free, so no new/delete pair is mismatched.
bool allocation_fault = false;
// V832I2-1 fault: while counting, allocations are numbered from 1 in counted, and the one
// numbered fail_at fails like the V832I-3 fault (fail_at 0: none fails).
bool counting = false;
std::size_t counted = 0;
std::size_t fail_at = 0;

void *allocate(std::size_t size, std::size_t alignment) noexcept {
    if (allocation_fault || (counting && ++counted == fail_at)) {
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

namespace subathon::server {
namespace {
void print_key(const core::RuleActionKey &key, std::ostream &out) {
    out << key.rule_ref << '/' << key.rule_version << '/' << key.action_ref << '/'
        << key.action_version << '/' << key.position;
}
} // namespace

// T832IF2R-3: GoogleTest prints an exact action by its fields instead of raw bytes.
void PrintTo(const EventAnnouncementAction &head, std::ostream *out) {
    *out << '{' << head.event.event_ref << ' ' << head.event.parent_ref.value_or("-") << ' '
         << head.event.root_ref << ' ';
    if (head.event.cause) {
        print_key(*head.event.cause, *out);
    } else {
        *out << '-';
    }
    *out << " | ";
    print_key(head.action, *out);
    *out << " | " << head.presentation_version_ref << '}';
}
} // namespace subathon::server

namespace {
using namespace announcement_service_t1;

// ---- V832I-1 (C1 S7 l.212–213, C1x E13b): "Recovery drops every arrival a committed L2
// removed, so a cancelled head is never restored", on every later intake path. The rows offer
// the removed heads again in later lists, leading, in the middle and trailing, over several
// passes, beside arrivals that must stay, H3 (never seen) and H4 (a sibling action of H1's event),
// and beside H0 (shown before H1 became the head), which must stay absent.
// Sweep: build/evidence/832/impl-fix2-tests3/02-sweep.md.
//
// The expected values come from the contracts, not from a run (01-oracles.md there):
// - Only the removed submission is dropped (832.91, live-owner parity): the identity is the
//   producer's SubmissionLess, the event_ref and the RuleActionKey with its position
//   (event_announcement_producer.cpp l.76–77; rule_actions.hpp l.22), so H4 stays.
// - The removed indices are taken over the port's arrivals (C1 l.210–213).
// - A shown arrival is not restored: producer #792 (C0 l.3, l.138–139), pinned by
//   RestartDropsCurrentAndStartsProvedWaitingFromZero (event_announcement_tests.cpp l.282–296).
// - In-place restart keeps the owner and its Hold (C1 l.208–209), so K1 stays.
// - The remaining arrivals keep arrival order (event_announcement_producer.hpp l.110–111,
//   l.114–115; C0 l.60, a later arrival is "behind" the head): H2, H3, H4.
// - Stuck flag: the captured observation renders it (C0 l.50–51, l.89–95). C0 l.91–93: "A newly
//   admitted authorized head does not count as stuck merely because its start facts have yet to
//   be checked", so each capture carries a withdrawn grant for every remaining head, "a known
//   withdrawn action grant" that establishes the stuck criteria (C0 l.232–234). The flag is then
//   decided: stuck. The fixture renders H3 and H4 as "other", so the rows also compare identity.
const auto H0 = action("h0");
const auto H3 = action("h3");
const EventAnnouncementAction H4{H1.event, {"rule", "v2", "A", "2", 1}, "presentation"};
const auto H5 = action("h5");
// Fix round 4 (V832I2-2): H6 and H7 are each offered once, in a batch or restart that begins
// (H6) or ends (H7) with a removed head. Oracles: build/evidence/832/impl-fix4-tests/03-oracles.md.
const auto H6 = action("h6");
const auto H7 = action("h7");

// The exact next head of the captured observation, or nullopt.
std::optional<EventAnnouncementAction> next_head(const AnnouncementService &service) {
    const auto observed = service.read(Grant::current);
    const auto *held_view = std::get_if<HeldEventAnnouncementQueue>(&observed.view);
    if (held_view == nullptr || !held_view->next_head) {
        return std::nullopt;
    }
    return held_view->next_head->action;
}

// (a) E13b with an earlier shown arrival H0 and a second removed head H5. Recover
// [H0 shown, H1, H5, H2] with removed {1, 2} and K1. Restart in place three times: H1 and H5 in
// the middle; H1 leading (H0 omitted); H5 trailing (H2, H3, H4 omitted, so unproved and stuck,
// C0 l.133–139). Fix round 4 (V832I2-2, gaps G1 and G2): two more in place, [H1, H6] (H1
// leading) and [H7, H5] (H5 trailing); each fresh head is offered only there and is imported
// behind the waiting items (event_announcement_producer.cpp l.229). Then live admit [H5, H1].
// Oracle: the queue behind K1 is H2, H3, H4, H6, H7, then empty.
TEST_F(ServiceTest, V832I_1a_InPlaceRestartKeepsTheRecoveredRemoval) {
    recover({kept(H0, RecoveryDisposition::shown), kept(H1), kept(H5), kept(H2)}, K1, {1, 2});
    const std::array again{
        kept(H0, RecoveryDisposition::shown), kept(H1), kept(H5), kept(H2), kept(H3), kept(H4)};
    life = "fixture lifetime two";
    svc.restart(life, again);
    const std::array leading{kept(H1), kept(H5), kept(H2), kept(H3), kept(H4)};
    life = "fixture lifetime three";
    svc.restart(life, leading);
    const std::array trailing{kept(H0, RecoveryDisposition::shown), kept(H1), kept(H5)};
    life = "fixture lifetime four";
    svc.restart(life, trailing);
    const std::array fresh_leading{kept(H1), kept(H6)};
    life = "fixture lifetime five";
    svc.restart(life, fresh_leading);
    const std::array fresh_trailing{kept(H7), kept(H5)};
    life = "fixture lifetime six";
    svc.restart(life, fresh_trailing);
    const std::array removed{arrival(H5), arrival(H1)};
    svc.admit(removed);
    capture({{H2, ActionAuthority::grant_withdrawn},
             {H3, ActionAuthority::grant_withdrawn},
             {H4, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
    svc.resolve(H2, RecoveryDisposition::shown);
    capture({{H3, ActionAuthority::grant_withdrawn}, {H4, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next other stuck"));
    EXPECT_EQ(next_head(svc), std::optional{H3});
    svc.resolve(H3, RecoveryDisposition::shown);
    capture({{H4, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next other stuck"));
    EXPECT_EQ(next_head(svc), std::optional{H4});
    svc.resolve(H4, RecoveryDisposition::shown);
    capture({{H6, ActionAuthority::grant_withdrawn}, {H7, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next other stuck"));
    EXPECT_EQ(next_head(svc), std::optional{H6});
    svc.resolve(H6, RecoveryDisposition::shown);
    capture({{H7, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next other stuck"));
    EXPECT_EQ(next_head(svc), std::optional{H7});
    svc.resolve(H7, RecoveryDisposition::shown);
    capture({});
    EXPECT_EQ(seen(), held(K1));
}

// (b) E13b: recover [H1, H2] with removed {0} and K1. Live admit [H1] (only element), then
// [H3, H1, H4] (middle), then [H3, H1] (trailing). H4 is offered only after H1, so a filter that
// stops at a removed arrival loses it (d7a). Re-offering the admitted H3 adds nothing: a retry
// creates no new occurrence, producer #792 (C0 l.3), pinned by
// RetriesAndConflictsCannotCreateNewOccurrence (event_announcement_tests.cpp l.186–212); for a
// waiting H3, by the producer's submission check (event_announcement_producer.cpp l.94, l.104).
// Fix round 4 (V832I2-2, gaps G3 and G4): then [H1, H6] (leading) and [H7, H1] (trailing); each
// fresh head is offered only there and admitted in batch order (l.105). Oracle: as (a), H2, H3,
// H4, H6, H7, then empty.
TEST_F(ServiceTest, V832I_1b_LiveAdmitDoesNotRestoreTheRecoveredRemoval) {
    recover({kept(H1), kept(H2)}, K1, {0});
    admit(H1);
    const std::array middle{arrival(H3), arrival(H1), arrival(H4)};
    svc.admit(middle);
    const std::array trailing{arrival(H3), arrival(H1)};
    svc.admit(trailing);
    const std::array leading{arrival(H1), arrival(H6)};
    svc.admit(leading);
    const std::array fresh_trailing{arrival(H7), arrival(H1)};
    svc.admit(fresh_trailing);
    capture({{H2, ActionAuthority::grant_withdrawn},
             {H3, ActionAuthority::grant_withdrawn},
             {H4, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
    svc.resolve(H2, RecoveryDisposition::shown);
    capture({{H3, ActionAuthority::grant_withdrawn}, {H4, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next other stuck"));
    EXPECT_EQ(next_head(svc), std::optional{H3});
    svc.resolve(H3, RecoveryDisposition::shown);
    capture({{H4, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next other stuck"));
    EXPECT_EQ(next_head(svc), std::optional{H4});
    svc.resolve(H4, RecoveryDisposition::shown);
    capture({{H6, ActionAuthority::grant_withdrawn}, {H7, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next other stuck"));
    EXPECT_EQ(next_head(svc), std::optional{H6});
    svc.resolve(H6, RecoveryDisposition::shown);
    capture({{H7, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next other stuck"));
    EXPECT_EQ(next_head(svc), std::optional{H7});
    svc.resolve(H7, RecoveryDisposition::shown);
    capture({});
    EXPECT_EQ(seen(), held(K1));
}

// ---- Fix round 3 (advisor 832.91; oracles: build/evidence/832/impl-fix3-tests/01-oracles.md).
// R832IF2-1, live-owner parity (832.85 (a)): a recovered owner refuses what a live owner that
// cancelled H1 refuses. The producer's submission identity is SubmissionLess, the event_ref plus
// the RuleActionKey (event_announcement_producer.cpp l.72–80); admit skips a known submission
// (l.94) and restart imports none (l.224), and a cancel keeps H1 a submission. So a re-delivery
// of the removed H1 that differs only in presentation version (1a) or only in lineage (1b) adds
// nothing (C1 l.212–213). Each row offers it in an in-place restart first (C1 l.208–209: K1
// stays), then as a live admit. Oracle: H2, then empty, after each path.
const EventAnnouncementAction H1_other_version{H1.event, H1.action, "presentation-2"};
const EventAnnouncementAction H1_other_lineage{
    {"h1", "parent", "root", H2.action}, H1.action, "presentation"};

TEST_F(ServiceTest, R832IF2_1a_RedeliveryWithAnotherPresentationVersionStaysRemoved) {
    recover({kept(H1), kept(H2)}, K1, {0});
    life = "fixture lifetime two";
    const std::array again{kept(H1_other_version), kept(H2)};
    svc.restart(life, again);
    capture({{H2, ActionAuthority::grant_withdrawn},
             {H1_other_version, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
    svc.resolve(H2, RecoveryDisposition::shown);
    capture({{H1_other_version, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1));
    admit(H1_other_version);
    capture({{H1_other_version, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1));
}

TEST_F(ServiceTest, R832IF2_1b_RedeliveryWithAnotherLineageStaysRemoved) {
    recover({kept(H1), kept(H2)}, K1, {0});
    life = "fixture lifetime two";
    const std::array again{kept(H1_other_lineage), kept(H2)};
    svc.restart(life, again);
    capture({{H2, ActionAuthority::grant_withdrawn},
             {H1_other_lineage, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
    svc.resolve(H2, RecoveryDisposition::shown);
    capture({{H1_other_lineage, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1));
    admit(H1_other_lineage);
    capture({{H1_other_lineage, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1));
}

// R832IF2-3 (re-check probe Y1, byte for byte; kills n4): a recovery whose last cancel was
// continue_queue has removed heads but no Hold (C1 l.235, l.226–227). The removal still filters a
// later live admit (C1 l.212–213; a live owner keeps H1 a submission, 832.85 (a)). Without a Hold
// the view is "stuck H2", then "no stuck" (C0 l.232–234: the withdrawn grant makes it stuck).
TEST_F(ServiceTest, R832IF2_3_RemovalWithoutAHoldStillFilters) {
    recover({kept(H1), kept(H2)}, std::nullopt, {0});
    admit(H1);
    capture({{H2, ActionAuthority::grant_withdrawn}, {H1, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), std::string{owner_ref} + ": stuck H2");
    svc.resolve(H2, RecoveryDisposition::shown);
    capture({{H1, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), std::string{owner_ref} + ": no stuck");
}

// R832IF2-2 (re-check probe Y2, byte for byte; kills n3): an arrival buffered during a unit's S5
// owner fence is admitted after the unit (C1 l.141–144) through the same removal filter. The
// cancel names H3, which is not the head, so its preview is not applied and no S6 fence follows.
// Oracle: as without the admit, H2, then empty.
TEST_F(ServiceTest, R832IF2_2_BufferedAdmitIsFiltered) {
    recover({kept(H1), kept(H2)}, K1, {0});
    cancel("O9", {.before_completion = [this] { admit(H1); }}, {H3});
    ASSERT_EQ(replies.size(), 1u);
    capture({{H2, ActionAuthority::grant_withdrawn}, {H1, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
    svc.resolve(H2, RecoveryDisposition::shown);
    capture({{H1, ActionAuthority::grant_withdrawn}});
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

// ---- Fix round 4, V832I2-1 (C1 l.212–219; 832.85 (c); oracles:
// build/evidence/832/impl-fix4-tests/03-oracles.md): a fault inside the recovery completion. The
// writer contains it (sqlite_writer.cpp l.704–711), so what the completion published before the
// fault stays. Recover [H1, H5, H2] with removed {0, 1} and K1. A clean run counts the N
// allocations made while the store runs the completion (its copy of the read included, fixture
// l.142); each run k = 1..N fails the k-th, on a fresh owner, for each intake path. Oracle: the
// owner stays fenced, so a Cancel is Unavailable at S3 step 4 with no lookup (as V832I-3), and the
// producer's queue is empty (fault before adoption) or exactly [H2]: no removed head, and not the
// fresh H3 of the dropped intake. The run k = N+1 counts N again and is ready with both removals
// installed: the queue is H2, H3.
class RecoveryFault final : public FaultTest {
  public:
    enum class Intake { admit, restart };
    void TestBody() override {}

    // Fails the nth allocation (0: none); returns the allocations counted while the store ran the
    // recovery completion.
    std::size_t recover_failing(std::size_t nth) {
        arrivals.value = std::vector{kept(H1), kept(H5), kept(H2)};
        store.recoveries.emplace_back(WorkAdmission::admitted, RecoveredState{K1, {0, 1}});
        svc.recover(life);
        counted = 0;
        fail_at = nth;
        counting = true;
        try {
            store.drain();
        } catch (...) { // as the writer's complete()
        }
        counting = false;
        return counted;
    }
    // Offers both removed heads and the fresh H3 on one intake path.
    void offer(Intake intake) {
        if (intake == Intake::admit) {
            const std::array batch{arrival(H1), arrival(H5), arrival(H3)};
            svc.admit(batch);
            return;
        }
        const std::array list{kept(H1), kept(H5), kept(H2), kept(H3)};
        life = "fixture lifetime two";
        svc.restart(life, list);
    }
    // The producer's whole queue, read past the service: the front head under the Hold (or a
    // stuck head), resolved as shown, until no head is left.
    std::vector<EventAnnouncementAction> queue() {
        std::vector<EventAnnouncementAction> heads;
        while (heads.size() < 8) {
            const auto view = producer.management(Disclosure::allowed);
            const auto *held_view = std::get_if<HeldEventAnnouncementQueue>(&view);
            const auto *stuck = std::get_if<StuckEventAnnouncement>(&view);
            if (held_view != nullptr && held_view->next_head) {
                heads.push_back(held_view->next_head->action);
            } else if (stuck != nullptr) {
                heads.push_back(stuck->head);
            } else {
                break;
            }
            producer.resolve(heads.back(), RecoveryDisposition::shown);
        }
        return heads;
    }
    void expect_fenced_after(Intake intake) {
        offer(intake);
        cancel("O9", {.stage = "result O9"}, {H1, Choice::continue_queue});
        expect_reply(Out::unavailable);
        EXPECT_TRUE(store.lookups.empty());
        expect_fenced();
        // Empty if the fault came before adoption, else the recovered remaining H2 alone.
        const auto left = queue();
        if (!left.empty()) {
            EXPECT_EQ(left, std::vector{H2});
        }
    }
    void expect_ready_after(Intake intake) {
        offer(intake);
        capture({{H2, ActionAuthority::grant_withdrawn}, {H3, ActionAuthority::grant_withdrawn}});
        EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
        EXPECT_EQ(queue(), (std::vector{H2, H3}));
    }
};

TEST_F(FaultTest, V832I2_1_FaultInTheRecoveryCompletionKeepsTheOwnerFenced) {
    const auto n = RecoveryFault{}.recover_failing(0);
    ASSERT_GE(n, 1u);
    RecordProperty("recovery_completion_allocations", static_cast<int>(n));
    for (const auto intake : {RecoveryFault::Intake::admit, RecoveryFault::Intake::restart}) {
        for (std::size_t nth = 1; nth <= n; ++nth) {
            SCOPED_TRACE(testing::Message()
                         << (intake == RecoveryFault::Intake::admit ? "admit" : "restart")
                         << ", fault at allocation " << nth << " of " << n);
            RecoveryFault run;
            EXPECT_GE(run.recover_failing(nth), nth);
            run.expect_fenced_after(intake);
        }
        RecoveryFault run;
        EXPECT_EQ(run.recover_failing(n + 1), n);
        run.expect_ready_after(intake);
    }
}

} // namespace
