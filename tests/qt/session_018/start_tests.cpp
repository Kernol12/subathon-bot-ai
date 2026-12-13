// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-018 (#1297) rows S1-S16: admit_timer_start on a disposable v22 store. One method per
// row of the #1297 examples table; expected values come from that table and from the contract
// header (server/include/subathon/server/timer_command_authority.hpp), never from the
// implementation. "Unchanged" means the stopped store file's SHA-256 is equal before and after
// the committed work that ran the call.
#include "fixture.hpp"

using namespace session_018;
namespace {
using Refusal = TimerStartRefusal;
using Result = std::variant<AdmittedTimerStart, TimerStartRefusal>;

// The base Start command: operation (S, J) on session s.
TimerStartCommand base_command() { return {{"S", "J"}, session_s()}; }

Result admit(Store &store, Rig &rig, const TimerStartCommand &command = base_command()) {
    return store.run<Result>([&](const SqliteWorkSession &session) {
        return admit_timer_start(session, command, rig.ports);
    });
}

// Runs the base command and requires the stopped store file to stay byte-equal.
Result admit_unchanged(Store &store, Rig &rig, const TimerStartCommand &command = base_command()) {
    const auto before = store.seal();
    auto result = admit(store, rig, command);
    require(store.seal() == before, "The store file is unchanged");
    return result;
}

// The first three length-prefixed refs of a form-0 slot document (version byte 0, then a
// 32-bit big-endian length and the bytes of each ref).
QList<QByteArray> slot_refs(const QByteArray &slot) {
    require(!slot.isEmpty() && slot.front() == 0, "Form-0 slot document");
    QList<QByteArray> refs;
    qsizetype at = 1;
    for (int n = 0; n != 3; ++n) {
        require(at + 4 <= slot.size(), "Slot ref length fits");
        const auto *p = reinterpret_cast<const unsigned char *>(slot.constData() + at);
        const qsizetype length = (qsizetype(p[0]) << 24) | (qsizetype(p[1]) << 16) |
                                 (qsizetype(p[2]) << 8) | qsizetype(p[3]);
        at += 4;
        require(at + length <= slot.size(), "Slot ref bytes fit");
        refs.append(slot.mid(at, length));
        at += length;
    }
    return refs;
}
} // namespace

class Session018StartTests final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { qt_test_support::fail_on_sql_warnings(); }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // S1 (AC1): the base Start yields exactly the refs the initial stage takes.
    void s1AdmittedStartYieldsTheInitialRefs() {
        row([] {
            Store store;
            Rig rig;
            const auto result = admit_unchanged(store, rig);
            const auto *admitted = std::get_if<AdmittedTimerStart>(&result);
            require(admitted != nullptr, "The base Start is admitted");
            require(admitted->installation == "I", "Installation I from the resolved session");
            require(admitted->timer == "T", "Timer T from the configured facts");
            require(admitted->lineage == "L", "Lineage L issued by the lineage port");
            require(admitted->operation.operation_scope == "S" &&
                        admitted->operation.operation_ref == "J",
                    "The command's operation key (S, J)");
            require(admitted->configuration_ref == "K", "The configuration document's ref K");
            expect_timer(admitted->timer_state,
                         {core::TimerLifecycle::Active, core::CountdownPhase::Main, 3'600'000,
                          120'000, false});
            require(admitted->observed_utc_ms == 1'000, "The authoritative observation 1,000");
            require(rig.source.lineage_calls == 1, "The lineage port is called once");
            require(rig.permission.calls.size() == 1 &&
                        rig.permission.calls[0].operation == TimerCommandOperation::start &&
                        rig.permission.calls[0].timer == "T" &&
                        rig.permission.calls[0].installation == "I" &&
                        rig.permission.calls[0].account == "A",
                    "One start permission check for timer T by the resolved actor A on I");
        });
    }

    // S2 (AC1): S1's refs fit the initial stage in the same work.
    void s2AdmittedRefsFitTheInitialStage() {
        row([] {
            Store store;
            Rig rig;
            const auto staged =
                store.run<SqliteBundleInitialDisposition>([&](const SqliteWorkSession &session) {
                    const auto result = admit_timer_start(session, base_command(), rig.ports);
                    const auto *admitted = std::get_if<AdmittedTimerStart>(&result);
                    require(admitted != nullptr, "The base Start is admitted");
                    const detail::ClockInitialCheckpoint checkpoint{
                        QByteArray::fromStdString(admitted->installation),
                        QByteArray::fromStdString(admitted->timer),
                        QByteArray::fromStdString(admitted->lineage),
                        admitted->operation,
                        1000,
                        0,
                        s3::slot_document,
                        s3::seed_root};
                    const auto outcome = detail::stage_clock_checkpoint_initial(
                        session, w2::configuration, w2::initial_state, checkpoint);
                    const auto *disposition = std::get_if<SqliteBundleInitialDisposition>(&outcome);
                    require(disposition != nullptr, "The initial stage returns a disposition");
                    return *disposition;
                });
            require(staged == SqliteBundleInitialDisposition::inserted, "The stage inserts");
            const auto slot = store.rows("SELECT document FROM subathon_clock_checkpoint");
            require(slot.size() == 1, "One stored slot");
            require(slot_refs(slot[0][0].toByteArray()) == QList<QByteArray>{"I", "T", "L"},
                    "The stored slot's identity is (I, T, L)");
            const auto root = store.rows("SELECT installation_ref,timer_ref,lineage_ref FROM "
                                         "subathon_clock_evidence WHERE ordinal=0");
            require(root.size() == 1 && root[0][0].toByteArray() == "I" &&
                        root[0][1].toByteArray() == "T" && root[0][2].toByteArray() == "L",
                    "The root row's refs are (I, T, L)");
        });
    }

    // S3 (AC1, spec l.171): a hard end after the observation admits.
    void s3HardEndAfterTheObservationAdmits() {
        row([] {
            Store store;
            Rig rig;
            rig.source.next->config.hard_end_utc_ms = 1'001;
            const auto result = admit(store, rig);
            require(std::holds_alternative<AdmittedTimerStart>(result),
                    "Hard end 1,001 after observation 1,000 is admitted");
        });
    }

    // S4 (AC2): a hard end equal to the observation refuses before the lineage.
    void s4HardEndAtTheObservationRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.source.next->config.hard_end_utc_ms = 1'000;
            expect_refusal(admit_unchanged(store, rig), Refusal::deadline_reached);
            require(rig.source.lineage_calls == 0, "No lineage is issued");
        });
    }

    // S5 (AC2): a hard end before the observation refuses.
    void s5HardEndBeforeTheObservationRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.source.next->config.hard_end_utc_ms = 999;
            expect_refusal(admit_unchanged(store, rig), Refusal::deadline_reached);
        });
    }

    // S6 (AC2): start permission Denied.
    void s6PermissionDeniedRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.permission.answers[TimerCommandOperation::start] = ApplicationAccessDenied{};
            expect_refusal(admit_unchanged(store, rig), Refusal::denied);
            require(rig.source.lineage_calls == 0, "No lineage is issued");
        });
    }

    // S7 (AC2): a revoked session is denied before any permission check.
    void s7RevokedSessionIsDenied() {
        row([] {
            Store store;
            store.revoke_session();
            Rig rig;
            expect_refusal(admit_unchanged(store, rig), Refusal::denied);
            require(rig.permission.calls.empty(), "The permission port is not called");
        });
    }

    // S8 (AC2): an expired session is denied.
    void s8ExpiredSessionIsDenied() {
        row([] {
            Store store;
            Rig rig;
            rig.clock.next = SessionClockSample{86'401'000};
            expect_refusal(admit_unchanged(store, rig), Refusal::denied);
        });
    }

    // S9 (AC2): start permission Unknown.
    void s9PermissionUnknownRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.permission.answers[TimerCommandOperation::start] = ApplicationAccessUnknown{};
            expect_refusal(admit_unchanged(store, rig), Refusal::access_unknown);
        });
    }

    // S10 (AC2): Allowed with an empty permission revision is not a grant.
    void s10AllowedWithEmptyRevisionRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.permission.answers[TimerCommandOperation::start] = ApplicationAccessAllowed{""};
            expect_refusal(admit_unchanged(store, rig), Refusal::access_unknown);
        });
    }

    // S11 (AC2): the session source cannot answer (its clock is unavailable).
    void s11SessionSourceUnavailableRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.clock.next = SessionSourceUnavailable{};
            expect_refusal(admit_unchanged(store, rig), Refusal::access_unknown);
        });
    }

    // S12 (AC2): absent facts refuse before any permission check.
    void s12FactsAbsentRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.source.next.reset();
            expect_refusal(admit_unchanged(store, rig), Refusal::configuration_unavailable);
            require(rig.permission.calls.empty(), "The permission port is not called");
        });
    }

    // S13 (AC2): Main 0 is not a usable first Start.
    void s13MainZeroRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.source.next->main_ms = 0;
            expect_refusal(admit_unchanged(store, rig), Refusal::configuration_unavailable);
        });
    }

    // S14 (AC2): a store whose application head exists is already started.
    void s14HeadPresentIsAlreadyStarted() {
        row([] {
            Store store(true);
            Rig rig;
            expect_refusal(admit_unchanged(store, rig), Refusal::already_started);
            require(rig.source.lineage_calls == 0, "No lineage is issued");
        });
    }

    // S15 (AC2): an empty issued lineage refuses.
    void s15EmptyLineageRefuses() {
        row([] {
            Store store;
            Rig rig;
            rig.source.lineage = std::string{};
            expect_refusal(admit_unchanged(store, rig), Refusal::lineage_unavailable);
        });
    }

    // S16 (AC2): an empty operation ref refuses before any port is called.
    void s16EmptyOperationRefRefuses() {
        row([] {
            Store store;
            Rig rig;
            auto command = base_command();
            command.operation.operation_ref.clear();
            expect_refusal(admit_unchanged(store, rig, command), Refusal::invalid_input);
            require(rig.clock.calls == 0 && rig.permission.calls.empty() &&
                        rig.source.facts_calls == 0 && rig.source.lineage_calls == 0,
                    "No port is called");
        });
    }
};

QTEST_GUILESS_MAIN(Session018StartTests)
#include "start_tests.moc"
