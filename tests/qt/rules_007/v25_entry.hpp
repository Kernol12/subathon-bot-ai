// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-007 (#776) v25 entry as independent test literals (K17, 776.95, 776.96). The author's
// script (PR #1022 body) derives them from the shipped v23 projection, the sealed v24
// statement and the §3 DDL, never from a build; the same script reproduces the shipped v24
// digest and prefix and the N = 24 seal. Shared by storage-035 and the RATES-015 controls.
#include "../rates_015/v24_entry.hpp"

namespace rules_007_v25 {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;

inline constexpr std::string_view id = "rule-chain-state-v1";
inline constexpr std::string_view digest =
    "4a39e8ae24b81f7615ba91e151fb6f28d152a2e24bec192491de92ded6e2edf2";
inline constexpr std::string_view prefix =
    "06ebb0f084f1ee6cc5af7480e7590ab1015cfd37378fc9f5940895f51fa5351d";
inline constexpr sd::SealedSuccessorLimits seal{{25, 55, 338, 2'425'738},
                                                {35, 3'564, 1'321, 1'487'408}};
// The v25 step adds 41 schema objects, all on tables named subathon_rule_chain_* or
// subathon_restore_markers (§3; counted from the statements by the author's script).
inline constexpr qsizetype objects = 41;
inline bool v25_table(const QString &table) {
    return table.startsWith("subathon_rule_chain_") || table == "subathon_restore_markers";
}

// The v1-v24 history plus (25, id, digest).
inline subathon::server::SqlRows history25() {
    auto rows = rates_015::history24();
    rows.append(
        {s3::integer(25), rates_015::qtext(id),
         s3::blob(QByteArray::fromHex(QByteArray(digest.data(), qsizetype(digest.size()))))});
    return rows;
}
} // namespace rules_007_v25
