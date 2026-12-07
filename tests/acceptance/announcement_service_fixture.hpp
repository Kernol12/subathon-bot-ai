// SPDX-License-Identifier: GPL-3.0-or-later
// #832 T1 (advisor 832.53, 832.61): AnnouncementService behaviour above the storage port. The
// store and the retained arrivals are scripted ports: they record each call and return the
// outcome each case scripts. They implement no C1 storage effect. Producer and
// AnnouncementManagement are the real components. Shared by the T1a and T1b suites.
#pragma once

#include "event_announcement_service.hpp"

#include <array>
#include <deque>
#include <gtest/gtest.h>
#include <stdexcept>

namespace announcement_service_t1 {
using namespace subathon::server;
using namespace subathon::server::event_announcement_owner;
using namespace std::chrono_literals;
using Grant = CommandAuthority;
using Out = DurableManagementOutcome;
using Choice = EventAnnouncementAfterCancel;
using Reads = std::vector<std::vector<EventAnnouncementAction>>;

inline EventAnnouncementAction action(std::string event) {
    return {
        {event, std::nullopt, event, std::nullopt}, {"rule", "v2", "A", "2", 0}, "presentation"};
}
inline const auto H1 = action("h1");
inline const auto H2 = action("h2");
constexpr auto owner_ref = "fixture owner observation";
constexpr auto first_life = "fixture lifetime zero";
constexpr auto next_life = "fixture lifetime one";
constexpr auto K1 = "fixture hold K1";
constexpr auto bad_choice = static_cast<Choice>(99);

inline RetainedAnnouncement kept(const EventAnnouncementAction &head,
                                 RecoveryDisposition shown = RecoveryDisposition::never_shown) {
    return {head, 100ms, shown};
}
inline Admission arrival(const EventAnnouncementAction &head) {
    return {head, AuthoredVersion{head.presentation_version_ref, 100ms}, Cause::event_announcement,
            ApplicationCompletion::committed, ActionAuthority::current};
}
// "JournalUsed with the scripted match, a retained decision, and retained bytes when exact".
inline JournalLookup used(JournalMatch match) {
    return JournalUsed{"fixture retained decision", match,
                       match == JournalMatch::exact
                           ? std::optional<std::string>{"fixture result O1"}
                           : std::nullopt};
}

// Whole-token renderings: every action, Hold reference and owner reference is compared exactly.
inline std::string name(const EventAnnouncementAction &head) {
    return head == H1 ? "H1" : head == H2 ? "H2" : "other";
}
inline std::string describe(const EventAnnouncementManagement &view) {
    if (const auto *stuck = std::get_if<StuckEventAnnouncement>(&view)) {
        return "stuck " + name(stuck->head);
    }
    if (const auto *held = std::get_if<HeldEventAnnouncementQueue>(&view)) {
        const auto &next = held->next_head;
        return "held " + held->hold_ref +
               (next ? " next " + name(next->action) + (next->stuck ? " stuck" : " ready")
                     : " empty");
    }
    if (std::holds_alternative<NoStuckEventAnnouncement>(view)) {
        return "no stuck";
    }
    return std::holds_alternative<EventAnnouncementUnavailable>(view) ? "unavailable"
                                                                      : "undisclosed";
}
inline std::string describe(const JournalIntent &intent) {
    if (const auto *cancel = std::get_if<CancelStuckEventAnnouncement>(&intent.command)) {
        return intent.observed_owner + " cancel " + name(cancel->expected_head) +
               (cancel->after_cancel == Choice::hold ? " hold" : " continue");
    }
    const auto &resume = std::get<ResumeEventAnnouncementQueue>(intent.command);
    return intent.observed_owner + " resume " + resume.expected_hold_ref +
           (resume.expected_next_head ? " next " + name(*resume.expected_next_head) : " empty");
}

// One scripted run_unit attempt: the lookup answer (nullopt throws), the staged result bytes
// (nullopt throws), the completion, the admission, whether the body runs, and a hook that runs
// between body and completion.
struct Unit {
    std::optional<JournalLookup> lookup{JournalUnused{}};
    std::optional<std::string> stage{};
    UnitOutcome end{UnitOutcome::committed};
    WorkAdmission admission{WorkAdmission::admitted};
    bool body{true};
    std::function<void()> before_completion{};
};

// The scripted storage port (advisor 832.53). Admitted work waits in FIFO order until the test
// runs it, so a test can hold an admitted body or queue a second unit behind the first.
class ScriptedStore final : public AnnouncementStore, public AnnouncementUnitSession {
  public:
    std::deque<Unit> units;
    std::deque<std::pair<WorkAdmission, RecoveryRead>> recoveries;
    std::vector<std::pair<std::string, JournalIntent>> lookups;
    std::vector<AppliedUnit> staged;
    Reads recovery_reads;
    int submitted{0};

    WorkAdmission run_unit(UnitBody body, std::function<void(UnitResult)> done) override {
        ++submitted;
        if (units.empty()) {
            ADD_FAILURE() << "unscripted unit";
            return WorkAdmission::rejected;
        }
        auto unit = units.front();
        units.pop_front();
        if (unit.admission == WorkAdmission::admitted) {
            pending_.emplace_back([this, unit, body, done] {
                active_ = unit;
                std::optional<DurableManagementResult> value;
                if (unit.body) {
                    try {
                        value = body(*this);
                    } catch (...) {
                        value.reset();
                    }
                }
                if (unit.before_completion) {
                    unit.before_completion();
                }
                done({unit.end, unit.end == UnitOutcome::committed ? value : std::nullopt});
            });
        }
        return unit.admission;
    }
    WorkAdmission read_recovery(std::vector<EventAnnouncementAction> arrivals,
                                std::function<void(RecoveryRead)> done) override {
        recovery_reads.push_back(std::move(arrivals));
        if (recoveries.empty()) {
            ADD_FAILURE() << "unscripted recovery read";
            return WorkAdmission::rejected;
        }
        const auto [admission, read] = recoveries.front();
        recoveries.pop_front();
        if (admission == WorkAdmission::admitted) {
            pending_.emplace_back([read, done] { done(read); });
        }
        return admission;
    }
    JournalLookup lookup(std::string_view operation, const JournalIntent &intent) override {
        lookups.emplace_back(std::string{operation}, intent);
        if (!active_.lookup) {
            throw std::runtime_error("fixture journal read failure");
        }
        return *active_.lookup;
    }
    std::string stage(const AppliedUnit &unit) override {
        staged.push_back(unit);
        if (!active_.stage) {
            throw std::runtime_error("fixture staging failure");
        }
        return *active_.stage;
    }
    void drain() {
        while (!pending_.empty()) {
            auto next = std::move(pending_.front());
            pending_.pop_front();
            next();
        }
    }

  private:
    std::deque<std::function<void()>> pending_;
    Unit active_;
};

class ScriptedArrivals final : public RetainedArrivals {
  public:
    std::optional<std::vector<RetainedAnnouncement>> value;
    std::optional<std::vector<RetainedAnnouncement>> retained() override { return value; }
};

// The #294 inputs of one command (synthetic, advisor 832.4) and its request fields.
struct Knobs {
    bool admitted{true};
    Grant command{Grant::current};
    Grant disclosure{Grant::current};
    bool discloses{true};
    std::string echo{owner_ref};
    std::vector<StartFact> facts{{H1, ActionAuthority::grant_withdrawn}};
    std::optional<std::chrono::milliseconds> elapsed{};
    bool resume{false};
    EventAnnouncementAction head{H1};
    Choice choice{Choice::hold};
    std::string hold{K1};
    std::optional<EventAnnouncementAction> next{H1};
};

class ServiceTest : public testing::Test {
  protected:
    Producer producer{first_life};
    AnnouncementManagement management{producer, owner_ref};
    ScriptedStore store;
    ScriptedArrivals arrivals;
    AnnouncementService svc{producer, management, store, arrivals};
    std::string life{next_life};
    Knobs k;
    int turns{0};
    std::vector<std::string> asked;
    std::vector<DurableManagementResult> replies;

    // An authenticated S7 recovery (C1 l.210–246) with the given arrivals and stored Hold.
    void recover(std::vector<RetainedAnnouncement> retained, std::optional<std::string> hold = {},
                 std::vector<std::size_t> removed = {}) {
        arrivals.value = std::move(retained);
        store.recoveries.emplace_back(WorkAdmission::admitted,
                                      RecoveredState{std::move(hold), std::move(removed)});
        svc.recover(life);
        store.drain();
    }
    void capture(std::vector<StartFact> facts, std::optional<std::chrono::milliseconds> at = {}) {
        svc.advance_and_capture({{life, at}, facts});
    }
    void admit(const EventAnnouncementAction &head) {
        const auto one = arrival(head);
        svc.admit(std::span{&one, 1});
    }
    // The fake current_turn: counts its calls and reads the knobs when the body calls it.
    std::function<DurableManagementTurn()> turn() {
        return [this] {
            ++turns;
            return DurableManagementTurn{
                {k.admitted, k.command, k.disclosure, {{life, k.elapsed}, k.facts}},
                "fixture actor",
                "fixture decision",
                [this](std::string_view decision) {
                    asked.emplace_back(decision);
                    return k.discloses;
                }};
        };
    }
    std::function<void(DurableManagementResult)> reply() {
        return [this](DurableManagementResult result) { replies.push_back(std::move(result)); };
    }
    void cancel(std::string op, Unit unit, CancelStuckEventAnnouncement request = {H1},
                bool run = true) {
        store.units.push_back(std::move(unit));
        svc.cancel(std::move(op), k.echo, std::move(request), turn(), reply());
        if (run) {
            store.drain();
        }
    }
    void resume(std::string op, Unit unit, ResumeEventAnnouncementQueue request, bool run = true) {
        store.units.push_back(std::move(unit));
        svc.resume(std::move(op), k.echo, std::move(request), turn(), reply());
        if (run) {
            store.drain();
        }
    }
    void expect_reply(Out outcome, std::optional<std::string> bytes = {}) {
        ASSERT_EQ(replies.size(), 1u);
        EXPECT_EQ(replies[0].outcome, outcome);
        EXPECT_EQ(replies[0].retained_result, bytes);
        replies.clear();
    }
    void expect_staged(std::size_t index, std::string op, std::string intent, HoldResult result) {
        ASSERT_GT(store.staged.size(), index);
        const auto &unit = store.staged[index];
        EXPECT_EQ(unit.operation, op);
        EXPECT_EQ(describe(unit.intent), intent);
        EXPECT_EQ(unit.actor, "fixture actor");
        EXPECT_EQ(unit.decision, "fixture decision");
        EXPECT_EQ(unit.hold_result, result);
    }
    std::string seen(Grant disclosure = Grant::current) const {
        const auto observed = svc.read(disclosure);
        return observed.owner_reference + ": " + describe(observed.view);
    }
    std::string state() const { return describe(producer.management(Disclosure::allowed)); }
    std::string playing(std::chrono::milliseconds at) const {
        const auto now = producer.current({life, at}, Disclosure::allowed);
        const auto *active = std::get_if<ActiveEventAnnouncement>(&now);
        return active ? name(active->occurrence.source) : "none";
    }
    static std::string held(const std::string &hold, std::string_view rest = "empty") {
        return std::string{owner_ref} + ": held " + hold + " " + std::string{rest};
    }
    // S6 fence (E06 fix text, V832C3B-5): denied or unestablished disclosure is Undisclosed before
    // the fence; an authorized read is Unavailable; a qualified advance starts no startable head.
    void expect_fenced() {
        EXPECT_EQ(seen(Grant::withdrawn), ": undisclosed");
        EXPECT_EQ(seen(Grant::unavailable), ": undisclosed");
        EXPECT_EQ(seen(), ": unavailable");
        capture({{H1, ActionAuthority::current}, {H2, ActionAuthority::current}}, 10ms);
        EXPECT_EQ(playing(10ms), "none");
    }
};

} // namespace announcement_service_t1
