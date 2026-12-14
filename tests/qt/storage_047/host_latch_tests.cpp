// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-047 (#1170) tests stage: the API Host rows of case table v6 (rows 6, 12, 17, 34).
// The native profile installs once per process, so each function and data row runs in its own
// process (tests/qt/CMakeLists.txt) and starts one Host. The lease and the latch are
// process-local (corrections C2), so the state before the start is made by a plain
// SqliteWriter in the same process, never by a second Host. Each refused start is paired with
// row 12: the same Rig construction with a free lease starts.
#include "../support/api_host_fixture.hpp"
#include "path_forms.hpp"

#include <QCryptographicHash>
#include <QTest>

using namespace api_host_fixture;
using subathon::server::testing::SqliteWriterWorkAccess;
using subathon::server::testing::WorkControlFault;

namespace {
QByteArray file_sha256(const QString &path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "Read the store file");
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256);
}

struct Sidecars {
    bool wal, shm;
    bool operator==(const Sidecars &) const = default;
};
Sidecars sidecars(const QString &path) {
    return {QFileInfo::exists(path + "-wal"), QFileInfo::exists(path + "-shm")};
}

// Starts the Rig's Host once; reports whether the hook before the writer open ran.
host::Result<host::StartAccepted> start_once(Rig &r, bool &hook_ran) {
    success(hooks::HostAccess::before_writer_open(*r.instance, [&hook_ran] { hook_ran = true; }),
            "Arm the before-writer-open hook");
    return r.instance->start([](auto) {});
}

// S4 (L2): one work item whose real ROLLBACK acknowledgement is lost (outcome_unknown).
void latch_rollback(SqliteWriter &owner) {
    require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                owner, WorkControlFault::lose_next_rollback_ack) == StorageError::none,
            "Arm one lost rollback acknowledgement");
    const auto result = qt_test_support::run_work(
        owner,
        [](SqliteWorkContext c) {
            auto s = c.begin();
            try {
                s.rollback();
            } catch (const SqliteWorkFailure &) {
            }
            return QVariant();
        },
        wait_ms);
    require(result.transaction == TransactionOutcome::outcome_unknown &&
                result.error == WorkError::uncertain_outcome,
            "outcome_unknown / uncertain_outcome");
}

// S6: an old batch whose statement fails after BEGIN (a SELECT of a missing table passes the
// governing filter) and whose real ROLLBACK the seam reports as not established.
void latch_batch(SqliteWriter &owner) {
    require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                owner, WorkControlFault::lose_next_batch_rollback_ack) == StorageError::none,
            "Arm the batch ROLLBACK fault");
    const auto done = std::make_shared<std::optional<WriteResult>>();
    require(owner.enqueue({{"SELECT * FROM storage_047_absent_table", {}}},
                          [done](WriteResult w) { *done = w; }) == StorageError::none &&
                QTest::qWaitFor([done] { return done->has_value(); }, wait_ms),
            "The failing batch completes");
    require((*done)->error == StorageError::sql_failure, "The batch fails with sql_failure");
    require(owner.enqueue({{"SELECT 1", {}}}, [](WriteResult) {}) == StorageError::shutting_down,
            "Admission is closed after the failed rollback");
}

template <class Body> void row(Body body) {
    try {
        body();
    } catch (const std::exception &failure) {
        QFAIL(failure.what());
    }
}
} // namespace

class Storage047HostLatchTests final : public QObject {
    Q_OBJECT
  private slots:
    // Row 12: the lease is free and the Host starts (C6: only a latch refuses). Data: a fresh
    // store (S1), and a store whose plain writer opened and shut down first (S3a, sw l.127-128,
    // C5). The control of rows 6, 17 and 34: the same Rig construction, the hook runs, the
    // transport starts. Data `writer_after_host_stop`: the Host's own stop shuts down its writer
    // (api-host-lifecycle-v1 l.254-256), so a plain writer then acquires the released lease
    // (sw l.127; C5) and opens `none`.
    void lease_free_host_starts_data() {
        QTest::addColumn<bool>("writer_first");
        QTest::addColumn<bool>("writer_after_stop");
        QTest::newRow("fresh") << false << false;
        QTest::newRow("after_writer_shutdown") << true << false;
        QTest::newRow("writer_after_host_stop") << false << true;
    }
    void lease_free_host_starts() {
        QFETCH(bool, writer_first);
        QFETCH(bool, writer_after_stop);
        row([writer_first, writer_after_stop] {
            Rig r;
            if (writer_first) {
                SqliteWriter earlier;
                require(earlier.open(r.store.path, account_sessions_fixture::limits()) ==
                            StorageError::none,
                        "A plain writer opens the Host store");
                storage_047_forms::stop(earlier);
            }
            bool hook_ran = false;
            success(start_once(r, hook_ran), "Host::start on a free lease");
            require(hook_ran && r.transport->ingress != nullptr,
                    "The hook ran and the transport started");
            require(
                QTest::qWaitFor([&] { return r.instance->inspect().state == host::State::serving; },
                                wait_ms),
                "The Host serves");
            if (!writer_after_stop)
                return;
            r.instance->request_stop();
            require(QTest::qWaitFor(
                        [&] {
                            const auto s = r.instance->inspect();
                            return s.state == host::State::stopped && s.writer_barrier &&
                                   s.network_barrier && s.owner_cleanup;
                        },
                        wait_ms),
                    "The Host stops and passes its writer barrier");
            const auto reopened =
                storage_047_forms::attempt(r.store.path, account_sessions_fixture::limits());
            require(reopened == StorageError::none,
                    "A plain writer opens the store after the Host stopped");
        });
    }

    // Row 6: S2 x A5. A plain writer holds the Host store open (sw l.26-28); the Host's
    // start() reaches its writer open and fails exactly unavailable (C6 clarification,
    // api_host.cpp l.1533-1536, l.839), and the transport never starts (V1170C2-2).
    void s2_open_writer_refuses_host() {
        row([] {
            Rig r;
            SqliteWriter holder;
            require(holder.open(r.store.path, account_sessions_fixture::limits()) ==
                        StorageError::none,
                    "A plain writer opens the Host store and stays open");
            bool hook_ran = false;
            const auto started = start_once(r, hook_ran);
            require(hook_ran, "The start reached the hook before its writer open");
            failure(started, host::Failure::unavailable);
            require(r.transport->ingress == nullptr, "The transport never started");
            storage_047_forms::stop(holder);
        });
    }

    // Row 17: S4 (L2) and S6 x A5. A plain writer latches the Host store by a lost work
    // ROLLBACK acknowledgement (C2 (a), C6) or by an old batch whose ROLLBACK is not
    // established (C2 (b), C3) and shuts down; the Host's start() reaches its writer open and
    // fails exactly unavailable. L1 is row 34; S5 rests on the row's grouping (C2 (a)-(c)).
    void latched_store_refuses_host_data() {
        QTest::addColumn<bool>("batch");
        QTest::newRow("L2") << false;
        QTest::newRow("batch") << true;
    }
    void latched_store_refuses_host() {
        QFETCH(bool, batch);
        row([batch] {
            Rig r;
            {
                SqliteWriter owner;
                require(owner.open(r.store.path, account_sessions_fixture::limits()) ==
                            StorageError::none,
                        "A plain writer opens the Host store");
                if (batch)
                    latch_batch(owner);
                else
                    latch_rollback(owner);
                storage_047_forms::stop(owner);
            }
            bool hook_ran = false;
            const auto started = start_once(r, hook_ran);
            require(hook_ran, "The start reached the hook before its writer open");
            failure(started, host::Failure::unavailable);
            require(r.transport->ingress == nullptr, "The transport never started");
        });
    }

    // Row 34: a plain SqliteWriter outside any Host latches the store by L1; the Host's
    // start() reaches its writer open and fails exactly unavailable. The transport never
    // starts (V1170C2-2) and the store bytes and sidecars are unchanged.
    void plain_writer_latch_refuses_host() {
        row([] {
            Rig r;
            {
                SqliteWriter owner;
                require(owner.open(r.store.path, account_sessions_fixture::limits()) ==
                            StorageError::none,
                        "A plain writer opens the Host store");
                require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                            owner, WorkControlFault::lose_next_commit_ack) == StorageError::none,
                        "Arm one lost commit acknowledgement");
                const auto result = qt_test_support::run_work(
                    owner,
                    [](SqliteWorkContext c) {
                        auto s = c.begin();
                        try {
                            s.commit();
                        } catch (const SqliteWorkFailure &) {
                        }
                        return QVariant();
                    },
                    wait_ms);
                require(result.transaction == TransactionOutcome::outcome_unknown &&
                            result.error == WorkError::uncertain_outcome,
                        "outcome_unknown / uncertain_outcome");
                storage_047_forms::stop(owner);
            }
            const auto before = file_sha256(r.store.path);
            const auto sides = sidecars(r.store.path);
            bool hook_ran = false;
            const auto started = start_once(r, hook_ran);
            const auto after = file_sha256(r.store.path);
            require(hook_ran, "The start reached the hook before its writer open");
            failure(started, host::Failure::unavailable);
            require(r.transport->ingress == nullptr, "The transport never started");
            require(after == before && sidecars(r.store.path) == sides,
                    "The store file and its sidecars are unchanged");
        });
    }
};

QTEST_GUILESS_MAIN(Storage047HostLatchTests)
#include "host_latch_tests.moc"
