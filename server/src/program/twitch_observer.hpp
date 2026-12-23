// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "intake.hpp"

namespace subathon::server::program {
class TwitchObserver {
    using Number = std::uint64_t;
    using Session = twitch_eventsub_session::Session;

  public:
    TwitchObserver() noexcept;
    struct Scope {
        explicit Scope(TwitchObserver *) noexcept;
        ~Scope();
        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;
    };
    static TwitchObserver *current() noexcept;
    void activation(IntakeState, IntakeReason, std::optional<bool>) noexcept;
    void advance(const twitch_eventsub_session::Input &,
                 const std::vector<twitch_eventsub_session::Effect> &, bool failed) noexcept;
    void state(const Session &) noexcept;
    using Reply = std::variant<twitch::HttpResponse, twitch::TransportFailure>;
    void subscription(const twitch_eventsub_session::Create &, const Reply *) noexcept;
    using Normalized = std::variant<twitch_eventsub::Event, twitch_eventsub::Refusal>;
    void notification(const twitch_eventsub_session::Deliver &, std::string_view broadcaster,
                      const Normalized *, bool hasTime) noexcept;
    Number arrival() const noexcept;
    void complete(Number, const connector_intake::IntakeOutcome &, bool acknowledged) noexcept;
    void end() noexcept;
};
} // namespace subathon::server::program
