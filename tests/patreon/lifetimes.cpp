// SPDX-License-Identifier: GPL-3.0-or-later
#include "fixture.hpp"
#include <algorithm>
#include <cstdint>

using namespace patreon_test;

namespace {
// Observe only the unique synthetic allocation supplied to callback, while
// it is live. Never read a released allocation or log the marker.
thread_local std::uintptr_t watched;
thread_local size_t length;
thread_local bool erased;
} // namespace
extern "C" void __real_sodium_memzero(void *, size_t);
extern "C" void __wrap_sodium_memzero(void *p, size_t n) {
    __real_sodium_memzero(p, n);
    if (watched && reinterpret_cast<std::uintptr_t>(p) == watched && n == length) {
        const auto *first = static_cast<const unsigned char *>(p);
        erased = std::all_of(first, first + n, [](unsigned char c) { return c == 0; });
    }
}

class PatreonLifetimes final : public QObject {
    Q_OBJECT
    QTemporaryDir root;
    QString migrated;
    std::optional<CredentialKey> key;

  private slots:
    void initTestCase() {
        qt_test_support::fail_on_sql_warnings();
        QVERIFY(root.isValid());
        const auto path = QFile::encodeName(root.filePath("fixture"));
        credential_test_support::KeyFixture::write(path);
        auto provisioned = credential_test_support::provision_path(path);
        QVERIFY(std::holds_alternative<CredentialKey>(provisioned));
        key.emplace(std::get<CredentialKey>(std::move(provisioned)));

        migrated = root.filePath("template.sqlite");
        SqliteWriter writer;
        StorageLimits limits{64, 16384, 4194304, 33554432, 65536, 33554432};
        QCOMPARE(writer.open(migrated, limits), StorageError::none);
        std::optional<MigrationResult> done;
        QCOMPARE(SqliteMigrationRunner::enqueue(
                     writer,
                     {MigrationMode::advance, provider_credentials_repository_manifest(), {}, {}},
                     [&](MigrationResult result) { done.emplace(std::move(result)); })
                     .error,
                 StorageError::none);
        QVERIFY(QTest::qWaitFor([&] { return done.has_value(); }, 120000));
        QVERIFY(done->report && done->report->version == 16);
        bool stopped = false;
        QCOMPARE(writer.shutdown([&] { stopped = true; }), StorageError::none);
        QVERIFY(QTest::qWaitFor([&] { return stopped; }, 10000));
    }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // I01. Installation authority alone allows guidance. Neither missing
    // source selection nor a stored record this adapter cannot read proves consent.
    void setupWithoutGrant_data() {
        QTest::addColumn<bool>("selected");
        QTest::newRow("source not selected") << false;
        QTest::newRow("unreadable grant") << true;
    }
    void setupWithoutGrant() {
        QFETCH(bool, selected);
        Store s(migrated, *key);
        if (selected) {
            const auto work = s.writer.run_idle_owner_work([&](SqliteWorkContext context) {
                const auto unit = context.begin();
                const unsigned char marker[]{'o', 't', 'h', 'e', 'r'};
                require(std::holds_alternative<CredentialStaged>(
                            CredentialRepository(unit, *key).stage_put(scope(), marker)),
                        "Seed record");
                unit.commit();
                return QVariant(true);
            });
            QCOMPARE(work.error, WorkError::none);
        } else {
            s.permissions.live->expected = {};
            s.permissions.live->required.clear();
        }
        const auto guide = s.routes.setup(manager);
        QVERIFY(guide.setup.callback_url == site.callback.toString().toStdString());
        QCOMPARE(guide.webhook, site.webhook);
        QCOMPARE(guide.setup.account_consent, ConnectorConsent::unknown);
        QVERIFY(s.routes.begin(manager).authorization.isEmpty());
        for (const bool denied : {false, true}) {
            if (denied)
                s.permissions.live.reset();
            else
                ++s.permissions.live->setup_revision;
            const auto refused = s.routes.setup(manager);
            QVERIFY(!refused.setup.callback_url && refused.webhook.isEmpty());
        }
    }

    // I02. Unique owned input must be erased even when no provider takes it.
    void callbackMaterial_data() {
        QTest::addColumn<int>("exit");
        QTest::newRow("refused before queue") << 0;
        QTest::newRow("destroyed before dispatch") << 1;
        QTest::newRow("expired at dispatch") << 2;
    }
    void callbackMaterial() {
        QFETCH(int, exit);
        Store s(migrated, *key);
        Replies out;
        erased = false;
        {
            Routes routes(site, s.grants, s.provider, s.clock);
            auto input = callback_for(routes.begin(manager));
            if (exit == 0)
                input.destination = site.webhook;
            input.code.detach();
            QVERIFY(input.code.isDetached() && !input.code.isEmpty());
            watched = reinterpret_cast<std::uintptr_t>(input.code.constData());
            length = size_t(input.code.size());
            routes.callback(std::move(input), out.sink());
            if (exit == 2) {
                s.clock.now += Routes::lifetime_ms;
                QCOMPARE(out.one().result, Result::expired);
            }
        }
        watched = 0;
        QVERIFY(s.provider.calls.empty());
        QVERIFY(erased);
    }

    // I03. End the response lifetime with provider calls still pending.
    // Retain all the completions, including after the deadlines have fired.
    void providerWorkOutlivesReplies() {
        Store s(migrated, *key);
        constexpr size_t limit = 32;
        std::vector<Replies> replies(limit);
        std::vector<std::function<void(Verification)>> pending;
        std::vector<Callback> requests;
        for (size_t i = 0; i < limit; ++i)
            requests.push_back(callback_for(s.routes.begin(manager)));
        s.clock.now += Routes::lifetime_ms - 1;
        for (size_t i = 0; i < limit; ++i) {
            s.routes.callback(std::move(requests[i]), replies[i].sink());
            QCoreApplication::processEvents();
            QCOMPARE(s.provider.calls.size(), i + 1);
            pending.push_back(s.provider.complete);
        }
        ++s.clock.now;
        QVERIFY(QTest::qWaitFor(
            [&] {
                return std::all_of(replies.begin(), replies.end(), [](const Replies &r) {
                    return r.seen->size() == 1 && r.seen->front().status >= 400;
                });
            },
            2000));
        Replies blocked;
        s.routes.callback(callback_for(s.routes.begin(manager)), blocked.sink());
        QCoreApplication::processEvents();
        QCOMPARE(s.provider.calls.size(), limit);
        QCOMPARE(blocked.one().result, Result::unavailable);

        pending.front()(proof);
        pending.front()(proof);
        QCOMPARE(replies.front().seen->size(), 1u);
        QCOMPARE(s.rows(), 0);
        Replies admitted, still_full;
        s.routes.callback(callback_for(s.routes.begin(manager)), admitted.sink());
        QCoreApplication::processEvents();
        QCOMPARE(s.provider.calls.size(), limit + 1);
        s.routes.callback(callback_for(s.routes.begin(manager)), still_full.sink());
        QCoreApplication::processEvents();
        QCOMPARE(s.provider.calls.size(), limit + 1);
        QCOMPARE(still_full.one().result, Result::unavailable);
    }

    // I04. A late result from before a successful link cannot displace a
    // subsequent denial on the current grant, even when it never enters SQL.
    void obsoleteFailure_data() {
        QTest::addColumn<bool>("verified");
        QTest::newRow("stale writer refusal") << true;
        QTest::newRow("late provider failure") << false;
    }
    void obsoleteFailure() {
        QFETCH(bool, verified);
        Store s(migrated, *key);
        Replies first, winner, denied;
        auto start = [&](Replies &out) {
            s.routes.callback(callback_for(s.routes.begin(manager)), out.sink());
            QCoreApplication::processEvents();
            return s.provider.complete;
        };
        const auto old = start(first);
        start(winner)(proof);
        QCOMPARE(winner.one().result, Result::linked);
        start(denied)(ProviderFailure::denied);
        QCOMPARE(denied.one().result, Result::denied);
        QCOMPARE(s.routes.health(manager).grant, Result::denied);
        if (verified)
            old(proof);
        else
            old(ProviderFailure::unavailable);
        QCOMPARE(first.one().result, verified ? Result::stale : Result::unavailable);
        QCOMPARE(s.routes.health(manager).grant, Result::denied);
    }
};

QTEST_GUILESS_MAIN(PatreonLifetimes)
#include "lifetimes.moc"
