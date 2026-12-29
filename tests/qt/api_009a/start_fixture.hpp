// SPDX-License-Identifier: GPL-3.0-or-later
// #1468 (API-009a-3) Q/S rig: the real Program on a disposable file store at the current head
// (sealed by the production fresh-store entry, never a literal), started through its production
// entry with a scripted reference clock and a manual scheduler, and the timer family's
// Dispatcher (#280) driven over the program's TimerPorts. Identity and permissions are seeded
// by their shipped owners as the #1465 rows do (tests/qt/api_009a_2a/permissions_tests.cpp):
// accounts A and B with one session each, then provision_owner_permissions for A, so A holds
// the owner's timer USE and B none. A controlled adapter on the ProviderGate counts connects.
// Expected values come from TL (docs/contracts/http-api-timer-lifecycle-v1.md) §2-§5 and §7,
// the issue's 318.1 scope and the rulings 1468.1/1468.2, never from the program.
#pragma once
#include "../support/session_installation_epoch_fixture.hpp"
#include "../support/sqlite_permission_graph_fixture.hpp"
#include "fixture.hpp"
#include "program/timer_ports.hpp"
#include "start_seed.hpp"

#include <deque>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/sqlite_retained_context.hpp>

namespace api009a3 {
using namespace api_009a;
namespace seed = api009a_seed;
namespace epoch = installation_epoch_fixture;
namespace tl = subathon::server::timer_lifecycle;
using tl::Route;

// ---- TL replies, as "status body" (the Dispatcher's three headers are #280's) ----
inline std::string ok(std::string_view body) { return "200 " + std::string(body); }
inline std::string disposition(std::string_view value) {
    return ok(R"({"disposition":")" + std::string(value) + R"("})");
}
// TL §5 / http-api-v1 §4: CommonFailure with a null correlation (the host echoes it).
inline std::string refused(int status, std::string_view code) {
    return std::to_string(status) + R"( {"code":")" + std::string(code) +
           R"(","correlation_id":null})";
}
inline const std::string unavailable = refused(503, "unavailable");
// TL l.224 (L01).
inline const std::string ready_state =
    ok(R"({"lifecycle":"ready","phase":null,"main_ms":null,"grace_ms":null,)"
       R"("awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":null})");
// TL §2 member order; `reasons` is the JSON array text.
inline std::string state(std::string_view lifecycle, std::string_view phase, std::int64_t main,
                         std::int64_t grace, std::string_view reasons, std::int64_t observed) {
    return ok(R"({"lifecycle":")" + std::string(lifecycle) + R"(","phase":")" + std::string(phase) +
              R"(","main_ms":")" + std::to_string(main) + R"(","grace_ms":")" +
              std::to_string(grace) + R"(","awaiting_confirmation":false,"pause_reasons":)" +
              std::string(reasons) + R"(,"observed_utc_ms":")" + std::to_string(observed) +
              R"("})");
}
inline const std::string start_01 = R"({"operation_id":"01"})";
inline std::string pause(bool on, std::string_view id = "02") {
    return R"({"operation_id":")" + std::string(id) + R"(","paused":)" + (on ? "true" : "false") +
           "}";
}

struct StartRig final : ReferenceClockSampler, ReferenceEntropy, sd::LiveScheduler {
    QTemporaryDir dir;
    QString db = dir.filePath("store"), file = dir.filePath("server.json");
    QByteArray bytes = f();
    // Scripted reference clock: `next` first, then `now` (the last sample) again.
    ReferenceClockSample now{0, 1000};
    std::deque<ReferenceClockSample> next;
    bool qualified = true;
    int reads = 0;
    std::function<void()> wake;
    std::unique_ptr<Program> program;
    SqliteWriter *writer = nullptr; // the program's writer, lent by the production activation
    epoch::Clock session_clock;     // 2000: inside the seeded sessions' lifetime (1000..86401000)
    int connects = 0;               // the controlled provider adapter of the current program

    StartRig() { require(dir.isValid(), "FIXTURE: disposable directory"); }
    ReferenceClockSampleResult sample() override {
        if (!qualified)
            return ReferenceUnavailable{};
        if (!next.empty()) {
            now = next.front();
            next.pop_front();
        }
        return now;
    }
    ReferenceEntropyRead read32() override {
        ReferenceEntropyRead r{{}, 32, ReferenceEntropyError::none};
        r.bytes.fill(static_cast<std::uint8_t>(++reads));
        return r;
    }
    void arm(std::int64_t, std::function<void()> fn) override { wake = std::move(fn); }
    void cancel() override { wake = {}; }

    ServerFileConfiguration settings() const { return resolved(decode_server_file(bytes)); }

    // The sealed store, accounts A and B (one session each), the M1 enrollment facts, the
    // reference graph at head 1, then the owner's grant for A (head 4) by its shipped owner.
    void prepare() {
        Rig::write(file, bytes);
        {
            SqliteWriter w;
            require(w.open(db) == StorageError::none, "FIXTURE: blank store");
            auto result = std::make_shared<std::optional<MigrationResult>>();
            require(sd::enqueue_fresh_store(w, {}, [result](auto r) { *result = std::move(r); })
                                .error == StorageError::none &&
                        QTest::qWaitFor([result] { return result->has_value(); }, 10000) &&
                        (**result).work.transaction == Tx::committed,
                    "FIXTURE: fresh store committed");
        }
        seed::commit(db, [](const SqliteWorkSession &s) {
            epoch::seed_identity(s, "AB");
            (void)s.execute({"INSERT INTO main.subathon_identity_enrollment_control "
                             "VALUES(X'49',X'52',1,NULL,NULL,NULL)",
                             {}});
            (void)s.execute({"INSERT INTO main.subathon_identity_security_audit "
                             "VALUES(X'49',1,'initial_owner_enrolled',X'45',NULL,X'41',NULL,1000)",
                             {}});
            const subathon::core::PermissionEditableState empty{
                subathon::core::PermissionFactsState::complete, {}, {{"A", {}, {}}, {"B", {}, {}}}};
            const auto trust = permission_graph_fixture::trust();
            require(SqlitePermissionGraphUnit(s, "I", trust).bootstrap("A", empty, empty) ==
                        PermissionGraphWrite::staged,
                    "FIXTURE: reference graph head 1");
        });
        const auto file_settings = settings();
        seed::commit(db, [&](const SqliteWorkSession &s) {
            require(provision_owner_permissions(s, lookup('A'), {}, session_clock, file_settings,
                                                "grant", 1) == OwnerSetup::staged,
                    "FIXTURE: the owner's timer grant (head 4)");
        });
    }
    static SessionLookupRequest lookup(char account) {
        return epoch::lookup(epoch::record(account));
    }

    // The production entry with `limits`; the activation lends the writer and proceeds. #1877:
    // `restricted` is the activation for a restored copy that waits, if a row offers it.
    template <class... Restricted>
    Startup launch(StorageLimits limits = {}, Restricted... restricted) {
        Rig::write(file, bytes);
        connects = 0;
        writer = nullptr;
        program = std::make_unique<Program>(*this, *this, *this);
        program->providers().enroll([this] { ++connects; });
        auto result = std::make_shared<std::optional<Startup>>();
        program->start(
            {"--configuration", file, "--database", db, "--installation", "I",
             "--runtime-directory", dir.path()},
            limits,
            [this](const Program::Bound &bound, std::function<void(bool)> proceed) {
                writer = &bound.writer;
                proceed(true);
            },
            [result](Startup s) { *result = std::move(s); }, std::move(restricted)...);
        require(QTest::qWaitFor([result] { return result->has_value(); }, 10000),
                "FIXTURE: startup completion");
        return std::move(**result);
    }
    void stop() {
        auto closed = std::make_shared<bool>();
        program->stop([closed] { *closed = true; });
        require(QTest::qWaitFor([closed] { return *closed; }, 10000), "FIXTURE: ordered stop");
        writer = nullptr;
    }

    // One family request of `account`'s session through the Dispatcher; "status body".
    std::string call(Route route, std::string_view body = {}, char account = 'A') {
        TimerPorts ports(*program, lookup(account), session_clock);
        tl::Dispatcher dispatcher(true, ports);
        auto replies = std::make_shared<std::vector<std::optional<api_negotiation::Reply>>>();
        dispatcher.execute(static_cast<std::uint32_t>(route), std::as_bytes(std::span(body)),
                           [replies](std::optional<api_negotiation::Reply> r) {
                               replies->push_back(std::move(r));
                           });
        if (!QTest::qWaitFor([replies] { return !replies->empty(); }, 10000))
            return "no reply";
        QTest::qWait(20); // a second completion would arrive with the same owner-loop turn
        if (replies->size() != 1 || !replies->front())
            return "replies " + std::to_string(replies->size());
        const auto &r = *replies->front();
        return std::to_string(r.status) + " " + r.body;
    }
    // Fires the armed wake at the scripted `sample`, then lets its work complete.
    bool fire(ReferenceClockSample sample) {
        if (!wake)
            return false;
        now = sample;
        auto armed = std::exchange(wake, {});
        armed();
        QTest::qWait(200);
        return true;
    }

    // Every user table's rows, for "nothing written" (read while the writer is idle).
    std::vector<SqlRows> image() {
        SqliteReader reader;
        require(reader.open(db) == StorageError::none, "FIXTURE: reader");
        auto names = reader.read({"SELECT name FROM sqlite_schema WHERE type='table' AND name "
                                  "NOT LIKE 'sqlite_%' ORDER BY name",
                                  {}});
        require(names.error == StorageError::none, "FIXTURE: table names");
        std::vector<SqlRows> out;
        for (const auto &row : names.rows) {
            auto rows = reader.read({"SELECT * FROM \"" + row[0].toString() + "\"", {}}, 65536);
            require(rows.error == StorageError::none, "FIXTURE: table rows");
            out.push_back(rows.rows);
        }
        return out;
    }
    qint64 count(const QString &table) {
        return inspect("SELECT count(*) FROM " + table).front().front().toLongLong();
    }
    SqlRows inspect(const QString &statement) {
        SqliteReader reader;
        require(reader.open(db) == StorageError::none, "FIXTURE: reader");
        auto result = reader.read({statement, {}});
        require(result.error == StorageError::none, "FIXTURE: inspection");
        return result.rows;
    }
    // On the stopped store: the committed cut and whether `ref` is retained, unlinked, as `doc`.
    sd::LiveReadOutcome cut() {
        SqliteWriter w;
        require(w.open(db) == StorageError::none, "FIXTURE: reopen stopped store");
        auto out = std::make_shared<sd::LiveReadOutcome>();
        auto done = std::make_shared<bool>(false);
        require(sd::LiveClockStore::read(w,
                                         [out, done](auto r) {
                                             *out = std::move(r);
                                             *done = true;
                                         }) == StorageError::none &&
                    QTest::qWaitFor([done] { return *done; }, 10000),
                "FIXTURE: committed cut");
        return *out;
    }
    bool retained(const std::string &ref, const QByteArray &doc) {
        bool found = false;
        seed::commit(db, [&](const SqliteWorkSession &s) {
            auto d = SqliteRetainedContextStore(s).find({RetainedKind::configuration, ref});
            found = d && !d->configuration && d->document == doc;
        });
        return found;
    }
};
} // namespace api009a3
