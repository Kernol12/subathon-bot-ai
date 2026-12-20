// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 phase T stub: fail-closed bodies (the writers refuse); replaced in the implementation.
#include "auth_secret_reply.hpp"

namespace subathon::server::auth_reply {

SecretReply::~SecretReply() { wipe(); }

std::span<const std::byte> SecretReply::bytes() const noexcept {
    return std::span<const std::byte>(body_.data(), size_);
}

std::size_t SecretReply::size() const noexcept { return size_; }

void SecretReply::wipe() noexcept {
    volatile std::byte *p = body_.data();
    for (std::size_t i = 0; i < capacity; ++i)
        p[i] = std::byte{0};
    size_ = 0;
}

bool write_login_result(SecretReply &reply, std::span<const char, 64>) noexcept {
    reply.wipe();
    return false;
}

bool write_owner_setup_result(SecretReply &reply, std::span<const char>) noexcept {
    reply.wipe();
    return false;
}

} // namespace subathon::server::auth_reply
