// SPDX-License-Identifier: GPL-3.0-or-later
// #560 (H1): the protected_route command and reply byte forms and the in-flight gate of one
// composed command route. Every count is 4 bytes, big-endian; a decode accepts exactly the
// bytes its encode produces (no trailing byte, no short field).
#include <subathon/server/protected_route.hpp>

#include <limits>
#include <stdexcept>
#include <string_view>

namespace subathon::server::protected_route {
namespace {

void put32(std::vector<std::byte> &out, std::uint64_t value) {
    if (value > std::numeric_limits<std::uint32_t>::max())
        throw std::length_error("protected_route field");
    for (int shift = 24; shift >= 0; shift -= 8)
        out.push_back(std::byte((value >> shift) & 0xff));
}
void put(std::vector<std::byte> &out, std::string_view text) {
    put32(out, text.size());
    for (const char c : text)
        out.push_back(std::byte(c));
}

// A bounds-checked cursor over one encoded value; `ok` turns false at the first short field.
struct Reader {
    std::span<const std::byte> in;
    bool ok = true;
    std::uint32_t u32() {
        if (!ok || in.size() < 4) {
            ok = false;
            return 0;
        }
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < 4; ++i)
            value = (value << 8) | std::to_integer<std::uint32_t>(in[i]);
        in = in.subspan(4);
        return value;
    }
    std::string text() {
        const auto size = u32();
        if (!ok || in.size() < size) {
            ok = false;
            return {};
        }
        std::string out(reinterpret_cast<const char *>(in.data()), size);
        in = in.subspan(size);
        return out;
    }
};

} // namespace

// route, installation_ref, then the 32 digest bytes.
std::vector<std::byte> encode_command(const Command &command) {
    std::vector<std::byte> out;
    put32(out, command.route);
    put(out, command.lookup.installation_ref);
    for (const auto b : command.lookup.digest)
        out.push_back(std::byte(b));
    return out;
}

std::optional<Command> decode_command(std::span<const std::byte> bytes) try {
    Reader r{bytes};
    Command command;
    command.route = r.u32();
    command.lookup.installation_ref = r.text();
    if (!r.ok || r.in.size() != command.lookup.digest.size())
        return std::nullopt;
    for (std::size_t i = 0; i < command.lookup.digest.size(); ++i)
        command.lookup.digest[i] = std::to_integer<std::uint8_t>(r.in[i]);
    return command;
} catch (...) {
    return std::nullopt; // allocation only
}

// status, the header count, each header's name and value, then the body.
std::vector<std::byte> encode_reply(const api_negotiation::Reply &reply) {
    std::vector<std::byte> out;
    put32(out, reply.status);
    put32(out, reply.headers.size());
    for (const auto &h : reply.headers) {
        put(out, h.name);
        put(out, h.value);
    }
    put(out, reply.body);
    return out;
}

std::optional<api_negotiation::Reply> decode_reply(std::span<const std::byte> bytes) try {
    Reader r{bytes};
    api_negotiation::Reply reply;
    const auto status = r.u32();
    if (status > std::numeric_limits<std::uint16_t>::max())
        return std::nullopt;
    reply.status = std::uint16_t(status);
    const auto count = r.u32();
    for (std::uint32_t i = 0; r.ok && i < count; ++i) {
        auto name = r.text();
        auto value = r.text();
        reply.headers.push_back({std::move(name), std::move(value)});
    }
    reply.body = r.text();
    if (!r.ok || !r.in.empty())
        return std::nullopt;
    return reply;
} catch (...) {
    return std::nullopt; // allocation only
}

bool InFlight::try_acquire() noexcept {
    auto current = count_.load();
    do {
        if (current >= limit_)
            return false;
    } while (!count_.compare_exchange_weak(current, current + 1));
    return true;
}
void InFlight::release() noexcept {
    auto current = count_.load();
    while (current != 0 && !count_.compare_exchange_weak(current, current - 1)) {
    }
}
std::uint64_t InFlight::count() const noexcept { return count_.load(); }

} // namespace subathon::server::protected_route
