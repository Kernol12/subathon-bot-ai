// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_envelope.hpp"

#include "credential_internal.hpp"

#include <algorithm>
#include <array>
#include <new>

namespace subathon::server::detail::backup {
namespace {
using credential_detail::GuardedBytes;
using Bytes = std::span<unsigned char>;
using View = std::span<const unsigned char>;
using Header = std::array<unsigned char, header_size>;
using Stream = crypto_secretstream_xchacha20poly1305_state;

constexpr std::array<unsigned char, 4> magic{'S', 'B', 'K', 'E'};
constexpr std::array<unsigned char, 2> version{0, 1};
constexpr std::size_t version_offset = magic.size();
constexpr std::size_t fingerprint_offset = version_offset + version.size();
constexpr std::size_t length_offset = fingerprint_offset + crypto_hash_sha256_BYTES;
constexpr std::size_t length_size = 8;
constexpr std::size_t sealed_key_offset = length_offset + length_size;
constexpr std::size_t key_size = crypto_secretstream_xchacha20poly1305_KEYBYTES;
constexpr std::size_t sealed_key_size = key_size + crypto_box_SEALBYTES;
constexpr std::size_t stream_header_offset = sealed_key_offset + sealed_key_size;
constexpr unsigned char message_tag = crypto_secretstream_xchacha20poly1305_TAG_MESSAGE;
constexpr unsigned char final_tag = crypto_secretstream_xchacha20poly1305_TAG_FINAL;

static_assert(crypto_box_PUBLICKEYBYTES == 32 && crypto_box_SECRETKEYBYTES == 32 &&
              key_size == 32 && fingerprint_offset == 6 && length_offset == 38 &&
              sealed_key_offset == 46 && stream_header_offset == 126 &&
              stream_header_offset + crypto_secretstream_xchacha20poly1305_HEADERBYTES ==
                  header_size &&
              crypto_secretstream_xchacha20poly1305_ABYTES == frame_overhead);
// sodium_malloc does not align an allocation of this size. The state may start at any address.
static_assert(alignof(Stream) == 1);

// The memory of one call, the same for any content length. Everything is locked, and erased and
// freed with this object. Construct it only after libsodium is ready.
class Workspace final {
  public:
    Workspace() noexcept {
        if (!state_.bytes().empty())
            stream_ = ::new (static_cast<void *>(state_.bytes().data())) Stream{};
    }
    [[nodiscard]] bool ready() const noexcept {
        return stream_ && !key_.bytes().empty() && !plain_.bytes().empty() &&
               !frame_.bytes().empty();
    }
    [[nodiscard]] unsigned char *key() noexcept { return key_.bytes().data(); }
    [[nodiscard]] Stream *stream() noexcept { return stream_; }
    [[nodiscard]] Bytes plain(std::size_t size) noexcept { return plain_.bytes().first(size); }
    // The sealed frame for a content of this size.
    [[nodiscard]] Bytes frame(std::size_t size) noexcept {
        return frame_.bytes().first(size + frame_overhead);
    }

  private:
    GuardedBytes key_{key_size};
    GuardedBytes state_{sizeof(Stream)};
    GuardedBytes plain_{frame_size};
    GuardedBytes frame_{frame_size + frame_overhead};
    Stream *stream_ = nullptr;
};

// One read, checked against the port contract. `count` is 0 only at the end.
Result read_some(Source &source, Bytes into, std::size_t &count,
                 const std::atomic_bool &stop) noexcept {
    count = 0;
    if (stop.load())
        return Result::cancelled;
    const auto read = source.read(into);
    if (read.status == ReadStatus::end)
        return Result::ok;
    if (read.status != ReadStatus::data || read.count == 0 || read.count > into.size())
        return Result::io_failure;
    count = read.count;
    return Result::ok;
}

// Fills the whole span from short reads. An early end is `invalid`.
Result fill(Source &source, Bytes into, const std::atomic_bool &stop) noexcept {
    while (!into.empty()) {
        std::size_t count{};
        if (const auto result = read_some(source, into, count, stop); result != Result::ok)
            return result;
        if (count == 0)
            return Result::invalid;
        into = into.subspan(count);
    }
    return Result::ok;
}

// A byte that follows is `invalid`. It lands in the caller's protected scratch byte.
Result expect_end(Source &source, Bytes scratch, const std::atomic_bool &stop) noexcept {
    std::size_t count{};
    const auto result = read_some(source, scratch, count, stop);
    return result == Result::ok && count != 0 ? Result::invalid : result;
}

Result deliver(Sink &sink, View bytes, const std::atomic_bool &stop) noexcept {
    if (stop.load())
        return Result::cancelled;
    switch (sink.write(bytes)) {
    case WriteResult::ok:
        return Result::ok;
    case WriteResult::disk_full:
        return Result::disk_full;
    case WriteResult::io_failure:
        break;
    }
    return Result::io_failure;
}

Result check_length(std::uint64_t size, std::uint64_t maximum) noexcept {
    if (size == 0)
        return Result::invalid;
    return size > max_content_size || size > maximum ? Result::limit : Result::ok;
}

// The size of the next data frame's content.
std::size_t next_size(std::uint64_t left) noexcept {
    return static_cast<std::size_t>(std::min<std::uint64_t>(left, frame_size));
}

// Encrypts the first `size` bytes of the plain buffer into the frame buffer.
bool push(Workspace &work, std::size_t size, const Header &header, unsigned char tag) noexcept {
    const auto frame = work.frame(size);
    unsigned long long written{};
    return crypto_secretstream_xchacha20poly1305_push(work.stream(), frame.data(), &written,
                                                      work.plain(size).data(), size, header.data(),
                                                      header.size(), tag) == 0 &&
           written == frame.size();
}

// Decrypts the frame buffer into the plain buffer. True only for an authentic frame with this tag.
bool pull(Workspace &work, std::size_t size, const Header &header, unsigned char tag) noexcept {
    const auto frame = work.frame(size);
    unsigned long long written{};
    unsigned char actual{};
    return crypto_secretstream_xchacha20poly1305_pull(work.stream(), work.plain(size).data(),
                                                      &written, &actual, frame.data(), frame.size(),
                                                      header.data(), header.size()) == 0 &&
           written == size && actual == tag;
}
} // namespace

Result seal(Source &content, std::uint64_t size, Recipient recipient, Sink &provisional,
            std::uint64_t maximum, const std::atomic_bool &stop) noexcept {
    if (stop.load())
        return Result::cancelled;
    if (const auto result = check_length(size, maximum); result != Result::ok)
        return result;
    if (!credential_detail::sodium_ready())
        return Result::crypto_unavailable;
    Workspace work;
    if (!work.ready())
        return Result::crypto_unavailable;

    Header header{};
    std::ranges::copy(magic, header.begin());
    std::ranges::copy(version, header.begin() + version_offset);
    for (std::size_t i = 0; i < length_size; ++i)
        header[length_offset + i] = static_cast<unsigned char>(size >> (8 * (length_size - 1 - i)));
    crypto_secretstream_xchacha20poly1305_keygen(work.key());
    if (crypto_box_seal(header.data() + sealed_key_offset, work.key(), key_size,
                        recipient.public_key.data()) != 0)
        return Result::invalid;
    if (crypto_hash_sha256(header.data() + fingerprint_offset, recipient.public_key.data(),
                           recipient.public_key.size()) != 0 ||
        crypto_secretstream_xchacha20poly1305_init_push(
            work.stream(), header.data() + stream_header_offset, work.key()) != 0)
        return Result::crypto_unavailable;
    if (const auto result = deliver(provisional, header, stop); result != Result::ok)
        return result;

    for (auto left = size; left != 0;) {
        const auto part = next_size(left);
        if (const auto result = fill(content, work.plain(part), stop); result != Result::ok)
            return result;
        if (!push(work, part, header, message_tag))
            return Result::crypto_unavailable;
        if (const auto result = deliver(provisional, work.frame(part), stop); result != Result::ok)
            return result;
        left -= part;
    }
    if (const auto result = expect_end(content, work.plain(1), stop); result != Result::ok)
        return result;
    if (!push(work, 0, header, final_tag))
        return Result::crypto_unavailable;
    if (const auto result = deliver(provisional, work.frame(0), stop); result != Result::ok)
        return result;
    return stop.load() ? Result::cancelled : Result::ok;
}

Result open(Source &file, RecoveryPair recovery, Sink &provisional, std::uint64_t maximum,
            const std::atomic_bool &stop) noexcept {
    Header header{};
    const auto all = std::span(header);
    const auto found_magic = all.first<magic.size()>();
    if (const auto result = fill(file, found_magic, stop); result != Result::ok)
        return result;
    if (!std::ranges::equal(found_magic, magic))
        return Result::invalid;
    const auto found_version = all.subspan<version_offset, version.size()>();
    if (const auto result = fill(file, found_version, stop); result != Result::ok)
        return result;
    if (!std::ranges::equal(found_version, version))
        return Result::unsupported;
    if (const auto result = fill(file, all.subspan<fingerprint_offset>(), stop);
        result != Result::ok)
        return result;
    std::uint64_t size{};
    for (const auto byte : all.subspan<length_offset, length_size>())
        size = (size << 8) | byte;
    if (const auto result = check_length(size, maximum); result != Result::ok)
        return result;

    if (!credential_detail::sodium_ready())
        return Result::crypto_unavailable;
    std::array<unsigned char, crypto_hash_sha256_BYTES> fingerprint{};
    if (crypto_hash_sha256(fingerprint.data(), recovery.public_key.data(),
                           recovery.public_key.size()) != 0)
        return Result::crypto_unavailable;
    if (!std::ranges::equal(all.subspan<fingerprint_offset, fingerprint.size()>(), fingerprint))
        return Result::other_recipient;

    Workspace work;
    if (!work.ready())
        return Result::crypto_unavailable;
    if (crypto_box_seal_open(work.key(), header.data() + sealed_key_offset, sealed_key_size,
                             recovery.public_key.data(), recovery.secret_key.data()) != 0 ||
        crypto_secretstream_xchacha20poly1305_init_pull(
            work.stream(), header.data() + stream_header_offset, work.key()) != 0)
        return Result::invalid;

    for (auto left = size; left != 0;) {
        const auto part = next_size(left);
        if (const auto result = fill(file, work.frame(part), stop); result != Result::ok)
            return result;
        if (!pull(work, part, header, message_tag))
            return Result::invalid;
        if (const auto result = deliver(provisional, work.plain(part), stop); result != Result::ok)
            return result;
        left -= part;
    }
    if (const auto result = fill(file, work.frame(0), stop); result != Result::ok)
        return result;
    if (!pull(work, 0, header, final_tag))
        return Result::invalid;
    if (const auto result = expect_end(file, work.plain(1), stop); result != Result::ok)
        return result;
    return stop.load() ? Result::cancelled : Result::ok;
}
} // namespace subathon::server::detail::backup
