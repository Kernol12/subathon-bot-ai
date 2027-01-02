// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #836 STORAGE-003 live clock store fixture (rows: EXAMPLES.md). F0 is the storage_041 store
// (tests/qt/storage_041/fixture.hpp): a disposable store of release 1 on the domain
// list, its W1 initial unit and the slot document of the row. Every stored literal (SAS1
// state, slot document, root envelope) is encoded here field by field from the grammars, never
// produced by the code under test. Expected values come from EXAMPLES.md, derived by hand
// from core's timer and pause rules.
#include "../storage_041/fixture.hpp"
#include "live_clock_store.hpp"

#include <subathon/server/application_service.hpp>
#include <subathon/server/receipt_intake.hpp>

namespace subathon::server::detail::testing {
// The testing friend of LiveClockStore: its acceptance-only readback seam.
class LiveClockStoreFixture final {
  public:
    using Hook = std::function<void(const SqliteWorkSession &)>;
    static StorageError checkpoint(SqliteWriter &w, LiveClockStore::CheckpointRequest r,
                                   Hook before_readback, LiveClockStore::Done done) {
        return LiveClockStore::checkpoint(w, std::move(r), {std::move(before_readback)},
                                          std::move(done));
    }
    static StorageError set_manual_pause(SqliteWriter &w, LiveClockStore::PauseRequest r,
                                         Hook before_readback, LiveClockStore::Done done) {
        return LiveClockStore::set_manual_pause(w, std::move(r), {std::move(before_readback)},
                                                std::move(done));
    }
    static StorageError anchor(SqliteWriter &w, LiveClockStore::AnchorRequest r,
                               Hook before_readback, LiveClockStore::Done done) {
        return LiveClockStore::anchor(w, std::move(r), {std::move(before_readback)},
                                      std::move(done));
    }
};
} // namespace subathon::server::detail::testing

namespace storage_836 {
using namespace subathon::server;
namespace core = subathon::core;
namespace sd = subathon::server::detail;
namespace s41 = storage_041;
namespace w2 = storage_003_w2_w4;
using qt_test_support::require;
using Live = sd::LiveOutcome;
using Refusal = sd::LiveRefusal;
using Write = sd::LiveWrite;
using Hook = sd::testing::LiveClockStoreFixture::Hook;
using Fault = subathon::server::testing::WorkControlFault;
using s41::row;
using s41::str;

// 2026-01-01T00:00:00.000Z; every row's UTC is an offset from it.
inline constexpr qint64 utc0 = 1'767'225'600'000;
inline constexpr qint64 utc(qint64 offset) { return utc0 + offset; }

// F0's configuration: Grace mode, grace 3,000, Fresh, hard end only when the row states one.
inline core::TimerConfig config(std::optional<qint64> hard_end = {},
                                core::TimerEndMode mode = core::TimerEndMode::Grace) {
    return {mode, 3'000, core::GraceReuse::Fresh,
            hard_end ? std::optional<qint64>(utc(*hard_end)) : std::nullopt};
}
inline core::TimerState timer(core::TimerLifecycle lifecycle, core::CountdownPhase phase,
                              qint64 main, qint64 grace) {
    return {lifecycle, phase, main, grace, false};
}
inline const core::TimerState head_a =
    timer(core::TimerLifecycle::Active, core::CountdownPhase::Main, 10'000, 3'000);

// F0: head A (K, clock lineage K1, observation O0) and slot S(1, 1) with document K1, UTC 0,
// elapsed 0, no pause; root (1, 0) envelope (0, 0, 1, 1).
inline s41::StoreSpec f0() {
    s41::StoreSpec spec;
    spec.head.token = "A";
    spec.head.configuration = "K";
    spec.head.clock_lineage = "K1";
    spec.head.observation = "O0";
    spec.head.timer = head_a;
    spec.slot.observation = "O0";
    spec.slot.clock = "K1";
    spec.slot.utc = utc(0);
    spec.slot.elapsed = 0;
    return spec;
}

// The slot document of F0 with the row's live fields (form 0, fix2 l.52).
inline QByteArray slot_doc(const QByteArray &observation, const QByteArray &clock, qint64 at,
                           qint64 elapsed, quint8 mask = 0) {
    auto slot = f0().slot;
    slot.observation = observation;
    slot.clock = clock;
    slot.utc = utc(at);
    slot.elapsed = elapsed;
    slot.mask = mask;
    return s41::slot_document(slot);
}
inline constexpr quint8 manual_mask = 0x01; // PauseReason::Manual is index 0 (M1)

// ---- SAS1 (application_state_codec_internal.hpp:7-34), with a clock observation ----
struct Step {
    qint64 elapsed, at; // `at` is a UTC offset
    bool paused;
    bool operator==(const Step &) const = default;
};
inline QByteArray sas1(const QByteArray &basis, const QByteArray &lineage,
                       const QByteArray &observation, qint64 at, const std::vector<Step> &steps,
                       const core::TimerState &t) {
    QByteArray d("SAS1");
    d += s41::ref("K");
    d += basis.isEmpty() ? QByteArray(1, '\0') : QByteArray(1, '\1') + s41::ref(basis);
    d += s41::ref(lineage) + s41::ref(observation) + s41::be64(utc(at)) +
         s41::be32(quint32(steps.size()));
    for (const auto &s : steps)
        d += s41::be64(s.elapsed) + s41::be64(utc(s.at)) + char(s.paused ? 1 : 0);
    d += s41::ref("P");
    d += char(t.lifecycle);
    d += char(t.phase);
    d += s41::be64(t.main_remaining_ms) + s41::be64(t.grace_remaining_ms);
    d += char(t.awaiting_confirmation ? 1 : 0);
    d += s41::be64(0) + s41::be32(0);
    return d;
}
inline ApplicationStateSnapshot state(const QByteArray &token, const QByteArray &document,
                                      const core::TimerState &t) {
    return {str(token), {w2::state_format, document}, "K", t, 0, {}};
}

// ---- Typed readers of the store ----
inline core::TimerState typed_timer(const SqlRow &state) {
    return {core::TimerLifecycle(state[4].toInt()), core::CountdownPhase(state[5].toInt()),
            state[6].toLongLong(), state[7].toLongLong(), state[8].toLongLong() != 0};
}
inline bool same(const core::TimerState &a, const core::TimerState &b) {
    return a.lifecycle == b.lifecycle && a.phase == b.phase &&
           a.main_remaining_ms == b.main_remaining_ms &&
           a.grace_remaining_ms == b.grace_remaining_ms &&
           a.awaiting_confirmation == b.awaiting_confirmation;
}
inline qint64 state_rows(s41::Store &store) {
    return store.rows("SELECT count(*) FROM subathon_app_states").front()[0].toLongLong();
}
inline QString describe(const core::TimerState &t) {
    return QString("(%1,%2,%3,%4,%5)")
        .arg(int(t.lifecycle))
        .arg(int(t.phase))
        .arg(t.main_remaining_ms)
        .arg(t.grace_remaining_ms)
        .arg(int(t.awaiting_confirmation));
}

// The head's typed timer and SAS1 document, decoded here by the fixture's own reader.
struct Head {
    QByteArray token;
    core::TimerState timer;
    QByteArray document;
};
inline Head head(s41::Store &store) {
    const auto token = store.head_token();
    const auto row = store.state(token);
    return {token, typed_timer(row), row[2].toByteArray()};
}
inline void expect_head(s41::Store &store, const core::TimerState &expected, const QString &what) {
    const auto h = head(store);
    require(same(h.timer, expected),
            what +
                QString(": head timer %1, expected %2").arg(describe(h.timer), describe(expected)));
}
inline void expect_slot(s41::Store &store, qint64 generation, qint64 revision, qint64 main,
                        qint64 grace, const QString &what) {
    const auto s = store.slot();
    require(s.generation == generation && s.revision == revision && s.main == main &&
                s.grace == grace && !s.pending_revision && !s.pending_ordinal,
            what + QString(": slot S(%1,%2) Main %3 Grace %4, expected S(%5,%6) Main %7 Grace %8")
                       .arg(s.generation)
                       .arg(s.revision)
                       .arg(s.main)
                       .arg(s.grace)
                       .arg(generation)
                       .arg(revision)
                       .arg(main)
                       .arg(grace));
}

// ---- Live works ----
struct Cut {
    std::string token;
    qint64 revision{0};
};
inline Cut cut_of(s41::Store &store) { return {str(store.head_token()), store.slot().revision}; }
struct Obs {
    std::string ref;
    qint64 at{0};
    qint64 elapsed{0};
    std::string lineage{"K1"};
};
inline sd::LiveObservation observation(const Obs &o) {
    return {o.ref, o.lineage, utc(o.at), o.elapsed};
}

template <class Enqueue>
Live run(s41::Store &store, Enqueue enqueue, std::optional<Fault> fault = {}) {
    SqliteWriter writer;
    require(writer.open(store.file().path(), StorageLimits{}) == StorageError::none,
            "The live work's writer opens the store with the open() limits");
    if (fault)
        require(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    writer, *fault) == StorageError::none,
                "The lost-acknowledgement seam is installed");
    auto out = std::make_shared<std::optional<Live>>();
    const auto admitted = enqueue(writer, [out](Live o) { out->emplace(std::move(o)); });
    require(admitted == StorageError::none,
            QString("The live work is admitted (StorageError %1)").arg(int(admitted)));
    require(QTest::qWaitFor([out] { return out->has_value(); }, s41::timeout_ms),
            "The live work completes");
    return std::move(**out);
}
struct Options {
    core::TimerConfig config = storage_836::config();
    std::string configuration_ref{"K"};
    Hook before_readback;
    std::optional<Fault> fault;
};
inline Live checkpoint(s41::Store &store, const Cut &cut, const Obs &o, const Options &opt = {}) {
    return run(
        store,
        [&](SqliteWriter &w, auto done) {
            return sd::testing::LiveClockStoreFixture::checkpoint(
                w, {{cut.token, cut.revision}, {opt.configuration_ref, opt.config}, observation(o)},
                opt.before_readback, std::move(done));
        },
        opt.fault);
}
inline Live pause(s41::Store &store, const Cut &cut, const Obs &o, bool manual,
                  const Options &opt = {}) {
    return run(store, [&](SqliteWriter &w, auto done) {
        return sd::testing::LiveClockStoreFixture::set_manual_pause(
            w,
            {{cut.token, cut.revision},
             {opt.configuration_ref, opt.config},
             observation(o),
             manual},
            opt.before_readback, std::move(done));
    });
}
inline Live anchor(s41::Store &store, const Cut &cut, const Obs &o, const Options &opt = {},
                   core::DowntimePolicy policy = core::DowntimePolicy::Freeze) {
    return run(store, [&](SqliteWriter &w, auto done) {
        return sd::testing::LiveClockStoreFixture::anchor(w,
                                                          {{cut.token, cut.revision},
                                                           {opt.configuration_ref, opt.config},
                                                           observation(o),
                                                           policy},
                                                          opt.before_readback, std::move(done));
    });
}

// ---- Outcome checks ----
inline QString tuple(const Live &o) {
    return QString("(transaction %1, error %2, refused %3, write %4, paused %5)")
        .arg(int(o.transaction))
        .arg(int(o.error))
        .arg(int(o.refused))
        .arg(int(o.write))
        .arg(int(o.paused));
}
inline void expect_write(const Live &o, Write write, const QString &what) {
    require(o.transaction == TransactionOutcome::committed && o.error == WorkError::none &&
                o.refused == Refusal::none && o.write == write,
            what + QString(": committed write %1, got ").arg(int(write)) + tuple(o));
}
// A refusal with no write: the refusal and the unchanged file.
inline void expect_refused(const Live &o, Refusal refusal, const QByteArray &before,
                           const QByteArray &after, const QString &what) {
    require(o.refused == refusal && o.write == Write::none &&
                o.transaction != TransactionOutcome::committed,
            what + QString(": refused %1 without COMMIT, got ").arg(int(refusal)) + tuple(o));
    require(before == after, what + ": the store file is unchanged");
}
inline void expect_transitions(const Live &o, std::vector<core::TimerTransition> expected,
                               const QString &what) {
    require(o.transitions == expected, what + ": the proposed transitions, in order");
}

// The SAS1 clock fields of a state document: basis, lineage, observation, UTC and segments.
struct Clock {
    std::optional<QByteArray> basis;
    QByteArray lineage, observation;
    qint64 at{0};
    std::vector<Step> steps;
};
inline std::optional<Clock> clock_of(const QByteArray &document) {
    qsizetype pos = 0;
    bool ok = document.startsWith("SAS1");
    pos = 4;
    const auto take = [&](qsizetype n) {
        if (!ok || n < 0 || pos + n > document.size()) {
            ok = false;
            return QByteArray();
        }
        const auto out = document.mid(pos, n);
        pos += n;
        return out;
    };
    const auto u = [&](int bytes) {
        quint64 v = 0;
        for (const char c : take(bytes))
            v = (v << 8) | quint8(c);
        return v;
    };
    const auto reference = [&] { return take(qsizetype(u(4))); };
    Clock c;
    (void)reference(); // configuration
    if (u(1) == 1)
        c.basis = reference();
    c.lineage = reference();
    c.observation = reference();
    c.at = qint64(u(8)) - utc0;
    const auto n = u(4);
    for (quint64 i = 0; ok && i < n; ++i) {
        const auto elapsed = qint64(u(8));
        const auto at = qint64(u(8)) - utc0;
        c.steps.push_back({elapsed, at, u(1) == 1});
    }
    return ok ? std::optional<Clock>(c) : std::nullopt;
}
inline void expect_clock(s41::Store &store, const std::optional<QByteArray> &basis,
                         const QByteArray &lineage, const QByteArray &observation, qint64 at,
                         const std::vector<Step> &steps, const QString &what) {
    const auto clock = clock_of(head(store).document);
    require(clock.has_value(), what + ": the new head's SAS1 decodes");
    require(clock->basis == basis && clock->lineage == lineage &&
                clock->observation == observation && clock->at == at,
            what + ": SAS1 basis, clock lineage, observation and UTC");
    require(clock->steps == steps,
            what + QString(": SAS1 segments (%1 found)").arg(clock->steps.size()));
}

// The D6 operation ref: hex SHA-256(lineage | be64 g | be64 r).
inline QByteArray live_ref(const QByteArray &lineage, qint64 g, qint64 r) {
    return s41::sha256(lineage + s41::be64(g) + s41::be64(r)).toHex();
}

// ---- Stores of the table ----
inline void s1(s41::Store &store) {
    expect_write(checkpoint(store, {"A", 1}, {"O1", 1'000, 1'000}), Write::heartbeat, "S1");
}
inline void s2(s41::Store &store) {
    s1(store);
    expect_write(checkpoint(store, {"A", 1}, {"O2", 2'250, 2'250}), Write::heartbeat, "S2");
}
inline void s10(s41::Store &store) {
    s2(store);
    expect_write(checkpoint(store, {"A", 1}, {"O3", 10'400, 10'400}), Write::semantic, "S10");
}
inline void s11(s41::Store &store) {
    s10(store);
    expect_write(checkpoint(store, cut_of(store), {"O4", 13'000, 2'600}), Write::semantic, "S11");
}
inline void s14(s41::Store &store, const Options &opt = {}) {
    expect_write(pause(store, {"A", 1}, {"O1", 3'000, 3'000}, true, opt), Write::semantic, "S14");
}

// A C1 X3 store: the keyed store admits a Review episode, S(3, 3) with pending (2, 1).
inline void x3(s41::Store &store) {
    s41::Facts facts;
    facts.policy = core::DowntimePolicy::Review;
    facts.timer = head_a;
    facts.config = config();
    facts.checkpoint = utc(0);
    facts.restart = utc(12'000);
    (void)s41::admit(store, facts);
}

// ---- #312 command fixture (storage_003/w2_w4_fixture.hpp) ----
// The source units of storage_003/w2_w4_tests.cpp:52-80 on the F0 store: context X, receipt
// 1, contribution 0 and plan F/1, each committed by its shipped owner.
template <typename Body> void commit_unit(s41::Store &store, const char *unit, Body body) {
    SqliteWriter writer;
    require(writer.open(store.file().path(), w2::unit_writer_limits) == StorageError::none,
            QString("%1: writer opens the store").arg(unit));
    const auto result = qt_test_support::run_work(writer, body, w2::timeout_ms);
    require(result.transaction == TransactionOutcome::committed && result.error == WorkError::none,
            QString("%1: acknowledged COMMIT").arg(unit));
}
// On a fresh store, and compared at the end: the rows of the spec, and those of the source units
// from the reviewed SAS1 seed. Where both name a table, no unit writes there and the spec counts.
inline void seed_sources(s41::Store &store) {
    commit_unit(store, "Context and receipt unit", [](SqliteWorkContext context) -> QVariant {
        const auto session = context.begin();
        require(
            SqliteRetainedContextStore(session, w2::context_limits).retain(w2::arrival_context) ==
                RetainDisposition::inserted,
            "Arrival context X is staged");
        SqliteReceiptRepository receipts(adopt_active_receipt_session, session, w2::receipt_limits);
        const auto created = ReceiptIntake(receipts).ingest(w2::receipt_input);
        require(created.receipt_id == w2::receipt_id &&
                    created.disposition == core::ReceiptDisposition::created,
                "The receipt owner creates receipt 1");
        return 1;
    });
    commit_unit(store, "Contribution unit", [](SqliteWorkContext context) -> QVariant {
        SqliteContributionRepository contributions(context, w2::contribution_limits);
        const auto linked = ContributionEvidenceService(contributions).observe(w2::support);
        require(linked.contribution_id == w2::contribution_id &&
                    linked.disposition == ContributionLinkDisposition::created,
                "The contribution owner creates contribution 0");
        return 1;
    });
    commit_unit(store, "Plan unit", [](SqliteWorkContext context) -> QVariant {
        const auto session = context.begin();
        require(SqliteApplicationPlanStore(session, w2::plan_limits)
                        .retain_initial("F", w2::captured) ==
                    SqlitePlanInitialDisposition::inserted,
                "Plan F revision 1 is staged");
        session.commit();
        return 1;
    });
    auto added = store.seeded_rows();
    added.merge(storage_003_fixture::sas1_rows());
    storage_003_fixture::expect_added(store.file(), added);
}

// The five fact ports of w2::Ports with the row's clock segments and F0's configuration. The
// plan's +137 ms Main request is applied by the real reducer.
class Ports final : public qt_test_support::ApplicationPortFake {
  public:
    explicit Ports(std::vector<Step> steps) : steps_(std::move(steps)) {}
    AccessDecision check(const ApplicationReferenceReadView &,
                         const OriginalApplicationCommand &) override {
        return ApplicationAccessAllowed{"H"};
    }
    bool disclose_application(const ApplicationReferenceReadView &,
                              const OriginalApplicationCommand &,
                              const RecordedApplicationBundle &) override {
        return true;
    }
    bool disclose_holds(const ApplicationReferenceReadView &, const OriginalApplicationCommand &,
                        const ApplicationHoldActiveSet &) override {
        return false;
    }
    PolicyResolution resolve(const ApplicationReferenceReadView &,
                             const OriginalApplicationCommand &, const ApplicationBundleInputs &,
                             const AccessDecision &) override {
        auto policy = w2::policy;
        policy.timer_config = config();
        return policy;
    }
    ClockResolution observe(const ApplicationReferenceReadView &,
                            const OriginalApplicationCommand &, const ApplicationBundleInputs &,
                            const BoundApplicationPolicy &) override {
        ApplicationClockObservation clock{"K1", "N", "K", "P", "A", utc(steps_.back().at), {}};
        for (const auto &s : steps_)
            clock.segments.push_back({s.elapsed, utc(s.at), s.paused});
        return clock;
    }
    ActionResolution prepare(const ApplicationReferenceReadView &,
                             const OriginalApplicationCommand &, const ApplicationBundleInputs &,
                             const BoundApplicationPolicy &,
                             const ApplicationCalculatedProposal &) override {
        return PreparedApplicationActions{{}, "no-jobs"};
    }
    ReferenceResolution issue(ApplicationReferencePurpose purpose,
                              const ApplicationReferenceBinding &binding) override {
        return IssuedApplicationReference{
            binding, purpose == ApplicationReferencePurpose::advanced_state ? "D" : "B"};
    }

  private:
    std::vector<Step> steps_;
};
// One #312 command S/Q (+137 ms Main) through the real OriginalApplicationService and stage.
inline ApplicationServiceCompletion command(s41::Store &store, std::vector<Step> steps) {
    SqliteWriter writer;
    require(writer.open(store.file().path(), w2::service_writer_limits) == StorageError::none,
            "The service writer opens the store");
    Ports facts(std::move(steps));
    auto ports = facts.ports();
    OriginalApplicationService service(writer, ports);
    auto out = std::make_shared<std::optional<ApplicationServiceCompletion>>();
    auto work = service.make_work(
        w2::command, [out](ApplicationServiceCompletion c) { out->emplace(std::move(c)); });
    require(writer.enqueue_work(std::move(work.body), std::move(work.completion)) ==
                StorageError::none,
            "The writer admits the service work");
    require(QTest::qWaitFor([out] { return out->has_value(); }, w2::timeout_ms),
            "The service work completes");
    return std::move(**out);
}

// ---- The #949 H1 follow (sqlite_financial_refunds.cpp:1657, :1686) ----
// One work as the financial timer resolution moves the head: the follow basis over `after`,
// the state row, the head CAS and the follow's root, slot and readback.
inline SqliteWorkResult follow_h1(s41::Store &store, const ApplicationStateSnapshot &after,
                                  const ApplicationOperationKey &op) {
    SqliteWriter writer;
    require(writer.open(store.file().path(), s41::setup_limits) == StorageError::none,
            "The H1 writer opens the store");
    return qt_test_support::run_work(
        writer,
        [&](SqliteWorkContext context) -> QVariant {
            const auto s = context.begin();
            bundle_access::Access access(s, SqliteBundleLimits{});
            const auto current = access.current();
            require(current.has_value(), "The head is readable");
            const auto follow = bundle_access::clock_follow_basis(access, *current, op, after);
            require(follow.has_value(), "The store is slotted");
            const auto &t = after.timer;
            (void)s.execute({"INSERT INTO main.subathon_app_states VALUES(?,?,?,?,?,?,?,?,?,?,?)",
                             {QByteArray::fromStdString(after.token),
                              QByteArray::fromStdString(w2::state_format), after.envelope.document,
                              QByteArray("K"), qint64(t.lifecycle), qint64(t.phase),
                              qint64(t.main_remaining_ms), qint64(t.grace_remaining_ms), qint64(0),
                              qint64(0), qint64(0)}});
            (void)s.execute(
                {"UPDATE main.subathon_app_head SET token=? WHERE singleton=1 AND token=?",
                 {QByteArray::fromStdString(after.token),
                  QByteArray::fromStdString(current->token)}});
            (void)bundle_access::clock_follow(access, *follow, [] { return true; });
            s.commit();
            return 1;
        },
        s41::timeout_ms);
}

} // namespace storage_836
