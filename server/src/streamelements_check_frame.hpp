// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1817 (http-api-streamelements-setup-v1 §6): what one text frame means for the check of a
// token. It uses the frame rules of the Astro session, but none of its state.
#include <cstdint>
#include <string>
#include <string_view>

namespace subathon::server::streamelements_astro_session {
enum class CheckFrame { ignored, welcome, accepted, refused, invalid, missing_channel };
struct CheckAnswer {
    CheckFrame frame{};
    std::string channel{}; // only with accepted, exactly as received
};
// `nonce` is the one of the pending subscription, empty before it. Only its answer can settle the
// check. A frame that cannot be read is invalid, because it could be that answer.
[[nodiscard]] CheckAnswer read_check_frame(std::string_view frame, std::uint64_t connection,
                                           const std::string &nonce);
} // namespace subathon::server::streamelements_astro_session
