// SPDX-License-Identifier: GPL-3.0-or-later
#include "management_authority.hpp"

#include "setup_status.hpp"
#include <QMetaObject>
#include <QThread>
#include <future>
#include <sodium.h>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/sqlite_account_sessions.hpp>

namespace subathon::server::program {
using Decision = std::optional<twitch::ManagementDecision>;

ManagementAuthority::ManagementAuthority(SqliteWriter &writer, CurrentSessionClock &clock)
    : writer_(writer), clock_(clock) {}

Decision ManagementAuthority::current(const twitch::SessionBinding &binding,
                                      twitch::Operation operation,
                                      std::optional<twitch::GrantRole> role, bool require_fresh) {
    // A call on the writer's thread could only wait for itself.
    if (QThread::currentThread() == writer_.thread())
        return {};
    // Only the posted call and the writer's completion own the promise. If either is refused or
    // dropped, the promise breaks and releases this thread with an empty answer.
    auto promise = std::make_shared<std::promise<Decision>>();
    auto answer = promise->get_future();
    (void)QMetaObject::invokeMethod(
        owner_context_.get(),
        [this, binding, operation, role, require_fresh, promise = std::move(promise)] {
            try {
                auto decision = std::make_shared<Decision>();
                (void)writer_.enqueue_work(
                    [this, binding, operation, role, require_fresh,
                     decision](SqliteWorkContext context) -> QVariant {
                        const auto session = context.begin();
                        *decision = in_unit(session, binding, operation, role, require_fresh);
                        session.commit(); // the check writes nothing
                        return 1;
                    },
                    [decision, promise](const SqliteWorkResult &result) {
                        const bool read = result.transaction == TransactionOutcome::committed &&
                                          result.error == WorkError::none && result.value;
                        promise->set_value(read ? std::move(*decision) : Decision{});
                    });
            } catch (...) {
                // No exception may reach the event loop. The promise breaks here.
            }
        },
        Qt::QueuedConnection);
    try {
        return answer.get();
    } catch (const std::future_error &) {
        return {};
    }
}

Decision ManagementAuthority::in_unit(const SqliteWorkSession &session,
                                      const twitch::SessionBinding &binding,
                                      twitch::Operation operation,
                                      std::optional<twitch::GrantRole> role, bool require_fresh) {
    try {
        AccountSessionReadScope scope;
        randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
        SqliteAccountSessionUnit accounts(session, scope);
        const auto resolved = resolve_current_account_session(
            {binding.installation_ref, binding.digest}, require_fresh, accounts, clock_);
        const auto *actor = std::get_if<ResolvedAccountSession>(&resolved);
        if (!actor || actor->installation_ref != binding.installation_ref ||
            actor->account_ref != binding.account_ref || actor->session_ref != binding.session_ref)
            return {};
        const auto trust = combined_permission_graph_trust();
        const auto read = SqlitePermissionGraphUnit(session, actor->installation_ref, trust).load();
        const auto *graph = std::get_if<StoredPermissionGraph>(&read);
        if (setup::owner(graph, actor->account_ref) != milestone::Access::permit)
            return {};
        return twitch::ManagementDecision{operation, role, actor->account_ref, actor->session_ref,
                                          std::to_string(graph->revision)};
    } catch (const SqliteWorkFailure &) {
        throw; // the unit is over, and the writer reports it
    } catch (const std::runtime_error &) {
        return {}; // the session's or the graph's own failure: an unreadable fact
    }
}
} // namespace subathon::server::program
