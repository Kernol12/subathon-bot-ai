// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
#include "streamelements_observer.hpp"
#endif
#include <QPointer>
#include <QScopeGuard>
#include <sodium.h>

namespace subathon::server::program {
namespace a = streamelements_astro_session;
namespace ws = websocket_client;
namespace se = streamelements_intake;
struct AstroDriver::State : QObject {
    ProviderIO io;
    se::DeliveryContext context;
    bool resumed;
    decltype(IntakePolicy::with_jwt) jwt;
    Delivery deliver;
    a::Session session;
    std::unique_ptr<ws::Port> socket;
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
    StreamElementsObserver *observer = StreamElementsObserver::current();
#endif
    AstroReport last{};
    std::uint64_t socketGeneration{};
    State(ProviderIO i, se::DeliveryContext c, bool r, decltype(jwt) j, Delivery d)
        : io(std::move(i)), context(std::move(c)), resumed(r), jwt(std::move(j)),
          deliver(std::move(d)) {}

    void advance(a::Input input) {
        auto now = io.now();
        auto self = QPointer(this);
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
        auto effects = session.advance(input, {now.elapsed_ms, now.utc_ms});
        if (observer)
            observer->advance(input, session, effects, now.utc_ms);
        for (auto &effect : effects) {
#else
        for (auto &effect : session.advance(input, {now.elapsed_ms, now.utc_ms})) {
#endif
            if (auto open = std::get_if<a::Open>(&effect)) {
                ws::Command cmd = ws::Open{open->connection, a::connect_url(*open)};
                auto erase = qScopeGuard([&] {
                    auto &url = std::get<ws::Open>(cmd).url;
                    sodium_memzero(url.data(), url.size());
                    if (open->reconnect_token)
                        sodium_memzero(open->reconnect_token->data(),
                                       open->reconnect_token->size());
                });
                socket->execute(cmd);
            } else if (auto close = std::get_if<a::Close>(&effect))
                socket->execute(ws::Close{close->connection});
            else if (auto ping = std::get_if<a::Ping>(&effect))
                socket->execute(ws::Ping{ping->connection});
            else if (auto subscribe = std::get_if<a::Subscribe>(&effect)) {
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
                bool used = false;
#endif
                jwt([&](auto bytes) {
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
                    used = true;
#endif
                    ws::Command cmd =
                        ws::Send{subscribe->connection,
                                 a::subscribe_frame(*subscribe, std::as_bytes(bytes))};
                    auto &text = std::get<ws::Send>(cmd).text;
                    auto erase = qScopeGuard([&] { sodium_memzero(text.data(), text.size()); });
                    socket->execute(cmd);
                });
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
                if (observer)
                    observer->subscribe(*subscribe, used);
#endif
            } else if (auto frame = std::get_if<a::Deliver>(&effect)) {
                if (!now.utc_ms) {
                    last.admission = StorageError::invalid_work;
                    continue;
                }
                auto &scope = context.source.scope;
                auto copy = context;
                copy.arrival.server_timestamp_utc_ms = *now.utc_ms;
                copy.arrival.connection_ref = "astro-" + std::to_string(frame->connection);
                last.terminal.reset();
                last.admission =
                    deliver(std::move(copy), frame->frame, frame->connection,
                            {scope.account.toStdString(), frame->connection,
                             scope.installation.toStdString(), scope.stream.toStdString()},
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
                            session.journal(),
                            [self, call = observer ? observer->arrival() : nullptr](auto outcome) {
                                if (self && self->observer)
                                    self->observer->complete(call, outcome);
#else
                            session.journal(), [self](auto outcome) {
#endif
                                if (self) {
                                    self->last.terminal = std::move(outcome);
                                    ++self->last.completions;
                                }
                            });
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
                if (observer)
                    observer->admission(*last.admission);
#endif
            }
        }
#ifdef SUBATHON_STREAMELEMENTS_OBSERVER
        if (observer)
            observer->state(session, bool(jwt));
#endif
        io.schedule(session.next_deadline_ms(), [self, generation = socketGeneration] {
            if (self && self->socket && self->socketGeneration == generation)
                self->advance(a::Tick{});
        });
    }
};
AstroDriver::AstroDriver(ProviderIO io, se::DeliveryContext c, bool resumed,
                         decltype(IntakePolicy::with_jwt) jwt, Delivery d)
    : state_(std::make_unique<State>(std::move(io), std::move(c), resumed, std::move(jwt),
                                     std::move(d))) {}
AstroDriver::~AstroDriver() { stop(); }
void AstroDriver::start() {
    auto &s = *state_;
    if (s.socket || !s.jwt)
        return;
    auto generation = ++s.socketGeneration;
    s.socket = s.io.socket([this, self = QPointer(&s), generation](auto event) {
        if (self && generation == self->socketGeneration)
            on_event(std::move(event));
    });
    if (s.socket)
        s.advance(a::Start{s.context.source.scope.account.toStdString(), s.resumed});
}
void AstroDriver::on_event(ws::Event event) {
    if (!state_->socket)
        return;
    std::visit(
        [&](auto &v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, ws::Opened>)
                state_->advance(a::Opened{v.id});
            else if constexpr (std::is_same_v<T, ws::Text>)
                state_->advance(a::Text{v.id, v.frame});
            else if constexpr (std::is_same_v<T, ws::Pong>)
                state_->advance(a::PongFrame{v.id});
            else if constexpr (std::is_same_v<T, ws::Binary>)
                state_->advance(a::Binary{v.id});
            else {
                using End = std::conditional_t<std::is_same_v<T, ws::Closed>, a::Closed, a::Failed>;
                state_->advance(End{v.id, v.end.close_code, v.end.http_status, v.end.retry_after});
            }
        },
        event);
}
void AstroDriver::tick() {
    if (state_->socket)
        state_->advance(a::Tick{});
}
void AstroDriver::stop() {
    if (state_->socket) {
        state_->advance(a::Stop{});
        state_->socket.reset();
    }
}
std::variant<Inert, AstroReport> AstroDriver::report() const {
    using Gap = streamelements_astro::Gap;
    auto &s = state_->session;
    auto report = state_->last;
    report.connector = s.report({bool(state_->jwt)});
    report.gaps = s.gaps();
    report.dropped = s.dropped_gaps();
    report.retired = s.item_gaps(Gap::retired_delivery);
    report.refusal = s.refusal();
    for (auto reason : {Gap::missing_tip_identity, Gap::missing_transaction, Gap::invalid_amount,
                        Gap::invalid_currency, Gap::retired_delivery, Gap::reconnect_interruption,
                        Gap::unclassifiable_text})
        report.item_gaps += s.item_gaps(reason);
    return report;
}
const std::string &AstroDriver::reported_channel() const {
    return state_->session.reported_channel();
}
} // namespace subathon::server::program
