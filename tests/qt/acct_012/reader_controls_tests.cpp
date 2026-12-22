// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) upgrade controls for catalog step v26 (docs/AGENT_WORKFLOW.md, "one upgrade
// control per reader that exercises its normal entry point after advancing from the protected
// catalog to the proposed version"; examples.md R13). Each STORAGE-036 populated store's S23
// copy is advanced through the production list to N (32 since #1262), and every existing
// reader's normal entry expects its reviewed result unchanged: no side row reads as the legacy
// default.
// - The #941 readers R7-R13 run the STORAGE-036 entries that exercise them, as #730's
//   session_016/reader_rows.cpp lists them (E3 stranded included); each entry asserts its
//   reviewed v21 literal itself.
// - The four settlement carriers read base F1's original through their normal entries; each
//   expects the S23 routed value in full, with the gate clear and the default admission that the
//   fixture wrote (sqlite_financial_refunds_fixture.hpp link_support).
#include "../storage_035/v32_entry.hpp"
#include "../storage_036/reader_stores.hpp"

namespace {
namespace s35 = storage_035_fixture;

constexpr std::pair<const char *, const char *> routed_rows[] = {
    {"R7", "E7 rates"},    {"R8", "E6 definition"},     {"R8", "E6 instance"},
    {"R9", "E5 lookup"},   {"R9", "E5 resolution"},     {"R9", "E5 active"},
    {"R10", "E3 pending"}, {"R10", "E3 interrupted"},   {"R10", "E3 stranded"},
    {"R11", "E4 preview"}, {"R11", "E4 read"},          {"R12", "E1 dense"},
    {"R12", "E1 tagged"},  {"R12", "E1 contradictory"}, {"R13", "E2 preview"},
    {"R13", "E2 lookup"}};
constexpr const char *carriers[] = {"current state", "support conditions", "plan revision",
                                    "bundle snapshot"};

// What the four carriers return for base F1's original.
struct CarrierValues {
    std::optional<ContributionRecord> current;
    std::optional<ContributionEvidenceRecord> support;
    std::optional<core::ApplicationPlan> plan;
    std::optional<core::ContributionState> intent, snapshot;
};

// The S23 store of each base, and its copy advanced through the production list to N = 32.
struct V26Stores : ReaderStores {
    std::array<Owned, base_count> v26;
    std::array<MigrationResult, base_count> reports;
    V26Stores() {
        build_a();
        build_g();
        build_e();
        build_financial(false);
        build_financial(true);
        for (int base = 0; base < base_count; ++base) {
            v26[base] = copy_of(*stores[base].at(st::S23));
            SqliteWriter writer;
            require(writer.open(v26[base]->path(), s3::setup_profile) == StorageError::none,
                    "Open S23 for the production advance");
            reports[base] = s35::advance(writer);
            s3::shutdown_writer(writer);
        }
    }

    CarrierValues read(const s3::DisposableFile &stored, int carrier) const {
        const auto &file = fins[0]->file;
        const auto copy = copy_of(stored);
        CarrierValues out;
        SqliteWriter writer;
        require(writer.open(copy->path(), s3::setup_profile) == StorageError::none,
                "Open the carrier store");
        std::optional<std::string> failure;
        try {
            if (carrier < 2)
                finance::normal(qt_test_support::run_work(
                    writer,
                    [&](SqliteWorkContext context) -> QVariant {
                        SqliteContributionRepository repository(context);
                        auto tx = repository.begin();
                        if (carrier == 0)
                            out.current =
                                tx->find_activity({file.payment.origin, "support-v1", "s1"});
                        else
                            out.support = tx->find_receipt(file.payment.support_receipt);
                        tx->commit();
                        return 1;
                    },
                    10000));
            else
                in_unit(writer, [&](const auto &s) {
                    if (carrier == 2) {
                        out.plan =
                            SqliteApplicationPlanStore(s).find(finance::original_plan.plan_ref);
                        return;
                    }
                    const auto recorded = SqliteApplicationBundleStore(s).lookup(finance::original);
                    require(recorded && recorded->contribution,
                            "The original keeps its bundle and contribution snapshot");
                    out.intent = recorded->intent.expected_contribution_state;
                    out.snapshot = recorded->contribution->before;
                });
        } catch (const std::exception &e) {
            failure = e.what();
        }
        s3::shutdown_writer(writer);
        require(!failure, failure.value_or(""));
        return out;
    }
};

bool legacy(const core::ContributionConditions &c) {
    return c.settlement == core::SettlementGate::clear &&
           c.settlement_admission == core::SettlementAdmission{};
}

template <class Body> void check(Body body) {
    try {
        body();
    } catch (const std::exception &error) {
        QFAIL(error.what());
    }
}
} // namespace

class Acct012ReaderControlsTests final : public QObject {
    Q_OBJECT
    // Built once; released before the application ends, since the fixtures hold Qt SQL
    // connections (session_016/reader_rows.cpp, T730P2B-3).
    std::unique_ptr<V26Stores> stores_;

  private slots:
    void initTestCase() {
        check([&] { stores_ = std::make_unique<V26Stores>(); });
    }
    void cleanupTestCase() { stores_.reset(); }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void fullAdvance() {
        check([&] {
            for (const auto &report : stores_->reports)
                s3::expect_current(report, 32, 9);
        });
    }

    void readerUpgradeControl_data() {
        QTest::addColumn<int>("row");
        QTest::addColumn<bool>("via31");
        for (bool via : {false, true})
            for (int i = 0; i < int(std::size(routed_rows)); ++i)
                QTest::newRow((std::string(via ? "v31 " : "v23 ") + routed_rows[i].first + ": " +
                               routed_rows[i].second)
                                  .c_str())
                    << i << via;
    }

    // Control: the reader's normal entry on the store advanced to N gives its reviewed result
    // and leaves a read-only entry's file unchanged.
    void readerUpgradeControl() {
        QFETCH(int, row);
        QFETCH(bool, via31);
        check([&] {
            require(stores_ != nullptr, "The populated stores were built");
            const auto name = routed_rows[row].second;
            const auto entry = std::ranges::find_if(
                stores_->entries, [&](const ReaderEntry &e) { return e.name == QByteArray(name); });
            require(entry != stores_->entries.end(), "The STORAGE-036 entry exists");
            const auto file = copy_of(via31 ? *stores_->stores[entry->base].at(st::S23)
                                            : *stores_->v26[entry->base]);
            if (via31)
                scene_v32::upgrade(*file);
            else
                s3::expect_current(stores_->reports[entry->base], 32, 9);
            const auto before = file->seal();
            SqliteWriter writer;
            require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
                    "The ordinary writer opens the v26 store");
            std::optional<std::string> failure;
            try {
                entry->value(writer);
            } catch (const std::exception &e) {
                failure = e.what();
            }
            s3::shutdown_writer(writer);
            require(!failure, failure.value_or(""));
            require(entry->writes ||
                        (file->seal() == before && !QFileInfo::exists(file->path() + "-journal")),
                    "The stopped v26 file is unchanged");
        });
    }

    void carrierUpgradeControl_data() {
        QTest::addColumn<int>("carrier");
        for (int i = 0; i < int(std::size(carriers)); ++i)
            QTest::newRow(carriers[i]) << i;
    }

    // Control: each settlement carrier on F1 advanced to N equals its S23 routed value in full,
    // with the gate clear and the legacy default admission.
    void carrierUpgradeControl() {
        QFETCH(int, carrier);
        check([&] {
            require(stores_ != nullptr, "The populated stores were built");
            const auto s23 = stores_->read(*stores_->stores[base_f1].at(st::S23), carrier);
            const auto v26 = stores_->read(*stores_->v26[base_f1], carrier);
            auto via = copy_of(*stores_->stores[base_f1].at(st::S23));
            scene_v32::upgrade(*via);
            const auto next = stores_->read(*via, carrier);
            require(next.current == v26.current && next.support == v26.support &&
                        next.plan == v26.plan && next.intent == v26.intent &&
                        next.snapshot == v26.snapshot,
                    "Carrier matches both routes");
            switch (carrier) {
            case 0:
                require(s23.current && legacy(s23.current->state.conditions),
                        "S23 anchor: the current contribution is clear with the default");
                require(v26.current == s23.current, "v26 current contribution equals S23");
                break;
            case 1:
                require(s23.support && s23.support->observation.support_conditions &&
                            legacy(*s23.support->observation.support_conditions),
                        "S23 anchor: the support conditions are clear with the default");
                require(v26.support == s23.support, "v26 support observation equals S23");
                break;
            case 2:
                require(s23.plan && s23.plan->revisions.size() == 1 &&
                            legacy(s23.plan->revisions[0].captured.contribution_state.conditions),
                        "S23 anchor: the plan revision is clear with the default");
                require(v26.plan == s23.plan, "v26 plan equals S23");
                break;
            default:
                require(s23.intent && s23.snapshot && legacy(s23.intent->conditions) &&
                            legacy(s23.snapshot->conditions),
                        "S23 anchor: the bundle intent and snapshot are clear with the default");
                require(v26.intent == s23.intent && v26.snapshot == s23.snapshot,
                        "v26 bundle intent and snapshot equal S23");
            }
        });
    }
};

QTEST_GUILESS_MAIN(Acct012ReaderControlsTests)
#include "reader_controls_tests.moc"
