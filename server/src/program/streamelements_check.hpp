// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1817 (http-api-streamelements-setup-v1 §6): asks StreamElements for the channel of a token, and
// keeps the token of a confirmed save until the read that stores it. host.cpp has the route, the
// rule for a check after Start and the storing unit.
#include "streamelements_setup.hpp"
#include <QObject>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <subathon/server/twitch_authorization.hpp>
#include <subathon/server/websocket_client.hpp>

namespace subathon::server::program::streamelements_check {
using streamelements_setup::CheckRequest;

// Qt only. The check's own socket, clock and alarm; it never uses those of the live connection.
struct IO {
    std::function<std::unique_ptr<websocket_client::Port>(
        std::function<void(websocket_client::Event)>)>
        socket;
    std::function<std::int64_t()> now; // monotonic milliseconds
    // One wake at `now` >= the given time, replacing any prior one. Empty cancels.
    std::function<void(std::optional<std::int64_t>, std::function<void()>)> schedule;
    std::function<bool()> ready; // provider setup and its key
};
// The production clock and alarm with the given socket. Requires a QCoreApplication.
IO make_io(decltype(IO::socket), decltype(IO::ready));

inline constexpr std::int64_t phase_ms = 10000;  // each of connection, welcome and answer
inline constexpr std::int64_t forget_ms = 60000; // from the beginning of a check
// From this length on, a frame with the token in it is refused unread. A shorter entry can be a
// word of the protocol by accident.
inline constexpr std::size_t echo_bytes = 8;

// The 200 body of a state that names neither a check nor a channel, with the revision of `stored`.
api_negotiation::Reply result(std::string_view state, std::optional<std::uint64_t> revision = {});

// The one check of this server, for the session that began it. Qt only. Without ready ports, and
// after stop(), it serves nothing.
class Checker final : public QObject {
  public:
    explicit Checker(IO);
    ~Checker() override;

    bool ready() const;
    bool busy(); // a check asks StreamElements
    // Replaces a finished check or a match that waits; the caller has made sure that none is busy.
    // `current` and `revision` are those in force now. After Start only a token for the channel
    // `current` is accepted.
    api_negotiation::Reply begin(twitch::SessionBinding, std::unique_ptr<CheckRequest>,
                                 bool started, std::optional<std::string> current,
                                 std::uint64_t revision);
    // Reads or cancels.
    api_negotiation::Reply answer(const twitch::SessionBinding &, const CheckRequest &);
    // First in the writer unit of the read `asked`, so without the socket and the alarm: the
    // request of a match that waits for its storing, once, for the session with this digest. Else
    // null. The caller must conclude it at every end of the unit, and asks began() before it
    // stores.
    std::unique_ptr<CheckRequest> take(const AccountSessionDigest &, const CheckRequest &asked);
    // Whether exactly this session, as the unit resolved it, began the check `asked`.
    bool began(const twitch::SessionBinding &, const CheckRequest &asked) const;
    // After that unit: the result to show from now on. Without one the check is forgotten.
    void conclude(const CheckRequest &asked, const std::optional<api_negotiation::Reply> &);
    void revoke(const AccountSessionDigest &); // forgets the check of this session
    void forget() noexcept;                    // ends the check too, when it is pending
    void stop();

  private:
    enum class Phase { opening, welcome, response, ended };
    struct Slot;
    void receive(std::uint64_t connection, const websocket_client::Event &);
    void enter(Phase, std::int64_t now); // `now`: the one sample of this step
    void subscribe(std::int64_t now);
    void settle(std::string channel);
    void end(std::string_view state, bool close = true); // wipes the token, except for "pending"
    void expire();                                       // what is due now
    void arm();
    api_negotiation::Reply project() const;

    IO io_;
    std::unique_ptr<Slot> slot_;
    std::uint64_t connections_{};
    bool stopped_{};
};
} // namespace subathon::server::program::streamelements_check
