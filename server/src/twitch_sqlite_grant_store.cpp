// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 (#333): the #270-backed GrantStore of state contract §3 and the clarifications
// C333-ADAPTER, -STAGE, -WB, -ADM, -FENCE, -ORDER, -AEAD and -PUT. Each stage(),
// stage_management() or load() call runs at most one writer unit on the writer's owner thread
// (exactly one when admitted), through the #270 repository, and blocks the calling
// (authorization) thread until the call is released. The writer's result is read only through
// detail::classify_completion and classify_admission_refusal. #963: stage_management() also
// writes the unit's durable audit row (docs/contracts/twitch-management-audit-v1.md).
#include "sqlite_migration_inspection.hpp"
#include <QMetaObject>
#include <QObject>
#include <QThread>
#include <algorithm>
#include <condition_variable>
#include <limits>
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

// One call's shared state. `logical`, `decision` and `loaded` are set by the unit body; `outcome`
// and `records` by the completion, or `outcome` by the posted call on an admission refusal. All of
// that runs on the owner thread. The caller waits until the call is released and only then reads
// `outcome`, `decision` and `records`. Release happens once: the first deliver wins.
struct Pending {
    std::mutex mutex;
    std::condition_variable condition;
    bool done = false;
    detail::StoreOutcome outcome = terminal;
    detail::UnitLogical logical = detail::UnitLogical::committed;
    std::optional<ManagementDecision> decision;
    std::vector<std::optional<CredentialLoadResult>> loaded;
    std::vector<LoadedSlot> records;

    [[nodiscard]] bool delivered() {
        const std::lock_guard lock(mutex);
        return done;
    }
    // Releases the caller with the fields as set.
    void deliver() { release(false); }
    // Releases the caller with writer_terminal (loads: writer_terminal); loaded plaintext and
    // records are destroyed undelivered. Does nothing once the call was released.
    void deliver_terminal() { release(true); }
    void wait() {
        std::unique_lock lock(mutex);
        condition.wait(lock, [this] { return done; });
    }

  private:
    void release(bool fail_closed) {
        {
            const std::lock_guard lock(mutex);
            if (done)
                return;
            if (fail_closed) {
                outcome = terminal;
                records.clear();
                loaded.clear();
            }
            done = true;
        }
        condition.notify_all();
    }
};

// Shared by the posted call and the writer completion (R333I2-1, R333I2-2). Whatever ends the
// call, the caller is released exactly once: if the last owner is destroyed before a deliver,
// for example because the owner's event loop stopped with the call still queued or the writer
// dropped the completion, the destructor releases it with writer_terminal.
class Release final {
  public:
    explicit Release(std::shared_ptr<Pending> pending) : pending_(std::move(pending)) {}
    Release(const Release &) = delete;
    Release &operator=(const Release &) = delete;
    ~Release() { pending_->deliver_terminal(); }
    [[nodiscard]] Pending &pending() const { return *pending_; }

  private:
    std::shared_ptr<Pending> pending_;
};

// C333-PUT: any stage_put CredentialError other than a budget refusal ends the unit with a work
// exception, so the writer completes it as writer_terminal.
class StagePutRefused final : public std::runtime_error {
  public:
    StagePutRefused() : std::runtime_error("credential stage_put refused") {}
};

// #963 management-audit §4 step 4: an in-unit decision out of shape ends the unit with a work
// exception before any write (writer_terminal).
class DecisionOutOfShape final : public std::runtime_error {
  public:
    DecisionOutOfShape() : std::runtime_error("management decision out of shape") {}
};

// management-audit §2 bound: nonempty and at most 4096 bytes, compared as exact bytes.
bool bounded_ref(std::string_view ref) { return !ref.empty() && ref.size() <= 4096; }

// management-audit §3 tags: the contract's fixed ASCII strings, never the numeric values.
struct AuditShape {
    std::string_view operation;
    std::optional<std::string_view> role;
    std::string_view outcome;
};

// management-audit §3 table and console rule, §4 step 0: the row that a context's operation, role
// and intent stand for, or nullopt when they form no allowed row (a value no enumerator names
// included). A console unit is allowed only for configure_application and the broadcaster link.
std::optional<AuditShape> audit_shape(Operation operation, std::optional<GrantRole> role,
                                      std::optional<AuthorizationIntent> intent, bool console) {
    std::optional<std::string_view> role_tag;
    if (role) {
        if (*role == GrantRole::broadcaster)
            role_tag = "broadcaster";
        else if (*role == GrantRole::bot)
            role_tag = "bot";
        else
            return std::nullopt;
    }
    switch (operation) {
    case Operation::configure_application:
        if (role || intent)
            return std::nullopt;
        return AuditShape{"configure_application", std::nullopt, "application_configured"};
    case Operation::link_grant:
        if (!role || !intent || (console && *role != GrantRole::broadcaster))
            return std::nullopt;
        if (*intent == AuthorizationIntent::link)
            return AuditShape{"link_grant", role_tag, "grant_linked"};
        if (*intent == AuthorizationIntent::replace_account)
            return AuditShape{"link_grant", role_tag, "grant_replaced"};
        return std::nullopt;
    case Operation::disconnect_grant:
        if (console || !role || intent)
            return std::nullopt;
        return AuditShape{"disconnect_grant", role_tag, "grant_disconnected"};
    }
    return std::nullopt;
}

// management-audit §4 step 4: the in-unit decision names the unit's binding (account and
// session), operation and role, and its account_ref and decision_ref meet the §2 bound and are
// neither console constant (§3 collision rule).
bool decision_in_shape(const ManagementDecision &d, const UnitAuthority &unit) {
    const auto console_constant = [](std::string_view ref) {
        return ref == console_principal_ref || ref == console_decision_ref;
    };
    return d.operation == unit.operation && d.role == unit.role &&
           d.account_ref == unit.binding.account_ref && d.session_ref == unit.binding.session_ref &&
           bounded_ref(d.account_ref) && bounded_ref(d.decision_ref) &&
           !console_constant(d.account_ref) && !console_constant(d.decision_ref);
}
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

    // Marshals one unit to the owner thread, admits it there and blocks until the call is
    // released: by `complete` after the completion, by an admission refusal, or by the Release
    // token's terminal fallback. An exception from enqueue_work or from `complete` releases the
    // call with writer_terminal instead of leaving the caller blocked (R333I2-1).
    void run(const std::shared_ptr<Pending> &pending, SqliteWriter::Work work,
             std::function<void(const SqliteWorkResult &)> complete) {
        {
            auto release = std::make_shared<Release>(pending);
            (void)QMetaObject::invokeMethod(
                owner_context.get(),
                [this, release, work = std::move(work), complete = std::move(complete)]() mutable {
                    auto &call = release->pending();
                    try {
                        const auto refused = writer.enqueue_work(
                            std::move(work), [release, complete](SqliteWorkResult result) {
                                auto &done = release->pending();
                                if (done.delivered())
                                    return;
                                try {
                                    complete(result);
                                    done.deliver();
                                } catch (...) {
                                    done.deliver_terminal();
                                }
                            });
                        if (refused != StorageError::none) { // C333-ADM, C333-FENCE
                            call.outcome = detail::classify_admission_refusal(refused);
                            call.deliver();
                        }
                    } catch (...) {
                        call.deliver_terminal();
                    }
                },
                Qt::QueuedConnection);
            // If the call was not posted, its functor and this last reference are gone here, and
            // the token has released the call with writer_terminal.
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
            pending->loaded.at(i).emplace(repository.load(state.scope(wanted[i])));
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

// #963 (management-audit §4 steps 0-9, §5; C1-C3). Step 0 runs on the calling thread before any
// unit; steps 1-9 are one writer unit, so the credential writes and the audit row commit together
// or not at all. The row is derived here: the adapter's scope, the next ordinal of that scope,
// the context's operation, role and intent, and the in-unit decision's references (a console
// unit: the two console constants). There is no second insert and no replay.
StageOutcome SqliteGrantStore::stage_management(std::span<const SlotGuard> guards,
                                                std::span<const SlotWrite> writes,
                                                const ManagementContext &context) {
    auto &state = *state_;
    // Step 0: stage()'s caller errors, the §3 shape of the context and the §2 bound of the
    // adapter's scope references, all before any unit (writer_terminal, as R333I1-2).
    const auto unnamed = [](auto &&item) { return !slot_ref(item.slot); };
    const auto *session_unit = std::get_if<UnitAuthority>(&context.unit);
    const auto *console_unit = std::get_if<ConsoleUnit>(&context.unit);
    const auto operation = session_unit ? session_unit->operation : console_unit->operation;
    const auto role = session_unit ? session_unit->role : console_unit->role;
    const auto row = audit_shape(operation, role, context.intent, console_unit != nullptr);
    if (state.on_owner_thread() || std::ranges::any_of(guards, unnamed) ||
        std::ranges::any_of(writes, unnamed) ||
        std::ranges::any_of(writes, [](const SlotWrite &w) { return w.bytes.empty(); }) || !row ||
        !bounded_ref(state.installation_ref) || !bounded_ref(state.connector_ref))
        return {StageResult::writer_terminal, std::nullopt};

    auto pending = std::make_shared<Pending>();
    // The caller blocks until completion, so the spans and `session_unit` outlive the unit.
    auto work = [&state, pending, guards, writes, session_unit, row](SqliteWorkContext unit) {
        const auto session = unit.begin();
        // Step 1: v29 adds the audit relation and v30 through v38 retain it. On any other head
        // roll back before the first statement (963.4).
        if (!server::detail::CatalogWriterAccess::verified_release(session) &&
            !server::detail::CatalogWriterAccess::verified_v29(session) &&
            !server::detail::CatalogWriterAccess::verified_v30(session) &&
            !server::detail::CatalogWriterAccess::verified_v31(session) &&
            !server::detail::CatalogWriterAccess::verified_v32(session) &&
            !server::detail::CatalogWriterAccess::verified_v33(session) &&
            !server::detail::CatalogWriterAccess::verified_v34(session) &&
            !server::detail::CatalogWriterAccess::verified_v35(session) &&
            !server::detail::CatalogWriterAccess::verified_v36(session) &&
            !server::detail::CatalogWriterAccess::verified_v37(session) &&
            !server::detail::CatalogWriterAccess::verified_v38(session)) {
            session.rollback();
            return QVariant(1);
        }
        const CredentialRepository repository(session, state.key);
        // Step 2: the guards, exactly as stage() (C333-AEAD).
        bool differs = false;
        for (const auto &guard : guards) {
            const auto loaded = repository.load(state.scope(guard.slot));
            if (const auto *value = std::get_if<CredentialValue>(&loaded))
                differs =
                    differs || !guard.bytes || !std::ranges::equal(value->bytes(), *guard.bytes);
            else if (std::holds_alternative<CredentialMissing>(loaded))
                differs = differs || guard.bytes.has_value();
            else
                differs = true;
        }
        // Step 3: the in-unit authority of a session unit; denied wins over stale (C333-ORDER).
        // A console unit makes no call.
        if (session_unit) {
            pending->decision =
                state.authority.in_unit(session, session_unit->binding, session_unit->operation,
                                        session_unit->role, session_unit->require_fresh);
            if (!pending->decision) {
                pending->logical = detail::UnitLogical::denied;
                session.commit();
                return QVariant(1);
            }
            // Step 4: the decision names this binding, operation and role, and its references
            // meet the §2 bound and the §3 collision rule; otherwise a work exception.
            if (!decision_in_shape(*pending->decision, *session_unit)) {
                pending->decision.reset();
                throw DecisionOutOfShape();
            }
        }
        // Step 5: stale.
        if (differs) {
            pending->logical = detail::UnitLogical::stale;
            session.commit();
            return QVariant(1);
        }
        // Step 6: the scope's next ordinal; at the maximum the unit rolls back (never wraps).
        const auto inst = QByteArray::fromStdString(state.installation_ref);
        const auto conn = QByteArray::fromStdString(state.connector_ref);
        const auto highest =
            session.execute({"SELECT max(ordinal) FROM main.subathon_twitch_management_audit "
                             "WHERE installation_ref=? AND connector_ref=?",
                             {inst, conn}});
        const auto &top = highest.front().front();
        if (!top.isNull() && top.toLongLong() == std::numeric_limits<qint64>::max()) {
            session.rollback();
            return QVariant(1);
        }
        const qint64 ordinal = top.isNull() ? 1 : top.toLongLong() + 1;
        // Step 7: the writes, exactly as stage() (C333-PUT).
        for (const auto &write : writes) {
            const auto put = repository.stage_put(state.scope(write.slot), write.bytes);
            if (const auto *error = std::get_if<CredentialError>(&put)) {
                if (*error != CredentialError::resource_limit)
                    throw StagePutRefused();
                session.rollback();
                return QVariant(1);
            }
        }
        // Step 8: the row. A statement or constraint error, a key collision included, propagates
        // as SqliteWorkFailure and the writer rolls the whole unit back.
        const auto principal =
            session_unit ? pending->decision->account_ref : std::string(console_principal_ref);
        const auto decision =
            session_unit ? pending->decision->decision_ref : std::string(console_decision_ref);
        (void)session.execute(
            {"INSERT INTO main.subathon_twitch_management_audit(installation_ref,connector_ref,"
             "ordinal,operation,principal_ref,decision_ref,role,outcome) VALUES(?,?,?,?,?,?,?,?)",
             {inst, conn, ordinal, QString::fromLatin1(row->operation),
              QByteArray::fromStdString(principal), QByteArray::fromStdString(decision),
              row->role ? QVariant(QString::fromLatin1(*row->role))
                        : QVariant(QMetaType::fromType<QString>()),
              QString::fromLatin1(row->outcome)}});
        // Step 9.
        pending->logical = detail::UnitLogical::committed;
        session.commit();
        return QVariant(1);
    };
    state.run(pending, std::move(work), [pending, session_unit](const SqliteWorkResult &result) {
        pending->outcome = detail::classify_completion(result, pending->logical);
        // C333-STAGE: a committed session unit carries its in-unit decision.
        if (pending->outcome.stage == StageResult::committed && session_unit && !pending->decision)
            pending->outcome = terminal;
    });
    if (pending->outcome.stage == StageResult::committed && session_unit)
        return {StageResult::committed, std::move(pending->decision)};
    return {pending->outcome.stage, std::nullopt};
}
} // namespace subathon::server::twitch
