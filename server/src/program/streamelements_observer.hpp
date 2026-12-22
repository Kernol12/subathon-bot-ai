// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string_view>

namespace subathon::server::program {
class StreamElementsObserver {
  public:
    explicit StreamElementsObserver(std::string_view currency) noexcept;
    struct Scope {
        explicit Scope(StreamElementsObserver *) noexcept;
        ~Scope();
    };
};
} // namespace subathon::server::program
