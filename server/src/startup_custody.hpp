// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <mutex>
#include <string>
#include <utility>

namespace subathon::server::startup_custody {

using Startup = std::uint64_t;
enum class Role { application, overlay };
enum class Acceptor { first, second };
enum class Party { framework, io };
enum class Route { closing_400, use_existing_predicates };
enum class Turn { pending, accepted, stale, terminal };

struct Binding {
    Role role;
    std::string address;
    std::uint16_t port;
    bool operator==(const Binding &) const = default;
};

struct Registration {
    Acceptor acceptor;
    Binding requested;
};

struct SocketEndpoint {
    std::string address;
    std::uint16_t port;
};

struct Endpoint {
    Binding binding;
    bool options_verified;
    bool operator==(const Endpoint &) const = default;
};

struct Snapshot {
    Endpoint application;
    Endpoint overlay;
    std::string scratch_root;
    bool operator==(const Snapshot &) const = default;
};

struct Observations {
    unsigned publications{};
    unsigned record_reads{}; // Reads of the immutable record, excluding its construction.
    unsigned admitted_readers{};
    // The common fence for new socket work, publication and observation.
    bool admission_open{};
    unsigned io_outstanding{}; // Accepted IO0 work that has yet to complete or be discarded.
    bool framework_retired{};
    bool io_retired{};
    bool record_released{};
    bool unavailable{};
    bool operator==(const Observations &) const = default;
};

// One Host startup. The mutex serializes closing with each admitted turn.
class Custody {
  public:
    Custody(Startup identity, std::array<Registration, 2> registrations, std::string scratch)
        : identity_(identity), registrations_(std::move(registrations)), scratch_(std::move(scratch)) {
        state_.admission_open = true;
    }

    template <class Socket>
    Turn socket_options(Startup identity, Acceptor acceptor, std::optional<Role> role,
                        const Socket &socket) {
        std::lock_guard lock(mutex_);
        if (!open(identity))
            return Turn::stale;
        if (!role || index(*role) >= facts_.size() || index(acceptor) >= registrations_.size())
            return terminal();
        auto &slot = facts_[index(*role)];
        const auto &registration = registrations_[index(acceptor)];
        const auto &requested = registration.requested;
        if (registration.acceptor != acceptor || requested.role != *role || slot)
            return terminal();
        io_ever_ = true;
        const auto endpoint = socket.endpoint();
        if (endpoint.address != requested.address || !endpoint.port ||
            (requested.port && endpoint.port != requested.port) || !socket.verify_options())
            return terminal();
        slot = Endpoint{{*role, endpoint.address, endpoint.port}, true};
        pending_returns_[index(*role)] = true;
        ++state_.io_outstanding;
        return Turn::accepted;
    }

    Turn listen_return(Startup identity, Role role) {
        std::lock_guard lock(mutex_);
        if (identity != identity_ || index(role) >= facts_.size() || !pending_returns_[index(role)])
            return Turn::stale;
        pending_returns_[index(role)] = false;
        --state_.io_outstanding;
        if (!open(identity))
            return Turn::stale;
        returned_[index(role)] = true;
        return Turn::accepted;
    }

    bool offer(Startup identity) {
        std::lock_guard lock(mutex_);
        if (!open(identity) || state_.framework_retired || offered_)
            return false;
        offered_ = handoff_pending_ = io_ever_ = true;
        ++state_.io_outstanding;
        return true;
    }

    Turn publish(Startup identity, bool consume_handoff = true) {
        std::lock_guard lock(mutex_);
        if (identity != identity_)
            return Turn::stale;
        if (consume_handoff && handoff_pending_) {
            handoff_pending_ = false;
            --state_.io_outstanding;
        }
        if (!open(identity))
            return Turn::stale;
        if (!offered_ || !returned_[0] || !returned_[1] || record_)
            return Turn::pending;
        if (facts_[0]->binding.port == facts_[1]->binding.port)
            return terminal();
        record_.emplace(Snapshot{*facts_[0], *facts_[1], scratch_});
        ++state_.publications;
        return Turn::accepted;
    }

    std::optional<Snapshot> admit_observer(Startup identity) {
        std::lock_guard lock(mutex_);
        if (!open(identity) || observed_ || !record_)
            return std::nullopt;
        auto copy = *record_;
        observed_ = true;
        ++state_.admitted_readers;
        ++state_.record_reads;
        return copy;
    }

    void release_observer(Startup identity) {
        std::lock_guard lock(mutex_);
        if (identity == identity_ && state_.admitted_readers) {
            --state_.admitted_readers;
            release_record();
        }
    }

    Route route(Startup identity, Role role, std::uint16_t port) {
        std::lock_guard lock(mutex_);
        if (!open(identity) || !record_ || index(role) >= facts_.size())
            return Route::closing_400;
        ++state_.record_reads;
        const auto &endpoint = role == Role::application ? record_->application : record_->overlay;
        return endpoint.binding.port == port ? Route::use_existing_predicates : Route::closing_400;
    }

    void stop(Startup identity) {
        std::lock_guard lock(mutex_);
        if (identity == identity_)
            state_.admission_open = false;
    }

    bool acknowledge(Startup identity, Party party) {
        std::lock_guard lock(mutex_);
        if (identity != identity_)
            return false;
        if (party == Party::io) {
            if (state_.admission_open || state_.io_outstanding)
                return false;
            state_.io_retired = true;
        } else {
            state_.framework_retired = true;
        }
        release_record();
        return true;
    }

    void cancel_cold(Startup identity) {
        std::lock_guard lock(mutex_);
        if (identity != identity_)
            return;
        state_.admission_open = false;
        if (!io_ever_) {
            state_.framework_retired = state_.io_retired = true;
            release_record();
        }
    }

    void framework_exception(Startup identity) {
        std::lock_guard lock(mutex_);
        if (identity != identity_)
            return;
        state_.admission_open = false;
        state_.unavailable = state_.framework_retired = true;
        if (!io_ever_)
            state_.io_retired = true;
        release_record();
    }

    Observations observations() const {
        std::lock_guard lock(mutex_);
        return state_;
    }

  private:
    template <typename Enum> static std::size_t index(Enum value) {
        return static_cast<std::size_t>(value);
    }

    bool open(Startup identity) const {
        return identity == identity_ && state_.admission_open && !state_.io_retired;
    }

    Turn terminal() {
        state_.admission_open = false;
        return Turn::terminal;
    }

    void release_record() {
        if (!state_.admission_open && state_.framework_retired && state_.io_retired &&
            !state_.admitted_readers) {
            record_.reset();
            state_.record_released = true;
        }
    }

    mutable std::mutex mutex_;
    const Startup identity_;
    const std::array<Registration, 2> registrations_;
    const std::string scratch_;
    Observations state_;
    std::array<std::optional<Endpoint>, 2> facts_;
    std::array<bool, 2> pending_returns_{}, returned_{};
    std::optional<Snapshot> record_;
    bool io_ever_{}, offered_{}, handoff_pending_{}, observed_{};
};

} // namespace subathon::server::startup_custody
