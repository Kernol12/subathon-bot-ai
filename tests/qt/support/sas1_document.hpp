// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1336: an SAS1 application-state document encoded field by field from the grammar
// (application-service-api-v1.md l.435-438, l.454), never by the code under test:
//   "SAS1", B(configuration), O(B(basis)), Clock = B(lineage), B(observation), I64(UTC),
//   V(I64 elapsed, I64 UTC, Bool paused), B(policy), Timer = U8 lifecycle, U8 phase, I64 Main,
//   I64 Grace, Bool wait, I64(debt), V(U8 kind, B(target), I64 units).
// B = U32 length and the bytes, O = a flag byte (0 absent, 1 present), V = U32 count; integers
// big-endian. Used by rules_action_owner_tests.cpp (O1-O9) and rules_007/chain_tests.cpp (H1-H5),
// which also compare whole snapshots with snapshot_difference.
#include <QByteArray>
#include <QString>
#include <cstdint>
#include <optional>
#include <string>
#include <subathon/server/sqlite_application_bundle.hpp>
#include <vector>

namespace sas1_document {

inline const std::string state_format = "subathon.internal.application-state.v1";

inline QByteArray be32(quint32 v) {
    QByteArray b;
    for (int shift = 24; shift >= 0; shift -= 8)
        b += char((v >> shift) & 0xff);
    return b;
}
inline QByteArray be64(std::int64_t v) {
    QByteArray b;
    for (int shift = 56; shift >= 0; shift -= 8)
        b += char((quint64(v) >> shift) & 0xff);
    return b;
}
inline QByteArray B(const std::string &s) {
    return be32(quint32(s.size())) + QByteArray(s.data(), qsizetype(s.size()));
}

// One clock segment: elapsed ms, UTC ms, paused.
struct Seg {
    std::int64_t elapsed, utc;
    bool paused;
};
struct Sas1 {
    std::string configuration;
    std::optional<std::string> basis;
    std::string lineage, observation;
    std::int64_t utc;
    std::vector<Seg> segments;
    std::string policy;
    subathon::core::TimerState timer;
    std::int64_t debt;
    std::vector<subathon::server::ApplicationBalance> balances;
};
inline QByteArray encode(const Sas1 &m) {
    QByteArray d("SAS1");
    d += B(m.configuration);
    d += m.basis ? QByteArray(1, '\1') + B(*m.basis) : QByteArray(1, '\0');
    d += B(m.lineage) + B(m.observation) + be64(m.utc) + be32(quint32(m.segments.size()));
    for (const auto &s : m.segments)
        d += be64(s.elapsed) + be64(s.utc) + char(s.paused ? 1 : 0);
    d += B(m.policy);
    d += char(m.timer.lifecycle);
    d += char(m.timer.phase);
    d += be64(m.timer.main_remaining_ms) + be64(m.timer.grace_remaining_ms);
    d += char(m.timer.awaiting_confirmation ? 1 : 0);
    d += be64(m.debt) + be32(quint32(m.balances.size()));
    for (const auto &b : m.balances)
        d += char(b.kind) + B(b.target_ref) + be64(b.units);
    return d;
}

// The first field where snapshot `a` differs from the expected `e`, named under `what`, or an
// empty string: token, envelope, configuration, timer, debt and balances, all of them.
inline QString snapshot_difference(const subathon::server::ApplicationStateSnapshot &a,
                                   const subathon::server::ApplicationStateSnapshot &e,
                                   const QString &what) {
    if (a.token != e.token)
        return what + ".token " + QString::fromStdString(a.token);
    if (a.envelope.format_ref != e.envelope.format_ref)
        return what + ".envelope.format_ref " + QString::fromStdString(a.envelope.format_ref);
    if (a.envelope.document != e.envelope.document)
        return what + ".envelope.document " + QString::fromLatin1(a.envelope.document.toHex());
    if (a.configuration_ref != e.configuration_ref)
        return what + ".configuration_ref " + QString::fromStdString(a.configuration_ref);
    if (a.timer.lifecycle != e.timer.lifecycle || a.timer.phase != e.timer.phase ||
        a.timer.main_remaining_ms != e.timer.main_remaining_ms ||
        a.timer.grace_remaining_ms != e.timer.grace_remaining_ms ||
        a.timer.awaiting_confirmation != e.timer.awaiting_confirmation)
        return what + QString(".timer main %1").arg(a.timer.main_remaining_ms);
    if (a.time_debt_ms != e.time_debt_ms)
        return what + QString(".time_debt_ms %1").arg(a.time_debt_ms);
    if (a.balances.size() != e.balances.size())
        return what + QString(".balances size %1").arg(a.balances.size());
    for (std::size_t i = 0; i < e.balances.size(); ++i)
        if (a.balances[i].kind != e.balances[i].kind ||
            a.balances[i].target_ref != e.balances[i].target_ref ||
            a.balances[i].units != e.balances[i].units)
            return what + QString(".balances[%1] units %2").arg(i).arg(a.balances[i].units);
    return {};
}

} // namespace sas1_document
