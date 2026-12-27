// SPDX-License-Identifier: GPL-3.0-or-later
#include "streamelements_check.hpp"

#include "../streamelements_check_frame.hpp"
#include "public_reply.hpp"
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QScopeGuard>
#include <QTimer>
#include <algorithm>
#include <climits>
#include <sodium.h>
#include <subathon/server/streamelements_astro_session.hpp>

namespace subathon::server::program::streamelements_check {
namespace {
namespace ws = websocket_client;
namespace a = streamelements_astro_session;

std::string fresh_hex() {
    std::array<unsigned char, 16> bytes;
    randombytes_buf(bytes.data(), bytes.size());
    return QByteArray(reinterpret_cast<const char *>(bytes.data()), bytes.size())
        .toHex()
        .toStdString();
}
std::string_view view(std::span<const unsigned char> bytes) {
    return {reinterpret_cast<const char *>(bytes.data()), bytes.size()};
}
std::string_view token(const CheckRequest &request) {
    return view(std::span(request.entry.token).first(request.entry.token_size));
}
// The alphabet of a::showable_channel, with the 256 bytes of §6. No ID may contain the token.
bool usable(std::string_view channel, std::string_view token) {
    return channel.size() <= 256 &&
           std::ranges::all_of(channel,
                               [](const char &c) { return a::showable_channel({&c, 1}); }) &&
           channel.find(token) == std::string_view::npos;
}
api_negotiation::Reply reply(const QJsonObject &body) {
    return {200,
            {public_reply::no_store, public_reply::json, public_reply::nosniff},
            QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString()};
}
} // namespace

IO make_io(decltype(IO::socket) socket, decltype(IO::ready) ready) {
    QElapsedTimer elapsed;
    elapsed.start();
    const auto timer = std::make_shared<QTimer>();
    timer->setSingleShot(true);
    timer->setTimerType(Qt::PreciseTimer);
    return {std::move(socket), [elapsed] { return elapsed.elapsed(); },
            [elapsed, timer](std::optional<std::int64_t> at, std::function<void()> wake) {
                timer->stop();
                timer->disconnect();
                if (!at)
                    return;
                QObject::connect(timer.get(), &QTimer::timeout, timer.get(), std::move(wake));
                timer->start(std::chrono::milliseconds(
                    std::clamp<qint64>(*at - elapsed.elapsed(), 0, INT_MAX)));
            },
            std::move(ready)};
}

api_negotiation::Reply result(std::string_view state, std::optional<std::uint64_t> revision) {
    QJsonObject body{{"state", QString::fromLatin1(state)}};
    if (revision)
        body["revision"] = QString::number(*revision);
    return reply(body);
}

struct Checker::Slot {
    twitch::SessionBinding session;
    std::string id;
    std::int64_t began{};
    bool started{};
    std::optional<std::string> current;    // the channel in force at the beginning
    std::uint64_t revision{};              // then too
    std::unique_ptr<CheckRequest> request; // the token, until the check ends or its save is taken
    std::uint64_t connection{};
    std::unique_ptr<ws::Port> port{};
    Phase phase = Phase::opening;
    std::int64_t deadline{};
    std::string nonce{};
    std::string_view state = "pending";
    std::string channel{};
    std::optional<api_negotiation::Reply> result{}; // of the storing unit
};

Checker::Checker(IO io) : io_(std::move(io)) {}
Checker::~Checker() { stop(); }

bool Checker::ready() const { return !stopped_ && io_.ready && io_.ready(); }

bool Checker::busy() {
    expire();
    return slot_ && slot_->phase != Phase::ended;
}

api_negotiation::Reply Checker::begin(twitch::SessionBinding session,
                                      std::unique_ptr<CheckRequest> request, bool started,
                                      std::optional<std::string> current, std::uint64_t revision) {
    forget();
    const auto connection = ++connections_;
    slot_ =
        std::make_unique<Slot>(Slot{std::move(session), fresh_hex(), io_.now(), started,
                                    std::move(current), revision, std::move(request), connection});
    auto undo = qScopeGuard([this] { forget(); }); // without memory
    slot_->port = io_.socket([self = QPointer(this), connection](ws::Event event) {
        // This function owns the frame, which can repeat the token.
        const auto wipe = qScopeGuard([&event] {
            if (auto *text = std::get_if<ws::Text>(&event))
                sodium_memzero(text->frame.data(), text->frame.size());
        });
        if (self)
            self->receive(connection, event);
    });
    auto pending = project();
    slot_->port->execute(ws::Open{connection, a::connect_url({connection, {}})});
    enter(Phase::opening, slot_->began);
    undo.dismiss();
    return pending;
}

api_negotiation::Reply Checker::answer(const twitch::SessionBinding &session,
                                       const CheckRequest &request) {
    expire();
    if (!slot_ || slot_->session != session || slot_->id != view(request.id))
        return public_reply::failure(409, "conflict");
    if (slot_->result)
        return *slot_->result;
    if (request.kind == CheckRequest::Kind::cancel && slot_->state == "pending")
        end("cancelled", slot_->phase != Phase::ended);
    return project();
}

std::unique_ptr<CheckRequest> Checker::take(const AccountSessionDigest &digest,
                                            const CheckRequest &asked) {
    if (asked.kind != CheckRequest::Kind::read || !slot_ || slot_->phase != Phase::ended ||
        slot_->session.digest != digest || slot_->id != view(asked.id) ||
        io_.now() >= slot_->began + forget_ms)
        return {};
    return std::move(slot_->request); // only a match that waits has it in this phase
}

bool Checker::began(const twitch::SessionBinding &session, const CheckRequest &asked) const {
    return slot_ && slot_->session == session && slot_->id == view(asked.id);
}

void Checker::conclude(const CheckRequest &asked,
                       const std::optional<api_negotiation::Reply> &result) {
    if (!slot_ || slot_->id != view(asked.id))
        return;
    if (!result)
        return forget();
    slot_->result = result;
}

void Checker::revoke(const AccountSessionDigest &digest) {
    if (slot_ && slot_->session.digest == digest)
        forget();
}

void Checker::stop() {
    stopped_ = true;
    forget();
}

// The port calls this from its event loop, so the slot and with it the port must stay.
void Checker::receive(std::uint64_t connection, const ws::Event &event) {
    const auto id = std::visit([](const auto &e) { return e.id; }, event);
    if (!slot_ || slot_->phase == Phase::ended || slot_->connection != connection ||
        id != connection)
        return;
    const bool open =
        !std::holds_alternative<ws::Closed>(event) && !std::holds_alternative<ws::Failed>(event);
    const auto now = io_.now();
    if (now >= slot_->deadline)
        return end("timeout", open);
    if (!open)
        return end("lost", false);
    if (std::holds_alternative<ws::Opened>(event) && slot_->phase == Phase::opening)
        return enter(Phase::welcome, now);
    const auto *text = std::get_if<ws::Text>(&event);
    if (!text)
        return;
    // Before the frame is read, so that no decoded copy of the token is made.
    const auto sent = token(*slot_->request);
    if (slot_->phase == Phase::response && sent.size() >= echo_bytes &&
        text->frame.find(sent) != std::string::npos)
        return end("invalid_reply");
    auto answer = a::read_check_frame(text->frame, connection, slot_->nonce);
    switch (answer.frame) {
    case a::CheckFrame::ignored:
        return;
    case a::CheckFrame::welcome:
        return slot_->phase == Phase::welcome ? subscribe(now) : void();
    case a::CheckFrame::refused:
        return end("refused");
    case a::CheckFrame::invalid:
        return end("invalid_reply");
    case a::CheckFrame::missing_channel:
        return end("missing_channel");
    case a::CheckFrame::accepted:
        return settle(std::move(answer.channel));
    }
}

void Checker::enter(Phase phase, std::int64_t now) {
    slot_->phase = phase;
    slot_->deadline = now + phase_ms;
    arm();
}

void Checker::subscribe(std::int64_t now) {
    slot_->nonce = fresh_hex();
    ws::Command command = ws::Send{
        slot_->connection, a::subscribe_frame({slot_->connection, slot_->nonce, {}},
                                              std::as_bytes(std::span(token(*slot_->request))))};
    auto &text = std::get<ws::Send>(command).text;
    const auto wipe = qScopeGuard([&text] { sodium_memzero(text.data(), text.size()); });
    slot_->port->execute(command);
    enter(Phase::response, now);
}

void Checker::settle(std::string channel) {
    const auto sent = token(*slot_->request);
    if (!usable(channel, sent))
        return end("invalid_reply");
    if (slot_->started && slot_->current != channel)
        return end("different_after_start");
    if (slot_->request->kind == CheckRequest::Kind::save &&
        slot_->request->entry.confirmed() == channel)
        return end("pending"); // the next read stores it
    if (slot_->current && !usable(*slot_->current, sent))
        slot_->current.reset();
    slot_->channel = std::move(channel);
    end("accepted");
}

void Checker::end(std::string_view state, bool close) {
    slot_->phase = Phase::ended;
    slot_->state = state;
    if (state != "pending")
        slot_->request.reset();
    if (close && slot_->port)
        slot_->port->execute(ws::Close{slot_->connection});
    arm();
}

void Checker::expire() {
    if (slot_ && slot_->phase != Phase::ended && io_.now() >= slot_->deadline)
        end("timeout");
    if (slot_ && io_.now() >= slot_->began + forget_ms)
        forget();
}

// Without end(), which arms the alarm once more: this also runs when memory is short.
void Checker::forget() noexcept {
    if (!slot_)
        return;
    try {
        if (slot_->phase != Phase::ended && slot_->port)
            slot_->port->execute(ws::Close{slot_->connection});
    } catch (...) { // the port ends the connection when it goes with the slot
    }
    slot_.reset(); // wipes the token
    try {
        arm();
    } catch (...) { // a late wake with no slot only retries cancellation
    }
}

void Checker::arm() {
    if (!slot_)
        return io_.schedule({}, {});
    io_.schedule(slot_->phase == Phase::ended ? slot_->began + forget_ms : slot_->deadline,
                 [self = QPointer(this)] {
                     if (!self)
                         return;
                     self->expire();
                     self->arm();
                 });
}

api_negotiation::Reply Checker::project() const {
    QJsonObject body{{"state", QString::fromLatin1(slot_->state)}};
    if (slot_->state == "pending")
        body["check_id"] = QString::fromStdString(slot_->id);
    if (slot_->state == "accepted") {
        body["channel_id"] = QString::fromStdString(slot_->channel);
        body["current_channel_id"] =
            slot_->current ? QJsonValue(QString::fromStdString(*slot_->current)) : QJsonValue();
        body["revision"] = QString::number(slot_->revision);
    }
    return reply(body);
}
} // namespace subathon::server::program::streamelements_check
