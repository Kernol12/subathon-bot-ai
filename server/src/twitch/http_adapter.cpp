// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001c (#1118) tests commit: a stub so that the rows fail on their own assertions, not on
// a missing symbol. Every exchange answers outcome_unknown; the implementation commit replaces it.
#include <subathon/server/detail/twitch_http_loopback.hpp>
#include <subathon/server/twitch_http_adapter.hpp>

namespace subathon::server::twitch {

struct TwitchHttpAdapter::State {};

TwitchHttpAdapter::TwitchHttpAdapter() : state_(std::make_unique<State>()) {}
TwitchHttpAdapter::~TwitchHttpAdapter() = default;

std::variant<HttpResponse, TransportFailure> TwitchHttpAdapter::exchange(const HttpRequest &) {
    return TransportFailure::outcome_unknown;
}

std::unique_ptr<TwitchHttpAdapter> detail::TwitchHttpLoopback::make(std::vector<LoopbackRoute>,
                                                                    std::string) {
    return std::make_unique<TwitchHttpAdapter>();
}

} // namespace subathon::server::twitch
