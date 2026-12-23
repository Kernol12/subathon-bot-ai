// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_envelope.hpp"

#include "credential_internal.hpp"

namespace subathon::server::detail::backup {
static_assert(crypto_box_PUBLICKEYBYTES == 32 && crypto_box_SECRETKEYBYTES == 32 &&
              crypto_secretstream_xchacha20poly1305_KEYBYTES == 32 &&
              crypto_secretstream_xchacha20poly1305_ABYTES == frame_overhead &&
              4 + 2 + crypto_hash_sha256_BYTES + 8 + 32 + crypto_box_SEALBYTES +
                      crypto_secretstream_xchacha20poly1305_HEADERBYTES ==
                  header_size);

Result seal(Source &, std::uint64_t, Recipient, Sink &, std::uint64_t,
            const std::atomic_bool &) noexcept {
    return Result::feature_not_implemented;
}

Result open(Source &, RecoveryPair, Sink &, std::uint64_t, const std::atomic_bool &) noexcept {
    return Result::feature_not_implemented;
}
} // namespace subathon::server::detail::backup
