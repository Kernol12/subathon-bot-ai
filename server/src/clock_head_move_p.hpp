// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #836: the C1b K4 head-move helpers (N1-N3, H1-H4) and the SAS1 state codec, moved unchanged
// from keyed_recovery_store.cpp (#835) so that the live clock store (#836) shares them.
// move_head is a template over the caller's work state: it refuses through
// refuse(st, step, ...) and fail_closure(s, st, step), found by argument-dependent lookup, and
// sets st.out.head_moved.
#include "keyed_recovery_store.hpp"
#include "sqlite_clock_follow_p.hpp"

#include <subathon/server/application_service.hpp>

#include <QByteArray>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace subathon::server::detail::clock_head {
namespace ba = bundle_access;

// reference_state_internal.hpp:7, the SAS1 state format (C1b K4 N1).
constexpr std::string_view state_format = "subathon.internal.application-state.v1";
constexpr qsizetype max_ref = 4096;
constexpr qsizetype state_document_max = 262'144; // sqlite-application-bundle-v1.md:370

QByteArray bytes(const std::string &s);
std::string text(QByteArrayView b);
QByteArray sha256(QByteArrayView b);

// ---- B2 primitives (C1a §5) ----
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

bool same(const core::TimerState &a, const core::TimerState &b);
bool is_blob(const SqlRow &row, const ba::ClockSelect &s, int column);
QByteArray blob(const SqlRow &row, const ba::ClockSelect &s, int column);

// ---- SAS1 (application_state_codec_internal.hpp) ----
struct Sas1 {
    std::string configuration;
    std::optional<std::string> basis;
    ApplicationClockObservation clock;
    std::string policy;
    core::TimerState timer;
    std::int64_t debt{0};
    std::vector<ApplicationBalance> balances;
};
std::optional<Sas1> decode_sas1(QByteArrayView document);
QByteArray encode_sas1(const Sas1 &m);
std::string generated_ref(const ApplicationOperationKey &key, const std::string &purpose);

struct Head {
    QByteArray token, format, configuration;
    core::TimerState timer;
    qint64 debt{0};
    qint64 balance_count{0};
};

// The second R0 and N1: o's format and document, checked against its typed row.
template <class Shared> Sas1 read_sas1(const SqliteWorkSession &s, Shared &st, const Head &o) {
    const auto sel =
        ba::clock_select({"format_ref", "document"}, "rd",
                         "FROM main.subathon_app_states WHERE token=? LIMIT 2", {o.token});
    const auto rows = s.execute(sel.statement);
    if (rows.size() != 1 || !is_blob(rows.front(), sel, 0))
        fail_closure(s, st, KeyedStep::a1_cut);
    const auto &row = rows.front();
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
    return std::move(*decoded);
}

// ---- K4: the head move (N1-N3, H1-H4) ----
// #836: the live clock store passes its new clock observation (SAS1 lineage, observation, UTC
// and segments) and its own token purpose; the keyed store keeps o's clock and its purpose.
template <class Shared>
Head move_head(const SqliteWorkSession &s, Shared &st, const Head &o, const core::TimerState &timer,
               qint64 debt, const ApplicationOperationKey &op,
               const std::function<void(const SqliteWorkSession &)> &after_balances,
               const std::optional<ApplicationClockObservation> &clock = std::nullopt,
               const std::string &purpose = "keyed-recovery-state") {
    auto next = read_sas1(s, st, o);
    // N2, N3
    Head n = o;
    n.token = bytes(generated_ref(op, purpose));
    n.timer = timer;
    n.debt = debt;
    next.basis = text(o.token);
    next.timer = timer;
    next.debt = debt;
    if (clock)
        next.clock = *clock;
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

} // namespace subathon::server::detail::clock_head
