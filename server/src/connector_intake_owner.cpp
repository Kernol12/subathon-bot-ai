// SPDX-License-Identifier: GPL-3.0-or-later
// Owner decision 175 A (#288): the asynchronous connector intake owner entry. Both
// overloads admit on the owner thread, keep an owned request snapshot and complete exactly
// once on that thread from the event loop. Only a normally acknowledged terminal unit
// publishes its result; any other completion is relayed with no result and stops the chain.
#include "connector_intake_owner_p.hpp"

#include <QThread>
#include <QTimer>

namespace subathon::server::connector_intake {
namespace owner {

bool acknowledged(const SqliteWorkResult &work) {
    return work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
           work.value.has_value();
}

namespace {
bool acknowledged(const ApplicationServiceCompletion &completion) {
    return completion.transaction == TransactionOutcome::committed &&
           completion.work_error == WorkError::none && !completion.failure &&
           completion.response.has_value();
}
} // namespace

void Chain::deliver(IntakeOutcome outcome) {
    if (auto callback = std::exchange(complete, {}))
        callback(std::move(outcome));
}

void Chain::finish(IntakeResult result, std::optional<IntakeTerminal> terminal) {
    deliver({StorageError::none, std::move(terminal), std::move(result)});
}

void Chain::refuse(IntakeStatus status) { finish(IntakeResult{status}); }

void Chain::stop(IntakeTerminal terminal) {
    deliver({StorageError::none, std::move(terminal), std::nullopt});
}

void Chain::reject(StorageError admission) { deliver({admission, std::nullopt, std::nullopt}); }

void Chain::turn(SqliteWriter::Work body, std::function<void(SqliteWorkResult)> then) {
    const auto admission =
        owner.writer.enqueue_work(std::move(body), [self = shared_from_this(),
                                                    then = std::move(then)](SqliteWorkResult work) {
            if (!acknowledged(work))
                self->stop(std::move(work));
            else
                then(std::move(work));
        });
    if (admission != StorageError::none)
        reject(admission);
}

void Chain::later(std::function<void()> step) {
    // A zero timer on the owner thread: the step never nests inside a writer callback.
    QTimer::singleShot(0, [self = shared_from_this(), step = std::move(step)] {
        if (!self->done())
            step();
    });
}

void Chain::apply(const OriginalApplicationCommand &command,
                  std::function<void(ApplicationServiceCompletion)> then) {
    // The service borrows the writer and ports; the chain keeps it until its completion.
    auto service = std::make_shared<OriginalApplicationService>(owner.writer, owner.application);
    const auto admission =
        service->enqueue(command, [self = shared_from_this(), service, then = std::move(then)](
                                      ApplicationServiceCompletion completion) {
            if (!acknowledged(completion))
                self->stop(std::move(completion));
            else
                then(std::move(completion));
        });
    if (admission.error != StorageError::none)
        reject(admission.error);
}

namespace {
// The current-authority action each selected command is checked against.
Action action_for(const Command &command) {
    return std::visit(
        [](const auto &value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, Baseline>)
                return Action::baseline;
            else if constexpr (std::is_same_v<T, OpenGap>)
                return Action::gap;
            else if constexpr (std::is_same_v<T, BeginHistory>)
                return value.purpose == HistoryPurpose::import ? Action::import : Action::catch_up;
            else if constexpr (std::is_same_v<T, Item> || std::is_same_v<T, AmountOverflow>)
                return Action::live; // order list A.1: an overflow passes live authority
            else if constexpr (std::is_same_v<T, Page>)
                return Action::page;
            else
                return Action::inspect;
        },
        command);
}

void route(const ChainPtr &chain, Command command) {
    // Current authority precedes every observation and protected lookup of the selected
    // route; each route rechecks it in its decisive and readback turns (175 A L90-91).
    switch (chain->owner.inputs.current_authority(action_for(command), chain->selection.scope)) {
    case Authorization::denied:
        chain->refuse(IntakeStatus::denied);
        return;
    case Authorization::unavailable:
        chain->refuse(IntakeStatus::unavailable);
        return;
    case Authorization::allowed:
        break;
    }
    std::visit(
        [&](auto &&value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, Baseline>) {
                // First connect has its own activation overload; here it is invalid input
                // under the applicable authority ordering (175 A L28-36).
                if (value.purpose == CutPurpose::first_connect)
                    chain->refuse(IntakeStatus::invalid_input);
                else
                    run_transition(chain, std::move(value));
            } else if constexpr (std::is_same_v<T, OpenGap>)
                run_gap(chain, std::move(value));
            else if constexpr (std::is_same_v<T, BeginHistory>)
                run_history(chain, std::move(value));
            else if constexpr (std::is_same_v<T, Item>)
                run_item(chain, std::move(value));
            else if constexpr (std::is_same_v<T, Page>)
                run_page(chain, std::move(value));
            else if constexpr (std::is_same_v<T, AmountOverflow>)
                // API-882 tests stage: a fail-closed stub; the code stage adds the overflow
                // writer (connector-intake-holds-v1.md H4-H7, order list A).
                chain->refuse(IntakeStatus::not_implemented);
            else
                run_inspect(chain, std::move(value));
        },
        std::move(command));
}

// Synchronous admission: the caller's thread, a completion and an open writer.
StorageError admit(const IntakeOwner &composition, const IntakeCompletion &completion) {
    if (!completion)
        return StorageError::invalid_work;
    if (QThread::currentThread() != composition.writer.thread())
        return StorageError::wrong_thread;
    return StorageError::none;
}
} // namespace
} // namespace owner

StorageError submit(IntakeOwner &composition, ActivateRequest request,
                    IntakeCompletion completion) {
    if (const auto refused = owner::admit(composition, completion); refused != StorageError::none)
        return refused;
    // #811 owns activation: its acknowledged result maps to IntakeResult with every
    // optional payload absent. Exact startup projections stay on #811's readback.
    return activate_first(
        composition.startup, std::move(request),
        [completion = std::move(completion)](StartupOutcome outcome) {
            std::optional<IntakeTerminal> terminal;
            if (outcome.work)
                terminal = std::move(*outcome.work);
            std::optional<IntakeResult> result;
            const bool normal =
                !terminal || owner::acknowledged(std::get<SqliteWorkResult>(*terminal));
            if (outcome.admission == StorageError::none && normal && outcome.result)
                result = IntakeResult{outcome.result->status};
            completion({outcome.admission, std::move(terminal), std::move(result)});
        });
}

StorageError submit(IntakeOwner &composition, Selection selection, Command command,
                    IntakeCompletion completion) {
    if (const auto refused = owner::admit(composition, completion); refused != StorageError::none)
        return refused;
    auto chain =
        std::make_shared<owner::Chain>(composition, std::move(selection), std::move(completion));
    chain->later([chain, command = std::move(command)]() mutable {
        owner::route(chain, std::move(command));
    });
    return StorageError::none;
}

} // namespace subathon::server::connector_intake
