// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "intake.hpp"
#include <array>
#include <atomic>
#include <map>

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

      private:
        TwitchObserver *previous;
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
    void refused(Number) noexcept;
    void complete(Number, const connector_intake::IntakeOutcome &, bool acknowledged) noexcept;
    void end() noexcept;

  private:
    void observe(auto action) noexcept {
        if (!silent) {
            try {
                action();
            } catch (...) {
                silent = true;
            }
        }
    }
    void write(const std::string &);
    void result(Number, const char *);
    std::string compare(Number, std::string_view);
    using Effects = std::vector<twitch_eventsub_session::Effect>;
    void text(const twitch_eventsub_session::Text &, const Effects &);
    void close(Number, const char *, const char *);
    static thread_local TwitchObserver *binding;

    // Only these counters and the fault flag cross the thread boundary.
    std::atomic<Number> sequence{}, count{};
    std::atomic<bool> silent{};
    std::string lastActivation; // Qt
    // Authorization thread only.
    struct Counts {
        Number keepalives{}, unknown{};
    };
    Number connection{}, handoff{};
    bool welcomed{};
    std::map<Number, Counts> contacts;
    std::string lastState;
    std::array<QByteArray, 256> messages;
};
} // namespace subathon::server::program
