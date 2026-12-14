// SPDX-License-Identifier: GPL-3.0-or-later
// #353, approved EPIC-012 r2. Only typed, synthetic inputs. No listener or live I/O.
#include "fixture.hpp"

using namespace patreon_test;

class PatreonTests final : public QObject {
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
    void init() {
        qt_test_support::fail_on_sql_warnings();
        QTest::failOnWarning(
            QRegularExpression(".*(synthetic (consent|grant|webhook) marker|sample-attempt-).*"));
    }

    // Green control distinguishes fixture or migration failure from missing behavior.
    void repositoryControl() {
        Store s(migrated, *key);
        QVERIFY(!s.load());
        const auto result = s.writer.run_idle_owner_work([&](SqliteWorkContext context) {
            const auto unit = context.begin();
            const unsigned char marker[]{'t', 'e', 's', 't'};
            require(std::holds_alternative<CredentialStaged>(
                        CredentialRepository(unit, *key).stage_put(scope(), marker)),
                    "Stage disposable marker");
            unit.commit();
            return QVariant(true);
        });
        QCOMPARE(result.error, WorkError::none);
        const auto value = s.load();
        QVERIFY(value && credential_test_support::blob(value->bytes()) == "test");
        QVERIFY(!s.load(scope("different")));
    }

    void installationBeforeConsent() {
        Store s(migrated, *key);
        auto missing = site;
        missing.client_provisioned = false;
        Routes setup(missing, s.grants, s.provider, s.clock);
        const auto guide = setup.setup(manager);
        QCOMPARE(guide.result, Result::setup_required);
        QCOMPARE(guide.setup.installation, ConnectorInstallation::missing);
        QCOMPARE(guide.setup.application_registration, ConnectorSupport::supported);
        QCOMPARE(guide.setup.webhook_setup, ConnectorSupport::supported);
        QVERIFY(guide.setup.callback_url == site.callback.toString().toStdString());
        QCOMPARE(guide.webhook, site.webhook);
        QCOMPARE(guide.setup.browser_link, ConnectorLink::needs_setup);
        const auto blocked = setup.begin(manager);
        QCOMPARE(blocked.result, Result::setup_required);
        QVERIFY(blocked.authorization.isEmpty());
        QVERIFY(s.provider.calls.empty());
        QCOMPARE(s.rows(), 0);
    }

    void directAuthorization() {
        Store s(migrated, *key);
        const auto guide = s.routes.setup(manager);
        QCOMPARE(guide.result, Result::ready);
        QCOMPARE(guide.setup.account_consent, ConnectorConsent::missing);
        QCOMPARE(guide.setup.browser_link, ConnectorLink::available);
        const auto link = s.routes.begin(manager);
        QCOMPARE(link.result, Result::ready);
        QCOMPARE(link.authorization.adjusted(QUrl::RemoveQuery),
                 QUrl("https://www.patreon.com/oauth2/authorize"));
        const QUrlQuery query(link.authorization);
        QCOMPARE(query.queryItems().size(), 5);
        QCOMPARE(query.queryItemValue("response_type"), "code");
        QCOMPARE(query.queryItemValue("client_id"), "public-client");
        QCOMPARE(query.queryItemValue("redirect_uri", QUrl::FullyDecoded),
                 site.callback.toString());
        const auto requested =
            query.queryItemValue("scope", QUrl::FullyDecoded).toLatin1().split(' ');
        QVERIFY(Scopes(requested.begin(), requested.end()) == scopes);
        QCOMPARE(query.queryItemValue("state"), "sample-attempt-1");
        const auto next = s.routes.begin(manager);
        QCOMPARE(next.result, Result::ready);
        QVERIFY(!callback_for(next).state.isEmpty());
        QVERIFY(callback_for(next).state != callback_for(link).state);
        QVERIFY(s.provider.calls.empty());
        QCOMPARE(s.rows(), 0);
    }

    void unauthorizedManagement() {
        Store s(migrated, *key);
        const Initiator other{"operator", "different-session"};
        QCOMPARE(s.routes.setup(other).result, Result::forbidden);
        QCOMPARE(s.routes.begin(other).result, Result::forbidden);
        QCOMPARE(s.routes.disconnect(other), Result::forbidden);
        QCOMPARE(s.routes.health(other).grant, Result::forbidden);
        QCOMPARE(s.clock.serial, 0);
        QCOMPARE(s.rows(), 0);
    }

    void callbackRejections_data() {
        QTest::addColumn<Result>("expected");
        QTest::newRow("unknown state") << Result::invalid_callback;
        QTest::newRow("wrong hosted destination") << Result::invalid_callback;
        QTest::newRow("expired") << Result::expired;
        QTest::newRow("consent declined") << Result::denied;
        QTest::newRow("oversize code") << Result::too_large;
        QTest::newRow("authority withdrawn") << Result::forbidden;
        QTest::newRow("setup replaced") << Result::stale;
    }
    void callbackRejections() {
        QFETCH(Result, expected);
        Store s(migrated, *key);
        const auto link = s.routes.begin(manager);
        auto input = callback_for(link);
        const QByteArray row = QTest::currentDataTag();
        if (row == "unknown state")
            input.state = "unknown";
        if (row == "wrong hosted destination")
            input.destination = site.webhook;
        if (row == "expired")
            s.clock.now += Routes::lifetime_ms;
        if (row == "consent declined") {
            input.code.clear();
            input.denied = true;
        }
        if (row == "oversize code")
            input.code.fill('x', Routes::field_limit + 1);
        if (row == "authority withdrawn")
            s.permissions.live.reset();
        if (row == "setup replaced")
            ++s.permissions.live->setup_revision;
        Replies out;
        s.routes.callback(input, out.sink());
        const auto rejected = out.one();
        QCOMPARE(rejected.result, expected);
        QVERIFY(rejected.status >= 400 && rejected.status < 600);
        if (input.denied) {
            Replies again;
            s.routes.callback(callback_for(link), again.sink());
            QCOMPARE(again.one().result, Result::invalid_callback);
        }
        QVERIFY(s.provider.calls.empty());
        QCOMPARE(s.rows(), 0);
    }

    void consumeBeforeExchangeAndCommitOnce() {
        Store s(migrated, *key);
        const auto link = s.routes.begin(manager);
        QCOMPARE(link.result, Result::ready);
        auto request = callback_for(link);
        Replies out;
        std::thread worker([&] { s.routes.callback(request, out.sink()); });
        worker.join();
        request.code.clear();
        QVERIFY(s.provider.calls.empty());
        QVERIFY(QTest::qWaitFor([&] { return !s.provider.calls.empty(); }, 2000));
        QCOMPARE(s.provider.thread, thread());
        const auto &call = s.provider.calls.front();
        QCOMPARE(call.client_id, site.client_id);
        QCOMPARE(call.redirect, site.callback);
        QCOMPARE(call.setup_revision, site.revision);
        QVERIFY(call.code == "synthetic consent marker");
        QVERIFY(out.seen->empty());
        QCOMPARE(s.rows(), 0);
        Replies replay;
        s.routes.callback(callback_for(link), replay.sink());
        QCOMPARE(replay.one().result, Result::invalid_callback);
        QCOMPARE(s.provider.calls.size(), 1u);
        auto complete = s.provider.complete;
        complete(proof);
        complete(ProviderFailure::denied);
        const auto response = out.one();
        QCOMPARE(response.result, Result::linked);
        QCOMPARE(response.status, 200);
        QVERIFY(s.load());
        const auto health = s.routes.health(manager);
        QCOMPARE(health.grant, Result::linked);
        QCOMPARE(health.report.account_consent, ConnectorConsent::granted);
        QVERIFY(health.report.connection != ConnectorConnection::connected);
        QCOMPARE(health.report.capabilities.feature_support(ConnectorFeature::gap_replay),
                 ConnectorSupport::unknown);
        QCOMPARE(s.routes.disconnect(manager), Result::disconnected);
        QCOMPARE(s.routes.health(manager).report.account_consent, ConnectorConsent::missing);
    }

    void completionFailure_data() {
        QTest::addColumn<Result>("expected");
        QTest::newRow("provider unavailable") << Result::unavailable;
        QTest::newRow("revoked") << Result::revoked;
        QTest::newRow("denied") << Result::denied;
        QTest::newRow("no owner proof") << Result::unverified_source;
        QTest::newRow("missing scopes") << Result::insufficient_scope;
        QTest::newRow("authority lost during exchange") << Result::forbidden;
    }
    void completionFailure() {
        QFETCH(Result, expected);
        Store s(migrated, *key);
        Replies out;
        s.routes.callback(callback_for(s.routes.begin(manager)), out.sink());
        QCoreApplication::processEvents();
        QVERIFY2(s.provider.complete, "A bound callback must reach verification");
        auto evidence = proof;
        switch (expected) {
        case Result::unavailable:
            s.provider.complete(ProviderFailure::unavailable);
            break;
        case Result::revoked:
            s.provider.complete(ProviderFailure::revoked);
            break;
        case Result::denied:
            s.provider.complete(ProviderFailure::denied);
            break;
        case Result::unverified_source:
            evidence.owner.reset();
            s.provider.complete(evidence);
            break;
        case Result::insufficient_scope:
            evidence.granted.reset();
            s.provider.complete(evidence);
            break;
        case Result::forbidden:
            s.permissions.live.reset();
            s.provider.complete(proof);
            break;
        default:
            QFAIL("Unspecified example");
        }
        const auto reply = out.one();
        QCOMPARE(reply.result, expected);
        QVERIFY(reply.status >= 400 && reply.status < 600);
        QCOMPARE(s.rows(), 0);
        if (expected != Result::forbidden)
            QCOMPARE(s.routes.health(manager).grant, expected);
    }

    void revokedCallbackResponse() {
        Store s(migrated, *key);
        Replies out;
        s.routes.callback(callback_for(s.routes.begin(manager)), out.sink());
        QCoreApplication::processEvents();
        QVERIFY2(s.provider.complete, "Callback awaiting verification");
        out.revoked->store(true);
        s.provider.complete(ProviderFailure::unavailable);
        QCoreApplication::processEvents();
        QVERIFY(out.seen->empty());
        QCOMPARE(s.rows(), 0);
    }

    void guardedWrite() {
        Store s(migrated, *key);
        auto extra = proof;
        // Patreon documents previously approved scopes may be retained.
        extra.granted->insert("identity.memberships");
        QCOMPARE(s.grants.install(initial, extra), Result::linked);
        QVERIFY(s.permissions.calls == std::vector{Operation::callback});
        QCOMPARE(s.rows(), 1);
        const auto stored = s.load();
        QVERIFY(stored &&
                credential_test_support::blob(stored->bytes()).contains(proof.grant_material));
        QVERIFY(!s.load(scope("different")));
        const auto state = s.grants.read(manager, Operation::health);
        QCOMPARE(state.consent, ConnectorConsent::granted);
        QVERIFY(state.attempt && state.attempt->grant_revision != 0);
        QCOMPARE(s.grants.install(initial, proof), Result::stale);
        const auto again = s.load();
        QVERIFY(again && credential_test_support::blob(again->bytes()) ==
                             credential_test_support::blob(stored->bytes()));
    }

    void guardRefusal_data() {
        QTest::addColumn<Result>("expected");
        QTest::newRow("permission") << Result::forbidden;
        QTest::newRow("session") << Result::forbidden;
        QTest::newRow("installation") << Result::stale;
        QTest::newRow("connector") << Result::stale;
        QTest::newRow("setup") << Result::stale;
        QTest::newRow("epoch") << Result::stale;
        QTest::newRow("revoked") << Result::revoked;
        QTest::newRow("changed source") << Result::stale;
        QTest::newRow("wrong account") << Result::unverified_source;
        QTest::newRow("wrong campaign") << Result::unverified_source;
        QTest::newRow("unknown source") << Result::unverified_source;
        QTest::newRow("unknown scopes") << Result::insufficient_scope;
        QTest::newRow("missing required scope") << Result::insufficient_scope;
        QTest::newRow("new scope required") << Result::insufficient_scope;
    }
    void guardRefusal() {
        QFETCH(Result, expected);
        Store s(migrated, *key);
        auto captured = initial;
        auto verified = proof;
        auto &live = s.permissions.live;
        const QByteArray row = QTest::currentDataTag();
        if (row == "permission")
            live.reset();
        if (row == "session")
            captured.initiator.session = "other";
        if (row == "installation")
            live->installation = "different";
        if (row == "connector")
            live->connector = "different";
        if (row == "setup")
            ++live->setup_revision;
        if (row == "epoch")
            ++live->authority_epoch;
        if (row == "revoked")
            live->revoked = true;
        if (row == "changed source")
            live->expected.campaign = "another";
        if (row == "wrong account")
            verified.owner->account = "another";
        if (row == "wrong campaign")
            verified.owner->campaign = "another";
        if (row == "unknown source")
            verified.owner.reset();
        if (row == "unknown scopes")
            verified.granted.reset();
        if (row == "missing required scope")
            verified.granted->erase("campaigns.members");
        if (row == "new scope required")
            live->required.insert("w:campaigns.webhook");
        QCOMPARE(s.grants.install(captured, verified), expected);
        QCOMPARE(s.rows(), 0);
    }

    void disconnectDuringExchange() {
        Store s(migrated, *key);
        QCOMPARE(s.grants.disconnect(initial), Result::disconnected);
        QCOMPARE(s.grants.install(initial, proof), Result::stale);
        const auto current = s.grants.read(manager, Operation::begin);
        QCOMPARE(current.consent, ConnectorConsent::missing);
        QVERIFY(current.attempt && current.attempt->grant_revision != 0);
        QCOMPARE(s.grants.install(*current.attempt, proof), Result::linked);
        QCOMPARE(s.grants.disconnect(initial), Result::stale);
        QVERIFY(s.load());
    }

    void commitAcknowledgementLost() {
        Store s(migrated, *key);
        QCOMPARE(testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                     s.writer, testing::WorkControlFault::lose_next_commit_ack),
                 StorageError::none);
        QCOMPARE(s.grants.install(initial, proof), Result::uncertain);
        QVERIFY(s.permissions.calls == std::vector{Operation::callback});
    }

    void completionMustBeNormal() {
        Store s(migrated, *key);
        const auto work = s.writer.run_idle_owner_work([](SqliteWorkContext context) -> QVariant {
            context.begin().commit();
            throw std::runtime_error("synthetic exception after commit");
        });
        QCOMPARE(work.transaction, TransactionOutcome::committed);
        QCOMPARE(work.error, WorkError::work_exception);
        QVERIFY(!work.value);
        QCOMPARE(publication(work, Result::linked), Result::unavailable);
    }

    void originalBodyAuthentication() {
        const auto message = notification();
        QVERIFY(authentic(message.body, message.signature, site.webhook_key));
        QVERIFY(!authentic(message.body.trimmed(), message.signature, site.webhook_key));
        QVERIFY(!authentic(message.body, message.signature, "other fixture"));
        QVERIFY(!authentic(message.body, {}, site.webhook_key));
        QVERIFY(!authentic(message.body, message.signature, {}));
    }

    void webhookFailures_data() {
        QTest::addColumn<Result>("expected");
        QTest::addColumn<int>("status");
        QTest::newRow("different body") << Result::unauthenticated << 401;
        QTest::newRow("absent signature") << Result::unauthenticated << 401;
        QTest::newRow("oversize body") << Result::too_large << 413;
        QTest::newRow("oversize trigger") << Result::too_large << 413;
        QTest::newRow("oversize signature") << Result::too_large << 413;
    }
    void webhookFailures() {
        QFETCH(Result, expected);
        QFETCH(int, status);
        Store s(migrated, *key);
        auto message = notification();
        const QByteArray row = QTest::currentDataTag();
        if (row == "different body")
            message.body = message.body.trimmed();
        if (row == "absent signature")
            message.signature.clear();
        if (row == "oversize body")
            message.body.fill(' ', Routes::body_limit + 1);
        if (row == "oversize trigger")
            message.trigger.fill('x', Routes::field_limit + 1);
        if (row == "oversize signature")
            message.signature.fill('a', Routes::field_limit + 1);
        Replies out;
        s.routes.webhook(message, out.sink());
        const auto failure = out.one();
        QCOMPARE(failure.result, expected);
        QCOMPARE(failure.status, status);
        QCOMPARE(s.routes.health(manager).webhook, expected);
        QVERIFY(s.provider.calls.empty());
        QCOMPARE(s.rows(), 0);
    }

    void signedNotificationHasNoReceiptIdentity() {
        Store s(migrated, *key);
        auto message = notification();
        for (const auto &trigger : {"members:update", "members:update", "members:delete"}) {
            message.trigger = trigger;
            Replies out;
            std::thread worker([&] { s.routes.webhook(message, out.sink()); });
            worker.join();
            const auto response = out.one();
            QCOMPARE(response.result, Result::identity_unknown);
            QCOMPARE(response.status, 503);
        }
        const auto health = s.routes.health(manager);
        QCOMPARE(health.webhook, Result::identity_unknown);
        QCOMPARE(health.report.capabilities.field_support("members:update",
                                                          ConnectorEventField::delivery_id),
                 ConnectorSupport::unknown);
        QCOMPARE(health.report.capabilities.field_support("members:update",
                                                          ConnectorEventField::payment_id),
                 ConnectorSupport::unknown);
        QVERIFY(s.provider.calls.empty());
        QCOMPARE(s.rows(), 0);
    }

    void revokedReply() {
        Store s(migrated, *key);
        Replies out;
        std::thread worker([&] { s.routes.webhook(notification(), out.sink()); });
        worker.join();
        out.revoked->store(true);
        QCoreApplication::processEvents();
        QVERIFY(out.seen->empty());
    }
};

QTEST_GUILESS_MAIN(PatreonTests)
#include "tests.moc"
