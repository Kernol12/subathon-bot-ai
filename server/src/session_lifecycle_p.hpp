// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-002 private host composition. See session-lifecycle-v1 §§1–2.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <subathon/server/session_lifecycle.hpp>
#include <utility>
#include <variant>

namespace subathon::server {
struct LifecycleRecordIdentity {
    std::string session_ref, record_revision_ref;
};

enum class LifecycleAccess : std::uint8_t { inspect_account, revoke_session };

// The views borrow the resolved actor and the selected target for one check.
struct LifecycleAccessRequest {
    std::string_view actor_account_ref, target_account_ref;
    LifecycleAccess action;
};

template <class T> using LifecycleRead = std::variant<T, LifecycleSourceFailure>;

// The store owner supplies one candidate. A collision never triggers a second draw.
class SessionRecordIdentityProducer {
  public:
    virtual ~SessionRecordIdentityProducer() = default;
    virtual LifecycleRead<LifecycleRecordIdentity>
    new_record_identity(std::optional<std::string_view> session) = 0;
};

// One active transaction and fresh read scope. Arguments are borrowed until return.
// The prepared body owns transaction control and releases the unit's borrows.
class SessionLifecycleUnit {
  public:
    virtual ~SessionLifecycleUnit() = default;
    virtual LifecycleRead<std::monostate> check_ingress(const LifecycleIngressBinding &) = 0;
    virtual LifecycleRead<LifecycleCurrentSession> load_actor(const SessionLookupRequest &) = 0;
    virtual LifecycleRead<CurrentAcceptanceFacts> load_accepted(std::string_view attempt_ref) = 0;
    virtual LifecycleRead<SessionLifetimePolicy> load_lifetime_policy() = 0;
    virtual LifecycleRead<LifecycleRecordIdentity>
    new_record_identity(std::optional<std::string_view> session) = 0;
    virtual LifecycleRead<std::monostate> check_access(const LifecycleAccessRequest &) = 0;
    virtual LifecycleRead<CompleteSessionFacts> load_selected(std::string_view installation,
                                                              std::string_view account,
                                                              std::string_view session) = 0;
    virtual LifecycleRead<LifecyclePageFacts> load_page(std::string_view installation,
                                                        std::string_view account,
                                                        const std::optional<std::string> &after,
                                                        std::uint64_t page_size) = 0;
    virtual LifecycleWriteResult insert_session(const SessionRecordFacts &, SessionRetention,
                                                const AcceptedSessionAuthentication &) = 0;
    virtual LifecycleWriteResult replace_session(const SessionRecordFacts &expected,
                                                 const SessionRecordFacts &replacement,
                                                 SessionRetention,
                                                 const AcceptedSessionAuthentication *accepted) = 0;
    virtual LifecycleWriteResult revoke_session(const SessionRecordFacts &expected,
                                                std::string_view replacement_revision) = 0;
};

// The host binds these dependencies to the original request and its actual work.
class SessionLifecyclePorts {
  public:
    virtual ~SessionLifecyclePorts() = default;

  protected:
    // Only the matching host consumes the pair, once, for its real writer wrapper.
    [[nodiscard]] std::pair<SqliteWriter::Work, SqliteWriter::WorkCompletion>
        take_work(SessionLifecyclePreparedWork);

  private:
    friend class SessionLifecycleService;

    // Bind inside the body after begin. The execution clock expires at body exit.
    virtual std::pair<std::unique_ptr<SessionLifecycleUnit>, std::shared_ptr<CurrentSessionClock>>
    bind_execution(const SqliteWorkContext &, const SqliteWorkSession &,
                   const SessionLifecycleLimits &) = 0;

    // Only eligible matching completion can bind the independent publication clock.
    virtual std::shared_ptr<CurrentSessionClock> bind_publication() = 0;
};
} // namespace subathon::server
