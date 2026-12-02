// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 (#333): the #270-backed GrantStore of state contract §3 and the clarifications
// C333-ADAPTER, -STAGE, -WB, -ADM, -FENCE, -ORDER, -AEAD and -PUT. Each stage() or load() call
// runs exactly one writer unit on the writer's owner thread, through the #270 repository, and
// blocks the calling (authorization) thread until the unit completes. The writer's result is read
// only through detail::classify_completion and classify_admission_refusal.
#include <QMetaObject>
#include <QObject>
#include <QThread>
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <subathon/server/detail/twitch_sqlite_grant_store.hpp>
#include <subathon/server/detail/twitch_store_outcome.hpp>
#include <vector>

namespace subathon::server::twitch {
namespace {
// Records contract "Scope and slots"; nullopt for a Slot value the contract does not name.
std::optional<std::string_view> slot_ref(Slot slot) {
    switch (slot) {
    case Slot::application:
        return "twitch.application";
    case Slot::broadcaster:
        return "twitch.grant.broadcaster";
    case Slot::bot:
        return "twitch.grant.bot";
    }
    return std::nullopt;
}

constexpr detail::StoreOutcome terminal{StageResult::writer_terminal, LoadFailure::writer_terminal,
                                        true};

// One unit's shared state. The unit body and its completion run on the owner thread; the caller
// waits on `done`, and reads the fields only after the completion has signalled.
struct Pending {
    std::mutex mutex;
    std::condition_variable condition;
    bool done = false;
    detail::StoreOutcome outcome = terminal;
    // Set inside the unit body.
    detail::UnitLogical logical = detail::UnitLogical::committed;
    std::optional<ManagementDecision> decision;
    std::vector<std::optional<CredentialLoadResult>> loaded;
    // Set by a load's completion.
    std::vector<LoadedSlot> records;

    void signal() {
        {
            const std::lock_guard lock(mutex);
            done = true;
        }
        condition.notify_all();
    }
    void wait() {
        std::unique_lock lock(mutex);
        condition.wait(lock, [this] { return done; });
    }
};

// C333-PUT: any stage_put CredentialError other than a budget refusal ends the unit with a work
// exception, so the writer completes it as writer_terminal.
class StagePutRefused final : public std::runtime_error {
  public:
    StagePutRefused() : std::runtime_error("credential stage_put refused") {}
};
} // namespace

struct SqliteGrantStore::State {
    SqliteWriter &writer;
    const CredentialKey &key;
    std::string installation_ref;
    std::string connector_ref;
    AuthorityPort &authority;
    // Lives on the writer's owner thread; queued calls on it run there.
    std::unique_ptr<QObject> owner_context = std::make_unique<QObject>();

    [[nodiscard]] bool on_owner_thread() const { return QThread::currentThread() == writer.thread(); }
    [[nodiscard]] CredentialScope scope(Slot slot) const {
        return {installation_ref, ConnectorProvider::twitch, connector_ref, InstallationSubject{},
                *slot_ref(slot)};
    }

    // Marshals one unit to the owner thread, admits it there and blocks until `complete` has run
    // with its completion, or until an admission refusal has been classified.
    void run(const std::shared_ptr<Pending> &pending, SqliteWriter::Work work,
             std::function<void(const SqliteWorkResult &)> complete) {
        const bool posted = QMetaObject::invokeMethod(
            owner_context.get(),
            [this, pending, work = std::move(work), complete = std::move(complete)]() mutable {
                const auto refused = writer.enqueue_work(
                    std::move(work), [pending, complete](SqliteWorkResult result) {
                        complete(result);
                        pending->signal();
                    });
                if (refused != StorageError::none) { // C333-ADM, C333-FENCE
                    pending->outcome = detail::classify_admission_refusal(refused);
                    pending->signal();
                }
            },
            Qt::QueuedConnection);
        if (!posted) {
            pending->outcome = terminal;
            return;
        }
        pending->wait();
    }
};

SqliteGrantStore::SqliteGrantStore(SqliteWriter &writer, const CredentialKey &key,
                                   std::string installation_ref, std::string connector_ref,
                                   AuthorityPort &authority)
    : state_(std::make_unique<State>(State{writer, key, std::move(installation_ref),
                                           std::move(connector_ref), authority})) {
    state_->owner_context->moveToThread(writer.thread());
}

SqliteGrantStore::~SqliteGrantStore() = default;

StageOutcome SqliteGrantStore::stage(std::span<const SlotGuard> guards,
                                     std::span<const SlotWrite> writes,
                                     const std::optional<UnitAuthority> &authority) {
    auto &state = *state_;
    // A call on the owner thread could only wait for itself: no unit (C333-ADAPTER). A slot the
    // contract does not name, or an empty value that #270 would refuse inside the unit, is a
    // caller error refused before any unit (R333I1-2): writer_terminal, as C333-PUT maps it.
    const auto unnamed = [](auto &&item) { return !slot_ref(item.slot); };
    if (state.on_owner_thread() || std::ranges::any_of(guards, unnamed) ||
        std::ranges::any_of(writes, unnamed) ||
        std::ranges::any_of(writes, [](const SlotWrite &w) { return w.bytes.empty(); }))
        return {StageResult::writer_terminal, std::nullopt};

    auto pending = std::make_shared<Pending>();
    // The caller blocks until completion, so the spans and `authority` outlive the unit.
    auto work = [&state, pending, guards, writes, &authority](SqliteWorkContext context) {
        const auto session = context.begin();
        const CredentialRepository repository(session, state.key);
        // Step 1: load every guarded slot and compare its exact plaintext. A slot whose #270
        // load returns CredentialError cannot be shown equal to its guard (C333-AEAD).
        bool differs = false;
        for (const auto &guard : guards) {
            const auto loaded = repository.load(state.scope(guard.slot));
            if (const auto *value = std::get_if<CredentialValue>(&loaded))
                differs = differs || !guard.bytes || !std::ranges::equal(value->bytes(), *guard.bytes);
            else if (std::holds_alternative<CredentialMissing>(loaded))
                differs = differs || guard.bytes.has_value();
            else
                differs = true;
        }
        // Step 2: the in-unit authority runs whether or not a guard differed; denied wins
        // (C333-ORDER). A throw from it is a work exception (writer_terminal).
        if (authority) {
            pending->decision = state.authority.in_unit(session, authority->binding,
                                                        authority->operation, authority->role,
                                                        authority->require_fresh);
            if (!pending->decision) {
                pending->logical = detail::UnitLogical::denied;
                session.commit();
                return QVariant(1);
            }
        }
        if (differs) {
            pending->logical = detail::UnitLogical::stale;
            session.commit();
            return QVariant(1);
        }
        // Step 4: the writes. A budget refusal is a clean known rollback; any other
        // CredentialError is a work exception (C333-PUT). SqliteWorkFailure propagates unchanged.
        for (const auto &write : writes) {
            const auto put = repository.stage_put(state.scope(write.slot), write.bytes);
            if (const auto *error = std::get_if<CredentialError>(&put)) {
                if (*error != CredentialError::resource_limit)
                    throw StagePutRefused();
                session.rollback();
                return QVariant(1);
            }
        }
        pending->logical = detail::UnitLogical::committed;
        session.commit();
        return QVariant(1);
    };
    state.run(pending, std::move(work), [pending, &authority](const SqliteWorkResult &result) {
        pending->outcome = detail::classify_completion(result, pending->logical);
        // C333-STAGE: a committed management unit carries its in-unit decision; without one the
        // service could not emit a correct audit fact, so it is writer_terminal.
        if (pending->outcome.stage == StageResult::committed && authority && !pending->decision)
            pending->outcome = terminal;
    });
    if (pending->outcome.stage == StageResult::committed && authority)
        return {StageResult::committed, std::move(pending->decision)};
    return {pending->outcome.stage, std::nullopt};
}

LoadResult SqliteGrantStore::load(std::span<const Slot> wanted) {
    auto &state = *state_;
    if (state.on_owner_thread() ||
        std::ranges::any_of(wanted, [](Slot slot) { return !slot_ref(slot); }))
        return LoadFailure::writer_terminal;

    auto pending = std::make_shared<Pending>();
    pending->loaded.resize(wanted.size());
    auto work = [&state, pending, wanted](SqliteWorkContext context) {
        const auto session = context.begin();
        const CredentialRepository repository(session, state.key);
        for (std::size_t i = 0; i < wanted.size(); ++i)
            pending->loaded[i].emplace(repository.load(state.scope(wanted[i])));
        session.commit();
        return QVariant(1);
    };
    state.run(pending, std::move(work), [pending, wanted](const SqliteWorkResult &result) {
        pending->outcome = detail::classify_completion(result, detail::UnitLogical::committed);
        // Loaded plaintext is released only after a clean committed completion
        // (#270 finish_credential_load); on any other completion the loaded values are destroyed.
        if (!pending->outcome.load) {
            for (std::size_t i = 0; i < wanted.size(); ++i) {
                auto &slot = pending->loaded[i];
                if (!slot) {
                    pending->outcome = terminal;
                    break;
                }
                if (std::holds_alternative<CredentialMissing>(*slot)) {
                    pending->records.push_back({wanted[i], SlotMissing{}});
                } else if (std::holds_alternative<CredentialError>(*slot)) {
                    pending->records.push_back({wanted[i], SlotUnreadable{}});
                } else if (auto value = finish_credential_load(std::move(slot), result)) {
                    pending->records.push_back({wanted[i], SecretBytes::copy_of(value->bytes())});
                } else {
                    pending->outcome = terminal;
                    break;
                }
            }
        }
        pending->loaded.clear();
        if (pending->outcome.load)
            pending->records.clear();
    });
    if (pending->outcome.load)
        return *pending->outcome.load;
    return std::move(pending->records);
}
} // namespace subathon::server::twitch
