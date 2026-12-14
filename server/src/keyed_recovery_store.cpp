// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-041 (#835) keyed durable recovery store, contract C1:
// docs/contracts/storage-041-keyed-recovery-v1.md (C1a) and
// docs/contracts/storage-041-keyed-resolution-v1.md (C1b). Labels (A1, V3, K4 ...) name the
// contract rules. Every work is one keyed-recovery work on the controlled writer: refusals that
// the store decides roll back explicitly before any write; contradictions found after a write
// fail the unit through the writer's own sql_failure path (CatalogWriterAccess::refuse_closure).
#include "keyed_recovery_store.hpp"

#include "application_state_codec_internal.hpp"
#include "sqlite_clock_follow_p.hpp"
#include "sqlite_financial_values.hpp"

#include <QCryptographicHash>
#include <QtEndian>
#include <algorithm>
#include <limits>
#include <subathon/core/pause_policy.hpp>

namespace subathon::server::detail {
namespace {
namespace ba = bundle_access;

// reference_state_internal.hpp:7, the SAS1 state format (C1b K4 N1).
constexpr std::string_view state_format = "subathon.internal.application-state.v1";
constexpr qint64 max_counter = std::numeric_limits<qint64>::max();
constexpr qsizetype max_ref = 4096;
constexpr qsizetype state_document_max = 262'144; // sqlite-application-bundle-v1.md:370

QByteArray bytes(const std::string &s) { return QByteArray(s.data(), qsizetype(s.size())); }
std::string text(QByteArrayView b) { return std::string(b.data(), size_t(b.size())); }
QByteArray sha256(QByteArrayView b) {
    return QCryptographicHash::hash(b, QCryptographicHash::Sha256);
}
QVariant null_value() { return QVariant(QMetaType::fromType<qint64>()); }
QByteArray be64(qint64 v) {
    char b[8];
    qToBigEndian(v, b);
    return QByteArray(b, 8);
}

// ---- B2 primitives (C1a §5) ----
class Out {
  public:
    QByteArray data;
    void u8(unsigned v) { data.append(char(v)); }
    void flag(bool v) { u8(v ? 1 : 0); }
    void u32(quint32 v) {
        char b[4];
        qToBigEndian(v, b);
        data.append(b, 4);
    }
    void i32(qint32 v) { u32(quint32(v)); }
    void u64(quint64 v) {
        char b[8];
        qToBigEndian(v, b);
        data.append(b, 8);
    }
    void i64(qint64 v) { u64(quint64(v)); }
    void str(const std::string &s) {
        u32(quint32(s.size()));
        data.append(s.data(), qsizetype(s.size()));
    }
    template <class E> void e(E v) { u8(unsigned(v)); }
    template <class T, class F> void opt(const std::optional<T> &v, F f) {
        flag(v.has_value());
        if (v)
            f(*v);
    }
    template <class C, class F> void vec(const C &c, F f) {
        u32(quint32(c.size()));
        for (const auto &x : c)
            f(x);
    }
};

class In {
  public:
    explicit In(QByteArrayView v) : v_(v) {}
    [[nodiscard]] bool ok() const { return ok_; }
    [[nodiscard]] bool end() const { return ok_ && pos_ == v_.size(); }
    void fail() { ok_ = false; }
    QByteArrayView take(qsizetype n) {
        if (!ok_ || n < 0 || n > v_.size() - pos_) {
            ok_ = false;
            return {};
        }
        const auto out = v_.sliced(pos_, n);
        pos_ += n;
        return out;
    }
    unsigned u8(unsigned max = 255) {
        const auto t = take(1);
        if (!ok_)
            return 0;
        const unsigned x = quint8(t[0]);
        if (x > max)
            ok_ = false;
        return ok_ ? x : 0;
    }
    bool flag() { return u8(1) != 0; }
    quint32 u32() {
        const auto t = take(4);
        return ok_ ? qFromBigEndian<quint32>(t.data()) : 0;
    }
    qint32 i32() { return qint32(u32()); }
    quint64 u64() {
        const auto t = take(8);
        return ok_ ? qFromBigEndian<quint64>(t.data()) : 0;
    }
    qint64 i64() { return qint64(u64()); }
    std::string str(qsizetype ceiling = max_ref) {
        const auto n = u32();
        if (qsizetype(n) > ceiling)
            ok_ = false;
        const auto t = take(qsizetype(n));
        return ok_ ? text(t) : std::string();
    }
    // A count within its ceiling and no larger than the remaining bytes (each element ≥ 1).
    qsizetype count(qsizetype ceiling) {
        const auto n = qsizetype(u32());
        if (!ok_ || n > ceiling || n > v_.size() - pos_) {
            ok_ = false;
            return 0;
        }
        return n;
    }
    template <class E> E e(unsigned count) { return E(u8(count - 1)); }
    template <class T, class F> void opt(std::optional<T> &v, F f) {
        v.reset();
        if (flag()) {
            T x{};
            f(x);
            v = std::move(x);
        }
    }
    template <class T, class F> void vec(std::vector<T> &v, qsizetype ceiling, F f) {
        const auto n = count(ceiling);
        v.clear();
        v.reserve(size_t(n));
        for (qsizetype i = 0; i < n && ok_; ++i) {
            T x{};
            f(x);
            v.push_back(std::move(x));
        }
    }

  private:
    QByteArrayView v_;
    qsizetype pos_{0};
    bool ok_{true};
};

// Count ceilings (B3): the core limits that bound each vector.
constexpr qsizetype entries_max = qsizetype(core::recovery_max_schedule_windows);
constexpr qsizetype zone_transitions_max = qsizetype(core::schedule_zone_max_transitions);
constexpr qsizetype schedules_max = qsizetype(core::recovery_keyed_max_schedules);
constexpr qsizetype proposal_transitions_max = 4;
constexpr qsizetype choices_max = 2;

// ---- B2 encoders and decoders of the core values, in header declaration order ----
void put(Out &o, const core::TimerState &t) {
    o.e(t.lifecycle);
    o.e(t.phase);
    o.i64(t.main_remaining_ms);
    o.i64(t.grace_remaining_ms);
    o.flag(t.awaiting_confirmation);
}
void get(In &in, core::TimerState &t) {
    t.lifecycle = in.e<core::TimerLifecycle>(3);
    t.phase = in.e<core::CountdownPhase>(2);
    t.main_remaining_ms = in.i64();
    t.grace_remaining_ms = in.i64();
    t.awaiting_confirmation = in.flag();
}
void put(Out &o, const core::TimerConfig &c) {
    o.e(c.end_mode);
    o.i64(c.grace_duration_ms);
    o.e(c.grace_reuse);
    o.opt(c.hard_end_utc_ms, [&](qint64 v) { o.i64(v); });
}
void get(In &in, core::TimerConfig &c) {
    c.end_mode = in.e<core::TimerEndMode>(3);
    c.grace_duration_ms = in.i64();
    c.grace_reuse = in.e<core::GraceReuse>(2);
    in.opt(c.hard_end_utc_ms, [&](std::int64_t &v) { v = in.i64(); });
}
// PauseReasons: bit i iff the enumerator with index i is present; bits 6-7 zero.
quint8 mask_of(const core::PauseReasons &reasons) {
    quint8 mask = 0;
    for (const auto r : reasons)
        mask |= quint8(1u << unsigned(r));
    return mask;
}
bool reasons_of(quint8 mask, core::PauseReasons &reasons) {
    reasons.clear();
    if (mask & 0xC0)
        return false;
    for (unsigned i = 0; i < 6; ++i)
        if (mask & (1u << i))
            reasons.insert(core::PauseReason(i));
    return true;
}
void put(Out &o, const core::PauseState &p) {
    o.u8(mask_of(p.reasons));
    for (const auto *v : {&p.stream_offline_pending_ms, &p.client_disconnect_pending_ms,
                          &p.stream_unknown_pending_ms})
        o.opt(*v, [&](qint64 x) { o.i64(x); });
    o.flag(p.stream_unknown_notice);
}
void get(In &in, core::PauseState &p) {
    if (!reasons_of(quint8(in.u8()), p.reasons))
        in.fail();
    for (auto *v : {&p.stream_offline_pending_ms, &p.client_disconnect_pending_ms,
                    &p.stream_unknown_pending_ms})
        in.opt(*v, [&](std::int64_t &x) { x = in.i64(); });
    p.stream_unknown_notice = in.flag();
}
void put(Out &o, const core::RecoveryUtcObservation &v) {
    o.str(v.observation_ref);
    o.opt(v.utc, [&](core::RecoveryUtcInstant x) { o.i64(x.ms); });
}
void get(In &in, core::RecoveryUtcObservation &v) {
    v.observation_ref = in.str();
    in.opt(v.utc, [&](core::RecoveryUtcInstant &x) { x.ms = in.i64(); });
}
void put(Out &o, const core::RecoveryBasis &b) {
    for (const auto *s :
         {&b.timer_lineage, &b.checkpoint_ref, &b.configuration_revision, &b.facts_bundle_ref})
        o.str(*s);
}
void get(In &in, core::RecoveryBasis &b) {
    for (auto *s :
         {&b.timer_lineage, &b.checkpoint_ref, &b.configuration_revision, &b.facts_bundle_ref})
        *s = in.str();
}
void put(Out &o, const core::ScheduleOccurrenceId &id) {
    o.i64(id.nominal_local_start.time_since_epoch().count());
    o.e(id.run);
}
void get(In &in, core::ScheduleOccurrenceId &id) {
    id.nominal_local_start = core::ScheduleLocalTime{std::chrono::milliseconds{in.i64()}};
    id.run = in.e<core::ScheduleFoldRun>(2);
}
void put(Out &o, const core::ScheduledPauseWindow &w) {
    o.i64(w.start_utc_ms);
    o.i64(w.end_utc_ms);
}
void get(In &in, core::ScheduledPauseWindow &w) {
    w.start_utc_ms = in.i64();
    w.end_utc_ms = in.i64();
}
void put_instant(Out &o, const std::optional<core::RecoveryUtcInstant> &v) {
    o.opt(v, [&](core::RecoveryUtcInstant x) { o.i64(x.ms); });
}
void get_instant(In &in, std::optional<core::RecoveryUtcInstant> &v) {
    in.opt(v, [&](core::RecoveryUtcInstant &x) { x.ms = in.i64(); });
}
void put(Out &o, const core::RecoveryRetainedPause &r) {
    o.str(r.schedule_ref);
    put(o, r.occurrence);
    put(o, r.window);
    put_instant(o, r.stopped_at);
}
void get(In &in, core::RecoveryRetainedPause &r) {
    r.schedule_ref = in.str();
    get(in, r.occurrence);
    get(in, r.window);
    get_instant(in, r.stopped_at);
}
void put(Out &o, const core::RecurringSchedule &s) {
    o.i64(s.local_time.count());
    for (const bool day : s.weekdays)
        o.flag(day);
    o.e(s.gap_policy);
    o.e(s.fold_policy);
}
void get(In &in, core::RecurringSchedule &s) {
    s.local_time = std::chrono::milliseconds{in.i64()};
    for (auto &day : s.weekdays)
        day = in.flag();
    s.gap_policy = in.e<core::ScheduleGapPolicy>(2);
    s.fold_policy = in.e<core::ScheduleFoldPolicy>(2);
}
void put(Out &o, const core::ScheduleZoneTransition &t) {
    o.i64(t.at_utc_ms);
    o.i32(t.offset_after_seconds);
}
void get(In &in, core::ScheduleZoneTransition &t) {
    t.at_utc_ms = in.i64();
    t.offset_after_seconds = in.i32();
}

void put(Out &o, const core::DowntimeRecoveryInput &i) {
    put(o, i.basis);
    o.e(i.policy);
    put(o, i.timer);
    put(o, i.config);
    put(o, i.pause);
    put(o, i.checkpoint);
    put(o, i.restart);
    o.u8(unsigned(i.gap.index()));
    if (const auto *u = std::get_if<core::RecoveryGapUnavailable>(&i.gap)) {
        o.e(*u);
    } else {
        const auto &g = std::get<core::RecoveryContinuousGap>(i.gap);
        o.str(g.evidence_ref);
        o.i64(g.checkpoint.ms);
        o.i64(g.restart.ms);
    }
    o.u8(unsigned(i.schedule.index()));
    if (const auto *u = std::get_if<core::RecoveryScheduleUnavailable>(&i.schedule)) {
        o.e(*u);
    } else {
        const auto &c = std::get<core::RecoveryScheduleCoverage>(i.schedule);
        o.str(c.facts_ref);
        o.str(c.delivery_revision);
        o.opt(c.zone, [&](const core::ScheduleZoneRules &z) {
            o.i64(z.coverage_start_utc_ms);
            o.i64(z.coverage_end_utc_ms);
            o.i32(z.offset_at_start_seconds);
            o.vec(z.transitions, [&](const auto &t) { put(o, t); });
        });
        o.vec(c.schedules, [&](const core::RecoveryRecurringPause &s) {
            o.str(s.schedule_ref);
            put(o, s.recurrence);
            o.i64(s.duration.count());
            o.vec(s.delivered, [&](const auto &id) { put(o, id); });
        });
        o.vec(c.retained, [&](const auto &r) { put(o, r); });
    }
}
void put(Out &o, const core::RecoveryKeyedInput &k) {
    o.u32(k.version);
    put(o, k.original);
    o.str(k.delivery.delivery_basis_ref);
    o.str(k.delivery.epoch_ref);
    o.u64(quint64(k.delivery.retained_delivery_keys));
    put_instant(o, k.delivery.last_proved_frontier);
    o.opt(k.delivery.declared_unavailable, [&](core::RecoveryKeyedUnavailable u) { o.e(u); });
}

// Decodes a keyed input into `s`, whose vectors own every span (B4).
void get(In &in, KeyedInputStorage &s) {
    auto &k = s.input;
    k.version = in.u32();
    auto &i = k.original;
    get(in, i.basis);
    i.policy = in.e<core::DowntimePolicy>(3);
    get(in, i.timer);
    get(in, i.config);
    get(in, i.pause);
    get(in, i.checkpoint);
    get(in, i.restart);
    if (in.u8(1) == 0) {
        i.gap = in.e<core::RecoveryGapUnavailable>(3);
    } else {
        core::RecoveryContinuousGap g;
        g.evidence_ref = in.str();
        g.checkpoint.ms = in.i64();
        g.restart.ms = in.i64();
        i.gap = std::move(g);
    }
    if (in.u8(1) == 0) {
        i.schedule = in.e<core::RecoveryScheduleUnavailable>(4);
    } else {
        core::RecoveryScheduleCoverage c;
        c.facts_ref = in.str();
        c.delivery_revision = in.str();
        std::optional<core::ScheduleZoneRules> zone;
        in.opt(zone, [&](core::ScheduleZoneRules &z) {
            z.coverage_start_utc_ms = in.i64();
            z.coverage_end_utc_ms = in.i64();
            z.offset_at_start_seconds = in.i32();
            in.vec(s.transitions, zone_transitions_max, [&](auto &t) { get(in, t); });
        });
        const auto n = in.count(schedules_max);
        s.schedules.resize(size_t(n));
        s.delivered.resize(size_t(n));
        for (qsizetype x = 0; x < n && in.ok(); ++x) {
            auto &p = s.schedules[size_t(x)];
            p.schedule_ref = in.str();
            get(in, p.recurrence);
            p.duration = std::chrono::milliseconds{in.i64()};
            in.vec(s.delivered[size_t(x)], entries_max, [&](auto &id) { get(in, id); });
            p.delivered = s.delivered[size_t(x)];
        }
        in.vec(s.retained, entries_max, [&](auto &r) { get(in, r); });
        if (zone) {
            zone->transitions = s.transitions;
            c.zone = zone;
        }
        c.schedules = s.schedules;
        c.retained = s.retained;
        i.schedule = std::move(c);
    }
    k.delivery.delivery_basis_ref = in.str();
    k.delivery.epoch_ref = in.str();
    k.delivery.retained_delivery_keys = size_t(in.u64());
    get_instant(in, k.delivery.last_proved_frontier);
    in.opt(k.delivery.declared_unavailable,
           [&](core::RecoveryKeyedUnavailable &u) { u = in.e<core::RecoveryKeyedUnavailable>(7); });
}

void put(Out &o, const core::RecoveryTimerProposal &p) {
    put(o, p.timer);
    put(o, p.pause);
    o.vec(p.transitions, [&](const core::RecoveryTransition &t) {
        o.e(t.transition);
        o.i64(t.utc.ms);
        o.e(t.basis);
    });
    o.vec(p.progression, [&](const core::RecoveryProgressSlice &s) {
        o.i64(s.from.ms);
        o.i64(s.elapsed_ms);
    });
}
void get(In &in, core::RecoveryTimerProposal &p) {
    get(in, p.timer);
    get(in, p.pause);
    in.vec(p.transitions, proposal_transitions_max, [&](core::RecoveryTransition &t) {
        t.transition = in.e<core::TimerTransition>(6);
        t.utc.ms = in.i64();
        t.basis = in.e<core::RecoveryTransitionBasis>(2);
    });
    in.vec(p.progression, entries_max, [&](core::RecoveryProgressSlice &s) {
        s.from.ms = in.i64();
        s.elapsed_ms = in.i64();
    });
}
void put(Out &o, const core::RecoveryKeyedRow &r) {
    o.str(r.schedule_ref);
    put(o, r.occurrence);
    put(o, r.original);
    put_instant(o, r.stopped_at);
}
void get(In &in, core::RecoveryKeyedRow &r) {
    r.schedule_ref = in.str();
    get(in, r.occurrence);
    get(in, r.original);
    get_instant(in, r.stopped_at);
}
void put(Out &o, const core::RecoveryKeyedPreview &p) {
    o.u32(p.version);
    o.str(p.delivery_basis_ref);
    o.str(p.epoch_ref);
    const auto &d = p.preview;
    put(o, d.basis);
    o.e(d.policy);
    put(o, d.freeze);
    o.opt(d.count_elapsed, [&](const auto &x) { put(o, x); });
    o.opt(d.review_hold, [&](const auto &x) { put(o, x); });
    o.e(d.deadline_at_restart);
    o.opt(d.gap_unavailable, [&](auto x) { o.e(x); });
    o.opt(d.schedule_unavailable, [&](auto x) { o.e(x); });
    o.u8(unsigned(p.keyed.index()));
    if (const auto *u = std::get_if<core::RecoveryKeyedUnavailability>(&p.keyed)) {
        o.e(u->reason);
        put_instant(o, u->last_proved_frontier);
    } else {
        const auto &c = std::get<core::RecoveryKeyedClosure>(p.keyed);
        o.vec(c.retained, [&](const auto &r) { put(o, r); });
        o.vec(c.selected, [&](const auto &r) { put(o, r); });
        o.vec(c.merged, [&](const auto &w) { put(o, w); });
    }
    o.vec(p.count_schedule_trace, [&](const core::RecoveryScheduleTraceEntry &t) {
        o.i64(t.utc.ms);
        o.e(t.change);
    });
    o.vec(p.admitted_choices, [&](core::RecoveryOfflineChoice c) { o.e(c); });
}
void get(In &in, core::RecoveryKeyedPreview &p) {
    p.version = in.u32();
    p.delivery_basis_ref = in.str();
    p.epoch_ref = in.str();
    auto &d = p.preview;
    get(in, d.basis);
    d.policy = in.e<core::DowntimePolicy>(3);
    get(in, d.freeze);
    in.opt(d.count_elapsed, [&](auto &x) { get(in, x); });
    in.opt(d.review_hold, [&](auto &x) { get(in, x); });
    d.deadline_at_restart = in.e<core::RecoveryDeadlineStatus>(4);
    in.opt(d.gap_unavailable, [&](auto &x) { x = in.e<core::RecoveryGapUnavailable>(3); });
    in.opt(d.schedule_unavailable,
           [&](auto &x) { x = in.e<core::RecoveryScheduleUnavailable>(4); });
    if (in.u8(1) == 0) {
        core::RecoveryKeyedUnavailability u{};
        u.reason = in.e<core::RecoveryKeyedUnavailable>(7);
        get_instant(in, u.last_proved_frontier);
        p.keyed = u;
    } else {
        core::RecoveryKeyedClosure c;
        in.vec(c.retained, entries_max, [&](auto &r) { get(in, r); });
        in.vec(c.selected, entries_max, [&](auto &r) { get(in, r); });
        in.vec(c.merged, entries_max, [&](auto &w) { get(in, w); });
        p.keyed = std::move(c);
    }
    in.vec(p.count_schedule_trace, entries_max, [&](core::RecoveryScheduleTraceEntry &t) {
        t.utc.ms = in.i64();
        t.change = in.e<core::RecoveryScheduleMembership>(2);
    });
    in.vec(p.admitted_choices, choices_max,
           [&](core::RecoveryOfflineChoice &c) { c = in.e<core::RecoveryOfflineChoice>(2); });
}
void put(Out &o, const core::RecoveryKeyedRecord &r) {
    o.str(r.ref.record_ref);
    o.u32(r.ref.version);
    put(o, r.preview);
}
void get(In &in, core::RecoveryKeyedRecord &r) {
    r.ref.record_ref = in.str();
    r.ref.version = in.u32();
    get(in, r.preview);
}

// C1b K2: the kind-2 body fields (encode only; the reader rebuilds basis and selection).
void put(Out &o, const core::RecoveryReviewCommand &c) {
    for (const auto *s : {&c.operation_ref, &c.expected_episode_ref, &c.expected_revision,
                          &c.expected_facts_bundle_ref})
        o.str(*s);
    o.opt(c.choice, [&](auto x) { o.e(x); });
    o.opt(c.correction, [&](const core::TimerSignedDelta &d) {
        o.i64(d.requested_ms);
        o.opt(d.negative_policy, [&](auto x) { o.e(x); });
    });
    o.opt(c.reason, [&](const std::string &s) { o.str(s); });
}
void put(Out &o, const core::RecoveryKeyedReviewResolution &k) {
    const auto &r = k.resolution;
    put(o, r.command);
    const auto &a = r.authorization;
    put(o, a.command);
    for (const auto *s : {&a.revision, &a.observation_ref, &a.actor_ref, &a.permission_revision})
        o.str(*s);
    o.opt(a.correction_access, [&](const core::TimerEditorialAccess &x) {
        o.e(x.state);
        o.opt(x.permission_revision, [&](const std::string &s) { o.str(s); });
    });
    put(o, r.decision_observation);
    put(o, r.resolved.timer);
    o.i64(r.resolved.time_debt_ms);
    o.opt(r.resolved.maximum_remaining_ms, [&](qint64 x) { o.i64(x); });
    put(o, r.resolved.config);
    put(o, r.pause);
    o.opt(r.correction, [&](const core::TimerEditorialAdjustment &x) {
        for (const auto v : {x.requested_ms, x.main_adjustment_ms, x.debt_repaid_ms,
                             x.debt_added_ms, x.cap_limited_ms, x.unapplied_ms})
            o.i64(v);
    });
    o.u8(r.correction_transitions.count);
    for (const auto t : r.correction_transitions.entries)
        o.e(t);
    o.str(k.record.record_ref);
    o.u32(k.record.version);
}

QByteArray encode_input(const core::RecoveryKeyedInput &input) {
    Out o;
    put(o, input);
    return o.data;
}
QByteArray encode_preview(const core::RecoveryKeyedPreview &preview) {
    Out o;
    put(o, preview);
    return o.data;
}
// B1: form byte 01, u32 Li, input, u32 Lr, record.
QByteArray encode_body(const core::RecoveryKeyedInput &input, const core::RecoveryKeyedRecord &r) {
    const auto i = encode_input(input);
    Out rec;
    put(rec, r);
    Out o;
    o.u8(1);
    o.u32(quint32(i.size()));
    o.data += i;
    o.u32(quint32(rec.data.size()));
    o.data += rec.data;
    return o.data;
}
// R3: facts_bundle_ref = SHA-256 of the encoded input with an empty facts_bundle_ref.
std::string facts_ref(const core::RecoveryKeyedInput &input) {
    auto copy = input;
    copy.original.basis.facts_bundle_ref.clear();
    return text(sha256(encode_input(copy)));
}

struct DecodedBody {
    std::shared_ptr<KeyedInputStorage> input;
    core::RecoveryKeyedRecord record;
};
// V5: B1 framing, canonical B2 decoding (re-encoding gives the same bytes), nothing after.
std::optional<DecodedBody> decode_body(QByteArrayView body) {
    In in(body);
    if (in.u8() != 1)
        return std::nullopt;
    const auto li = in.u32();
    In input_in(in.take(qsizetype(li)));
    const auto lr = in.u32();
    In record_in(in.take(qsizetype(lr)));
    if (!in.end())
        return std::nullopt;
    DecodedBody out;
    out.input = std::make_shared<KeyedInputStorage>();
    get(input_in, *out.input);
    get(record_in, out.record);
    if (!input_in.end() || !record_in.end())
        return std::nullopt;
    if (encode_body(out.input->input, out.record) != body)
        return std::nullopt;
    return out;
}

// ---- Equality of core values (K2, K5, K6) ----
bool same(const core::TimerState &a, const core::TimerState &b) {
    return a.lifecycle == b.lifecycle && a.phase == b.phase &&
           a.main_remaining_ms == b.main_remaining_ms &&
           a.grace_remaining_ms == b.grace_remaining_ms &&
           a.awaiting_confirmation == b.awaiting_confirmation;
}
bool same(const core::TimerConfig &a, const core::TimerConfig &b) {
    return a.end_mode == b.end_mode && a.grace_duration_ms == b.grace_duration_ms &&
           a.grace_reuse == b.grace_reuse && a.hard_end_utc_ms == b.hard_end_utc_ms;
}
bool same(const core::PauseState &a, const core::PauseState &b) {
    return a.reasons == b.reasons && a.stream_offline_pending_ms == b.stream_offline_pending_ms &&
           a.client_disconnect_pending_ms == b.client_disconnect_pending_ms &&
           a.stream_unknown_pending_ms == b.stream_unknown_pending_ms &&
           a.stream_unknown_notice == b.stream_unknown_notice;
}
bool same(const core::RecoveryBasis &a, const core::RecoveryBasis &b) {
    return a.timer_lineage == b.timer_lineage && a.checkpoint_ref == b.checkpoint_ref &&
           a.configuration_revision == b.configuration_revision &&
           a.facts_bundle_ref == b.facts_bundle_ref;
}
bool same(const core::RecoveryTimerProposal &a, const core::RecoveryTimerProposal &b) {
    Out x, y;
    put(x, a);
    put(y, b);
    return x.data == y.data;
}
// The hard end (timer_lifecycle.cpp:44-48): Finished, awaiting 0, phase, Main and Grace kept.
core::TimerState hard_end_form(core::TimerState t) {
    t.lifecycle = core::TimerLifecycle::Finished;
    t.awaiting_confirmation = false;
    return t;
}

// ---- SAS1 (application_state_codec_internal.hpp) ----
struct Sas1Writer {
    QByteArray out;
    void raw(std::string_view v) { out.append(v.data(), qsizetype(v.size())); }
    void u32(quint32 v) {
        char b[4];
        qToBigEndian(v, b);
        out.append(b, 4);
    }
    void b(std::string_view v) {
        u32(quint32(v.size()));
        raw(v);
    }
    void u8(unsigned v) { out.append(char(v)); }
    void i64(std::int64_t v) {
        char b[8];
        qToBigEndian(v, b);
        out.append(b, 8);
    }
    template <class C, class F> void vec(const C &c, F f) {
        u32(quint32(c.size()));
        for (const auto &x : c)
            f(x);
    }
};
struct Sas1 {
    std::string configuration;
    std::optional<std::string> basis;
    ApplicationClockObservation clock;
    std::string policy;
    core::TimerState timer;
    std::int64_t debt{0};
    std::vector<ApplicationBalance> balances;
};
// main's grammar and checks (application_service.cpp:235-290, :498-524, state_codec::read).
std::optional<Sas1> decode_sas1(QByteArrayView document) {
    In in(document);
    if (in.take(4) != QByteArrayView("SAS1"))
        return std::nullopt;
    const auto reference = [&] {
        auto s = in.str();
        if (s.empty())
            in.fail();
        return s;
    };
    Sas1 m;
    m.configuration = reference();
    in.opt(m.basis, [&](std::string &b) { b = reference(); });
    m.clock.clock_lineage_ref = reference();
    m.clock.observation_ref = reference();
    m.clock.observed_utc_ms = in.i64();
    in.vec(m.clock.segments, 1024, [&](core::TimerClockStep &s) {
        s.elapsed_ms = in.i64();
        s.utc_now_ms = in.i64();
        s.paused = in.flag();
        if (s.elapsed_ms < 0)
            in.fail();
    });
    m.policy = reference();
    m.timer.lifecycle = core::TimerLifecycle(in.u8(2));
    m.timer.phase = core::CountdownPhase(in.u8(1));
    m.timer.main_remaining_ms = in.i64();
    m.timer.grace_remaining_ms = in.i64();
    m.timer.awaiting_confirmation = in.flag();
    if (m.timer.main_remaining_ms < 0 || m.timer.grace_remaining_ms < 0)
        in.fail();
    m.debt = in.i64();
    in.vec(m.balances, 1024, [&](ApplicationBalance &b) {
        b.kind = ApplicationBalanceKind(in.u8(3));
        b.target_ref = reference();
        b.units = in.i64();
    });
    if (!in.end())
        return std::nullopt;
    return m;
}
QByteArray encode_sas1(const Sas1 &m) {
    ApplicationStateSnapshot s;
    s.configuration_ref = m.configuration;
    s.timer = m.timer;
    s.time_debt_ms = m.debt;
    s.balances = m.balances;
    Sas1Writer w;
    std::optional<std::string_view> basis;
    if (m.basis)
        basis = *m.basis;
    state_codec::write(w, s, basis, m.clock, m.policy);
    return w.out;
}

// N2: the form of sqlite_financial_refunds.cpp:157-162.
std::string generated_ref(const ApplicationOperationKey &key, const std::string &purpose) {
    financial_sql::Document doc;
    doc.operation(key);
    return purpose + "-" + sha256(doc.finish()).toHex().toStdString();
}

// ---- Guarded rows ----
// The #834 joined head/slot/root select (sqlite_clock_follow.cpp:15-29), same columns.
ba::ClockSelect read_join() {
    return ba::clock_select(
        {"h.token",           "s.base_token",        "s.configuration_ref",
         "s.format_version",  "s.generation",        "s.revision",
         "s.root_ordinal",    "s.pending_revision",  "s.pending_ordinal",
         "s.main_ms",         "s.grace_ms",          "s.cadence_ms",
         "s.ledger_revision", "s.document",          "e.kind",
         "e.member_count",    "e.operation_scope",   "e.operation_ref",
         "e.base_token",      "e.configuration_ref", "e.document"},
        "rrrssssssssssdssrrrrd",
        "FROM subathon_clock_checkpoint s LEFT JOIN "
        "subathon_app_head h ON h.singleton=s.singleton AND length(h.token) BETWEEN 1 AND 4096 "
        "JOIN "
        "subathon_clock_evidence e ON e.revision=s.revision AND e.ordinal=s.root_ordinal "
        "WHERE s.singleton=1 LIMIT 2");
}
enum Join {
    j_head_token,
    j_slot_base,
    j_slot_configuration,
    j_slot_format,
    j_slot_generation,
    j_slot_revision,
    j_slot_root_ordinal,
    j_slot_pending_revision,
    j_slot_pending_ordinal,
    j_slot_main,
    j_slot_grace,
    j_slot_cadence,
    j_slot_ledger,
    j_slot_document,
    j_root_kind,
    j_root_members,
    j_root_scope,
    j_root_operation,
    j_root_base,
    j_root_configuration,
    j_root_document,
};

// The 21 evidence columns in DDL order (v22:461), optionally with the fanout cells of V2.
enum Ev {
    e_revision,
    e_ordinal,
    e_kind,
    e_installation,
    e_timer,
    e_lineage,
    e_base,
    e_configuration,
    e_ledger,
    e_scope,
    e_operation,
    e_episode,
    e_schedule,
    e_nominal,
    e_fold,
    e_members,
    e_link_revision,
    e_link_ordinal,
    e_page,
    e_format,
    e_document,
    e_count,
    e_max_page,
};
ba::ClockSelect evidence_select(qint64 revision, qint64 ordinal, bool fanout) {
    QStringList columns{"e.revision",         "e.ordinal",           "e.kind",
                        "e.installation_ref", "e.timer_ref",         "e.lineage_ref",
                        "e.base_token",       "e.configuration_ref", "e.ledger_revision",
                        "e.operation_scope",  "e.operation_ref",     "e.episode_ref",
                        "e.schedule_id",      "e.nominal_ms",        "e.fold_run",
                        "e.member_count",     "e.link_revision",     "e.link_ordinal",
                        "e.page_no",          "e.format_version",    "e.document"};
    std::string kinds = "sssrrrrrsrrrrsssssssd";
    if (fanout) {
        columns << "(SELECT count(*) FROM main.subathon_clock_evidence c WHERE c.kind=7 AND "
                   "c.link_revision=e.revision AND c.link_ordinal=e.ordinal)"
                << "(SELECT max(c.page_no) FROM main.subathon_clock_evidence c WHERE c.kind=7 AND "
                   "c.link_revision=e.revision AND c.link_ordinal=e.ordinal)";
        kinds += "ss";
    }
    return ba::clock_select(columns, kinds.c_str(),
                            "FROM main.subathon_clock_evidence e WHERE e.revision=? AND "
                            "e.ordinal=? LIMIT 2",
                            {revision, ordinal});
}
bool is_blob(const SqlRow &row, const ba::ClockSelect &s, int column) {
    return ba::stored_as(row, s.cells[column], "blob") && !row[s.cells[column].value].isNull();
}
bool is_integer(const SqlRow &row, const ba::ClockSelect &s, int column) {
    return ba::stored_as(row, s.cells[column], "integer");
}
bool is_null(const SqlRow &row, const ba::ClockSelect &s, int column) {
    return ba::stored_as(row, s.cells[column], "null");
}
QByteArray blob(const SqlRow &row, const ba::ClockSelect &s, int column) {
    return row[s.cells[column].value].toByteArray();
}
qint64 integer(const SqlRow &row, const ba::ClockSelect &s, int column) {
    return row[s.cells[column].value].toLongLong();
}

// ---- Slot document (fix2 l.52; C1b M1-M2) ----
bool take_slot_ref(In &in, std::string &out) {
    out = in.str();
    return in.ok() && !out.empty();
}
} // namespace

std::optional<KeyedSlotDocument> decode_keyed_slot(QByteArrayView document) {
    In in(document);
    KeyedSlotDocument s;
    if (in.u8() != 0)
        return std::nullopt;
    for (auto *r : {&s.installation, &s.timer, &s.lineage, &s.policy_revision, &s.observation,
                    &s.clock_lineage, &s.provenance})
        if (!take_slot_ref(in, *r))
            return std::nullopt;
    in.opt(s.utc_ms, [&](std::int64_t &v) { v = in.i64(); });
    in.opt(s.elapsed_ms, [&](std::int64_t &v) { v = in.i64(); });
    if (s.elapsed_ms && *s.elapsed_ms < 0)
        return std::nullopt;
    s.qualified = in.flag();
    get(in, s.pause);
    in.opt(s.stream, [&](KeyedSlotStreamFact &f) {
        if (!take_slot_ref(in, f.source_ref))
            in.fail();
        f.status = in.e<core::StreamStatus>(3);
        if (!take_slot_ref(in, f.first_observation_ref))
            in.fail();
    });
    in.opt(s.client, [&](KeyedSlotClientFact &f) {
        if (!take_slot_ref(in, f.source_ref))
            in.fail();
        f.connected = in.flag();
        if (!take_slot_ref(in, f.first_observation_ref))
            in.fail();
    });
    in.opt(s.frontier_utc_ms, [&](std::int64_t &v) { v = in.i64(); });
    in.opt(s.coverage, [&](KeyedSlotCoverageHold &c) {
        c.source_family = std::uint8_t(in.u8());
        c.variant = std::uint8_t(in.u8());
        c.from_utc_ms = in.i64();
    });
    if (in.u8() != 0) // deadline disposition: only the disabled tag 0 is defined
        return std::nullopt;
    if (!in.end())
        return std::nullopt;
    return s;
}

QByteArray encode_keyed_slot(const KeyedSlotDocument &s) {
    Out o;
    o.u8(0);
    for (const auto *r : {&s.installation, &s.timer, &s.lineage, &s.policy_revision, &s.observation,
                          &s.clock_lineage, &s.provenance})
        o.str(*r);
    o.opt(s.utc_ms, [&](qint64 v) { o.i64(v); });
    o.opt(s.elapsed_ms, [&](qint64 v) { o.i64(v); });
    o.flag(s.qualified);
    put(o, s.pause);
    o.opt(s.stream, [&](const KeyedSlotStreamFact &f) {
        o.str(f.source_ref);
        o.e(f.status);
        o.str(f.first_observation_ref);
    });
    o.opt(s.client, [&](const KeyedSlotClientFact &f) {
        o.str(f.source_ref);
        o.flag(f.connected);
        o.str(f.first_observation_ref);
    });
    o.opt(s.frontier_utc_ms, [&](qint64 v) { o.i64(v); });
    o.opt(s.coverage, [&](const KeyedSlotCoverageHold &c) {
        o.u8(c.source_family);
        o.u8(c.variant);
        o.i64(c.from_utc_ms);
    });
    o.u8(0);
    return o.data;
}

KeyedSlotDocument observe_keyed_slot_stream(const KeyedSlotDocument &slot,
                                            const core::PauseConfig &config,
                                            const KeyedSlotStreamFact &fact,
                                            std::int64_t elapsed_ms) {
    auto out = slot;
    out.pause = core::observe_stream_signal(slot.pause, config, {elapsed_ms, fact.status});
    // M2: a new status (or source) starts a new fact; the same status keeps its first observation.
    if (!slot.stream || slot.stream->status != fact.status ||
        slot.stream->source_ref != fact.source_ref)
        out.stream = fact;
    return out;
}

KeyedSlotDocument
observe_keyed_slot_client(const KeyedSlotDocument &slot, const core::PauseConfig &config,
                          const std::string &source_ref, core::ClientConnectivity connectivity,
                          const std::string &first_observation_ref, std::int64_t elapsed_ms) {
    auto out = slot;
    out.pause = core::observe_client_signal(slot.pause, config, {elapsed_ms, connectivity});
    if (connectivity == core::ClientConnectivity::Unknown) {
        out.client.reset(); // M2 limit: unavailable, never a known value
        return out;
    }
    const bool connected = connectivity == core::ClientConnectivity::Connected;
    if (!slot.client || slot.client->connected != connected ||
        slot.client->source_ref != source_ref)
        out.client = KeyedSlotClientFact{source_ref, connected, first_observation_ref};
    return out;
}

KeyedInputStorage KeyedInputStorage::copy(const core::RecoveryKeyedInput &input) {
    KeyedInputStorage s;
    s.input = input;
    if (const auto *c = std::get_if<core::RecoveryScheduleCoverage>(&input.original.schedule)) {
        auto coverage = *c;
        if (c->zone) {
            s.transitions.assign(c->zone->transitions.begin(), c->zone->transitions.end());
            coverage.zone->transitions = s.transitions;
        }
        s.schedules.assign(c->schedules.begin(), c->schedules.end());
        s.delivered.resize(s.schedules.size());
        for (size_t i = 0; i < s.schedules.size(); ++i) {
            s.delivered[i].assign(c->schedules[i].delivered.begin(),
                                  c->schedules[i].delivered.end());
            s.schedules[i].delivered = s.delivered[i];
        }
        s.retained.assign(c->retained.begin(), c->retained.end());
        coverage.schedules = s.schedules;
        coverage.retained = s.retained;
        s.input.original.schedule = coverage;
    }
    return s;
}

namespace {

// ---- Work plumbing ----
// A store refusal decided inside the work: unwinds to the work's top, which rolls back.
struct Refused {};

struct Shared {
    KeyedOutcome out;
    // The step named when the writer fails the unit with that error (refuse_closure/_limit).
    KeyedStep on_sql{KeyedStep::none};
    KeyedStep on_limit{KeyedStep::none};
    std::optional<WorkError> error; // the store's own error for an explicit refusal
};

[[noreturn]] void refuse(Shared &st, KeyedStep step, KeyedW6 w6 = KeyedW6::none,
                         std::optional<WorkError> error = std::nullopt) {
    st.out.refused = step;
    st.out.w6 = w6;
    st.error = error;
    throw Refused{};
}
[[noreturn]] void fail_closure(const SqliteWorkSession &s, Shared &st, KeyedStep step) {
    st.on_sql = step;
    CatalogWriterAccess::refuse_closure(s);
}
[[noreturn]] void fail_limit(const SqliteWorkSession &s, Shared &st, KeyedStep step) {
    st.on_limit = step;
    CatalogWriterAccess::refuse_limit(s);
}

using Body = std::function<void(const SqliteWorkSession &, Shared &)>;

// The work and its completion; the store's entries admit them through
// KeyedRecoveryWriterAccess::enqueue with their increment.
struct KeyedWork {
    SqliteWriter::Work work;
    SqliteWriter::WorkCompletion completion;
};
KeyedWork keyed_work(Body body, KeyedRecoveryStore::Done done) {
    auto shared = std::make_shared<Shared>();
    return {[shared, body = std::move(body)](SqliteWorkContext context) -> QVariant {
                const auto session = context.begin();
                try {
                    body(session, *shared);
                } catch (const Refused &) {
                    session.rollback();
                    return {};
                }
                session.commit();
                return 1;
            },
            [shared, done = std::move(done)](SqliteWorkResult result) {
                auto out = std::move(shared->out);
                out.transaction = result.transaction;
                out.error = result.error;
                if (out.refused != KeyedStep::none) {
                    if (shared->error)
                        out.error = *shared->error;
                } else if (result.error == WorkError::sql_failure) {
                    out.refused = shared->on_sql;
                } else if (result.error == WorkError::resource_limit) {
                    out.refused = shared->on_limit;
                }
                // W6.2: nothing decoded is published without a known commit.
                if (out.transaction != TransactionOutcome::committed) {
                    out.admitted = false;
                    out.no_review.reset();
                    out.episode.reset();
                    out.review_hold.reset();
                    out.wait.reset();
                    out.resolution.reset();
                    out.head_moved = false;
                }
                done(std::move(out));
            }};
}

// ---- The checked cut (A1) ----
struct Head {
    QByteArray token, format, configuration;
    core::TimerState timer;
    qint64 debt{0};
    qint64 balance_count{0};
};
struct Cut {
    Head o;
    SqlRow before; // the joined row's main cells (follow.before)
    qint64 g{0}, r{0}, ledger{0};
    std::optional<KeyedPair> pending;
    KeyedSlotDocument slot;
};

// R0 (A1): the head's typed state row, no balance row and no document; then the before-cut
// checks of main's follow (follow:276-324). G3: a store with no slot refuses.
Cut read_cut(const SqliteWorkSession &s, Shared &st, const ApplicationOperationKey &op,
             KeyedW6 w6) {
    const auto r0 = ba::clock_select(
        {"token", "format_ref", "configuration_ref", "lifecycle", "phase", "main_remaining_ms",
         "grace_remaining_ms", "awaiting_confirmation", "time_debt_ms", "balance_count"},
        "rrrsssssss",
        "FROM main.subathon_app_states WHERE token=(SELECT token FROM main.subathon_app_head "
        "WHERE singleton=1) LIMIT 2");
    const auto rows = s.execute(r0.statement);
    if (rows.isEmpty()) {
        if (s.execute({"SELECT 1 FROM main.subathon_clock_checkpoint LIMIT 1", {}}).isEmpty())
            refuse(st, KeyedStep::g3, w6);
        fail_closure(s, st, KeyedStep::a1_cut);
    }
    const auto &row = rows.front();
    if (rows.size() != 1 || ba::main_width(row, r0) != 10)
        fail_closure(s, st, KeyedStep::a1_cut);
    for (int c = 0; c < 3; ++c)
        if (!is_blob(row, r0, c))
            fail_closure(s, st, KeyedStep::a1_cut);
    for (int c = 3; c < 10; ++c)
        if (!is_integer(row, r0, c))
            fail_closure(s, st, KeyedStep::a1_cut);
    Cut cut;
    cut.o.token = blob(row, r0, 0);
    cut.o.format = blob(row, r0, 1);
    cut.o.configuration = blob(row, r0, 2);
    const auto lifecycle = integer(row, r0, 3), phase = integer(row, r0, 4),
               awaiting = integer(row, r0, 7);
    if (lifecycle < 0 || lifecycle > 2 || phase < 0 || phase > 1 || awaiting < 0 || awaiting > 1)
        fail_closure(s, st, KeyedStep::a1_cut);
    cut.o.timer = {core::TimerLifecycle(lifecycle), core::CountdownPhase(phase),
                   integer(row, r0, 5), integer(row, r0, 6), awaiting == 1};
    cut.o.debt = integer(row, r0, 8);
    cut.o.balance_count = integer(row, r0, 9);

    ba::Access access(s, SqliteBundleLimits{});
    ApplicationStateSnapshot head;
    head.token = text(cut.o.token);
    head.configuration_ref = text(cut.o.configuration);
    head.timer = cut.o.timer;
    head.time_debt_ms = cut.o.debt;
    st.on_sql = KeyedStep::a1_cut;
    const auto follow = ba::clock_follow_basis(access, head, op, head);
    st.on_sql = KeyedStep::none;
    if (!follow)
        refuse(st, KeyedStep::g3, w6);
    cut.before = follow->before;
    cut.g = cut.before[j_slot_generation].toLongLong();
    cut.r = cut.before[j_slot_revision].toLongLong();
    cut.ledger = cut.before[j_slot_ledger].toLongLong();
    const auto &pr = cut.before[j_slot_pending_revision];
    const auto &po = cut.before[j_slot_pending_ordinal];
    if (!pr.isNull() || !po.isNull()) {
        if (pr.isNull() || po.isNull())
            fail_closure(s, st, KeyedStep::a1_cut);
        cut.pending = KeyedPair{pr.toLongLong(), po.toLongLong()};
    }
    const auto slot = decode_keyed_slot(cut.before[j_slot_document].toByteArray());
    if (!slot)
        refuse(st, KeyedStep::slot_document, w6);
    cut.slot = *slot;
    // L4: the pending pair exists iff the slot pause mask has RecoveryReview.
    if (cut.pending.has_value() !=
        cut.slot.pause.reasons.contains(core::PauseReason::RecoveryReview))
        fail_closure(s, st, KeyedStep::a1_cut);
    return cut;
}

// A1 / K1: g, r < max − 1, else resource_limit before any write.
void check_counters(const SqliteWorkSession &s, Shared &st, const Cut &cut) {
    if (cut.g >= max_counter - 1 || cut.r >= max_counter - 1)
        fail_limit(s, st, KeyedStep::a1_limit);
}

// ---- §8 reading and validation ----
struct Episode {
    KeyedEpisode episode;
    std::shared_ptr<KeyedInputStorage> input;
    SqlRow parent; // the parent's 21 values (main cells)
};

QList<QVariant> values(const SqlRow &row, const ba::ClockSelect &s, int n) {
    QList<QVariant> out;
    for (int i = 0; i < n; ++i)
        out.append(row[s.cells[i].value]);
    return out;
}

Episode read_episode(const SqliteWorkSession &s, Shared &st, const Cut &cut, KeyedW6 w6) {
    const auto pair = *cut.pending;
    // V1
    const auto ps = evidence_select(pair.revision, pair.ordinal, true);
    const auto rows = s.execute(ps.statement);
    if (rows.size() != 1)
        refuse(st, KeyedStep::v1, w6);
    const auto &p = rows.front();
    if (ba::main_width(p, ps) != 23 || !is_integer(p, ps, e_kind) || integer(p, ps, e_kind) != 1)
        refuse(st, KeyedStep::v1, w6);
    for (const int c : {e_installation, e_timer, e_lineage, e_base, e_configuration, e_episode})
        if (!is_blob(p, ps, c))
            refuse(st, KeyedStep::v1, w6);
    if (blob(p, ps, e_installation) != bytes(cut.slot.installation) ||
        blob(p, ps, e_timer) != bytes(cut.slot.timer) ||
        blob(p, ps, e_lineage) != bytes(cut.slot.lineage) || !is_integer(p, ps, e_ledger))
        refuse(st, KeyedStep::v1, w6);
    // V2: canonical per F1, the fanout cells, T ≤ B_max; before any page body.
    if (!is_blob(p, ps, e_document) || !is_integer(p, ps, e_count))
        refuse(st, KeyedStep::v2, w6);
    const auto document = blob(p, ps, e_document);
    qint64 pages = 0;
    qint64 total = 0;
    QByteArray digest;
    QByteArray body;
    if (document.size() >= 5 && document[0] == '\0') {
        const auto b = qFromBigEndian<quint32>(document.constData() + 1);
        if (qsizetype(b) != document.size() - 5 || b < 1 || qsizetype(b) > keyed_inline_body_max)
            refuse(st, KeyedStep::v2, w6);
        body = document.mid(5);
    } else if (document.size() == 41 && document[0] == '\1') {
        total = qFromBigEndian<quint32>(document.constData() + 1);
        pages = qFromBigEndian<quint32>(document.constData() + 5);
        digest = document.mid(9);
        if (total <= keyed_inline_body_max || total > keyed_episode_body_max ||
            pages != (total + keyed_page_bytes - 1) / keyed_page_bytes)
            refuse(st, KeyedStep::v2, w6);
    } else {
        refuse(st, KeyedStep::v2, w6);
    }
    if (integer(p, ps, e_count) != pages)
        refuse(st, KeyedStep::v2, w6);
    if (pages == 0 ? !is_null(p, ps, e_max_page)
                   : !is_integer(p, ps, e_max_page) || integer(p, ps, e_max_page) != pages)
        refuse(st, KeyedStep::v2, w6);
    // V3
    for (qint64 k = 1; k <= pages; ++k) {
        const auto ks = evidence_select(pair.revision, pair.ordinal + k, false);
        const auto page_rows = s.execute(ks.statement);
        if (page_rows.size() != 1)
            refuse(st, KeyedStep::v3, w6);
        const auto &x = page_rows.front();
        const auto expected_length =
            std::min<qint64>(keyed_page_bytes, total - (k - 1) * keyed_page_bytes);
        bool ok = ba::main_width(x, ks) == 21 && is_integer(x, ks, e_kind) &&
                  integer(x, ks, e_kind) == 7 && is_integer(x, ks, e_link_revision) &&
                  integer(x, ks, e_link_revision) == pair.revision &&
                  is_integer(x, ks, e_link_ordinal) &&
                  integer(x, ks, e_link_ordinal) == pair.ordinal && is_integer(x, ks, e_page) &&
                  integer(x, ks, e_page) == k && is_integer(x, ks, e_ledger) &&
                  integer(x, ks, e_ledger) == integer(p, ps, e_ledger) &&
                  is_blob(x, ks, e_document) && blob(x, ks, e_document).size() == expected_length;
        for (const int c : {e_installation, e_timer, e_lineage, e_base, e_configuration})
            ok = ok && is_blob(x, ks, c) && blob(x, ks, c) == blob(p, ps, c);
        if (!ok)
            refuse(st, KeyedStep::v3, w6);
        body += blob(x, ks, e_document);
    }
    // V4
    if (pages > 0 && sha256(body) != digest)
        refuse(st, KeyedStep::v4, w6);
    // V5
    auto decoded = decode_body(body);
    if (!decoded)
        refuse(st, KeyedStep::v5, w6);
    const auto &input = decoded->input->input;
    const auto &record = decoded->record;
    // V6
    if (input.version != core::recovery_keyed_version_v1 ||
        record.ref.version != core::recovery_keyed_version_v1 ||
        record.preview.version != core::recovery_keyed_version_v1) {
        st.out.replay = core::RecoveryKeyedReplayRefusal::UnknownVersion;
        refuse(st, KeyedStep::v6, w6);
    }
    // V7
    const auto &basis = input.original.basis;
    const auto episode_ref = blob(p, ps, e_episode);
    bool v7 = record.ref.record_ref == text(sha256(encode_preview(record.preview))) &&
              episode_ref == sha256(body) && basis.facts_bundle_ref == facts_ref(input) &&
              bytes(basis.timer_lineage) == blob(p, ps, e_lineage) &&
              basis.checkpoint_ref.size() == 16;
    if (v7) {
        const auto named = qFromBigEndian<qint64>(basis.checkpoint_ref.data() + 8);
        v7 = named < pair.revision;
    }
    if (!v7)
        refuse(st, KeyedStep::v7, w6);
    // V8
    const auto replay = core::replay_keyed_downtime_recovery(input, record);
    if (const auto *refusal = std::get_if<core::RecoveryKeyedReplayRefusal>(&replay)) {
        st.out.replay = *refusal;
        refuse(st, KeyedStep::v8, w6);
    }
    if (!record.preview.preview.review_hold)
        refuse(st, KeyedStep::v8, w6);
    Episode out;
    out.input = decoded->input;
    out.episode = {pair, episode_ref, decoded->input, record};
    out.parent = values(p, ps, 21);
    return out;
}

// ---- K4: the head move (N1-N3, H1-H4) ----
Head move_head(const SqliteWorkSession &s, Shared &st, const Head &o, const core::TimerState &timer,
               qint64 debt, const ApplicationOperationKey &op,
               const std::function<void(const SqliteWorkSession &)> &after_balances) {
    // The second R0: o's format and document.
    const auto sel =
        ba::clock_select({"format_ref", "document"}, "rd",
                         "FROM main.subathon_app_states WHERE token=? LIMIT 2", {o.token});
    const auto rows = s.execute(sel.statement);
    if (rows.size() != 1 || !is_blob(rows.front(), sel, 0))
        fail_closure(s, st, KeyedStep::a1_cut);
    const auto &row = rows.front();
    // N1
    if (blob(row, sel, 0) != QByteArray(state_format.data(), qsizetype(state_format.size())))
        refuse(st, KeyedStep::k4_unsupported);
    if (!is_blob(row, sel, 1))
        refuse(st, KeyedStep::k4_invalid);
    auto decoded = decode_sas1(blob(row, sel, 1));
    if (!decoded)
        refuse(st, KeyedStep::k4_invalid);
    if (bytes(decoded->configuration) != o.configuration || !same(decoded->timer, o.timer) ||
        decoded->debt != o.debt || qint64(decoded->balances.size()) != o.balance_count)
        refuse(st, KeyedStep::k4_contradictory);
    // N2, N3
    Head n = o;
    n.token = bytes(generated_ref(op, "keyed-recovery-state"));
    n.timer = timer;
    n.debt = debt;
    auto next = *decoded;
    next.basis = text(o.token);
    next.timer = timer;
    next.debt = debt;
    const auto document = encode_sas1(next);
    if (document.size() > state_document_max)
        refuse(st, KeyedStep::k4_limit, KeyedW6::none, WorkError::result_limit);
    // H1
    (void)s.execute(
        {"INSERT INTO main.subathon_app_states VALUES(?,?,?,?,?,?,?,?,?,?,?)",
         {n.token, n.format, document, n.configuration, qint64(timer.lifecycle),
          qint64(timer.phase), qint64(timer.main_remaining_ms), qint64(timer.grace_remaining_ms),
          qint64(timer.awaiting_confirmation ? 1 : 0), qint64(debt), qint64(n.balance_count)}});
    // H2
    (void)s.execute({"INSERT INTO main.subathon_app_balances SELECT ?,balance_kind,target_ref,"
                     "units FROM main.subathon_app_balances WHERE token=?",
                     {n.token, o.token}});
    if (after_balances)
        after_balances(s);
    // H3
    const auto proof = s.execute(
        {"WITH p(d,n,o) AS (VALUES(?,?,?)) SELECT s.format_ref,s.configuration_ref,s.lifecycle,"
         "s.phase,s.main_remaining_ms,s.grace_remaining_ms,s.awaiting_confirmation,"
         "s.time_debt_ms,s.balance_count,s.document=p.d,"
         "(SELECT x.balance_count FROM main.subathon_app_states x WHERE x.token=p.o),"
         "(SELECT count(*) FROM main.subathon_app_balances a WHERE a.token=p.o),"
         "(SELECT count(*) FROM main.subathon_app_balances b WHERE b.token=p.n),"
         "(SELECT count(*) FROM main.subathon_app_balances a JOIN main.subathon_app_balances b "
         "ON b.token=p.n AND b.balance_kind=a.balance_kind AND b.target_ref=a.target_ref AND "
         "b.units=a.units WHERE a.token=p.o) "
         "FROM p JOIN main.subathon_app_states s ON s.token=p.n LIMIT 2",
         {document, n.token, o.token}});
    bool proved = proof.size() == 1 && proof.front().size() == 14;
    if (proved) {
        const auto &x = proof.front();
        const auto bc = n.balance_count;
        proved = x[0].toByteArray() == n.format && x[1].toByteArray() == n.configuration &&
                 x[2].toLongLong() == qint64(timer.lifecycle) &&
                 x[3].toLongLong() == qint64(timer.phase) &&
                 x[4].toLongLong() == timer.main_remaining_ms &&
                 x[5].toLongLong() == timer.grace_remaining_ms &&
                 x[6].toLongLong() == (timer.awaiting_confirmation ? 1 : 0) &&
                 x[7].toLongLong() == debt && x[8].toLongLong() == bc && x[9].toLongLong() == 1 &&
                 x[10].toLongLong() == bc && x[11].toLongLong() == bc && x[12].toLongLong() == bc &&
                 x[13].toLongLong() == bc;
        for (const int c : {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13})
            proved = proved && !x[c].isNull();
    }
    if (!proved)
        fail_closure(s, st, KeyedStep::k4_h3);
    // H4
    (void)s.execute({"UPDATE main.subathon_app_head SET token=? WHERE singleton=1 AND token=?",
                     {n.token, o.token}});
    (void)ba::clock_changes(s);
    st.out.head_moved = true;
    return n;
}

// ---- Writes and the L7 readback ----
using Row = QList<QVariant>;

Row root_row(qint64 revision, const Cut &cut, const Head &head, const QByteArray &scope,
             const QByteArray &operation, qint64 members, const QByteArray &document) {
    const auto null = null_value();
    return {revision,
            qint64(0),
            qint64(0),
            bytes(cut.slot.installation),
            bytes(cut.slot.timer),
            bytes(cut.slot.lineage),
            head.token,
            head.configuration,
            cut.ledger,
            scope,
            operation,
            null,
            null,
            null,
            null,
            members,
            null,
            null,
            null,
            qint64(1),
            document};
}
Row member_row(qint64 revision, qint64 ordinal, qint64 kind, const Cut &cut, const Head &head,
               const QVariant &episode_ref, const QVariant &link_revision,
               const QVariant &link_ordinal, const QVariant &page, const QByteArray &document) {
    const auto null = null_value();
    return {revision,
            ordinal,
            kind,
            bytes(cut.slot.installation),
            bytes(cut.slot.timer),
            bytes(cut.slot.lineage),
            head.token,
            head.configuration,
            cut.ledger,
            null,
            null,
            episode_ref,
            null,
            null,
            null,
            null,
            link_revision,
            link_ordinal,
            page,
            qint64(1),
            document};
}
void insert(const SqliteWorkSession &s, const Row &row) {
    (void)s.execute({"INSERT INTO main.subathon_clock_evidence "
                     "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                     row});
}
QByteArray envelope(const QByteArray &scope, const QByteArray &operation, const Head &o,
                    const Head &head, qint64 g, qint64 r) {
    return ba::clock_root_document({text(scope), text(operation)}, o.token, head.token, g, r, g + 1,
                                   r + 1);
}

// The slot CAS from the checked cut to its after-state (A5, K1 (5), §8's wait write).
struct SlotAfter {
    qint64 generation, revision;
    std::optional<KeyedPair> pending;
    QByteArray document;
};
void move_slot(const SqliteWorkSession &s, const Cut &cut, const Head &head,
               const SlotAfter &after) {
    const auto null = null_value();
    QList<QVariant> b{head.token,
                      head.configuration,
                      after.generation,
                      after.revision,
                      after.pending ? QVariant(after.pending->revision) : null,
                      after.pending ? QVariant(after.pending->ordinal) : null,
                      qint64(head.timer.main_remaining_ms),
                      qint64(head.timer.grace_remaining_ms),
                      after.document,
                      cut.o.token,
                      cut.o.configuration,
                      cut.g,
                      cut.r};
    QString sql = "UPDATE main.subathon_clock_checkpoint SET base_token=?,configuration_ref=?,"
                  "generation=?,revision=?,pending_revision=?,pending_ordinal=?,main_ms=?,"
                  "grace_ms=?,document=? WHERE singleton=1 AND base_token=? AND "
                  "configuration_ref=? AND generation=? AND revision=? AND root_ordinal=0 AND ";
    if (cut.pending) {
        sql += "pending_revision=? AND pending_ordinal=?";
        b << cut.pending->revision << cut.pending->ordinal;
    } else {
        sql += "pending_revision IS NULL";
    }
    (void)s.execute({sql, b});
    (void)ba::clock_changes(s);
}

// L7: the joined head/slot/root row after the move, and every written evidence row.
void readback(const SqliteWorkSession &s, Shared &st, const Cut &cut, const Head &head,
              const SlotAfter &after, const Row &slot_root, const std::vector<Row> &members,
              std::optional<qint64> parent_pages) {
    const auto join = read_join();
    const auto joined = s.execute(join.statement);
    auto expected = cut.before;
    expected[j_head_token] = head.token;
    expected[j_slot_base] = head.token;
    expected[j_slot_configuration] = head.configuration;
    expected[j_slot_generation] = after.generation;
    expected[j_slot_revision] = after.revision;
    expected[j_slot_pending_revision] =
        after.pending ? QVariant(after.pending->revision) : null_value();
    expected[j_slot_pending_ordinal] =
        after.pending ? QVariant(after.pending->ordinal) : null_value();
    expected[j_slot_main] = qint64(head.timer.main_remaining_ms);
    expected[j_slot_grace] = qint64(head.timer.grace_remaining_ms);
    expected[j_slot_document] = after.document;
    expected[j_root_kind] = qint64(0);
    expected[j_root_members] = qint64(1);
    expected[j_root_scope] = slot_root[e_scope];
    expected[j_root_operation] = slot_root[e_operation];
    expected[j_root_base] = head.token;
    expected[j_root_configuration] = head.configuration;
    expected[j_root_document] = slot_root[e_document];
    if (joined.size() != 1 || !ba::same_cells(joined.front(), join, expected))
        fail_closure(s, st, KeyedStep::l7);
    std::vector<Row> rows = members;
    rows.push_back(slot_root);
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto &want = rows[i];
        const bool parent = i == 1 && parent_pages.has_value();
        const auto sel =
            evidence_select(want[e_revision].toLongLong(), want[e_ordinal].toLongLong(), parent);
        auto expected_row = want;
        if (parent)
            expected_row << QVariant(*parent_pages)
                         << (*parent_pages == 0 ? null_value() : QVariant(*parent_pages));
        const auto got = s.execute(sel.statement);
        if (got.size() != 1 || !ba::same_cells(got.front(), sel, expected_row))
            fail_closure(s, st, KeyedStep::l7);
    }
}

// The admission closure (A2-A5, L5-L7) for `body` on the checked cut, under head `head`.
void write_admission(const SqliteWorkSession &s, Shared &st, const Cut &cut, const Head &head,
                     const ApplicationOperationKey &op, const QByteArray &body,
                     const QByteArray &slot_document,
                     const std::function<void(const SqliteWorkSession &)> &before_readback) {
    const auto r = cut.r, g = cut.g;
    const bool chunked = body.size() > keyed_inline_body_max; // F1
    const auto pages = chunked ? (body.size() + keyed_page_bytes - 1) / keyed_page_bytes : 0;
    QByteArray parent;
    if (chunked) {
        Out o;
        o.u8(1);
        o.u32(quint32(body.size()));
        o.u32(quint32(pages));
        parent = o.data + sha256(body);
    } else {
        Out o;
        o.u8(0);
        o.u32(quint32(body.size()));
        parent = o.data + body;
    }
    const auto scope = bytes(op.operation_scope);
    const auto member_ref = sha256(parent);
    std::vector<Row> members;
    members.push_back(root_row(r + 1, cut, head, scope, member_ref, qint64(2 + pages),
                               envelope(scope, member_ref, cut.o, head, g, r)));
    members.push_back(member_row(r + 1, 1, 1, cut, head, sha256(body), null_value(), null_value(),
                                 null_value(), parent));
    for (qsizetype k = 1; k <= pages; ++k)
        members.push_back(member_row(r + 1, 1 + k, 7, cut, head, null_value(), r + 1, qint64(1),
                                     qint64(k),
                                     body.mid((k - 1) * keyed_page_bytes, keyed_page_bytes)));
    insert(s, members.front());
    (void)ba::clock_changes(s);
    for (size_t i = 1; i < members.size(); ++i)
        insert(s, members[i]);
    const auto operation = bytes(op.operation_ref);
    const auto slot_root = root_row(r + 2, cut, head, scope, operation, 1,
                                    envelope(scope, operation, cut.o, head, g + 1, r + 1));
    insert(s, slot_root);
    (void)ba::clock_changes(s);
    const SlotAfter after{g + 2, r + 2, KeyedPair{r + 1, 1}, slot_document};
    move_slot(s, cut, head, after);
    if (before_readback)
        before_readback(s);
    readback(s, st, cut, head, after, slot_root, members, qint64(pages));
}

// C1a A5 / C1b M1, M3: RecoveryReview set and pending durations cleared (the input keeps them).
core::PauseState held(const core::PauseState &pause, Shared &st, KeyedW6 w6) {
    try {
        auto p = core::clear_pause_pending_at_restart(pause);
        p.reasons.insert(core::PauseReason::RecoveryReview);
        return p;
    } catch (const std::exception &) {
        refuse(st, KeyedStep::slot_document, w6);
    }
}

// K6 form check: n's timer is o's typed timer in hard-end form, deadline Reached.
bool hard_end_move(const core::TimerState &next, const core::TimerState &o,
                   core::RecoveryDeadlineStatus deadline) {
    return same(next, hard_end_form(o)) && deadline == core::RecoveryDeadlineStatus::Reached;
}

// C1a §1 (835.16): true when the restore input needs a kind 3-6 row, which C2 (#1308) would
// hydrate or write: a delivered or retained #720 key (a retained stop included), retained keys
// outside the input, or a zone, which binds an epoch and is what selects new keys. Schedules
// alone need none.
bool needs_ledger_rows(const core::RecoveryKeyedInput &input) {
    if (input.delivery.retained_delivery_keys != 0)
        return true;
    const auto *coverage = std::get_if<core::RecoveryScheduleCoverage>(&input.original.schedule);
    if (!coverage)
        return false;
    return coverage->zone || !coverage->retained.empty() ||
           std::ranges::any_of(coverage->schedules, [](const core::RecoveryRecurringPause &s) {
               return !s.delivered.empty();
           });
}

} // namespace

// ---- Entries ----
StorageError KeyedRecoveryStore::restore(SqliteWriter &w, KeyedRestoreRequest r, Done done) {
    return restore(w, std::move(r), Seams{}, std::move(done));
}
StorageError KeyedRecoveryStore::resume_wait(SqliteWriter &w, KeyedWaitRequest r, Done done) {
    return resume_wait(w, std::move(r), Seams{}, std::move(done));
}
StorageError KeyedRecoveryStore::resolve(SqliteWriter &w, KeyedResolveRequest r, Done done) {
    return resolve(w, std::move(r), Seams{}, std::move(done));
}

StorageError KeyedRecoveryStore::restore(SqliteWriter &writer, KeyedRestoreRequest request,
                                         Seams seams, Done done) {
    if (!request.input)
        return StorageError::invalid_work;
    // The restore may admit, so it requests the admission increment (C1a S3).
    auto keyed = keyed_work(
        [request, seams](const SqliteWorkSession &s, Shared &st) {
            const auto cut = read_cut(s, st, request.operation, KeyedW6::w6_4);
            if (cut.pending) {
                // Reload (W6.3): §8 decides; nothing is written.
                auto episode = read_episode(s, st, cut, KeyedW6::w6_4);
                st.out.review_hold = episode.episode.record.preview.preview.review_hold;
                st.out.episode = std::move(episode.episode);
                return;
            }
            check_counters(s, st, cut);
            const auto &slot = cut.slot;
            // P2
            if (slot.frontier_utc_ms && slot.utc_ms && *slot.frontier_utc_ms > *slot.utc_ms)
                refuse(st, KeyedStep::p2, KeyedW6::w6_6);
            // C1a §1 (835.16): kinds 3-6 are cut to #1308; blocked before any write.
            if (needs_ledger_rows(request.input->input))
                refuse(st, KeyedStep::c2_unavailable, KeyedW6::w6_6);
            // R3, P1, P3, M1 and the checkpoint observation from the slot cut.
            auto storage =
                std::make_shared<KeyedInputStorage>(KeyedInputStorage::copy(request.input->input));
            auto &input = storage->input;
            input.original.basis = {
                slot.lineage, text(be64(cut.g) + be64(cut.r)), text(cut.o.configuration), {}};
            input.original.checkpoint = {
                slot.observation,
                slot.utc_ms ? std::optional{core::RecoveryUtcInstant{*slot.utc_ms}} : std::nullopt};
            input.original.pause = slot.pause;
            input.delivery.last_proved_frontier =
                slot.frontier_utc_ms
                    ? std::optional{core::RecoveryUtcInstant{*slot.frontier_utc_ms}}
                    : std::nullopt;
            if (slot.coverage)
                input.delivery.declared_unavailable =
                    core::RecoveryKeyedUnavailable::UnresolvedFrontier;
            input.original.basis.facts_bundle_ref = facts_ref(input);
            const auto computed = core::preview_keyed_downtime_recovery(input);
            if (const auto *refusal = std::get_if<core::RecoveryKeyedPreviewRefusal>(&computed)) {
                st.out.preview = *refusal;
                refuse(st, KeyedStep::core);
            }
            const auto &preview = std::get<core::RecoveryKeyedPreview>(computed);
            if (!preview.preview.review_hold) {
                st.out.no_review = preview;
                return;
            }
            const auto &hold = *preview.preview.review_hold;
            // C1b K6 E1: a Finished hold that differs from o moves the head, in form only.
            const bool e1 = hold.timer.lifecycle == core::TimerLifecycle::Finished &&
                            !same(hold.timer, cut.o.timer);
            if (e1 && !hard_end_move(hold.timer, cut.o.timer, preview.preview.deadline_at_restart))
                refuse(st, KeyedStep::k6, KeyedW6::w6_6);
            core::RecoveryKeyedRecord record{
                {text(sha256(encode_preview(preview))), core::recovery_keyed_version_v1}, preview};
            const auto body = encode_body(input, record);
            if (body.size() > keyed_episode_body_max)
                refuse(st, KeyedStep::s2);
            const auto head = e1 ? move_head(s, st, cut.o, hold.timer, cut.o.debt,
                                             request.operation, seams.after_balances)
                                 : cut.o;
            auto document = slot;
            document.pause = held(slot.pause, st, KeyedW6::w6_4);
            // P4: the frontier is the restart UTC iff the keyed outcome is a closure.
            if (std::holds_alternative<core::RecoveryKeyedClosure>(preview.keyed) &&
                input.original.restart.utc)
                document.frontier_utc_ms = input.original.restart.utc->ms;
            write_admission(s, st, cut, head, request.operation, body, encode_keyed_slot(document),
                            seams.before_readback);
            st.out.admitted = true;
            st.out.review_hold = hold;
            st.out.episode =
                KeyedEpisode{KeyedPair{cut.r + 1, 1}, sha256(body), storage, std::move(record)};
        },
        std::move(done));
    return KeyedRecoveryWriterAccess::enqueue(writer, keyed_admission_increment,
                                              std::move(keyed.work), std::move(keyed.completion));
}

StorageError KeyedRecoveryStore::admit_body(SqliteWriter &writer, ApplicationOperationKey op,
                                            QByteArray body, Seams seams, Done done) {
    if (body.size() > keyed_episode_body_max) {
        // S2: refused before any SQL.
        KeyedOutcome out;
        out.refused = KeyedStep::s2;
        out.error = WorkError::resource_limit;
        done(std::move(out));
        return StorageError::none;
    }
    auto keyed = keyed_work(
        [op, body, seams](const SqliteWorkSession &s, Shared &st) {
            const auto cut = read_cut(s, st, op, KeyedW6::none);
            if (cut.pending)
                refuse(st, KeyedStep::a1_pending);
            check_counters(s, st, cut);
            auto document = cut.slot;
            document.pause = held(cut.slot.pause, st, KeyedW6::none);
            write_admission(s, st, cut, cut.o, op, body, encode_keyed_slot(document),
                            seams.before_readback);
            st.out.admitted = true;
        },
        std::move(done));
    return KeyedRecoveryWriterAccess::enqueue(writer, keyed_admission_increment,
                                              std::move(keyed.work), std::move(keyed.completion));
}

StorageError KeyedRecoveryStore::resume_wait(SqliteWriter &writer, KeyedWaitRequest request,
                                             Seams seams, Done done) {
    auto keyed = keyed_work(
        [request, seams](const SqliteWorkSession &s, Shared &st) {
            const auto cut = read_cut(s, st, request.operation, KeyedW6::w6_4);
            if (!cut.pending) {
                st.out.wait_refusal = core::RecoveryKeyedWaitRefusal::NoReviewPending;
                refuse(st, KeyedStep::k1_no_pending);
            }
            check_counters(s, st, cut);
            const auto episode = read_episode(s, st, cut, KeyedW6::w6_4);
            const auto observed = core::observe_keyed_recovery_review_wait(
                episode.input->input, episode.episode.record, request.snapshot);
            if (const auto *refusal = std::get_if<core::RecoveryKeyedWaitRefusal>(&observed)) {
                st.out.wait_refusal = *refusal;
                refuse(st, KeyedStep::core);
            }
            const auto &wait = std::get<core::RecoveryReviewWait>(observed);
            // C1b K6 E2: the hard end passed during the wait.
            const bool e2 = wait.held.timer.lifecycle == core::TimerLifecycle::Finished &&
                            cut.o.timer.lifecycle == core::TimerLifecycle::Active;
            if (e2 && !hard_end_move(wait.held.timer, cut.o.timer, wait.deadline))
                refuse(st, KeyedStep::k6, KeyedW6::w6_6);
            const auto head = e2 ? move_head(s, st, cut.o, wait.held.timer, cut.o.debt,
                                             request.operation, seams.after_balances)
                                 : cut.o;
            // §8's wait write: one slot revision as A4-A5, keeping the pair and the mask (M3).
            auto document = cut.slot;
            document.pause = held(cut.slot.pause, st, KeyedW6::w6_4);
            const auto scope = bytes(request.operation.operation_scope);
            const auto operation = bytes(request.operation.operation_ref);
            const auto root = root_row(cut.r + 1, cut, head, scope, operation, 1,
                                       envelope(scope, operation, cut.o, head, cut.g, cut.r));
            insert(s, root);
            (void)ba::clock_changes(s);
            const SlotAfter after{cut.g + 1, cut.r + 1, cut.pending, encode_keyed_slot(document)};
            move_slot(s, cut, head, after);
            if (seams.before_readback)
                seams.before_readback(s);
            readback(s, st, cut, head, after, root, {}, std::nullopt);
            st.out.wait = wait;
        },
        std::move(done));
    return KeyedRecoveryWriterAccess::enqueue(writer, keyed_reload_increment, std::move(keyed.work),
                                              std::move(keyed.completion));
}

StorageError KeyedRecoveryStore::resolve(SqliteWriter &writer, KeyedResolveRequest request,
                                         Seams seams, Done done) {
    auto keyed = keyed_work(
        [request, seams](const SqliteWorkSession &s, Shared &st) {
            // K1 (1): access first, before any read of the store.
            if (const auto *refusal =
                    std::get_if<core::RecoveryReviewAccessRefusal>(&request.access)) {
                st.out.review = *refusal == core::RecoveryReviewAccessRefusal::Denied
                                    ? core::RecoveryKeyedReviewRefusal::AccessDenied
                                    : core::RecoveryKeyedReviewRefusal::AccessUnknown;
                refuse(st, KeyedStep::k1_access);
            }
            const auto cut = read_cut(s, st, request.operation, KeyedW6::none);
            // K1 (2)
            if (!cut.pending) {
                st.out.review = core::RecoveryKeyedReviewRefusal::NoReviewPending;
                refuse(st, KeyedStep::k1_no_pending);
            }
            check_counters(s, st, cut);
            // K1 (3): §8, then K5.
            const auto episode = read_episode(s, st, cut, KeyedW6::none);
            const auto &input = episode.input->input;
            const auto &review = request.snapshot.review;
            bool bound = same(review.current.values.timer, cut.o.timer) &&
                         review.current.values.time_debt_ms == cut.o.debt &&
                         same(review.pause, cut.slot.pause) &&
                         bytes(review.episode_ref) == episode.episode.episode_ref &&
                         bytes(review.current.revision) == be64(cut.g) + be64(cut.r);
            if (bound && cut.o.configuration == bytes(input.original.basis.configuration_revision))
                bound = same(review.current.values.config, input.original.config);
            if (!bound) {
                st.out.review = core::RecoveryKeyedReviewRefusal::StaleReview;
                refuse(st, KeyedStep::k5);
            }
            // K1 (4)
            auto resolved = core::resolve_keyed_recovery_review(
                input, episode.episode.record, request.snapshot, request.command, request.access);
            if (const auto *refusal = std::get_if<core::RecoveryKeyedReviewRefusal>(&resolved)) {
                st.out.review = *refusal;
                refuse(st, KeyedStep::core);
            }
            if (const auto *refusal = std::get_if<core::RecoveryCorrectionRefusal>(&resolved)) {
                st.out.correction = *refusal;
                refuse(st, KeyedStep::core);
            }
            auto resolution = std::get<core::RecoveryKeyedReviewResolution>(std::move(resolved));
            if (seams.resolution)
                seams.resolution(resolution);
            // K2
            const auto &preview = episode.episode.record.preview.preview;
            const auto choice = resolution.resolution.command.choice;
            const core::RecoveryTimerProposal *chosen =
                !choice ? nullptr
                : *choice == core::RecoveryOfflineChoice::Freeze
                    ? &preview.freeze
                    : (preview.count_elapsed ? &*preview.count_elapsed : nullptr);
            if (!chosen || !same(resolution.resolution.basis, input.original.basis) ||
                !same(resolution.resolution.selected_at_restart, *chosen))
                refuse(st, KeyedStep::k2);
            // K1 (5): K4 first when the resolved timer or debt differs from o.
            const auto &values = resolution.resolution.resolved;
            const bool moves =
                !same(values.timer, cut.o.timer) || values.time_debt_ms != cut.o.debt;
            const auto head = moves ? move_head(s, st, cut.o, values.timer, values.time_debt_ms,
                                                request.operation, seams.after_balances)
                                    : cut.o;
            Out k2;
            k2.u8(1);
            put(k2, resolution);
            Out framed;
            framed.u8(0);
            framed.u32(quint32(k2.data.size()));
            const auto document = framed.data + k2.data; // F3: always inline
            const auto scope = bytes(request.operation.operation_scope);
            const auto member_ref = sha256(document);
            const auto pair = *cut.pending;
            std::vector<Row> members;
            members.push_back(root_row(cut.r + 1, cut, head, scope, member_ref, 2,
                                       envelope(scope, member_ref, cut.o, head, cut.g, cut.r)));
            members.push_back(member_row(cut.r + 1, 1, 2, cut, head, episode.episode.episode_ref,
                                         pair.revision, pair.ordinal, null_value(), document));
            insert(s, members[0]);
            (void)ba::clock_changes(s);
            insert(s, members[1]);
            const auto operation = bytes(request.operation.operation_ref);
            const auto slot_root =
                root_row(cut.r + 2, cut, head, scope, operation, 1,
                         envelope(scope, operation, cut.o, head, cut.g + 1, cut.r + 1));
            insert(s, slot_root);
            (void)ba::clock_changes(s);
            auto slot = cut.slot;
            slot.pause.reasons.erase(core::PauseReason::RecoveryReview);
            const SlotAfter after{cut.g + 2, cut.r + 2, std::nullopt, encode_keyed_slot(slot)};
            move_slot(s, cut, head, after);
            if (seams.before_readback)
                seams.before_readback(s);
            readback(s, st, cut, head, after, slot_root, members, std::nullopt);
            // The reader rebuilds basis and selection from the episode (K2).
            resolution.resolution.basis = input.original.basis;
            resolution.resolution.selected_at_restart = *chosen;
            st.out.resolution = std::move(resolution);
        },
        std::move(done));
    return KeyedRecoveryWriterAccess::enqueue(writer, keyed_reload_increment, std::move(keyed.work),
                                              std::move(keyed.completion));
}

} // namespace subathon::server::detail
