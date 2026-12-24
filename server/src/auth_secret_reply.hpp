// SPDX-License-Identifier: GPL-3.0-or-later
// EG A1 (owner, 1280.5): the server-private carrier of one AUTH secret reply body, next to
// api_host::OwnedReply, which stays bytes only and never carries a secret, except the overlay
// link in the 200 body of POST /api/v1/overlay-links/issue (#1649, board.303 point 6) (host-auth
// rebase l.266-270, http-api-login-v1 l.94-98). It holds the login LoginResult (exactly 84 bytes,
// http-api-login-v1 §3) or the owner-setup OwnerSetupResult (exactly 252 bytes,
// http-api-owner-setup-v1 §3). It never enters a ResponseLease. The bytes live in a fixed
// in-object buffer: wipe() overwrites the whole buffer through volatile stores, the destructor
// wipes, and each writer wipes before it refuses. The transport fills the reply from bytes() on
// the peer's IO owner and wipes the carrier right after the fill, whether or not it commits.
#pragma once

#include <array>
#include <cstddef>
#include <span>

namespace subathon::server::auth_reply {

inline constexpr std::size_t login_body_bytes = 84;
inline constexpr std::size_t owner_setup_body_bytes = 252;

class SecretReply final {
  public:
    static constexpr std::size_t capacity = owner_setup_body_bytes;
    SecretReply() noexcept = default;
    SecretReply(const SecretReply &) = delete;
    SecretReply &operator=(const SecretReply &) = delete;
    ~SecretReply();
    // The written body: size() bytes; empty when nothing is held.
    std::span<const std::byte> bytes() const noexcept;
    std::size_t size() const noexcept;
    // Overwrites all `capacity` bytes, then holds nothing.
    void wipe() noexcept;

  private:
    std::array<std::byte, capacity> body_{};
    std::size_t size_ = 0;
    friend bool write_login_result(SecretReply &, std::span<const char, 64>) noexcept;
    friend bool write_owner_setup_result(SecretReply &, std::span<const char>) noexcept;
};

// http-api-login-v1 §3: {"session_token":"<64 lowercase hex>"}. false, holding nothing, unless
// the token is 64 lowercase hexadecimal characters.
bool write_login_result(SecretReply &, std::span<const char, 64> token_hex) noexcept;
// http-api-owner-setup-v1 §3: {"recovery_codes":["c1",...,"c8"]}, the 8 codes of 26 symbols in
// port order. false, holding nothing, unless `codes` is 208 symbols of the Crockford alphabet
// (upper case, no I, L, O or U).
bool write_owner_setup_result(SecretReply &, std::span<const char> codes) noexcept;

} // namespace subathon::server::auth_reply
