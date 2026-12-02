// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 (#333): SecretBytes keeps client secrets, tokens and record plaintext in one
// libsodium guarded allocation (guard pages, erased on free). The allocation is locked with a
// checked sodium_mlock before any byte is copied in, because sodium_malloc ignores its own lock
// result; a failed lock frees the allocation and throws. It has no printers and no copy; moves
// transfer the allocation.
#include <cstring>
#include <new>
#include <sodium.h>
#include <subathon/server/twitch_authorization.hpp>

namespace subathon::server::twitch {
namespace {
void require_sodium() {
    if (sodium_init() < 0)
        throw std::bad_alloc();
}
} // namespace

struct SecretBytes::Storage {
    void *data = nullptr;
    std::size_t size = 0;
    Storage() = default;
    Storage(const Storage &) = delete;
    Storage &operator=(const Storage &) = delete;
    // sodium_free unlocks and wipes the region before releasing it.
    ~Storage() {
        if (data)
            sodium_free(data);
    }
};

SecretBytes::SecretBytes() noexcept = default;

// Throws std::bad_alloc when libsodium cannot initialise, allocate or lock guarded memory; in
// each case before any plaintext is copied. Same checked lock as #270's GuardedBytes
// (credential_internal.hpp).
SecretBytes SecretBytes::copy_of(std::span<const unsigned char> bytes) {
    SecretBytes out;
    out.storage_ = std::make_unique<Storage>();
    if (bytes.empty())
        return out;
    require_sodium();
    void *data = sodium_malloc(bytes.size());
    if (!data)
        throw std::bad_alloc();
    if (sodium_mlock(data, bytes.size()) != 0) {
        sodium_free(data);
        throw std::bad_alloc();
    }
    out.storage_->data = data;
    std::memcpy(out.storage_->data, bytes.data(), bytes.size());
    out.storage_->size = bytes.size();
    return out;
}

SecretBytes::~SecretBytes() = default;
SecretBytes::SecretBytes(SecretBytes &&) noexcept = default;
SecretBytes &SecretBytes::operator=(SecretBytes &&) noexcept = default;

std::span<const unsigned char> SecretBytes::bytes() const noexcept {
    if (!storage_ || !storage_->data)
        return {};
    return {static_cast<const unsigned char *>(storage_->data), storage_->size};
}
} // namespace subathon::server::twitch
