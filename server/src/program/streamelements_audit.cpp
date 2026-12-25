// SPDX-License-Identifier: GPL-3.0-or-later
#include "streamelements_audit.hpp"

#include <QByteArray>
#include <array>
#include <limits>
#include <sodium.h>
#include <stdexcept>
#include <subathon/server/sqlite_writer.hpp>

namespace subathon::server::program::streamelements_audit {
void record(const SqliteWorkSession &session, std::string_view installation,
            std::optional<std::string_view> account, bool replaced, std::int64_t utc_ms) {
    const auto blob = [](std::string_view text) {
        return QByteArray(text.data(), static_cast<qsizetype>(text.size()));
    };
    const auto last =
        session
            .execute({"SELECT max(ordinal) FROM main.subathon_identity_security_audit "
                      "WHERE installation_ref=?",
                      {blob(installation)}})
            .front()[0]
            .toLongLong();
    if (last == std::numeric_limits<qlonglong>::max())
        throw std::runtime_error("The security audit has no room for another row");
    std::array<unsigned char, 32> operation;
    randombytes_buf(operation.data(), operation.size());
    (void)session.execute(
        {"INSERT INTO main.subathon_identity_security_audit VALUES(?,?,?,?,?,?,?,?)",
         {blob(installation), last + 1,
          replaced ? "streamelements_token_replaced" : "streamelements_token_entered",
          QByteArray::fromRawData(reinterpret_cast<const char *>(operation.data()), 32).toHex(),
          account ? QVariant(blob(*account)) : QVariant(), blob("streamelements"), QVariant(),
          qlonglong(utc_ms)}});
}
} // namespace subathon::server::program::streamelements_audit
