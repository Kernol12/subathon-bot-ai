// SPDX-License-Identifier: GPL-3.0-or-later
#include "twitch_observer.hpp"

namespace subathon::server::program {
namespace session = twitch_eventsub_session;

TwitchObserver::TwitchObserver() noexcept = default;
TwitchObserver::Scope::Scope(TwitchObserver *) noexcept {}
TwitchObserver::Scope::~Scope() = default;
TwitchObserver *TwitchObserver::current() noexcept { return nullptr; }
void TwitchObserver::activation(IntakeState, IntakeReason, std::optional<bool>) noexcept {}
void TwitchObserver::advance(const session::Input &, const std::vector<session::Effect> &,
                             bool) noexcept {}
void TwitchObserver::state(const Session &) noexcept {}
void TwitchObserver::subscription(const session::Create &, const Reply *) noexcept {}
void TwitchObserver::notification(const session::Deliver &, std::string_view, const Normalized *,
                                  bool) noexcept {}
std::uint64_t TwitchObserver::arrival() const noexcept { return 0; }
void TwitchObserver::complete(Number, const connector_intake::IntakeOutcome &, bool) noexcept {}
void TwitchObserver::end() noexcept {}
} // namespace subathon::server::program
