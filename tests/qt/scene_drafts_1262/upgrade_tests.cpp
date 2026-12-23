// SPDX-License-Identifier: GPL-3.0-or-later
#include "../api_009a/fixture.hpp"
#include "../storage_035/v32_entry.hpp"
#include "../storage_035/w1_heads.hpp"

using namespace storage_035_fixture;
namespace {
void populated(const s3::DisposableFile &file) {
    build_empty_v22(file);
    rebuild_v23(file);
    scene_v32::build_v31(file);
    account_sessions_fixture::Observer(file.path())
        .rows("INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')");
}
class Upgrade : public QObject {
    Q_OBJECT
  private slots:
    void program() {
        row([] {
            s3::DisposableFile file;
            populated(file);
            api_009a::Rig rig;
            rig.db = file.path();
            const auto before = file.seal();
            const auto r = rig.launch();
            rig.stop();
            require(r.status == program::Status::store_refused &&
                        r.reason == MigrationReason::feature_not_implemented &&
                        r.transaction == TransactionOutcome::not_started && !r.report &&
                        file.seal() == before,
                    "Program refuses populated v31 before writes");
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none &&
                        head(writer) == 31,
                    "Authenticated predecessor");
            s3::expect_current(advance(writer), 32, 1);
            const auto restarted = rig.launch();
            rig.stop();
            require(restarted.status == program::Status::ready && restarted.report &&
                        restarted.report->version == 32 && restarted.report->applied == 0,
                    "Verify upgraded installation at restart");
        });
    }
    void forgedDigest() {
        row([] {
            s3::DisposableFile file;
            populated(file);
            session_016_v26::apply_step(file, scene_v32::statements, 32, scene_v32::id,
                                        overlay_v31::digest);
            SqliteWriter writer;
            require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
                    "Open for refusal");
            refuse(file.path(), {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(writer, {}, done); });
        });
    }
};
} // namespace
QTEST_GUILESS_MAIN(Upgrade)
#include "upgrade_tests.moc"
