// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// RATES-015 (#872) tests stage: the v24 successor entry of docs/contracts/
// rate-sync-publication-v1.md r2 ("The v24 step entry") as independent test literals. The
// digest and prefix are re-derived by the author's script over the shipped v23 literals and
// the contract DDL (PR body), never read from a build. Shared by the RATES-015 controls
// (SUBATHON_RATES_015_V24), storage-035 and storage-036-readers.
#include "../storage_035/successor_support.hpp"
#include "v24_statement.hpp"

namespace rates_015 {
namespace s3 = storage_003_fixture;
namespace sd = subathon::server::detail;
using namespace subathon::server;

inline constexpr std::string_view id = "rate-sync-publications-v1";
inline constexpr std::string_view digest =
    "add365e2e34bca62754db656035a1f0599365809f292bb8fea4a8ea9a5bb8f3a";
inline constexpr std::string_view prefix =
    "de2ac39f12d110fc9d2f1cb8ac61ea23b812c735118e41aef3491573d259dbc7";

inline QString qtext(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

// The v1-v23 history plus (24, id, digest).
inline SqlRows history24() {
    auto rows = s3::history23();
    rows.append(
        {s3::integer(24), qtext(id),
         s3::blob(QByteArray::fromHex(QByteArray(digest.data(), qsizetype(digest.size()))))});
    return rows;
}

} // namespace rates_015
