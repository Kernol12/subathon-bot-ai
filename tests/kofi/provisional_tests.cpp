// SPDX-License-Identifier: GPL-3.0-or-later
#include <kofi/provisional.hpp>
#include <subathon/server/kofi_webhook.hpp>

#include <QTest>

namespace {
using namespace subathon;
using namespace server::kofi_webhook;
using adapter::Failure;

const intake::Scope source{"fixture", "kofi", "example", "payments"};

// K1-K10 fixture shape is unverified, third-party, not confirmed by Ko-fi.
// https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/ read 2026-12-14, verification.md.
// Every field value except the category label is invented for this test.
constexpr QByteArrayView media = "application/x-www-form-urlencoded";
const QByteArray fixture = R"({
    "verification_token":"example + label",
    "message_id":" Item+One ",
    "timestamp":"1970-01-01T00:00:01.234Z",
    "type":"Donation",
    "amount":"12.3400",
    "currency":"EUR",
    "kofi_transaction_id":"reference",
    "is_public":false,
    "unknown":{"confirmed":true, "account":"ignored"}
})";

// K2 unverified, third-party, not confirmed by Ko-fi.
// https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/ read 2026-12-14.
QByteArray form(const QByteArray &json) {
    return "data=" + json.toPercentEncoding().replace("%20", "+");
}

QByteArrayView expected(const intake::Scope &scope) {
    return scope == source ? QByteArrayView("example + label") : QByteArrayView{};
}

class ProvisionalTests final : public QObject {
    Q_OBJECT
  private slots:
    // K1-K10 unverified, third-party, not confirmed by Ko-fi.
    // https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/ read 2026-12-14.
    void verifiedFieldsReachOnlyAuditIntake() {
        const auto result =
            adapter::receive(adapter::provisional_verifier(expected), source, media, form(fixture));
        const auto *item = std::get_if<intake::Item>(&result);
        QVERIFY(item);
        QCOMPARE(item->identifier, std::optional{QByteArray(" Item+One ")});
        QCOMPARE(item->facts.event_type, "Donation");
        QCOMPARE(item->facts.source_timestamp_utc_ms, std::optional<std::int64_t>{1234});
        QCOMPARE(item->source_time, intake::SourceTimeQuality::unreliable);
        const core::ReceiptMoney money{"12.3400", "EUR"};
        QCOMPARE(item->facts.money, std::optional{money});
        const core::ReceiptLinkReference reference{"kofi_transaction_id", "reference"};
        QCOMPARE(item->facts.payment_reference, std::optional{reference});
        QCOMPARE(item->normalized, QByteArray("KOF1\1\1", 6));
        QCOMPARE(item->evidence, core::PaymentEvidence::unknown);
        QVERIFY(!item->activity && !item->facts.actor_id && !item->facts.actor_display_name &&
                !item->facts.activity_reference && item->disjointness_proof.isEmpty());
    }

    // K1-K3 unverified, third-party, not confirmed by Ko-fi.
    // https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/ read 2026-12-14.
    void invalidOrAmbiguousVerificationNeverSubmits() {
        QObject qt;
        int submissions = 0;
        Binding binding{"/fixture",
                        qt,
                        {source, {1, 2, 3, "example"}, "profile"},
                        adapter::provisional_verifier(expected),
                        [&](auto, auto, auto) {
                            ++submissions;
                            return server::StorageError::queue_full;
                        }};
        QList<int> statuses;
        const auto send = [&](const QByteArray &body) {
            handle({"POST", "/fixture", media, body}, binding,
                   Reply([](auto post) { post(); }, [&](int code) { statuses.append(code); }));
            QCoreApplication::sendPostedEvents(&qt, QEvent::MetaCall);
        };
        const auto original = form(fixture);
        binding.source.scope.account = "unconfigured";
        send(original);
        binding.source.scope = source;
        send(form(QByteArray(fixture).replace("example + label", "Example + label")));
        send(form(QByteArray(fixture).replace("verification_token", "missing")));
        send(form(QByteArray(fixture).replace("example + label", "")));
        send(form(QByteArray(fixture).replace(R"("example + label")", "false")));
        send(form(QByteArray(fixture).insert(1, R"("verification_\u0074oken":"other",)")));
        send(original + "&" + original);
        send(original + "%");
        QCOMPARE(statuses, QList<int>({503, 403, 400, 400, 400, 400, 400, 400}));
        QCOMPARE(submissions, 0);
        send(original);
        QCOMPARE(submissions, 1);
        QCOMPARE(statuses.back(), 503); // Synthetic intake refuses admission.
    }

    // K1, K4-K10 unverified, third-party, not confirmed by Ko-fi.
    // https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/ read 2026-12-14.
    void ambiguousOrLossyProjectionIsRejected() {
        const auto verify = adapter::provisional_verifier(expected);
        for (const auto &json : {QByteArray(fixture).replace("message_id", "missing"),
                                 QByteArray(fixture).replace(".234Z", ".2345Z"),
                                 QByteArray(fixture).replace("Donation", "unknown"),
                                 QByteArray(fixture).replace(R"("12.3400")", "12.34"),
                                 QByteArray(fixture).insert(1, R"("currency":"USD",)"),
                                 QByteArray(fixture).replace("kofi_transaction_id", "missing"),
                                 QByteArray(fixture).replace("false", R"("false")")}) {
            const auto result = adapter::receive(verify, source, media, form(json));
            QVERIFY(std::holds_alternative<Failure>(result));
            QCOMPARE(std::get<Failure>(result), Failure::malformed);
        }
        QVERIFY(std::holds_alternative<Failure>(
            adapter::receive(verify, source, "application/json", form(fixture))));
    }
};
} // namespace

QTEST_GUILESS_MAIN(ProvisionalTests)
#include "provisional_tests.moc"
