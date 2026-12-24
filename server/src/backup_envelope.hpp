// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

// The encrypted backup file, format version 1 (#1593, CRYPTO-02, contract revision 1).
//
// The format becomes fixed with the first merge that lets the product write a backup. Until then
// it can change without cost. After that, only a new version changes the layout or the suite.
// There is one format per version, and an unknown version is refused without a fallback.
//
// A file is the header H, the data frames, one empty final frame and nothing after it.
//
//   Offset  Size  Header field (150 bytes, all of them public)
//        0     4  ASCII "SBKE"
//        4     2  version, unsigned big-endian, 1
//        6    32  SHA-256 of the recipient's raw public key
//       38     8  content length N, unsigned big-endian, 1 to 2^40 inclusive
//       46    80  content key in a libsodium sealed box (crypto_box_seal)
//      126    24  secretstream header (crypto_secretstream_xchacha20poly1305)
//
// The content is cut into ceil(N / 65536) frames with the tag MESSAGE. Each holds 65536 bytes,
// except that the last one holds the rest. The empty frame with the tag FINAL always follows.
// A frame is 17 bytes longer than its content and has no length prefix, so a file has exactly
// 150 + N + 17 * (ceil(N / 65536) + 1) bytes. The tags PUSH and REKEY do not occur. Every frame,
// the final one included, authenticates the 150 raw bytes of H as associated data.
//
// Every attempt draws a new content key and a new secretstream header.
//
// What a file does not prove: anyone who knows the public key can make a valid one. A file says
// nothing about who made it or when, or whether a newer one exists. The fingerprint in the header
// links files of one recipient, and the header shows the content length.
namespace subathon::server::detail::backup {
inline constexpr std::size_t header_size = 150;
inline constexpr std::size_t frame_size = 65536;
inline constexpr std::size_t frame_overhead = 17;
inline constexpr std::uint64_t max_content_size = std::uint64_t{1} << 40;

enum class Result {
    ok,
    // Seal: an empty content, a source that does not hold exactly the declared bytes, or an
    // unusable public key. Open: a damaged, shortened or extended file, or a wrong secret key.
    invalid,
    unsupported, // The file has another format version.
    limit,       // The content is longer than the caller's maximum or 2^40 bytes.
    // The header names another public key. This is a hint: the header is not authenticated yet.
    other_recipient,
    cancelled,
    disk_full,
    io_failure,
    crypto_unavailable,      // libsodium is not ready, or protected memory is not available.
    feature_not_implemented, // Only the inert stub returns this.
};

// `end` means that no byte follows. `count` matters only for `data`: 1 up to the size of the
// span. A call may return fewer bytes than asked for. Any other count is an I/O failure.
enum class ReadStatus { data, end, failure };
struct ReadResult {
    ReadStatus status;
    std::size_t count = 0;
};
class Source {
  public:
    // The span is never empty.
    [[nodiscard]] virtual ReadResult read(std::span<unsigned char> into) noexcept = 0;

  protected:
    ~Source() = default;
};

// A sink takes the whole span or reports why it did not.
enum class WriteResult { ok, disk_full, io_failure };
class Sink {
  public:
    [[nodiscard]] virtual WriteResult write(std::span<const unsigned char> bytes) noexcept = 0;

  protected:
    ~Sink() = default;
};

// Raw Curve25519 keys, borrowed for the call. The caller protects and erases them. A backup key
// is never an account recovery code, a password or the credential key.
struct Recipient {
    std::span<const unsigned char, 32> public_key;
};
struct RecoveryPair {
    std::span<const unsigned char, 32> public_key;
    std::span<const unsigned char, 32> secret_key;
};

// Both calls are synchronous and keep a bounded amount of memory for any N. What a sink received
// counts for nothing before `ok`. On every other result, a late cancellation included, the caller
// discards all of it. `stop` is checked before any work, between reads and writes and before
// `ok`. A read or write that already runs is not interrupted. The content key lives in its own
// 32-byte guarded allocation, which is erased and freed on every exit.

// Seals exactly `size` bytes of `content`. The checks of `size`, of libsodium and of the public
// key come before the first write. Each frame is written before the content of the next one is
// read. The end of `content` is confirmed before the final frame.
[[nodiscard]] Result seal(Source &content, std::uint64_t size, Recipient recipient,
                          Sink &provisional, std::uint64_t maximum,
                          const std::atomic_bool &stop) noexcept;

// Opens a file and stops at the first failure, in this order: magic (`invalid`), version
// (`unsupported`), complete header (`invalid`), N = 0 (`invalid`), N above a limit (`limit`),
// libsodium readiness (`crypto_unavailable`), fingerprint (`other_recipient`). No byte after the
// header is requested before these pass. Then the content key, every frame, the final frame and
// the end of the file must be right. The sink gets the content of each frame only after that
// frame is authenticated. To check a file only, pass a sink that drops the bytes.
[[nodiscard]] Result open(Source &file, RecoveryPair recovery, Sink &provisional,
                          std::uint64_t maximum, const std::atomic_bool &stop) noexcept;
} // namespace subathon::server::detail::backup
