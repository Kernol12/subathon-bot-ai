// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1817 (http-api-streamelements-setup-v1 §6): asks StreamElements for the channel of a token,
// without saving anything.
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <subathon/server/websocket_client.hpp>

namespace subathon::server::program::streamelements_check {
// Qt only. The check's own socket, clock and alarm; it never uses those of the live connection.
struct IO {
    std::function<std::unique_ptr<websocket_client::Port>(
        std::function<void(websocket_client::Event)>)>
        socket;
    std::function<std::int64_t()> now; // monotonic milliseconds
    // One wake at `now` >= the given time, replacing any prior one. Empty cancels.
    std::function<void(std::optional<std::int64_t>, std::function<void()>)> schedule;
    std::function<bool()> ready; // provider setup and its key
};
} // namespace subathon::server::program::streamelements_check
