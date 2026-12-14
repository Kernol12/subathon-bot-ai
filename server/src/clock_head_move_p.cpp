// SPDX-License-Identifier: GPL-3.0-or-later
// #836: the head-move helpers and the SAS1 state codec, moved unchanged from
// keyed_recovery_store.cpp (#835); see clock_head_move_p.hpp.
#include "clock_head_move_p.hpp"

#include "application_state_codec_internal.hpp"
#include "sqlite_financial_values.hpp"

#include <QCryptographicHash>
#include <QtEndian>

namespace subathon::server::detail::clock_head {

QByteArray bytes(const std::string &s) { return QByteArray(s.data(), qsizetype(s.size())); }
std::string text(QByteArrayView b) { return std::string(b.data(), size_t(b.size())); }
QByteArray sha256(QByteArrayView b) {
    return QCryptographicHash::hash(b, QCryptographicHash::Sha256);
}

bool same(const core::TimerState &a, const core::TimerState &b) {
    return a.lifecycle == b.lifecycle && a.phase == b.phase &&
           a.main_remaining_ms == b.main_remaining_ms &&
           a.grace_remaining_ms == b.grace_remaining_ms &&
           a.awaiting_confirmation == b.awaiting_confirmation;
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

bool is_blob(const SqlRow &row, const ba::ClockSelect &s, int column) {
    return ba::stored_as(row, s.cells[column], "blob") && !row[s.cells[column].value].isNull();
}
QByteArray blob(const SqlRow &row, const ba::ClockSelect &s, int column) {
    return row[s.cells[column].value].toByteArray();
}

} // namespace subathon::server::detail::clock_head
