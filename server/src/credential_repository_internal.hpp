// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "credential_internal.hpp"

#include <QByteArray>
#include <array>

namespace subathon::server::credential_detail {
// Shared exact-row operations for the connector and FX families.
using SelectedRecord = std::variant<QByteArray, CredentialMissing, CredentialError>;

SelectedRecord select_record(const SqliteWorkSession &, const QByteArray &scope);
QByteArray blob(std::span<const unsigned char>);
std::span<const unsigned char> byte_view(const QByteArray &);
void store_record(const SqliteWorkSession &, const QByteArray &scope, const QByteArray *prior,
                  const QByteArray &record);
void erase_record(const SqliteWorkSession &, const QByteArray &scope, const QByteArray &prior);

// Keep the provisioned key and its raw bytes inside the credential repository.
struct RepositoryAccess {
    static bool usable(const CredentialKey *) noexcept;
    static CredentialLoadResult open(const CredentialKey &, std::span<const unsigned char> scope,
                                     const QByteArray &record);
    static EncodedBytes seal_guarded(const CredentialKey &, std::span<const unsigned char> scope,
                                     const GuardedBytes &);
    // For the encrypted backup only (#1831): copies the SKP1 file from `offset` on into the
    // caller's locked memory and returns the number of bytes, 0 at its end.
    static constexpr std::size_t file_size = 52;
    static constexpr std::array<unsigned char, 4> file_magic{'S', 'K', 'P', '1'}; // Its start.
    static std::size_t copy_file(const CredentialKey &, std::size_t offset,
                                 std::span<unsigned char> into) noexcept;
};
} // namespace subathon::server::credential_detail
