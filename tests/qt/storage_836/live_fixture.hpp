// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1328 STORAGE-003b fixture for the read rows R1-R3 and the runtime rows RT1-RT20 of
// EXAMPLES.md: the empty v22 store, the read runner and whole-value comparisons. Expected values
// come from EXAMPLES.md, derived by hand; nothing here is produced by the code under test.
#include "fixture.hpp"

namespace storage_836 {
namespace s3 = storage_003_fixture;

// An empty v22 store: the guarded production advance from a blank file and no W1 seed, so it
// has no head, no slot and no evidence.
class EmptyStore final {
  public:
    EmptyStore() {
        file_.create_blank();
        const auto witness = s3::candidate(file_, {0, sd::ClockPredecessor::blank, {}, {}});
        SqliteWriter migrator;
        require(migrator.open(file_.path(), s3::profile(s3::blank_advance)) == StorageError::none,
                "Migration writer opens the blank disposable file");
        s3::expect_guarded_v22_advance(migrator, s3::compiled_successor(), witness);
    }
    QString path() const { return file_.path(); }
    QByteArray seal() const { return file_.seal(); }

  private:
    s3::DisposableFile file_;
};

// One LiveClockStore::read on a writer of its own, at the open() limits.
inline sd::LiveReadOutcome read(const QString &path) {
    SqliteWriter writer;
    require(writer.open(path, StorageLimits{}) == StorageError::none,
            "The read's writer opens the store with the open() limits");
    auto out = std::make_shared<std::optional<sd::LiveReadOutcome>>();
    const auto admitted = sd::LiveClockStore::read(
        writer, [out](sd::LiveReadOutcome o) { out->emplace(std::move(o)); });
    require(admitted == StorageError::none,
            QString("The read is admitted (StorageError %1)").arg(int(admitted)));
    require(QTest::qWaitFor([out] { return out->has_value(); }, s41::timeout_ms),
            "The read completes");
    return std::move(**out);
}

// ---- Whole-value comparisons ----
inline bool same(const core::TimerClockStep &a, const core::TimerClockStep &b) {
    return a.elapsed_ms == b.elapsed_ms && a.utc_now_ms == b.utc_now_ms && a.paused == b.paused;
}
inline bool same(const std::vector<core::TimerClockStep> &a,
                 const std::vector<core::TimerClockStep> &b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (!same(a[i], b[i]))
            return false;
    return true;
}
// A segment {elapsed, UTC offset, paused} in the table's notation.
inline core::TimerClockStep step(qint64 elapsed, qint64 at, bool paused = false) {
    return {elapsed, utc(at), paused};
}
inline bool same(const core::PauseState &a, const core::PauseState &b) {
    return a.reasons == b.reasons && a.stream_offline_pending_ms == b.stream_offline_pending_ms &&
           a.client_disconnect_pending_ms == b.client_disconnect_pending_ms &&
           a.stream_unknown_pending_ms == b.stream_unknown_pending_ms &&
           a.stream_unknown_notice == b.stream_unknown_notice;
}
inline bool same(const ApplicationStateSnapshot &a, const ApplicationStateSnapshot &b) {
    if (a.token != b.token || a.envelope.format_ref != b.envelope.format_ref ||
        a.envelope.document != b.envelope.document || a.configuration_ref != b.configuration_ref ||
        !storage_836::same(a.timer, b.timer) || a.time_debt_ms != b.time_debt_ms ||
        a.balances.size() != b.balances.size())
        return false;
    for (std::size_t i = 0; i < a.balances.size(); ++i)
        if (a.balances[i].kind != b.balances[i].kind ||
            a.balances[i].target_ref != b.balances[i].target_ref ||
            a.balances[i].units != b.balances[i].units)
            return false;
    return true;
}
inline bool same(const sd::LiveStoredCut &a, const sd::LiveStoredCut &b) {
    return same(a.head, b.head) && a.generation == b.generation && a.revision == b.revision &&
           a.cadence_ms == b.cadence_ms && a.clock_lineage == b.clock_lineage &&
           a.heartbeat.has_value() == b.heartbeat.has_value() &&
           (!a.heartbeat || same(*a.heartbeat, *b.heartbeat)) && same(a.pause, b.pause) &&
           a.pending == b.pending;
}

} // namespace storage_836
