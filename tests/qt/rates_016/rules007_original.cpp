// SPDX-License-Identifier: GPL-3.0-or-later
// RATES-016 implementation, I016A-1 (K17, 872.18): rate_sync_relation at the RULES-007 head.
// The v23 base reaches v25 (#1022), built since ACCT-012's v26 (1046.14) as the sealed v24 and
// v25 steps on the stopped base (776.95), because the production advance now continues to v26.
// There the sync relation still holds: the witness is true, store A's sync record reads, and an
// X24-style sync occurrence on store B's manual decision refuses (rate-sync-codecs-v1.md §4, X24).
#include "../acct_012/v26_entry.hpp"
#include "original_fixture.hpp"

namespace {
using namespace rates_016;
using storage_035_fixture::row;
using Refusal = RateStoreRefusal;

// The observed result, for the failure message: a refusal's ordinal or a value.
QString seen(const RateRevisionResult &result) {
    if (const auto *why = std::get_if<RateStoreRefusal>(&result))
        return QString("refusal %1").arg(int(*why));
    return "a value";
}
RateRevisionResult read(Store &s, std::optional<std::string> ref = {}) {
    return call<RateRevisionResult>(s, [&](const auto &ss) {
        const SqliteRateOverrideUnit unit(ss);
        return ref ? unit.revision(*ref) : unit.head();
    });
}
} // namespace

class Rates016Rules007Control final : public QObject {
    Q_OBJECT

    Bases b_;
    s3::DisposableFile v25_;

    std::unique_ptr<Store> fresh() {
        auto store = std::make_unique<Store>();
        v25_.copy_to(store->file);
        return store;
    }

  private slots:
    void initTestCase() {
        row([this] {
            b_.build();
            b_.v23.copy_to(v25_);
            rates_015::build_v24(v25_);
            acct_012_v26::build_v25(v25_);
            SqliteWriter writer;
            require(writer.open(v25_.path(), s3::setup_profile) == StorageError::none &&
                        storage_035_fixture::head(writer) == 25,
                    "The built v25 copy opens at head 25");
            s3::shutdown_writer(writer);
        });
    }

    void relation_holds_at_v25() {
        row([this] {
            auto s = fresh();
            s->open();
            require(call<bool>(*s, [](const auto &ss) { return detail::rate_sync_relation(ss); }),
                    "rate_sync_relation holds at the RULES-007 head");
        });
    }
    // Store A's closure on the v25 copy: head() returns the literal successor S1.
    void sync_record_reads_at_v25() {
        row([this] {
            auto s = fresh();
            insert_closure(*s, Closure{});
            s->open();
            const auto result = read(*s);
            const auto *snapshot = std::get_if<core::EffectiveRateSnapshot>(&result);
            require(snapshot &&
                        rate_fixture::snapshot_bytes(*snapshot) == rate_fixture::snapshot_bytes(s1),
                    "Store A's sync record reads at v25, got " + seen(result));
        });
    }
    // Store B plus an RSO1 row on the manual decision M2 (X24's first case): revision("B2").
    void sync_occurrence_on_manual_decision_refuses_at_v25() {
        row([this] {
            auto s = fresh();
            s->open();
            save(*s, manual("K2", "E", "B2", "V2", "M2", false), manual_basis);
            s->close();
            insert_closure(*s, closure_b());
            occurrence("M2", "B2", x24_body)(*s);
            s->open();
            const auto result = read(*s, std::string("B2"));
            const auto *why = std::get_if<Refusal>(&result);
            require(why && *why == Refusal::invalid_retained_data,
                    "An X24-style sync occurrence on a manual decision refuses at v25, got " +
                        seen(result));
        });
    }
};

QTEST_GUILESS_MAIN(Rates016Rules007Control)
#include "rules007_original.moc"
