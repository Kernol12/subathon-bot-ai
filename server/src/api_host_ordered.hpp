// SPDX-License-Identifier: GPL-3.0-or-later
// API-040 (#1020): the state one ordered peer owns from its mark until its owner cleanup
// (api-host-lifecycle-v1-corrections.md §1.2-§1.9, -corrections-2.md §1.12-§1.20), and the
// pure rules over it. Server-private and independent of the Host Engine: api_host.cpp
// owns the lock (Engine::mutex) every fence section runs under and all charge accounting.
//
// Everything here is preallocated at the mark, so a fence section only moves, copies
// into fixed storage and compares; it never allocates.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <subathon/server/api_host.hpp>
#include <vector>

namespace subathon::server::api_host::ordered {
using U64 = std::uint64_t;
// §1.5: the per-peer diagnostic reserve, a contract constant.
inline constexpr std::size_t diagnostic_bytes = 2048;
// §1.12: a Close reason holds at most 123 bytes.
inline constexpr std::size_t reason_bytes = 123;

// Strict UTF-8 (RFC 3629): no overlong forms, surrogates, code points above U+10FFFF or
// truncated sequences.
inline bool valid_utf8(std::string_view s) noexcept {
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        std::size_t n = 0;
        unsigned char lo = 0x80, hi = 0xbf; // range of the first continuation byte
        if (c < 0x80)
            n = 0;
        else if (c >= 0xc2 && c <= 0xdf)
            n = 1;
        else if (c >= 0xe0 && c <= 0xef) {
            n = 2;
            if (c == 0xe0)
                lo = 0xa0; // no overlong
            if (c == 0xed)
                hi = 0x9f; // no surrogates
        } else if (c >= 0xf0 && c <= 0xf4) {
            n = 3;
            if (c == 0xf0)
                lo = 0x90; // no overlong
            if (c == 0xf4)
                hi = 0x8f; // at most U+10FFFF
        } else
            return false;
        if (n && s.size() - i <= n)
            return false; // truncated
        for (std::size_t k = 1; k <= n; ++k) {
            const auto b = static_cast<unsigned char>(s[i + k]);
            if (b < (k == 1 ? lo : 0x80) || b > (k == 1 ? hi : 0xbf))
                return false;
        }
        i += n + 1;
    }
    return true;
}
// §1.12 server Close predicate, also used for the startup ordered Close (§1.8): no status
// (and then no reason), or a code in 1000-1003, 1007-1014 or 3000-4999 other than 1010,
// with a complete valid UTF-8 reason of at most 123 bytes.
inline bool valid_close(const CloseFrame &c) noexcept {
    if (!c.code)
        return c.reason.empty();
    const auto k = *c.code;
    const bool code = (k >= 1000 && k <= 1003) || (k >= 1007 && k <= 1014 && k != 1010) ||
                      (k >= 3000 && k <= 4999);
    return code && c.reason.size() <= reason_bytes && valid_utf8(c.reason);
}
// A Close body in fixed storage, so latching one inside a fence section never allocates.
// Only valid_close() bodies are stored.
struct CloseBody {
    std::optional<std::uint16_t> code;
    std::array<char, reason_bytes> reason{};
    std::size_t size = 0;
    void assign(const CloseFrame &c) noexcept {
        code = c.code;
        size = c.reason.size();
        std::copy(c.reason.begin(), c.reason.end(), reason.begin());
    }
    // Materializes the frame; it allocates, so callers run it outside the section.
    CloseFrame frame() const { return {code, std::string(reason.data(), size)}; }
};

// One FIFO entry (§1.4): a push lease or a correlated reply lease, with its charges.
struct Entry {
    OutputKind kind = OutputKind::push;
    U64 deadline = 0; // handoff deadline, elapsed nanoseconds
    U64 charge = 0;   // the response_capacity charge C (its 128-byte slot is implied)
    std::vector<std::byte> bytes;
    // Reply: the command record that holds the reply's association, and its correlation
    // (borrowed from that record). Push: none; the entry itself holds one association.
    std::shared_ptr<void> record;
    std::span<const std::byte> correlation;
};
// Fixed-capacity ring of `per_peer` entries (§1.5: FIFO capacity is per_peer, so a
// charged lease always has a place). Qt appends; the peer's IO owner consumes the head.
class Ring {
  public:
    explicit Ring(std::size_t capacity)
        : slots_(std::make_unique<Entry[]>(capacity)), capacity_(capacity) {}
    bool empty() const noexcept { return count_ == 0; }
    bool full() const noexcept { return count_ == capacity_; }
    std::size_t size() const noexcept { return count_; }
    Entry &front() noexcept { return slots_[head_]; }
    // Precondition: !full(). Moves only.
    void push(Entry &&e) noexcept {
        slots_[(head_ + count_) % capacity_] = std::move(e);
        ++count_;
    }
    // Precondition: !empty(). Moves the head out; its storage is freed by the caller.
    Entry pop() noexcept {
        Entry e = std::move(slots_[head_]);
        head_ = (head_ + 1) % capacity_;
        --count_;
        return e;
    }

  private:
    std::unique_ptr<Entry[]> slots_;
    std::size_t capacity_, head_ = 0, count_ = 0;
};

// Sticky write-gate memory (native corrections §C6): after abort or teardown every later
// gate call returns the same; close_only records that the cutoff point has passed.
enum class GateMemo : unsigned char { none, close_only, abort, teardown };

// The write_gate table at or after D (corrections-2 §1.17; native corrections §C1, §C6),
// for a gate not yet sticky. `carried` is whether the latched cause carries a Close
// (requested, stop, missed). Returns the action; close_only without a requested Close
// hands the cause's body, which the caller attaches outside the section.
inline WriteGate::Action decide_at_cutoff(GateMemo memo, bool carried,
                                          const NativeWriteState &s) noexcept {
    using A = WriteGate::Action;
    if (s.frame_partial) // after the cutoff point a partial Close continues (§C1 item 4)
        return memo == GateMemo::close_only && s.close_permitted ? A::close_only : A::abort;
    if (s.close_handed_off) // (ii) takes precedence over (i)
        return A::teardown;
    if (!s.close_permitted) // requested but forbidden, or nothing permitted (§C6 abort)
        return A::abort;
    if (s.close_requested || carried) // eligible Close: ours, the echo, or the cause's
        return A::close_only;
    return A::abort; // (i) no eligible Close
}
inline GateMemo remember(WriteGate::Action a) noexcept {
    switch (a) {
    case WriteGate::Action::abort:
        return GateMemo::abort;
    case WriteGate::Action::teardown:
        return GateMemo::teardown;
    case WriteGate::Action::close_only:
        return GateMemo::close_only;
    case WriteGate::Action::write:
        break;
    }
    return GateMemo::none;
}

// One ordered peer's state. Fields marked "fence" change only under Engine::mutex;
// fields marked "Qt" are touched only on the Qt owner.
struct OrderedPeer {
    OrderedPeer(std::size_t per_peer, OrderedWake w)
        : wake(w), fifo(per_peer), scrap(std::make_unique<Entry[]>(per_peer)) {}
    const OrderedWake wake; // IO owner wake, posted only after the section is released
    // fence: the latch (first cause wins, §1.6) and, for requested, its Close body.
    std::optional<LatchCause> cause;
    CloseBody requested_close;
    bool reported = false;     // fence: IO's step has started the latched Close (§1.6)
    std::optional<U64> cutoff; // fence: D, elapsed nanoseconds; only moves earlier
    // fence: the one diagnostic slot of the reserve (§1.15): free -> held -> free.
    bool held = false;
    std::array<std::byte, diagnostic_bytes> diagnostic{};
    std::size_t diagnostic_size = 0;
    Ring fifo; // fence
    // fence: discarded entries are moved here inside the section and destroyed by the
    // same thread after release. Used by the IO owner, and by Qt only at owner cleanup,
    // after which no IO section can start (§1.15 barrier).
    std::unique_ptr<Entry[]> scrap;
    std::size_t scrapped = 0;
    GateMemo gate = GateMemo::none; // fence
    bool notified = false;          // fence: the close notice ran (§1.3)
    bool retired = false;           // fence: base disconnected ran (§1.13, §1.15 barrier)
    bool cleaned = false;           // fence: owner cleanup ran; the peer is inert (§1.16)
    // Qt: the armed or pending wake (§1.7) and the preallocated record it is stamped
    // into, so stamping inside the entry section never allocates.
    std::optional<U64> wake_at;
    std::shared_ptr<void> wake_record;
    bool open() const noexcept { return !cause; }
    // fence: moves every FIFO entry into scrap; the caller releases their charges first.
    template <class Release> void discard(Release release) noexcept {
        while (!fifo.empty()) {
            release(fifo.front());
            scrap[scrapped++] = fifo.pop();
        }
    }
    // After the section: frees what discard() moved out.
    void drain_scrap() noexcept {
        for (std::size_t i = 0; i < scrapped; ++i)
            scrap[i] = Entry{};
        scrapped = 0;
    }
};
} // namespace subathon::server::api_host::ordered
