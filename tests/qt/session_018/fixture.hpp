// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// SESSION-018 (#1297) fixture: a disposable store of release 1 on the domain list (#738, as
// storage_025/clock_tests.cpp seed()), literal account rows for
// installation I, account A and active session s (the literal rows of
// support/sqlite_reference_authority_fixture.hpp), fake ports that count their calls, and the
// file seal that "unchanged" compares. Expected values come from the #1297 examples table and
// the contract header, never from the implementation.
#include "../storage_003/release_store.hpp"
#include "../storage_003/w2_w4_fixture.hpp"

#include <QTest>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <subathon/server/timer_command_authority.hpp>
#include <vector>

namespace session_018 {
using namespace subathon::server;
namespace core = subathon::core;
namespace s3 = storage_003_fixture;
namespace w2 = storage_003_w2_w4;
using qt_test_support::require;

// Runs one row; a failed check, or an exception from the unit under test, fails the row with
// its message.
template <class Body> void row(Body body) {
    try {
        body();
    } catch (const std::exception &error) {
        QTest::qFail(error.what(), __FILE__, __LINE__);
    }
}

// Session s of account A on installation I: its digest is 32 bytes of 's'.
inline SessionLookupRequest session_s() {
    AccountSessionDigest digest{};
    digest.fill(static_cast<std::uint8_t>('s'));
    return {"I", digest};
}

// Base Start facts: timer T, configuration K (the W1 seed's configuration document), Grace
// 120,000 with no hard end, Main 3,600,000, observed 1,000.
inline TimerStartFacts base_facts() {
    return {w2::configuration,
            "T",
            {core::TimerEndMode::Grace, 120'000, core::GraceReuse::Fresh, std::nullopt},
            3'600'000,
            1'000};
}

struct Clock final : CurrentSessionClock {
    SessionClockResolution next{SessionClockSample{1'000}};
    int calls{0};
    SessionClockResolution sample_current() override {
        ++calls;
        return next;
    }
};

struct Permission final : TimerCommandPermission {
    struct Call {
        std::string installation, account;
        TimerCommandOperation operation;
        std::string timer;
    };
    std::map<TimerCommandOperation, AccessDecision> answers{
        {TimerCommandOperation::start, ApplicationAccessAllowed{"P1"}},
        {TimerCommandOperation::recovery_review, ApplicationAccessAllowed{"P2"}},
        {TimerCommandOperation::recovery_correction, ApplicationAccessAllowed{"P3"}}};
    std::vector<Call> calls;
    AccessDecision check(const ApplicationReferenceReadView &, const ResolvedAccountSession &actor,
                         TimerCommandOperation operation, std::string_view timer) override {
        calls.push_back({actor.installation_ref, actor.account_ref, operation, std::string(timer)});
        return answers.at(operation);
    }
    int count(TimerCommandOperation operation) const {
        int n = 0;
        for (const auto &call : calls)
            n += call.operation == operation ? 1 : 0;
        return n;
    }
};

struct Source final : TimerStartSource {
    std::optional<TimerStartFacts> next = base_facts();
    std::optional<std::string> lineage{"L"};
    int facts_calls{0}, lineage_calls{0};
    std::optional<TimerStartFacts> facts(const ApplicationReferenceReadView &) override {
        ++facts_calls;
        return next;
    }
    std::optional<std::string> issue_lineage() override {
        ++lineage_calls;
        return lineage;
    }
};

struct Rig {
    Clock clock;
    Permission permission;
    Source source;
    TimerCommandPorts ports{clock, permission, source};
};

// Generous writer limits for setup and for the work under test (structural_fixture.hpp).
inline constexpr StorageLimits work_limits = s3::setup_profile;

// The stored installation I, account A and active session s of Store.
inline s3::Added account_rows() {
    using s3::blob, s3::integer;
    return {{"subathon_account_installation", {{integer(1), blob("I"), blob("i"), blob("j")}}},
            {"subathon_accounts", {{blob("I"), blob("A"), integer(1), blob("e"), blob("v")}}},
            {"subathon_account_sessions",
             {{blob("I"), blob("A"), blob("s"), blob("i"), blob("e"), blob("v"), integer(1),
               blob(QByteArray(32, 's')), integer(0), integer(0), integer(1000), integer(1000),
               integer(86'401'000)}}}};
}

class Store final {
  public:
    // An empty release with installation I, account A and active session s. With `head`,
    // the W1 initial unit of the W2-W4 seed also runs (storage_025/clock_tests.cpp seed()):
    // it stages K, SAS1 A and the J root, slot and head, so an application head exists.
    explicit Store(bool head = false) {
        s3::create_release(file_);
        setup([](const SqliteWorkSession &s) {
            (void)s.execute(
                {"INSERT INTO subathon_account_installation VALUES(1,X'49',X'69',X'6a')", {}});
            (void)s.execute(
                {"INSERT INTO subathon_accounts VALUES(X'49',X'41',1,X'65',X'76')", {}});
            (void)s.execute({"INSERT INTO subathon_account_sessions VALUES(X'49',X'41',X'73',X'69',"
                             "X'65',X'76',1,?,0,0,1000,1000,86401000)",
                             {QByteArray(32, 's')}});
        });
        if (head)
            setup([](const SqliteWorkSession &s) {
                const auto staged = detail::stage_clock_checkpoint_initial(
                    s, w2::configuration, w2::initial_state, w2::initial_checkpoint);
                const auto *disposition = std::get_if<SqliteBundleInitialDisposition>(&staged);
                require(disposition && *disposition == SqliteBundleInitialDisposition::inserted,
                        "The initial owner stages K, A, the J root, slot and head");
            });
        auto added = account_rows();
        if (head)
            added.merge(s3::w1_rows(w2::row_a));
        s3::expect_added(file_, added);
    }

    // One committed setup work.
    void setup(const std::function<void(const SqliteWorkSession &)> &body) {
        (void)run<int>([&](const SqliteWorkSession &s) {
            body(s);
            return 1;
        });
    }

    void revoke_session() {
        setup([](const SqliteWorkSession &s) {
            (void)s.execute({"UPDATE subathon_account_sessions SET state=1", {}});
        });
    }

    // SHA-256 of the stopped store file (no writer open, no WAL bytes).
    QByteArray seal() const { return file_.seal(); }

    // Runs `call` in one work on a fresh writer and commits it. An exception from the call
    // (the tests-stage stub throws) fails the row with its message; the work then rolls back.
    template <class R, class Call> R run(Call call) {
        SqliteWriter writer;
        require(writer.open(file_.path(), work_limits) == StorageError::none,
                "Writer opens the release");
        const auto out = std::make_shared<std::optional<R>>();
        const auto failure = std::make_shared<QString>();
        const auto result = qt_test_support::run_work(
            writer,
            [&call, out, failure](SqliteWorkContext context) -> QVariant {
                try {
                    const auto session = context.begin();
                    out->emplace(call(session));
                    session.commit();
                    return 1;
                } catch (const std::exception &error) {
                    *failure = QString::fromUtf8(error.what());
                    throw;
                }
            },
            w2::timeout_ms);
        require(failure->isEmpty(), "The work body threw: " + *failure);
        require(result.transaction == TransactionOutcome::committed &&
                    result.error == WorkError::none && out->has_value(),
                "The work commits");
        return std::move(**out);
    }

    // Every row of `sql` read in one committed work.
    SqlRows rows(const QString &sql) {
        return run<SqlRows>([&](const SqliteWorkSession &s) { return s.execute({sql, {}}); });
    }

  private:
    s3::DisposableFile file_;
};

// The refusal a Start row expects, or a failure naming what was returned instead.
inline void expect_refusal(const std::variant<AdmittedTimerStart, TimerStartRefusal> &result,
                           TimerStartRefusal expected) {
    const auto *refusal = std::get_if<TimerStartRefusal>(&result);
    require(refusal != nullptr, "Expected a refusal, got an admitted Start");
    require(*refusal == expected, QString("Expected refusal %1, got %2")
                                      .arg(static_cast<int>(expected))
                                      .arg(static_cast<int>(*refusal)));
}

inline void expect_timer(const core::TimerState &actual, const core::TimerState &expected) {
    require(actual.lifecycle == expected.lifecycle && actual.phase == expected.phase &&
                actual.main_remaining_ms == expected.main_remaining_ms &&
                actual.grace_remaining_ms == expected.grace_remaining_ms &&
                actual.awaiting_confirmation == expected.awaiting_confirmation,
            "Timer state: lifecycle, phase, Main, Grace and awaiting");
}

} // namespace session_018
