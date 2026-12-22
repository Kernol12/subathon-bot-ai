// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "intake.hpp"
#include <array>

namespace subathon::server::program {
class StreamElementsObserver {
    using Time = std::optional<std::int64_t>;
    using Number = std::uint64_t;
    struct Arrival {
        Number number;
        Time ack, gapStart, gapEnd;
        bool observed{};
        Time created{};
    };
    using Call = std::shared_ptr<Arrival>;

  public:
    explicit StreamElementsObserver(std::string_view currency) noexcept;
    // Only construction of a driver borrows this thread-local binding.
    struct Scope {
        explicit Scope(StreamElementsObserver *) noexcept;
        ~Scope();
        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;

      private:
        StreamElementsObserver *previous;
    };
    static StreamElementsObserver *current() noexcept { return binding; }

    void activation(IntakeState, IntakeReason, std::optional<bool> resumed) noexcept;
    void advance(const streamelements_astro_session::Input &,
                 const streamelements_astro_session::Session &,
                 const std::vector<streamelements_astro_session::Effect> &, Time) noexcept;
    void subscribe(const streamelements_astro_session::Subscribe &, bool used) noexcept;
    void state(const streamelements_astro_session::Session &, bool hasCredentialCallback) noexcept;
    Call arrival() const noexcept { return active; }
    static void valuation(const Call &, Time) noexcept;
    void admission(const streamelements_intake::DeliveryAdmission &) noexcept;
    void complete(const Call &, const streamelements_intake::DeliveryOutcome &) noexcept;
    void end() noexcept;

  private:
    // Failure invalidates the sequence. Never let diagnostics affect the product.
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
    void text(const streamelements_astro_session::Text &,
              const streamelements_astro_session::Session &,
              const std::vector<streamelements_astro_session::Effect> &, Time);
    void result(const Arrival &, bool refused, std::optional<streamelements_astro::Status>,
                const connector_intake::IntakeResult *);
    using History = std::array<QByteArray, 256>;
    std::string compare(History &, std::string_view);
    static thread_local StreamElementsObserver *binding;
    bool silent{}, started{}, acknowledged{};
    Number sequence{}, count{}, connection{}, handoff{};
    std::string currency, room, nonce, lastActivation, lastState;
    Time start, ack;
    History tips, payments;
    Call active;
};
} // namespace subathon::server::program
