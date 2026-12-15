// SPDX-License-Identifier: GPL-3.0-or-later
#include <kofi/provisional.hpp>
#include <subathon/server/kofi_webhook.hpp>

#include "../fakes/receipt_repository.hpp"

#include <QTest>
#include <thread>

namespace {
using namespace subathon;
using namespace server;
using namespace server::kofi_webhook;
using Status = intake::IntakeStatus;
using Disposition = core::ReceiptDisposition;

// Default simulation labels for exercising the route independently of decoding.
constexpr Request post{"POST", "/payments", "synthetic", "accepted"};
const intake::Selection configured{
    {"installation", "kofi", "account", "stream"}, {1, 7, 2, "generation"}, "profile"};
const core::ReceiptIdentity expected_identity{
    {"kofi", "account"},
    QByteArray::fromHex("0000000673747265616d000000077061796d656e740000000a6d6573736167655f6964")
        .toStdString(),
    " MiXeD "};
const core::ReceiptFacts expected_facts{"example.payment",
                                        1,
                                        1200,
                                        {},
                                        {},
                                        core::ReceiptMoney{"12.3400", "EUR"},
                                        core::ReceiptLinkReference{"payment", "example"},
                                        {}};

struct Simulation {
    QObject qt;
    adapter::VerifiedPayment payment{" MiXeD ",
                                     "example.payment",
                                     expected_facts.money,
                                     1200,
                                     expected_facts.payment_reference,
                                     {},
                                     adapter::Category::tip,
                                     adapter::Privacy::private_only,
                                     core::PaymentEvidence::unconfirmed};
    QList<int> replies;
    QList<std::function<void()>> io;
    tests::FakeReceiptRepository store;
    QList<intake::Item> deliveries;
    Completion finish;
    int verifications{};
    StorageError admission{StorageError::none};
    Binding binding{
        "/payments", qt, configured,
        [this](const intake::Scope &scope, QByteArrayView type,
               QByteArrayView body) -> adapter::Verification {
            ++verifications;
            if (scope != configured.scope || QThread::currentThread() != qt.thread())
                return adapter::Failure::unavailable;
            if (body == "rejected")
                return adapter::Failure::invalid_verification;
            if (type != "synthetic" || (body != "accepted" && body != "accepted with extra fields"))
                return adapter::Failure::malformed;
            return payment;
        },
        [this](intake::Selection source, intake::Item item, Completion done) {
            if (source.scope != configured.scope || source.fence != configured.fence ||
                source.profile != configured.profile || QThread::currentThread() != qt.thread())
                return StorageError::invalid_work;
            deliveries.append(std::move(item));
            finish = std::move(done);
            return admission;
        }};

    Reply reply() {
        return {[this](auto send) { io.append(std::move(send)); },
                [this](int status) { replies.append(status); }};
    }
    void flush() {
        QCoreApplication::sendPostedEvents(&qt, QEvent::MetaCall);
        while (!io.empty())
            io.takeFirst()();
    }
    void send(Request request = post) {
        handle(request, binding, reply());
        flush();
    }

    // Exercise the shipped ACCT-001 equality decision over the disposable
    // repository. Simulate API-006's selection, capture and writer completion.
    std::pair<intake::IntakeOutcome, Proof> record() {
        const auto &item = deliveries.back();
        const auto frame = [](const QByteArray &s) {
            return QByteArray(3, '\0') + char(s.size()) + s;
        };
        const auto &scope = binding.source.scope;
        const core::ReceiptIdentity identity{
            {scope.provider.toStdString(), scope.account.toStdString()},
            (frame(scope.stream) + frame(item.role) + frame(item.identifier_namespace))
                .toStdString(),
            item.identifier.value().toStdString()};
        const auto result = ReceiptIntake(store).ingest(
            {identity, item.facts, {2000 + deliveries.size(), "connection", "config", "context"}});
        const auto &row = store.records().at(result.receipt_id.value - 1);
        const auto status = result.disposition == Disposition::created ? Status::held
                            : result.disposition == Disposition::retry ? Status::exact_replay
                                                                       : Status::conflict;
        intake::AttemptLocator locator{row.id, qint64(row.attempts.size())};
        return {{StorageError::none,
                 SqliteWorkResult{TransactionOutcome::committed, WorkError::none, QVariant(true)},
                 intake::IntakeResult{status, locator}},
                {locator, row.identity, row.original_facts, row.attempts.back()}};
    }
    void settle() {
        auto [outcome, proof] = record();
        finish(outcome, proof);
        flush();
    }
};

class WebhookTests final : public QObject {
    Q_OBJECT
  private slots:
    void onlyBoundedConfiguredPostReachesVerification() {
        Simulation s;
        const QByteArray huge(body_limit + 1, 'x');
        s.send({"GET", post.target, post.content_type, post.body});
        s.send({"POST", "/payments?other", post.content_type, post.body});
        s.send({"POST", post.target, post.content_type, huge});
        s.send({"POST", post.target, post.content_type, {}});
        QCOMPARE(s.replies, QList<int>({405, 404, 413, 400}));
        QCOMPARE(s.verifications, 0);
        QVERIFY(s.deliveries.empty());
    }

    void verificationMustSucceedBeforeIntake() {
        Simulation s;
        for (auto body : {"rejected", "ambiguous", "malformed"})
            s.send({"POST", post.target, post.content_type, body});
        s.binding.verify = {};
        s.send();
        QCOMPARE(s.replies, QList<int>({403, 400, 400, 503}));
        QCOMPARE(s.verifications, 3);
        QVERIFY(s.deliveries.empty());
    }

    // K1-K10, https://ko-fi.com/manage/webhooks (owner-redacted text, 15 Dec 2026).
    // Invented inputs for the local profile. K2 exclusivity and K4-K9 requiredness
    // are unverified, third-party, not confirmed by Ko-fi.
    // https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/ read 2026-12-14.
    void authenticatedTipTypeConflictAndOriginalRetry() {
        Simulation s;
        s.binding.verify = adapter::provisional_verifier([](const intake::Scope &scope) {
            return scope == configured.scope ? QByteArrayView("synthetic only") : QByteArrayView{};
        });
        const QByteArray tip = R"({
            "verification_token":"synthetic only", "message_id":" MiXeD ",
            "type":"Tip", "amount":"9007199254740993.0100", "currency":"CHF",
            "kofi_transaction_id":"local reference", "timestamp":"1970-01-01T00:00:04Z",
            "is_public":false, "message":"discard this fixture text"
        })";
        const auto send = [&](const QByteArray &json) {
            const auto body = "data=" + json.toPercentEncoding();
            s.send({"POST", post.target, "application/x-www-form-urlencoded", body});
        };
        send(QByteArray(tip).replace("synthetic only", "synthetic only "));
        send(QByteArray(tip).insert(1, R"("verification_token":"synthetic only",)"));
        QCOMPARE(s.replies, QList<int>({403, 400}));
        QVERIFY(s.deliveries.empty() && s.store.records().empty());

        const auto donation = QByteArray(tip).replace("Tip", "Donation");
        for (const auto &json : {tip, donation, tip}) {
            const auto before = s.replies.size();
            const auto attempts = s.deliveries.size();
            send(json);
            QCOMPARE(s.replies.size(), before);
            QCOMPARE(s.deliveries.size(), attempts + 1);
            const auto &item = s.deliveries.back();
            QCOMPARE(item.normalized, QByteArray("KOF1\1\1", 6));
            QCOMPARE(item.evidence, core::PaymentEvidence::unknown);
            QVERIFY(!item.activity && item.disjointness_proof.isEmpty());
            s.settle();
            QCOMPARE(s.replies.size(), before + 1);
        }
        QCOMPARE(s.replies, QList<int>({403, 400, 200, 409, 200}));
        QCOMPARE(s.store.records().size(), 1U);
        const auto &row = s.store.records().front();
        QCOMPARE(row.identity, expected_identity);
        const core::ReceiptFacts original{
            "Tip",
            1,
            4000,
            {},
            {},
            core::ReceiptMoney{"9007199254740993.0100", "CHF"},
            core::ReceiptLinkReference{"kofi_transaction_id", "local reference"},
            {}};
        QCOMPARE(row.original_facts, original);
        QCOMPARE(row.original_arrival.server_timestamp_utc_ms, 2001);
        QCOMPARE(row.attempts.size(), 3U);
        QCOMPARE(row.attempts[0].disposition, Disposition::created);
        QCOMPARE(row.attempts[1].disposition, Disposition::conflict);
        auto changed = original;
        changed.event_type = "Donation";
        QCOMPARE(row.attempts[1].observed_facts, changed);
        QCOMPARE(row.attempts[2].disposition, Disposition::retry);
        QCOMPARE(row.attempts[2].observed_facts, original);
        QCOMPARE(row.attempts[2].arrival.server_timestamp_utc_ms, 2003);
    }

    void ownedQtHandoffPreservesExactFactsAndPrivacy() {
        Simulation s;
        std::thread io([&] {
            QByteArray bytes("accepted");
            handle({"POST", post.target, post.content_type, bytes}, s.binding, s.reply());
            bytes.fill('x');
        });
        io.join();
        QCOMPARE(s.verifications, 0);
        s.flush();
        QCOMPARE(s.deliveries.size(), 1);
        const auto &item = s.deliveries.front();
        QCOMPARE(item.identifier, std::optional{QByteArray(" MiXeD ")});
        QCOMPARE(item.facts, expected_facts);
        QCOMPARE(item.source_time, intake::SourceTimeQuality::unreliable);
        QCOMPARE(item.evidence, core::PaymentEvidence::unconfirmed);
        QCOMPARE(item.normalized, QByteArray("KOF1\1\1", 6));
        QCOMPARE(item.kind, ContributionObservationKind::support);
        QCOMPARE(item.award_class, "individual");
        QVERIFY(!item.activity && !item.aggregate_metric && item.position.isEmpty() &&
                item.membership_proof.isEmpty() && item.disjointness_proof.isEmpty());
        QVERIFY(s.io.empty() && s.replies.empty());
        auto [outcome, proof] = s.record();
        QCOMPARE(proof.identity, expected_identity);
        s.finish(outcome, proof);
        QVERIFY(s.replies.empty());
        s.flush();
        QCOMPARE(s.replies, QList<int>({200}));
    }

    void unreportedDetailsStayUnknown() {
        Simulation s;
        s.payment = {"example", "example.payment", {}, {}, {}, {}};
        s.send();
        QCOMPARE(s.deliveries.size(), 1);
        const auto &item = s.deliveries.front();
        QVERIFY(!item.facts.money && !item.facts.source_timestamp_utc_ms &&
                !item.facts.payment_reference && !item.facts.activity_reference);
        QCOMPARE(item.source_time, intake::SourceTimeQuality::absent);
        QCOMPARE(item.evidence, core::PaymentEvidence::unknown);
        QCOMPARE(item.normalized, QByteArray("KOF1\0\0", 6));
    }

    void missingIdentityOrInvalidMoneyStopsBeforeIntake() {
        Simulation s;
        s.payment.message_id.clear();
        s.send();
        s.payment.message_id = "example";
        s.payment.money->original_decimal = "12.?";
        s.send();
        s.payment.money = core::ReceiptMoney{"1", ""};
        s.send();
        QCOMPARE(s.replies, QList<int>({400, 400, 400}));
        QVERIFY(s.deliveries.empty());
    }

    void retriesKeepOneOriginalAndDistinctAttempts() {
        Simulation s;
        for (auto body : {"accepted", "accepted with extra fields"}) {
            s.send({"POST", post.target, post.content_type, body});
            QVERIFY(s.finish);
            s.settle();
        }
        QCOMPARE(s.deliveries.size(), 2);
        const auto &a = s.deliveries.front();
        const auto &b = s.deliveries.back();
        QVERIFY(!a.key.isEmpty() && !b.key.isEmpty() && a.key != b.key);
        QCOMPARE(a.normalized, b.normalized);
        QCOMPARE(a.evidence, b.evidence);
        QCOMPARE(s.replies, QList<int>({200, 200}));
        QCOMPARE(s.store.records().size(), 1U);
        const auto &row = s.store.records().front();
        QCOMPARE(row.original_facts, expected_facts);
        QCOMPARE(row.original_arrival.server_timestamp_utc_ms, 2001);
        QCOMPARE(row.attempts.size(), 2U);
        QCOMPARE(row.attempts.back().arrival.server_timestamp_utc_ms, 2002);
        QCOMPARE(row.attempts.back().disposition, Disposition::retry);
    }

    void conflictingPrecisionIsRetainedEvenOnRecovery() {
        Simulation s;
        s.send();
        QVERIFY(s.finish);
        s.settle();
        s.payment.money->original_decimal = "12.34";
        s.send();
        auto [outcome, proof] = s.record();
        QCOMPARE(outcome.result->status, Status::conflict);
        s.finish(outcome, proof);
        // A second conflicting delivery is a distinct attempt. Simulate the
        // owner recovering that attempt after settlement, before completion.
        s.send();
        auto [recovered, retained] = s.record();
        QCOMPARE(recovered.result->status, Status::conflict);
        recovered.result->status = Status::exact_replay;
        s.finish(recovered, retained);
        s.flush();
        s.payment.money = expected_facts.money;
        s.send();
        s.settle();
        QCOMPARE(s.replies, QList<int>({200, 409, 409, 200}));
        QCOMPARE(s.store.records().size(), 1U);
        const auto &row = s.store.records().front();
        QCOMPARE(row.original_facts, expected_facts);
        QCOMPARE(row.attempts.size(), 4U);
        QCOMPARE(row.attempts[1].observed_facts.money->original_decimal, "12.34");
        QCOMPARE(row.attempts[1].disposition, Disposition::conflict);
        QCOMPARE(row.attempts[2].disposition, Disposition::conflict);
        QCOMPARE(row.attempts[3].disposition, Disposition::retry);
    }

    void noSuccessWithoutMatchingDurableAttempt() {
        Simulation s;
        s.send();
        QVERIFY(s.finish);
        const auto [base, receipt] = s.record();
        const auto refuse = [&](auto change) {
            auto result = base;
            auto proof = receipt;
            change(result, proof);
            s.finish(result, proof);
            s.flush();
            s.send();
        };
        refuse([](auto &o, auto &) { o.result->attempt.reset(); });
        refuse([](auto &o, auto &) { o.result->status = Status::unproved; });
        refuse([](auto &o, auto &) { o.result->status = Status::stale; });
        refuse([](auto &o, auto &) { o.completion.reset(); });
        refuse([](auto &o, auto &) {
            std::get<SqliteWorkResult>(*o.completion).transaction =
                TransactionOutcome::outcome_unknown;
        });
        refuse([](auto &o, auto &) {
            std::get<SqliteWorkResult>(*o.completion).error = WorkError::work_exception;
        });
        refuse([](auto &, auto &p) { ++p.locator.ordinal; });
        refuse([](auto &, auto &p) { p.identity.origin.source_account = "other"; });
        auto replay = base;
        replay.result->status = Status::exact_replay;
        s.finish(replay, {});
        s.flush();
        QCOMPARE(s.replies, QList<int>(9, 503));
    }

    void refusalDisconnectAndLateCompletion() {
        Simulation s;
        s.admission = StorageError::queue_full;
        s.send();
        QCOMPARE(s.replies, QList<int>({503}));
        s.admission = StorageError::none;
        auto disconnected = s.reply();
        handle(post, s.binding, disconnected);
        s.flush();
        QVERIFY(s.finish);
        const auto [outcome, proof] = s.record();
        s.finish(outcome, proof);
        disconnected.revoke();
        s.flush();
        QCOMPARE(s.replies, QList<int>({503}));
        s.send();
        s.finish({}, {});
        s.finish(outcome, proof);
        s.flush();
        QCOMPARE(s.replies, QList<int>({503, 503}));
    }
};
} // namespace

QTEST_GUILESS_MAIN(WebhookTests)
#include "webhook_tests.moc"
