// SPDX-License-Identifier: GPL-3.0-or-later
#include "streamelements_observer.hpp"

namespace subathon::server::program {
StreamElementsObserver::StreamElementsObserver(std::string_view) noexcept {}
StreamElementsObserver::Scope::Scope(StreamElementsObserver *) noexcept {}
StreamElementsObserver::Scope::~Scope() = default;
} // namespace subathon::server::program
