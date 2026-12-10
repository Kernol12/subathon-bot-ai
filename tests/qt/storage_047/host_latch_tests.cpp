// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-047 (#1170) tests stage: the API Host rows of case table v6 that one process can
// reach (rows 12 and 34). The native profile installs once per process, so each function runs
// in its own process (tests/qt/CMakeLists.txt) and starts one Host. Row 34's refused start is
// paired with row 12: the same Rig construction with a free lease starts. Rows 6 and 17 need a
// second Host in one process and are open questions of the tests stage, with no test.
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
    // Row 12 (data: first Host on a fresh store): the lease is free and the Host starts.
    // The control of row 34: the same Rig construction, the hook runs, the transport starts.
    void lease_free_host_starts() {
        row([] {
            Rig r;
            bool hook_ran = false;
            success(start_once(r, hook_ran), "Host::start on a free lease");
            require(hook_ran && r.transport->ingress != nullptr,
                    "The hook ran and the transport started");
            require(
                QTest::qWaitFor([&] { return r.instance->inspect().state == host::State::serving; },
                                wait_ms),
                "The Host serves");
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
