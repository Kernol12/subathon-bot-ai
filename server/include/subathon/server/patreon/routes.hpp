// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <map>
#include <subathon/server/patreon/link.hpp>

namespace subathon::server::patreon {
// Validated server configuration, separate from account consent. Blank client
// or unprovisioned installation precludes linking. Never export key material.
struct Installation {
    QByteArray installation;
    QByteArray connector;
    quint64 revision;
    QUrl callback;
    QUrl webhook;
    QByteArray client_id;
    bool client_provisioned;
    QByteArray webhook_key;
};
struct Guidance {
    Result result;
    ConnectorSetupGuidance setup;
    QUrl webhook;
};
struct Health {
    Result grant;
    Result webhook;
    ConnectorReport report;
};
struct Link {
    Result result;
    QUrl authorization;
};
struct Runtime {
    virtual ~Runtime() = default;
    // Production supplies fresh unpredictable single-use state and monotonic time.
    virtual QByteArray new_state() = 0;
    virtual qint64 now_ms() = 0;
};

// Decoded typed inputs only. Route adapter rejects ambiguous fields before
// dispatch. The callback must match the hosted URL and one unexpired state.
// A matched attempt is consumed before any exchange, including on denial.
struct Callback {
    QUrl destination;
    QByteArray state;
    QByteArray code;
    bool denied = false;
};
struct Webhook {
    QByteArray body;
    QByteArray signature;
    QByteArray trigger; // informational only
};
struct Reply {
    int status;
    Result result;
};
struct Response {
    std::shared_ptr<std::atomic_bool> revoked;
    std::function<void(Reply)> deliver;
};

// Local resource policy, not claimed Patreon limits. No admission, persistence,
// quarantine or processing port until identity and source eligibility are proved.
class Routes final : public QObject {
  public:
    static constexpr qsizetype body_limit = 1024 * 1024;
    static constexpr qsizetype field_limit = 4096;
    static constexpr qint64 lifetime_ms = 300000;
    // The ports outlive the routes. Stop request admission before destruction.
    Routes(Installation, GrantWriter &, Provider &, Runtime &);
    ~Routes() override;

    // Qt owner only. Read access also requires authority.
    [[nodiscard]] Guidance setup(const Initiator &);
    [[nodiscard]] Link begin(const Initiator &);
    [[nodiscard]] Result disconnect(const Initiator &);
    [[nodiscard]] Health health(const Initiator &);

    // Request threads. Bound before queueing. Own inputs across the Qt handoff.
    // Reply once unless revoked. Report only fixed categories to callers.
    void callback(Callback, Response);
    void webhook(Webhook, Response);

  private:
    struct Pending {
        Attempt attempt;
        qint64 started;
    };
    Installation site_;
    GrantWriter &grants_;
    Provider &provider_;
    Runtime &runtime_;
    std::map<QByteArray, Pending> attempts_;
    std::optional<std::pair<Attempt, Result>> failure_;
    std::atomic<Result> webhook_health_{Result::unavailable};
    std::atomic_uint queued_{0};
    unsigned verifying_ = 0;
    Snapshot current(const Initiator &, Operation);
    bool reserve(const Response &);
    void discard_attempts(std::optional<qint64> now = {});
    void receive(Callback &, Response);
    void exchange(Pending, QByteArray &, Response);
};
} // namespace subathon::server::patreon
