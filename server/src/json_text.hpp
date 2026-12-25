// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <string_view>

namespace subathon::server {
// A JSON string of valid UTF-8 text, as the owner replies write it (review_service.cpp,
// server_file_configuration.cpp).
inline std::string quote(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (static_cast<unsigned char>(c) < 0x20) {
            out += "\\u00";
            out += "0123456789abcdef"[c / 16];
            out += "0123456789abcdef"[c % 16];
            continue;
        }
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out + '"';
}
} // namespace subathon::server
