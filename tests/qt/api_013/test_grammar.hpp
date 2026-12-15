// SPDX-License-Identifier: GPL-3.0-or-later
// #1129 (route 1-A) test-only pieces of the AUTH hook, included only by test targets (rebase
// part 2 §R4 "Route decoder"): the test grammar TG, a port wrapper that counts calls, and a
// fake reservation port for the native SESSION-010 lane, which has no auth host. #1266 adds
// the guarded grammar TK (a password and a code/token) beside TG. Production has the decoder
// ports and no concrete decoder; no production library compiles this file.
#pragma once
#include "session_ingress.hpp"

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace subathon::server::session_ingress::testing {
// TG body: "TG", one selection length byte, the selection, a two-byte big-endian password
// length, the password bytes, and nothing after. Any other shape is malformed.
inline std::string tg_body(std::string_view selection, std::string_view password) {
    std::string out("TG");
    out.push_back(static_cast<char>(selection.size()));
    out.append(selection);
    out.push_back(static_cast<char>((password.size() >> 8) & 0xff));
    out.push_back(static_cast<char>(password.size() & 0xff));
    out.append(password);
    return out;
}
// #1266 TK body (guarded routes): "TK", one selection length byte, the selection, one
// username flag byte (0: none; 1: one length byte and the username follow), a two-byte
// big-endian password length, the password, a two-byte big-endian code/token length, the
// code/token, and nothing after. Any other shape is malformed.
inline std::string tk_body(std::string_view selection, std::optional<std::string_view> username,
                           std::string_view password, std::string_view token) {
    std::string out("TK");
    out.push_back(static_cast<char>(selection.size()));
    out.append(selection);
    out.push_back(username ? 1 : 0);
    if (username) {
        out.push_back(static_cast<char>(username->size()));
        out.append(*username);
    }
    for (const auto s : {password, token}) {
        out.push_back(static_cast<char>((s.size() >> 8) & 0xff));
        out.push_back(static_cast<char>(s.size() & 0xff));
        out.append(s);
    }
    return out;
}
inline std::span<const std::byte> raw(std::string_view s) {
    return {reinterpret_cast<const std::byte *>(s.data()), s.size()};
}
// The test grammar. Counts each pass; `fail_decode` is the pass-2 failure seam (C7): pass 2
// writes the password into the job, then refuses, so the wipe of the whole job is observable.
class TestGrammar final : public AuthRouteDecoder {
  public:
    std::atomic<unsigned> measured{0}, decoded{0};
    std::atomic<bool> fail_decode{false};
    std::optional<std::size_t> measure(std::span<const std::byte> body) noexcept override {
        ++measured;
        const auto shape = parse(body);
        if (!shape)
            return std::nullopt;
        return shape->password_size;
    }
    bool decode(std::span<const std::byte> body, std::span<std::byte> password,
                std::string &selection) noexcept override {
        ++decoded;
        const auto shape = parse(body);
        if (!shape || shape->password_size != password.size())
            return false;
        if (!password.empty())
            std::memcpy(password.data(), body.data() + shape->password_at, password.size());
        if (fail_decode.load())
            return false;
        try {
            selection.assign(reinterpret_cast<const char *>(body.data()) + 3,
                             shape->selection_size);
        } catch (...) {
            return false;
        }
        return true;
    }

  private:
    struct Shape {
        std::size_t selection_size, password_size, password_at;
    };
    static std::optional<Shape> parse(std::span<const std::byte> b) noexcept {
        if (b.size() < 3 || b[0] != std::byte{'T'} || b[1] != std::byte{'G'})
            return std::nullopt;
        const auto sel = std::to_integer<std::size_t>(b[2]);
        if (b.size() < 3 + sel + 2)
            return std::nullopt;
        const auto at = 3 + sel;
        const auto pw =
            (std::to_integer<std::size_t>(b[at]) << 8) | std::to_integer<std::size_t>(b[at + 1]);
        if (b.size() != at + 2 + pw) // cut inside the grammar, or trailing bytes
            return std::nullopt;
        return Shape{sel, pw, at + 2};
    }
};
// #1266: the guarded test grammar TK. Counts each pass; `fail_decode` is the pass-2 failure
// seam (N4): pass 2 writes the password and the code/token, then refuses, so the wipe of both
// whole allocations is observable.
class GuardedGrammar final : public GuardedRouteDecoder {
  public:
    std::atomic<unsigned> measured{0}, decoded{0};
    std::atomic<bool> fail_decode{false};
    std::optional<GuardedLengths> measure(std::span<const std::byte> body) noexcept override {
        ++measured;
        const auto shape = parse(body);
        if (!shape)
            return std::nullopt;
        return GuardedLengths{shape->password_size, shape->token_size};
    }
    bool decode(std::span<const std::byte> body, std::span<std::byte> password,
                std::span<std::byte> token, GuardedSelection &selection) noexcept override {
        ++decoded;
        const auto shape = parse(body);
        if (!shape || shape->password_size != password.size() || shape->token_size != token.size())
            return false;
        if (!password.empty())
            std::memcpy(password.data(), body.data() + shape->password_at, password.size());
        if (!token.empty())
            std::memcpy(token.data(), body.data() + shape->token_at, token.size());
        if (fail_decode.load())
            return false;
        try {
            const auto *b = reinterpret_cast<const char *>(body.data());
            selection.selection.assign(b + 3, shape->selection_size);
            if (shape->username_at)
                selection.username.emplace(b + shape->username_at, shape->username_size);
        } catch (...) {
            return false;
        }
        return true;
    }

  private:
    struct Shape {
        std::size_t selection_size, username_at, username_size;
        std::size_t password_size, password_at, token_size, token_at;
    };
    static std::optional<Shape> parse(std::span<const std::byte> b) noexcept {
        const auto at = [&](std::size_t i) { return std::to_integer<std::size_t>(b[i]); };
        if (b.size() < 4 || b[0] != std::byte{'T'} || b[1] != std::byte{'K'})
            return std::nullopt;
        Shape s{at(2), 0, 0, 0, 0, 0, 0};
        auto i = 3 + s.selection_size;
        if (b.size() < i + 1 || at(i) > 1)
            return std::nullopt;
        if (at(i++) == 1) {
            if (b.size() < i + 1)
                return std::nullopt;
            s.username_size = at(i++);
            s.username_at = i;
            i += s.username_size;
        }
        if (b.size() < i + 2)
            return std::nullopt;
        s.password_size = (at(i) << 8) | at(i + 1);
        s.password_at = i + 2;
        i = s.password_at + s.password_size;
        if (b.size() < i + 2)
            return std::nullopt;
        s.token_size = (at(i) << 8) | at(i + 1);
        s.token_at = i + 2;
        if (b.size() != s.token_at + s.token_size) // cut inside the grammar, or trailing bytes
            return std::nullopt;
        return s;
    }
};
// Wraps a reservation port and counts its calls and refusals (rows "clean" and
// "port-refused" of the #1129 case table; #1266 counts guarded reservations too).
class CountingPort final : public AuthReservationPort {
  public:
    explicit CountingPort(std::shared_ptr<AuthReservationPort> inner) : inner_(std::move(inner)) {}
    std::atomic<unsigned> calls{0}, refusals{0};
    AuthReserved reserve(std::size_t password_bytes) noexcept override {
        ++calls;
        auto r = inner_->reserve(password_bytes);
        if (std::holds_alternative<AuthReservationRefusal>(r))
            ++refusals;
        return r;
    }
    AuthReserved reserve_guarded(std::size_t password_bytes,
                                 std::size_t token_bytes) noexcept override {
        ++calls;
        auto r = inner_->reserve_guarded(password_bytes, token_bytes);
        if (std::holds_alternative<AuthReservationRefusal>(r))
            ++refusals;
        return r;
    }

  private:
    std::shared_ptr<AuthReservationPort> inner_;
};
// The native lane's fake port: it records each reservation and the moment it is released.
// It does not wipe; a released job whose bytes are all zero was wiped by the code under test.
class FakePort final : public AuthReservationPort {
  public:
    struct Event {
        std::size_t length = 0;
        bool released = false, zero_at_release = false;
        // #1266: a guarded reservation's code/token region and whether it was all zero.
        bool guarded = false;
        std::size_t token_length = 0;
        bool token_zero_at_release = false;
    };
    std::optional<AuthReservationRefusal> refuse; // when set, every reserve refuses with it
    std::atomic<unsigned> calls{0};
    std::vector<Event> events() const {
        std::lock_guard lock(mutex_);
        return events_;
    }
    std::vector<std::size_t> lengths() const { // the length of every call, refused or not
        std::lock_guard lock(mutex_);
        return lengths_;
    }
    // #1266: the (password, code/token) lengths of every guarded call, refused or not.
    std::vector<std::pair<std::size_t, std::size_t>> guarded_lengths() const {
        std::lock_guard lock(mutex_);
        return guarded_lengths_;
    }
    AuthReserved reserve_guarded(std::size_t password_bytes,
                                 std::size_t token_bytes) noexcept override {
        ++calls;
        try {
            std::lock_guard lock(mutex_);
            guarded_lengths_.emplace_back(password_bytes, token_bytes);
        } catch (...) {
            return AuthReservationRefusal::allocation;
        }
        if (refuse)
            return *refuse;
        try {
            std::lock_guard lock(mutex_);
            events_.push_back({password_bytes, false, false, true, token_bytes, false});
            return std::make_unique<Job>(*this, events_.size() - 1, password_bytes, token_bytes);
        } catch (...) {
            return AuthReservationRefusal::allocation;
        }
    }
    AuthReserved reserve(std::size_t password_bytes) noexcept override {
        ++calls;
        try {
            std::lock_guard lock(mutex_);
            lengths_.push_back(password_bytes);
        } catch (...) {
            return AuthReservationRefusal::allocation;
        }
        if (refuse)
            return *refuse;
        try {
            std::lock_guard lock(mutex_);
            events_.push_back({password_bytes});
            return std::make_unique<Job>(*this, events_.size() - 1, password_bytes);
        } catch (...) {
            return AuthReservationRefusal::allocation;
        }
    }

  private:
    struct Job final : AuthReservation {
        FakePort &port;
        std::size_t index;
        std::vector<std::byte> bytes;
        std::size_t length;
        std::vector<std::byte> code; // #1266: empty for a login job
        std::size_t code_length = 0;
        Job(FakePort &p, std::size_t i, std::size_t n)
            : port(p), index(i), bytes(std::max<std::size_t>(n, 1), std::byte{0x5a}), length(n) {}
        Job(FakePort &p, std::size_t i, std::size_t n, std::size_t t) : Job(p, i, n) {
            code.assign(std::max<std::size_t>(t, 1), std::byte{0x5a});
            code_length = t;
        }
        std::span<std::byte> password() noexcept override { return {bytes.data(), length}; }
        std::span<std::byte> token() noexcept override { return {code.data(), code_length}; }
        static bool zero(const std::vector<std::byte> &v) {
            bool z = true;
            for (const auto b : v)
                z &= b == std::byte{0};
            return z;
        }
        ~Job() override {
            std::lock_guard lock(port.mutex_);
            port.events_[index].released = true;
            port.events_[index].zero_at_release = zero(bytes);
            port.events_[index].token_zero_at_release = zero(code);
        }
    };
    mutable std::mutex mutex_;
    std::vector<Event> events_;
    std::vector<std::size_t> lengths_;
    std::vector<std::pair<std::size_t, std::size_t>> guarded_lengths_;
};
} // namespace subathon::server::session_ingress::testing
