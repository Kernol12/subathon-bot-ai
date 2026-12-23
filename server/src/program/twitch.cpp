// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"
#ifdef SUBATHON_TWITCH_OBSERVER
#include "twitch_observer.hpp"
#endif
#include <QPointer>
#include <QScopeGuard>
#include <sodium.h>
#include <subathon/server/twitch_intake_profile.hpp>

namespace subathon::server::program {
namespace es = twitch_eventsub_session;
namespace ws = websocket_client;
namespace {
const twitch::ScopeSet required{{"bits:read", "channel:read:subscriptions"}};
void wipe(std::string &s) { sodium_memzero(s.data(), s.size()); }
} // namespace

struct TwitchDriver::State : QObject {
    ProviderIO io;
    BroadcasterGrant grant;
    TwitchBinding binding;
    Delivery deliver;
    es::Session session;
    std::unique_ptr<ws::Port> socket;
    std::optional<std::uint64_t> generation;
    const std::string user;
#ifdef SUBATHON_TWITCH_OBSERVER
    TwitchObserver *observer = TwitchObserver::current();

    es::CreateOutcome noToken(const es::Create &effect) {
        if (observer)
            observer->subscription(effect, nullptr);
        return es::CreateOutcome::no_token;
    }
#endif

    State(ProviderIO i, BroadcasterGrant g, TwitchBinding b, Delivery d)
        : io(std::move(i)), grant(std::move(g)), binding(std::move(b)), deliver(std::move(d)),
          user(binding.active.scope.account.toStdString()) {}

    es::CreateOutcome create(const es::Create &effect) {
        auto result = grant.acquire(required);
        auto lease = std::get_if<TwitchLease>(&result);
        if (!lease || !generation || lease->token.generation != generation ||
            lease->token.user_id != user || !grant.current(*generation))
#ifdef SUBATHON_TWITCH_OBSERVER
            return noToken(effect);
#else
            return es::CreateOutcome::no_token;
#endif
        auto request = es::create_request(effect.type, user, effect.session_id);
        auto erase = qScopeGuard([&] {
            for (auto &header : request.headers)
                wipe(header.second);
            wipe(request.form_body);
        });
        request.headers.emplace_back("Client-Id", lease->client_id);
        auto &value = request.headers.emplace_back("Authorization", "Bearer ").second;
        auto token = lease->token.access_token.bytes();
        value.append(reinterpret_cast<const char *>(token.data()), token.size());
        auto reply = io.http.exchange(request);
        wipe(value);
        auto cleanup = qScopeGuard([&] {
            if (auto http = std::get_if<twitch::HttpResponse>(&reply)) {
                wipe(http->body);
                for (auto &header : http->headers)
                    wipe(header.second);
            }
        });
#ifdef SUBATHON_TWITCH_OBSERVER
        if (observer)
            observer->subscription(effect, &reply);
#endif
        return es::classify_create(reply, effect.type, effect.session_id);
    }

#ifdef SUBATHON_TWITCH_OBSERVER
    void advance(es::Input input, bool failed = false) {
        auto now = io.now();
        auto effects = session.advance(input, now);
        if (observer)
            observer->advance(input, effects, failed);
        for (auto &effect : effects) {
#else
    void advance(es::Input input) {
        auto now = io.now();
        for (auto &effect : session.advance(input, now)) {
#endif
            if (auto open = std::get_if<es::Open>(&effect))
                socket->execute(ws::Open{open->connection, std::move(open->url)});
            else if (auto close = std::get_if<es::Close>(&effect))
                socket->execute(ws::Close{close->connection});
            else if (auto rejection = std::get_if<es::ReportRejected>(&effect))
                grant.reject(rejection->token_generation);
            else if (auto command = std::get_if<es::Create>(&effect)) {
                auto outcome = create(*command);
                advance(es::CreateReply{command->connection, command->type, outcome});
                // Losing this connection retires the rest of the welcome's effects.
                if (outcome != es::CreateOutcome::enabled) {
                    if (outcome == es::CreateOutcome::no_token)
                        generation.reset();
                    break;
                }
            } else if (auto frame = std::get_if<es::Deliver>(&effect);
                       frame && now.utc_ms && generation && grant.current(*generation)) {
                core::ReceiptArrival arrival{*now.utc_ms,
                                             "eventsub-" + std::to_string(frame->connection),
                                             binding.configuration, binding.modifier_context};
                auto value = twitch_eventsub::normalize(frame->frame, {user}, arrival);
#ifdef SUBATHON_TWITCH_OBSERVER
                if (observer)
                    observer->notification(*frame, user, &value, true);
#endif
                if (auto event = std::get_if<twitch_eventsub::Event>(&value))
                    deliver(binding.active, twitch_intake::to_item(*event), std::move(arrival));
            }
#ifdef SUBATHON_TWITCH_OBSERVER
            else if (frame && observer)
                observer->notification(*frame, user, nullptr, now.utc_ms.has_value());
#endif
        }
#ifdef SUBATHON_TWITCH_OBSERVER
        if (observer)
            observer->state(session);
#endif
        io.schedule(session.next_deadline_ms(), [self = QPointer(this)] {
            if (self && self->generation)
                self->advance(es::Tick{});
        });
    }
};
TwitchDriver::TwitchDriver(ProviderIO io, BroadcasterGrant grant, TwitchBinding binding,
                           Delivery deliver)
    : state_(std::make_unique<State>(std::move(io), std::move(grant), std::move(binding),
                                     std::move(deliver))) {}
TwitchDriver::~TwitchDriver() { stop(); }
void TwitchDriver::start() {
    auto &s = *state_;
    if (s.generation)
        return;
    s.grant.register_scopes(required);
    auto result = s.grant.acquire(required);
    auto lease = std::get_if<TwitchLease>(&result);
    if (!lease || lease->token.user_id != s.user || !s.grant.current(lease->token.generation))
        return;
    auto self = QPointer(&s);
    if (!s.socket)
        s.socket = s.io.socket([this, self](auto event) {
            if (self)
                on_event(std::move(event));
        });
    if (!s.socket)
        return;
    s.grant.observe_end([self](auto generation) {
        if (self && self->generation == generation) {
            self->generation.reset();
            self->advance(es::TokenEnded{generation});
        }
    });
    s.generation = lease->token.generation;
    s.advance(es::Start{s.user, *s.generation, s.binding.resumed});
}
void TwitchDriver::on_event(ws::Event e) {
    if (!state_->generation)
        return;
    std::visit(
        [&](auto &v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, ws::Opened>)
                state_->advance(es::Opened{v.id});
            else if constexpr (std::is_same_v<T, ws::Text>)
                state_->advance(es::Text{v.id, v.frame});
#ifdef SUBATHON_TWITCH_OBSERVER
            else if constexpr (std::is_same_v<T, ws::Failed>)
                state_->advance(es::Closed{v.id, v.end.close_code}, true);
#endif
            else if constexpr (std::is_same_v<T, ws::Closed> || std::is_same_v<T, ws::Failed>)
                state_->advance(es::Closed{v.id, v.end.close_code});
            else if constexpr (std::is_same_v<T, ws::Binary>)
                state_->advance(es::Text{v.id, {}});
        },
        e);
}
void TwitchDriver::tick() {
    if (state_->generation)
        state_->advance(es::Tick{});
}
void TwitchDriver::stop() {
    if (state_->socket) {
        state_->generation.reset();
        state_->advance(es::Stop{});
        state_->grant.observe_end({});
        state_->socket.reset();
    }
}
std::variant<Inert, TwitchReport> TwitchDriver::report() const {
    auto &s = *state_;
    return TwitchReport{s.session.report(s.grant.report()),
                        s.session.gaps(),
                        s.session.dropped_gaps(),
                        s.generation,
                        {}};
}
} // namespace subathon::server::program
