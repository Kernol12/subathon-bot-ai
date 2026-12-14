// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <patreon/provider.hpp>
#include <subathon/server/credential_storage.hpp>
#include <subathon/server/sqlite_writer.hpp>

namespace subathon::server::patreon {
// PATREON-001 v1, #351 r2. Refs are server-owned. The session ref is an
// internal identity, never the session token or browser state.
struct Initiator {
    QByteArray principal;
    QByteArray session;
    bool operator==(const Initiator &) const = default;
};
enum class Operation { setup, begin, callback, disconnect, health };
struct Policy {
    QByteArray installation;
    QByteArray connector;
    quint64 setup_revision;
    Source expected;
    Scopes required;
    // Changes on revocation even if the same account is authorized again.
    quint64 authority_epoch;
    bool revoked;
    bool operator==(const Policy &) const = default;
};
struct Authority {
    virtual ~Authority() = default;
    // Resolve the exact initiator, current permission and policy in this unit.
    // Return owned fields. Missing permission or unproved identity returns no policy.
    virtual std::optional<Policy> current(const SqliteWorkSession &, const Initiator &,
                                          Operation) = 0;
};

enum class Result {
    not_implemented,
    ready,
    setup_required,
    forbidden,
    invalid_callback,
    expired,
    denied,
    revoked,
    unavailable,
    unverified_source,
    insufficient_scope,
    stale,
    linked,
    disconnected,
    uncertain,
    unauthenticated,
    identity_unknown,
    too_large
};
struct Attempt {
    Initiator initiator;
    Policy policy;
    quint64 grant_revision;
    bool operator==(const Attempt &) const = default;
};
struct Snapshot {
    Result result;
    std::optional<Attempt> attempt;
    ConnectorConsent consent;
};

// Concrete owner-thread binding. #270 scope is installation / patreon /
// connector / AccountSubject{expected.account} / "patreon.grant". Missing
// starts at revision zero. Disconnect advances the revision even from missing
// and replaces material with a tombstone. Keep the source and setup binding.
// Grant writes require matching current authority, setup, epoch, grant revision,
// verified owner and all current scopes in the SAME writer unit. Publish only
// after acknowledged commit and normal completion. No automatic retries.
class GrantWriter final {
  public:
    GrantWriter(SqliteWriter &, const CredentialKey &, Authority &);
    [[nodiscard]] Snapshot read(const Initiator &, Operation);
    [[nodiscard]] Result install(const Attempt &, const Evidence &);
    [[nodiscard]] Result disconnect(const Attempt &);

  private:
    SqliteWriter &writer_;
    const CredentialKey &key_;
    Authority &authority_;
    Result change(const Attempt &, const Evidence *);

    friend class Routes;
    Result authorize_setup(const Initiator &, const QByteArray &installation,
                           const QByteArray &connector, quint64 revision);
};

// Check the provider response before entering the writer and again against
// the current policy inside the unit. This by itself grants no authority.
[[nodiscard]] Result verify_evidence(const Evidence &, const Policy &);
[[nodiscard]] Result publication(const SqliteWorkResult &, Result provisional);
} // namespace subathon::server::patreon
