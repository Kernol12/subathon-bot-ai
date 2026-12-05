// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 (#333): the TWA1 codec of docs/contracts/twitch-authorization-records-v1.md.
// Decoding accepts exactly the contract layouts and grant rules for the slot; every refusal is
// RecordUnreadable, which the service reports as credential_unreadable (C333-UNREAD (1)).
// Encoding is canonical, so decode(encode(r)) == r and encode(decode(b)) == b.
#include <array>
#include <cstdint>
#include <cstring>
#include <new>
#include <sodium.h>
#include <stdexcept>
#include <string_view>
#include <subathon/server/twitch_authorization_records.hpp>

namespace subathon::server::twitch {
namespace {
constexpr std::array<unsigned char, 4> magic{0x54, 0x57, 0x41, 0x01}; // "TWA", version 01
constexpr unsigned char kind_application = 0x01, kind_grant = 0x03, application_validated = 0x01;
constexpr std::size_t id_bound = 256, secret_bound = 256, token_bound = 4096, scope_bound = 128,
                      scope_count_bound = 64;

// Bounds-checked big-endian reader; any short read leaves ok() false.
class Reader {
  public:
    explicit Reader(std::span<const unsigned char> bytes) : bytes_(bytes) {}
    std::uint64_t uint(std::size_t width) {
        std::uint64_t value = 0;
        for (const auto byte : take(width))
            value = (value << 8) | byte;
        return value;
    }
    // s16(bound): a u16 byte count of at most `bound`, then exactly that many bytes.
    std::span<const unsigned char> s16(std::size_t bound) {
        const auto size = static_cast<std::size_t>(uint(2));
        if (size > bound)
            ok_ = false;
        return ok_ ? take(size) : std::span<const unsigned char>{};
    }
    std::string text(std::size_t bound) {
        const auto view = s16(bound);
        return {view.begin(), view.end()};
    }
    [[nodiscard]] bool ok() const { return ok_; }
    [[nodiscard]] bool finished() const { return ok_ && at_ == bytes_.size(); }

  private:
    std::span<const unsigned char> take(std::size_t size) {
        if (!ok_ || bytes_.size() - at_ < size) {
            ok_ = false;
            return {};
        }
        const auto out = bytes_.subspan(at_, size);
        at_ += size;
        return out;
    }
    std::span<const unsigned char> bytes_;
    std::size_t at_ = 0;
    bool ok_ = true;
};

// Collects plaintext for one value in one locked libsodium guarded allocation of the largest
// TWA1 value (the records contract's grant maximum, 17316 bytes, which also covers the 522-byte
// application maximum). As in #270's GuardedBytes (credential_internal.hpp), sodium_malloc is
// followed by a checked sodium_mlock, because sodium_malloc ignores its own lock result. A failed
// sodium_init or sodium_malloc leaves nothing to free and throws; a failed lock frees the
// allocation and throws. Either way no byte has been written. The
// allocation never moves: append() writes at a cursor and refuses to pass the capacity.
// Callers encode only validated records, which fit. The destructor wipes and frees it on every
// path, and finish() copies the written prefix into SecretBytes.
class Writer {
  public:
    static constexpr std::size_t max_value_bytes = 17316;
    Writer() {
        if (sodium_init() < 0)
            throw std::bad_alloc();
        data_ = static_cast<unsigned char *>(sodium_malloc(max_value_bytes));
        if (!data_)
            throw std::bad_alloc();
        if (sodium_mlock(data_, max_value_bytes) != 0) {
            sodium_free(data_);
            data_ = nullptr;
            throw std::bad_alloc();
        }
        append(magic);
    }
    Writer(const Writer &) = delete;
    Writer &operator=(const Writer &) = delete;
    // sodium_free wipes, unlocks and releases the whole allocation.
    ~Writer() { sodium_free(data_); }
    void uint(std::uint64_t value, std::size_t width) {
        for (auto shift = width; shift-- > 0;) {
            const auto byte = static_cast<unsigned char>(value >> (8 * shift));
            append(std::span(&byte, 1));
        }
    }
    void s16(std::span<const unsigned char> bytes) {
        uint(bytes.size(), 2);
        append(bytes);
    }
    void s16(std::string_view text) {
        s16(std::span(reinterpret_cast<const unsigned char *>(text.data()), text.size()));
    }
    [[nodiscard]] SecretBytes finish() const { return SecretBytes::copy_of({data_, size_}); }

  private:
    // Writes at the cursor within the one allocation.
    void append(std::span<const unsigned char> bytes) {
        if (bytes.size() > max_value_bytes - size_)
            throw std::length_error("TWA1 value exceeds its reserved bound");
        if (!bytes.empty())
            std::memcpy(data_ + size_, bytes.data(), bytes.size());
        size_ += bytes.size();
    }
    unsigned char *data_ = nullptr;
    std::size_t size_ = 0;
};

bool within(std::size_t size, std::size_t bound, bool required) {
    return size <= bound && (!required || size > 0);
}

// Scopes: at most 64, each 1-128 bytes, sorted by unsigned bytewise comparison, unique.
// std::string ordering compares characters as unsigned char.
bool valid_scopes(const ScopeSet &scopes) {
    if (scopes.values.size() > scope_count_bound)
        return false;
    for (std::size_t i = 0; i < scopes.values.size(); ++i) {
        if (!within(scopes.values[i].size(), scope_bound, true))
            return false;
        if (i > 0 && !(scopes.values[i - 1] < scopes.values[i]))
            return false;
    }
    return true;
}

bool valid_application(const ApplicationRecord &record) {
    return within(record.client_id.size(), id_bound, true) &&
           within(record.client_secret.bytes().size(), secret_bound, true);
}

// The records contract's layout bounds and "Grant rules" table for one grant.
bool valid_grant(const GrantRecord &r) {
    const auto role = static_cast<unsigned>(r.role), state = static_cast<unsigned>(r.state),
               reason = static_cast<unsigned>(r.reason);
    if (role < 1 || role > 2 || state < 1 || state > 4 || reason > 3 || r.generation < 1)
        return false;
    const auto access = r.access_token.bytes().size(), refresh = r.refresh_token.bytes().size();
    if (r.client_id.size() > id_bound || r.user_id.size() > id_bound || r.login.size() > id_bound ||
        access > token_bound || refresh > token_bound || !valid_scopes(r.scopes))
        return false;
    const bool identities = !r.client_id.empty() && !r.user_id.empty() && !r.login.empty();
    const bool no_identities = r.client_id.empty() && r.user_id.empty() && r.login.empty();
    const bool tokens = access > 0 && refresh > 0, no_tokens = access == 0 && refresh == 0;
    switch (r.state) {
    case GrantRecordState::absent:
        return r.reason == RecordReason::none && no_identities && no_tokens &&
               r.scopes.values.empty() && r.expires_utc_ms == 0;
    case GrantRecordState::active:
    case GrantRecordState::refresh_in_flight:
        return r.reason == RecordReason::none && identities && tokens;
    case GrantRecordState::reauthorization_required:
        return r.reason != RecordReason::none && identities && no_tokens &&
               r.scopes.values.empty() && r.expires_utc_ms == 0;
    }
    return false;
}

DecodedRecord decode_application(Reader &in) {
    if (in.uint(1) != application_validated)
        return RecordUnreadable{};
    ApplicationRecord record;
    record.client_id = in.text(id_bound);
    record.client_secret = SecretBytes::copy_of(in.s16(secret_bound));
    if (!in.finished() || !valid_application(record))
        return RecordUnreadable{};
    return record;
}

DecodedRecord decode_grant(Reader &in, GrantRole expected) {
    GrantRecord r;
    const auto role = in.uint(1), state = in.uint(1), reason = in.uint(1);
    if (!in.ok() || role != static_cast<unsigned>(expected) || state < 1 || state > 4 || reason > 3)
        return RecordUnreadable{};
    r.role = expected;
    r.state = static_cast<GrantRecordState>(state);
    r.reason = static_cast<RecordReason>(reason);
    r.generation = in.uint(8);
    r.client_id = in.text(id_bound);
    r.user_id = in.text(id_bound);
    r.login = in.text(id_bound);
    r.access_token = SecretBytes::copy_of(in.s16(token_bound));
    r.refresh_token = SecretBytes::copy_of(in.s16(token_bound));
    r.expires_utc_ms = in.uint(8);
    const auto count = in.uint(2);
    if (!in.ok() || count > scope_count_bound)
        return RecordUnreadable{};
    for (std::uint64_t i = 0; i < count && in.ok(); ++i)
        r.scopes.values.push_back(in.text(scope_bound));
    if (!in.finished() || !valid_grant(r))
        return RecordUnreadable{};
    return r;
}
} // namespace

DecodedRecord decode_record(Slot slot, std::span<const unsigned char> bytes) {
    Reader in(bytes);
    for (const auto expected : magic)
        if (in.uint(1) != expected)
            return RecordUnreadable{};
    const auto kind = in.uint(1);
    if (!in.ok())
        return RecordUnreadable{};
    // Each named slot accepts only its own kind (and role); any other Slot value is refused.
    switch (slot) {
    case Slot::application:
        return kind == kind_application ? decode_application(in) : RecordUnreadable{};
    case Slot::broadcaster:
        return kind == kind_grant ? decode_grant(in, GrantRole::broadcaster) : RecordUnreadable{};
    case Slot::bot:
        return kind == kind_grant ? decode_grant(in, GrantRole::bot) : RecordUnreadable{};
    }
    return RecordUnreadable{};
}

SecretBytes encode_record(const ApplicationRecord &record) {
    if (!valid_application(record))
        return {};
    Writer out;
    out.uint(kind_application, 1);
    out.uint(application_validated, 1);
    out.s16(record.client_id);
    out.s16(record.client_secret.bytes());
    return out.finish();
}

SecretBytes encode_record(const GrantRecord &r) {
    if (!valid_grant(r))
        return {};
    Writer out;
    out.uint(kind_grant, 1);
    out.uint(static_cast<unsigned>(r.role), 1);
    out.uint(static_cast<unsigned>(r.state), 1);
    out.uint(static_cast<unsigned>(r.reason), 1);
    out.uint(r.generation, 8);
    out.s16(r.client_id);
    out.s16(r.user_id);
    out.s16(r.login);
    out.s16(r.access_token.bytes());
    out.s16(r.refresh_token.bytes());
    out.uint(r.expires_utc_ms, 8);
    out.uint(r.scopes.values.size(), 2);
    for (const auto &scope : r.scopes.values)
        out.s16(scope);
    return out.finish();
}
} // namespace subathon::server::twitch
