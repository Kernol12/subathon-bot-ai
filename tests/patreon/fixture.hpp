// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../qt/support/credential_key_fixture.hpp"
#include <QThread>
#include <QUrlQuery>
#include <subathon/server/patreon/routes.hpp>
#include <subathon/server/sqlite_credential_catalog.hpp>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>
#include <thread>

namespace patreon_test {
using namespace subathon::server;
using namespace subathon::server::patreon;
using qt_test_support::require;

inline const Initiator manager{"operator", "session-ref"};
inline const Scopes scopes{"identity", "campaigns", "campaigns.members"};
inline const Source source{"creator", "campaign"};
inline const Policy policy{"site", "patreon-main", 7, source, scopes, 3, false};
inline const Attempt initial{manager, policy, 0};
inline const Evidence proof{"synthetic grant marker", source, scopes};
inline const Installation site{"site",
                               "patreon-main",
                               7,
                               QUrl("https://stream.example/patreon/callback"),
                               QUrl("https://stream.example/patreon/hook"),
                               "public-client",
                               true,
                               "synthetic webhook marker"};

struct Permissions final : Authority {
    std::optional<Policy> live = policy;
    std::vector<Operation> calls;
    std::optional<Policy> current(const SqliteWorkSession &unit, const Initiator &who,
                                  Operation op) override {
        require(
            unit.execute({"SELECT count(*) FROM main.subathon_provider_credentials", {}}).size() ==
                1,
            "Resolve authority in a live unit");
        calls.push_back(op);
        return who == manager ? live : std::nullopt;
    }
};
struct Clock final : Runtime {
    qint64 now = 1000;
    int serial = 0;
    QByteArray new_state() override { return "sample-attempt-" + QByteArray::number(++serial); }
    qint64 now_ms() override { return now; }
};

struct Offline final : Provider {
    std::vector<Exchange> calls;
    std::function<void(Verification)> complete;
    QThread *thread = nullptr;
    void verify(Exchange exchange, std::function<void(Verification)> finish) override {
        thread = QThread::currentThread();
        calls.push_back(std::move(exchange));
        complete = std::move(finish);
    }
};

struct Replies {
    std::shared_ptr<std::atomic_bool> revoked = std::make_shared<std::atomic_bool>(false);
    std::shared_ptr<std::vector<Reply>> seen = std::make_shared<std::vector<Reply>>();
    Response sink() {
        return {revoked, [out = seen](Reply reply) { out->push_back(reply); }};
    }
    Reply one() const {
        require(QTest::qWaitFor([&] { return !seen->empty(); }, 2000), "Route replied");
        QCoreApplication::processEvents();
        require(seen->size() == 1, "Exactly one reply");
        return seen->front();
    }
};

// Precomputed independently with Python hmac.digest(key, original, 'md5').
// Preserve JSON spacing and the trailing LF. The digest is public fixture data.
inline Webhook notification() {
    const unsigned char digest[]{12,  253, 64,  189, 152, 160, 123, 175,
                                 200, 102, 134, 22,  146, 183, 212, 154};
    return {"{ \"data\": {\"type\":\"member\",\"id\":\"sample\"} }\n",
            QByteArray(reinterpret_cast<const char *>(digest), sizeof digest).toHex(),
            "members:update"};
}

inline CredentialScope scope(std::string_view account = "creator") {
    return {"site", ConnectorProvider::patreon, "patreon-main", AccountSubject{account},
            "patreon.grant"};
}

// The template is migrated once. Each example gets its own database and writer.
// TMPDIR must be beneath a protected, service-owned path for #270 provisioning.
struct Store {
    QTemporaryDir dir;
    SqliteWriter writer;
    const CredentialKey &key;
    Permissions permissions;
    GrantWriter grants;
    Clock clock;
    Offline provider;
    Routes routes;

    Store(const QString &migrated, const CredentialKey &k)
        : key(k), grants(writer, key, permissions), routes(site, grants, provider, clock) {
        const auto path = dir.filePath("copy.sqlite");
        require(dir.isValid() && QFile::copy(migrated, path), "Private migrated copy");
        require(writer.open(path) == StorageError::none, "Open writer");
    }

    // A separate repository unit reads the exact scope after normal completion.
    std::optional<CredentialValue> load(CredentialScope slot = scope()) {
        std::optional<CredentialLoadResult> held;
        const auto result = writer.run_idle_owner_work([&](SqliteWorkContext context) {
            auto unit = context.begin();
            held.emplace(CredentialRepository(unit, key).load(slot));
            unit.commit();
            return QVariant(true);
        });
        require(result.transaction == TransactionOutcome::committed &&
                    result.error == WorkError::none && result.value && held &&
                    !std::holds_alternative<CredentialError>(*held),
                "Independent load completed");
        return finish_credential_load(std::move(held), result);
    }
    int rows() {
        // No independent path may persist notifications or advance contributions.
        // The disposable v16 catalog contains both of these tables.

        int count = -1;
        auto result = writer.run_idle_owner_work([&](SqliteWorkContext context) {
            auto unit = context.begin();
            for (const auto &sql : {"SELECT count(*) FROM main.subathon_receipts",
                                    "SELECT count(*) FROM main.subathon_contributions"})
                require(unit.execute({sql, {}}).at(0).at(0).toInt() == 0,
                        "No durable intake or contribution");
            count = unit.execute({"SELECT count(*) FROM main.subathon_provider_credentials", {}})
                        .at(0)
                        .at(0)
                        .toInt();
            unit.commit();
            return QVariant(true);
        });
        require(result.error == WorkError::none && result.value, "Count committed scopes");
        return count;
    }
};

inline Callback callback_for(const Link &link) {
    return {site.callback, QUrlQuery(link.authorization).queryItemValue("state").toLatin1(),
            "synthetic consent marker"};
}

} // namespace patreon_test
