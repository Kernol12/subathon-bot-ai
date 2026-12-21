// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../twitch_001/flows.hpp"
#include "program/intake.hpp"
#include <subathon/server/twitch_intake_profile.hpp>

namespace api009a4 {
using namespace subathon::server;
using namespace subathon::server::program;
namespace ws = websocket_client;
namespace es = twitch_eventsub_session;
namespace auth = twitch_test;
constexpr auto role = twitch::GrantRole::broadcaster;
inline const std::vector<std::string> scopes{"bits:read", "channel:read:subscriptions"};
inline const std::vector<std::string> types{"channel.subscribe", "channel.subscription.gift",
                                            "channel.subscription.message", "channel.cheer"};

struct Script final : twitch::HttpPort {
    struct Socket final : ws::Port {
        Script &s;
        explicit Socket(Script &script) : s(script) {}
        void execute(const ws::Command &cmd) override {
            if (auto open = std::get_if<ws::Open>(&cmd); open && open->url == es::default_url)
                s.opened.push_back(open->id);
            else if (auto close = std::get_if<ws::Close>(&cmd)) {
                if (s.unauthorized)
                    s.valid &= s.rejected == std::vector<std::uint64_t>{1};
                s.closed.push_back(close->id);
            } else
                s.valid = false;
        }
    };
    auth::Harness h;
    std::function<void(ws::Event)> sink;
    std::function<void(std::uint64_t)> ended;
    std::function<void()> wake;
    std::optional<std::int64_t> deadline;
    es::Now now{0, 1000};
    std::vector<std::uint64_t> opened, closed, rejected;
    std::vector<std::string> creates, registered;
    bool valid = true, unauthorized = false;
    int delivered = 0, checked = 0;
    std::unique_ptr<TwitchDriver> driver;

    Script() {
        auto grant = auth::broadcaster_u100;
        grant.scopes = scopes;
        h.stored_application();
        h.start_healthy(twitch::Slot::broadcaster, grant);
        h.auth->start();
        auth::settle(h);
        if (!h.auth->lease_current(role, 1))
            throw std::runtime_error("fixture grant");
        ProviderIO io{[this](auto receive) {
                          sink = std::move(receive);
                          return std::make_unique<Socket>(*this);
                      },
                      *this, [this] { return now; },
                      [this](auto at, auto task) {
                          deadline = at;
                          wake = std::move(task);
                      }};
        BroadcasterGrant port{[this](auto required) {
                                  registered = required.values;
                                  h.auth->register_required_scopes(role, "EventSub", required);
                              },
                              [this](const auto &required) -> twitch::Outcome<TwitchLease> {
                                  valid &= required.values == scopes;
                                  auto result = h.auth->acquire_user_token(role, required);
                                  if (auto refusal = std::get_if<twitch::Refusal>(&result))
                                      return *refusal;
                                  return TwitchLease{
                                      std::get<twitch::TokenLease>(std::move(result)),
                                      h.auth->guidance(auth::context()).client_id.value()};
                              },
                              [this](auto g) {
                                  ++checked;
                                  return h.auth->lease_current(role, g);
                              },
                              [this](auto g) {
                                  rejected.push_back(g);
                                  h.auth->report_rejected(role, g);
                              },
                              [this](auto cb) { ended = std::move(cb); },
                              [this] { return h.auth->report(role); }};
        TwitchBinding binding{{twitch_intake::scope("I", "u-100"), {1, 2, 1, "live"}, "eventsub"},
                              false,
                              "R",
                              "context"};
        driver = std::make_unique<TwitchDriver>(std::move(io), std::move(port), binding,
                                                [this](auto, auto, auto) { ++delivered; });
        driver->start();
        send(ws::Opened{1});
    }
    void send(ws::Event event) {
        if (sink)
            sink(std::move(event));
    }
    void welcome() {
        send(ws::Text{
            1,
            R"({"metadata":{"message_type":"session_welcome"},"payload":{"session":{"id":"room","keepalive_timeout_seconds":10}}})"});
    }
    void advance(std::int64_t t) {
        now = {t, 1000 + t};
        if (deadline && *deadline <= t && wake)
            std::exchange(wake, {})();
    }
    std::variant<twitch::HttpResponse, twitch::TransportFailure>
    exchange(const twitch::HttpRequest &r) override {
        auto report = driver->report();
        auto p = std::get_if<TwitchReport>(&report);
        valid &= p && p->connector.connection == ConnectorConnection::connecting;
        bool client = false, bearer = false;
        for (const auto &[k, v] : r.headers) {
            client |= k == "Client-Id" && v == auth::broadcaster_u100.client_id;
            bearer |= k == "Authorization" && v == "Bearer " + auth::broadcaster_u100.access;
        }
        valid &= client && bearer && r.method == "POST" &&
                 r.url == "https://api.twitch.tv/helix/eventsub/subscriptions";
        for (const auto &t : types) {
            if (r.form_body !=
                R"({"type":")" + t +
                    R"(","version":"1","condition":{"broadcaster_user_id":"u-100"},"transport":{"method":"websocket","session_id":"room"}})")
                continue;
            creates.push_back(t);
            if (unauthorized)
                return twitch::HttpResponse{401, {}, "{}"};
            return twitch::HttpResponse{
                202,
                {},
                R"({"data":[{"type":")" + t +
                    R"(","version":"1","status":"enabled","transport":{"session_id":"room"}}]})"};
        }
        valid = false;
        return twitch::TransportFailure::not_sent;
    }
};
} // namespace api009a4
