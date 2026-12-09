// SPDX-License-Identifier: GPL-3.0-or-later
// #832: the durable management owner above the storage port (C1 S3–S7). The C3 header
// event_announcement_service.hpp declares it and cites the contract lines; comments here name
// only the step a block implements. C0 is event-announcement-management-v1.md and C1
// event-announcement-storage-v1.md under docs/contracts.
#include "event_announcement_service.hpp"

#include <algorithm>
#include <list>
#include <tuple>
#include <type_traits>
#include <utility>

namespace subathon::server::event_announcement_owner {
namespace {

using Command = std::variant<CancelStuckEventAnnouncement, ResumeEventAnnouncementQueue>;
using Outcome = DurableManagementOutcome;

DurableManagementResult refusal(Outcome outcome) { return {outcome, std::nullopt}; }

// An owned copy of an OwnerTurn, so that a deferred or completing call sees the turn's facts
// after the caller's storage is gone.
struct OwnedTurn {
    std::string lifetime;
    std::optional<std::chrono::milliseconds> sample;
    std::vector<StartFact> facts;

    explicit OwnedTurn(OwnerTurn turn)
        : lifetime(turn.clock.lifetime), sample(turn.clock.elapsed_sample),
          facts(turn.start_facts.begin(), turn.start_facts.end()) {}
    [[nodiscard]] OwnerTurn view() const { return {{lifetime, sample}, facts}; }
};

// An owned copy of a checked admission: the turn, authority and start facts of S3 steps 1–2
// that the preview and the checked completion both use (C1 S5).
struct OwnedAdmission {
    bool owner_admitted;
    CommandAuthority command;
    CommandAuthority disclosure;
    OwnedTurn turn;

    explicit OwnedAdmission(const CheckedManagementTurn &checked)
        : owner_admitted(checked.owner_admitted), command(checked.command),
          disclosure(checked.disclosure), turn(checked.turn) {}
    [[nodiscard]] CheckedManagementTurn view() const {
        return {owner_admitted, command, disclosure, turn.view()};
    }
};

// Owned arrivals for a deferred admit. The list keeps each version reference at a stable
// address for the views in items.
struct OwnedArrivals {
    std::list<std::string> version_refs;
    std::vector<Admission> items;

    explicit OwnedArrivals(std::span<const Admission> arrivals) {
        for (auto arrival : arrivals) {
            if (arrival.version) {
                arrival.version->version_ref =
                    version_refs.emplace_back(arrival.version->version_ref);
            }
            items.push_back(std::move(arrival));
        }
    }
};

// S3 step 3: the closed shape the checked component refuses (C0 l.56–60).
bool well_formed(std::string_view observed_owner, const Command &command) {
    if (observed_owner.empty()) {
        return false;
    }
    if (const auto *cancel = std::get_if<CancelStuckEventAnnouncement>(&command)) {
        return cancel->after_cancel == EventAnnouncementAfterCancel::hold ||
               cancel->after_cancel == EventAnnouncementAfterCancel::continue_queue;
    }
    return !std::get<ResumeEventAnnouncementQueue>(command).expected_hold_ref.empty();
}

std::optional<std::string> current_hold(const Producer &producer) {
    const auto view = producer.management(Disclosure::allowed);
    if (const auto *held = std::get_if<HeldEventAnnouncementQueue>(&view)) {
        return held->hold_ref;
    }
    return std::nullopt;
}

// Whether the producer's current lifetime is lifetime. A producer with an active window and no
// sample also reads as not owning it, which only makes recovery fail closed.
bool owns(const Producer &producer, std::string_view lifetime) {
    return std::holds_alternative<NoCurrentEventAnnouncement>(
        producer.current({lifetime, std::nullopt}, Disclosure::allowed));
}

// The preview one unit body recorded on the owner (C1 S5 "Owner fence"), for its completion.
struct Recorded {
    std::string observed_owner;
    Command command;
    OwnedAdmission admission;
    ManagementPreview preview;
};

} // namespace

// The service's state. Only the service owns it (state_). A unit body, completion or recovery
// completion that the store runs later holds a weak_ptr and locks it only for its own work: a
// completion releases its lock before it replies, and recover locks again after retained().
// So a reply or a port callback may destroy the service, and nothing keeps the state alive
// after the service once that work returns.
// If the service is gone, a body returns Unavailable without staging, and a completion makes no
// producer call and runs its reply once, with Unavailable and no success payload (C1 l.72,
// l.112). Deferred owner operations live inside the state and die with it.
struct AnnouncementService::State {
    // awaiting_recovery: no recovery tried yet. fenced: S7 not yet authenticated or failed, an
    // S5 mismatch, or the S6 fence; only a new owner after a process restart leaves it.
    enum class Phase { awaiting_recovery, fenced, ready };

    Producer &producer;
    AnnouncementManagement &management;
    AnnouncementStore &store;
    RetainedArrivals &arrivals;
    Phase phase{Phase::awaiting_recovery};
    // True from a body's preview until that unit's completion (C1 S5 "Owner fence").
    bool previewing{false};
    // Owner operations that arrived during the S5 fence, in order.
    std::vector<std::function<void()>> deferred;
    // The arrivals an authenticated recovery proved removed (C1 l.212–213); never re-admitted.
    // Kept for the life of this state: no capture, resolve, admit or restart clears or trims it.
    // The recovery completion installs it whole, by a non-throwing swap, just before ready.
    std::vector<EventAnnouncementAction> removed;

    // The producer's submission identity (SubmissionLess, event_announcement_producer.cpp
    // l.72–80): exactly these six fields. Presentation and the rest of the lineage are not
    // part of it (advisor 832.91, live-owner parity).
    [[nodiscard]] static bool same_submission(const EventAnnouncementAction &left,
                                              const EventAnnouncementAction &right) {
        const auto key = [](const EventAnnouncementAction &entry) {
            const auto &action = entry.action;
            return std::tie(entry.event.event_ref, action.rule_ref, action.rule_version,
                            action.action_ref, action.action_version, action.position);
        };
        return key(left) == key(right);
    }

    // The one removal filter of both intake paths, the live admit and the in-place restart.
    // It drops every row that is the same submission as an entry of removed and keeps every
    // other row in order; a match is skipped, never a stop.
    template <typename Row>
    [[nodiscard]] std::vector<Row> unremoved(const std::vector<Row> &rows) const {
        std::vector<Row> kept;
        for (const auto &row : rows) {
            if (std::ranges::none_of(removed, [&](const EventAnnouncementAction &gone) {
                    return same_submission(gone, row.action);
                })) {
                kept.push_back(row);
            }
        }
        return kept;
    }

    [[nodiscard]] bool ready() const { return phase == Phase::ready; }

    // Runs op now, or after the unit that holds the S5 fence; drops it while fenced.
    void owner_operation(std::function<void()> op) {
        if (!ready()) {
            return;
        }
        if (previewing) {
            deferred.push_back(std::move(op));
            return;
        }
        op();
    }

    void end_fence() {
        previewing = false;
        auto pending = std::exchange(deferred, {});
        for (auto &op : pending) {
            owner_operation(std::move(op));
        }
    }

    // S5 checked completion: the checked call with the preview's inputs must reproduce the
    // preview's outcome and Hold, else Mismatch fences this owner.
    bool apply(const Recorded &recorded) {
        const auto outcome = std::visit(
            [&](const auto &request) {
                if constexpr (std::is_same_v<std::decay_t<decltype(request)>,
                                             CancelStuckEventAnnouncement>) {
                    return management.cancel(recorded.observed_owner, request,
                                             recorded.admission.view());
                } else {
                    return management.resume(recorded.observed_owner, request,
                                             recorded.admission.view());
                }
            },
            recorded.command);
        if (outcome == CheckedManagementOutcome::applied &&
            current_hold(producer) == recorded.preview.hold_after) {
            return true;
        }
        phase = Phase::fenced;
        return false;
    }

    // S3 steps 1–7 inside the unit body. record receives the preview when step 6 runs.
    DurableManagementResult body(AnnouncementUnitSession &session, const std::string &operation,
                                 const std::string &observed_owner, const Command &command,
                                 const std::function<DurableManagementTurn()> &current_turn,
                                 std::optional<Recorded> &record) {
        const auto turn = current_turn();
        const auto &checked = turn.checked;
        if (!checked.owner_admitted) { // step 1
            return refusal(Outcome::unavailable);
        }
        if (checked.command == CommandAuthority::unavailable || // step 2
            checked.disclosure == CommandAuthority::unavailable) {
            return refusal(Outcome::unavailable);
        }
        if (checked.command != CommandAuthority::current ||
            checked.disclosure != CommandAuthority::current) {
            return refusal(Outcome::denied);
        }
        if (!well_formed(observed_owner, command)) { // step 3
            return refusal(Outcome::invalid_input);
        }
        // Step 4. Another unit's open preview also fails closed: its body cannot wait.
        if (!ready() || previewing) {
            return refusal(Outcome::unavailable);
        }

        const JournalIntent intent{observed_owner, command}; // step 5
        const auto lookup = session.lookup(operation, intent);
        if (std::holds_alternative<JournalUnreadable>(lookup)) {
            return refusal(Outcome::unavailable);
        }
        if (const auto *used = std::get_if<JournalUsed>(&lookup)) {
            if (!turn.discloses_retained || !turn.discloses_retained(used->decision)) {
                return refusal(Outcome::denied);
            }
            switch (used->match) {
            case JournalMatch::changed:
                return refusal(Outcome::conflict);
            case JournalMatch::exact:
                if (used->retained_result) {
                    return {Outcome::replay, used->retained_result};
                }
                return refusal(Outcome::unavailable);
            case JournalMatch::bounds_unproved:
            case JournalMatch::exact_unproved:
                break;
            }
            return refusal(Outcome::unavailable);
        }

        OwnedAdmission admission{checked}; // step 6
        const auto *cancel = std::get_if<CancelStuckEventAnnouncement>(&command);
        const auto preview =
            cancel ? management.preview_cancel(observed_owner, *cancel, admission.view())
                   : management.preview_resume(observed_owner,
                                               std::get<ResumeEventAnnouncementQueue>(command),
                                               admission.view());
        record.emplace(Recorded{observed_owner, command, std::move(admission), preview});
        previewing = true;
        switch (preview.outcome) {
        case CheckedManagementOutcome::applied:
            break;
        case CheckedManagementOutcome::stale:
            return refusal(Outcome::stale);
        case CheckedManagementOutcome::refused: // unreachable after steps 2–3; fail closed
        case CheckedManagementOutcome::unavailable:
            return refusal(Outcome::unavailable);
        }

        auto hold_result = HoldResult::cleared; // step 7
        if (cancel && cancel->after_cancel == EventAnnouncementAfterCancel::hold) {
            hold_result = current_hold(producer) == preview.hold_after ? HoldResult::kept
                                                                       : HoldResult::issued;
        }
        auto result = session.stage(
            {operation, intent, turn.actor, turn.decision, hold_result, preview.hold_after});
        return {Outcome::applied, std::move(result)};
    }

    // Step 8 and C1 S5–S6 on the completion's owner turn.
    DurableManagementResult complete(const std::optional<Recorded> &record, UnitResult unit) {
        const bool applied_preview =
            record && record->preview.outcome == CheckedManagementOutcome::applied;
        switch (unit.outcome) {
        case UnitOutcome::known_rollback:
            return refusal(Outcome::unavailable);
        case UnitOutcome::outcome_unknown:
            phase = Phase::fenced;
            return refusal(Outcome::unavailable);
        case UnitOutcome::committed:
            if (unit.value) {
                if (unit.value->outcome != Outcome::applied) {
                    return std::move(*unit.value);
                }
                if (!applied_preview) { // an applied value without its preview: fail closed
                    phase = Phase::fenced;
                    return refusal(Outcome::unavailable);
                }
                return apply(*record) ? std::move(*unit.value) : refusal(Outcome::unavailable);
            }
            break;
        case UnitOutcome::committed_with_error:
            break;
        }
        // Committed with an error: applied only for an applied preview, never published.
        if (applied_preview) {
            (void)apply(*record);
        }
        return refusal(Outcome::unavailable);
    }

    // complete and the fence drain. A fault leaves the producer unproved: fence, drop the
    // buffered work and reply Unavailable.
    DurableManagementResult finish(const std::optional<Recorded> &record, UnitResult unit) {
        try {
            auto result = complete(record, std::move(unit));
            if (record) {
                end_fence();
            }
            return result;
        } catch (...) {
            phase = Phase::fenced;
            previewing = false;
            deferred.clear();
            return refusal(Outcome::unavailable);
        }
    }

    // this may be destroyed by reply; nothing here touches it after run_unit returns.
    void run(const std::weak_ptr<State> &weak, std::string operation, std::string observed_owner,
             Command command, std::function<DurableManagementTurn()> current_turn,
             std::function<void(DurableManagementResult)> reply) {
        auto record = std::make_shared<std::optional<Recorded>>();
        auto body_fn = [weak, record, operation = std::move(operation),
                        observed_owner = std::move(observed_owner), command = std::move(command),
                        current_turn = std::move(current_turn)](AnnouncementUnitSession &session) {
            const auto state = weak.lock();
            if (!state) {
                return refusal(Outcome::unavailable);
            }
            return state->body(session, operation, observed_owner, command, current_turn, *record);
        };
        auto completion = [weak, record, reply](UnitResult unit) {
            auto result = [&] {
                const auto state = weak.lock();
                return state ? state->finish(*record, std::move(unit))
                             : refusal(Outcome::unavailable);
            }(); // the temporary owner ends here, before reply
            reply(std::move(result));
        };
        if (store.run_unit(std::move(body_fn), std::move(completion)) == WorkAdmission::rejected) {
            reply(refusal(Outcome::unavailable));
        }
    }
};

AnnouncementService::AnnouncementService(Producer &producer, AnnouncementManagement &management,
                                         AnnouncementStore &store, RetainedArrivals &arrivals)
    : state_(std::make_shared<State>(producer, management, store, arrivals)) {}

void AnnouncementService::cancel(std::string operation, std::string observed_owner,
                                 CancelStuckEventAnnouncement request,
                                 std::function<DurableManagementTurn()> current_turn,
                                 std::function<void(DurableManagementResult)> reply) {
    state_->run(state_, std::move(operation), std::move(observed_owner), std::move(request),
                std::move(current_turn), std::move(reply));
}

void AnnouncementService::resume(std::string operation, std::string observed_owner,
                                 ResumeEventAnnouncementQueue request,
                                 std::function<DurableManagementTurn()> current_turn,
                                 std::function<void(DurableManagementResult)> reply) {
    state_->run(state_, std::move(operation), std::move(observed_owner), std::move(request),
                std::move(current_turn), std::move(reply));
}

ObservedAnnouncementManagement AnnouncementService::read(CommandAuthority disclosure) const {
    if (disclosure != CommandAuthority::current) {
        return {{}, EventAnnouncementUndisclosed{}};
    }
    if (!state_->ready()) {
        return {{}, EventAnnouncementUnavailable{}};
    }
    return state_->management.read(disclosure);
}

void AnnouncementService::recover(std::string new_lifetime) {
    auto &state = *state_;
    if (state.phase != State::Phase::awaiting_recovery) {
        return;
    }
    state.phase = State::Phase::fenced; // until the read authenticates
    const std::weak_ptr<State> weak = state_;
    auto retained = state.arrivals.retained();
    const auto alive = weak.lock(); // retained() may have destroyed this service
    if (!alive || !retained) {
        return;
    }
    std::vector<EventAnnouncementAction> actions;
    actions.reserve(retained->size());
    for (const auto &row : *retained) {
        actions.push_back(row.action);
    }
    // A rejected read leaves the owner fenced: unauthenticated.
    (void)alive->store.read_recovery(
        std::move(actions), [weak, retained = std::move(*retained),
                             lifetime = std::move(new_lifetime)](RecoveryRead read) {
            const auto owner = weak.lock();
            const auto *recovered = std::get_if<RecoveredState>(&read);
            if (!owner || !recovered || owns(owner->producer, lifetime)) {
                return;
            }
            std::vector<bool> removed(retained.size(), false);
            for (const auto index : recovered->removed) {
                if (index >= retained.size()) {
                    return;
                }
                removed[index] = true;
            }
            // Both lists are built before the restart: after adoption nothing can fail, so the
            // owner is ready only with every removal installed (V832I2-1).
            std::vector<RetainedAnnouncement> remaining;
            std::vector<EventAnnouncementAction> gone;
            for (std::size_t index = 0; index < retained.size(); ++index) {
                if (removed[index]) {
                    gone.push_back(retained[index].action);
                } else {
                    remaining.push_back(retained[index]);
                }
            }
            owner->producer.restart(lifetime, remaining, recovered->hold);
            // A refused restart (an empty or former lifetime) adopted nothing.
            if (owns(owner->producer, lifetime)) {
                owner->removed.swap(gone);
                owner->phase = State::Phase::ready;
            }
        });
}

void AnnouncementService::admit(std::span<const Admission> arrivals) {
    auto owned = std::make_shared<const OwnedArrivals>(arrivals);
    state_->owner_operation(
        [state = state_.get(), owned] { state->producer.admit(state->unremoved(owned->items)); });
}

void AnnouncementService::advance_and_capture(OwnerTurn turn) {
    state_->owner_operation([state = state_.get(), owned = OwnedTurn{turn}] {
        state->management.advance_and_capture(owned.view());
    });
}

void AnnouncementService::restart(std::string_view new_lifetime,
                                  std::span<const RetainedAnnouncement> arrivals) {
    state_->owner_operation(
        [state = state_.get(), lifetime = std::string{new_lifetime},
         owned = std::vector<RetainedAnnouncement>(arrivals.begin(), arrivals.end())] {
            state->producer.restart(lifetime, state->unremoved(owned));
        });
}

void AnnouncementService::resolve(const EventAnnouncementAction &action,
                                  RecoveryDisposition evidence) {
    state_->owner_operation(
        [state = state_.get(), action, evidence] { state->producer.resolve(action, evidence); });
}

} // namespace subathon::server::event_announcement_owner
