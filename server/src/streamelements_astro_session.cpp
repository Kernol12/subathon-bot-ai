// SPDX-License-Identifier: GPL-3.0-or-later
// STREAMELEMENTS-004 (#374): the Astro session state machine, the subscribe frame and the
// connection URL. The rules are in streamelements_astro_session.hpp; each is an examples row.
// Subscription, acknowledgement, handoff and retired-delivery decisions go through the merged
// #369 seam streamelements_astro::advance, with connection ids as its generations.
#include <algorithm>
#include <subathon/server/streamelements_astro_session.hpp>

#include "exchange_rate_api_json.hpp"
#include "streamelements_check_frame.hpp"

namespace subathon::server::streamelements_astro_session {
namespace {
namespace wire = exchange_rate_api::detail;
namespace astro = streamelements_astro;
using astro::TransportEvent;
using astro::TransportStatus;

// The members of one strict JSON object of at most 256 KiB, or nothing.
std::optional<wire::JsonFields> object_members(std::string_view json) {
    if (json.size() > wire::body_limit)
        return std::nullopt;
    try {
        return wire::ReplyJson{json}.read_members();
    } catch (const exchange_rate_api::FailureKind &) {
        return std::nullopt;
    }
}

const wire::JsonField *member(const wire::JsonFields &fields, std::string_view key,
                              wire::JsonKind kind) {
    const auto it = fields.find(key);
    return it != fields.end() && it->second.kind == kind ? &it->second : nullptr;
}

std::optional<wire::JsonFields> object_member(const wire::JsonFields &fields,
                                              std::string_view key) {
    const auto *field = member(fields, key, wire::JsonKind::object);
    return field ? object_members(field->token) : std::nullopt;
}

// A string member's decoded text, or empty when absent or not a string.
std::string string_member(const wire::JsonFields &fields, std::string_view key) {
    const auto *field = member(fields, key, wire::JsonKind::string);
    return field ? field->text : std::string{};
}

// The refusal table of EXAMPLES.md; an error that is not a string arrives here as "".
Refusal classify(std::string_view error) {
    if (error == "err_unauthorized")
        return Refusal::unauthorized;
    if (error == "err_bad_request")
        return Refusal::bad_request;
    if (error == "invalid_message_type")
        return Refusal::message_type;
    if (error == "err_internal_error")
        return Refusal::internal;
    if (error == "err_deadline_exceeded")
        return Refusal::deadline;
    if (error == "rate_limit_exceeded")
        return Refusal::rate_limit;
    return Refusal::other;
}

bool control(const std::optional<wire::JsonFields> &frame) {
    if (!frame)
        return false;
    const auto type = string_member(*frame, "type");
    return type == "welcome" || type == "response" || type == "reconnect";
}

// D4: only a non-negative integer of seconds counts, capped at max_retry_after_ms.
std::optional<std::int64_t> retry_after_ms(const std::optional<std::string> &value) {
    if (!value || value->empty() || !std::ranges::all_of(*value, wire::digit))
        return std::nullopt;
    std::int64_t seconds = 0;
    for (const char c : *value) {
        seconds = seconds * 10 + (c - '0');
        if (seconds * 1000 >= max_retry_after_ms)
            return max_retry_after_ms;
    }
    return seconds * 1000;
}

// A JSON string literal with the mandatory escapes.
void append_json_string(std::string &out, std::string_view text) {
    constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (byte < 0x20) {
            out += "\\u00";
            out += hex[byte >> 4];
            out += hex[byte & 0xf];
        } else {
            out += c;
        }
    }
    out += '"';
}
} // namespace

void Session::Counter::record(astro::Gap gap) { ++counts.at(static_cast<std::size_t>(gap)); }

std::vector<Effect> Session::advance(const Input &input, const Now &now) {
    const auto find = [this](std::uint64_t id) -> Link * {
        if (current_ && current_->id == id)
            return &*current_;
        if (handoff_ && handoff_->id == id)
            return &*handoff_;
        return nullptr;
    };

    if (const auto *start = std::get_if<Start>(&input)) {
        if (current_ || retry_at_ms_)
            return {};
        if (start->configured_room.empty()) {
            room_missing_ = true;
            return {};
        }
        room_missing_ = false;
        refusal_.reset();
        reported_channel_.clear();
        started_ = true;
        resumed_ = start->resumed;
        transport_.configured_room = start->configured_room;
        transport_.canonical_room = start->configured_room;
        current_ = Link{++last_connection_, false, false, std::nullopt, std::nullopt, std::nullopt};
        return {Open{current_->id, std::nullopt}};
    }
    if (const auto *opened = std::get_if<Opened>(&input)) {
        if (auto *link = find(opened->connection); link && !link->opened) {
            link->opened = true;
            link->deadline_ms = now.elapsed_ms + welcome_deadline_ms;
            link->ping_ms = now.elapsed_ms + ping_interval_ms;
        }
        return {};
    }
    if (const auto *text = std::get_if<Text>(&input)) {
        if (auto *link = find(text->connection))
            return receive(*link, text->frame, now);
        // A connection no longer open: only a delivery counts, as a retired one (#369).
        if (!control(object_members(text->frame)))
            (void)astro::advance(transport_, {TransportEvent::delivery, text->connection},
                                 journal_);
        return {};
    }
    if (std::holds_alternative<Binary>(input))
        return {};
    if (const auto *ping = std::get_if<PingFrame>(&input)) {
        if (find(ping->connection))
            return {Pong{ping->connection, ping->payload}};
        return {};
    }
    if (const auto *pong = std::get_if<PongFrame>(&input)) {
        if (current_ && current_->id == pong->connection)
            current_->pong_ms.reset();
        return {};
    }
    if (const auto *closed = std::get_if<Closed>(&input))
        return end(closed->connection, closed->close_code, closed->retry_after, now);
    if (const auto *failed = std::get_if<Failed>(&input))
        return end(failed->connection, failed->close_code, failed->retry_after, now);
    if (std::holds_alternative<Tick>(input))
        return tick(now);

    // Stop: Close all, idle, no gap. The seam's subscription ends without an interruption.
    std::vector<Effect> effects;
    if (current_)
        effects.push_back(Close{current_->id});
    if (handoff_)
        effects.push_back(Close{handoff_->id});
    transport_.generation_floor = std::max(transport_.generation_floor, last_connection_);
    transport_.active_generation.reset();
    transport_.replacement_generation.reset();
    transport_.pending_nonce.reset();
    transport_.pending_generation.reset();
    transport_.tips_read = false;
    current_.reset();
    handoff_.reset();
    retry_at_ms_.reset();
    refusal_.reset();
    reported_channel_.clear();
    return effects;
}

std::vector<Effect> Session::receive(Link &link, std::string_view text, const Now &now) {
    const auto frame = object_members(text);
    if (frame)
        last_contact_utc_ms_ = now.utc_ms;
    const bool on_handoff = handoff_ && handoff_->id == link.id;
    const auto type = frame ? string_member(*frame, "type") : std::string{};

    if (type == "welcome") {
        if (link.welcomed)
            return {};
        if (on_handoff) {
            if (astro::advance(transport_, {TransportEvent::replacement_welcome, link.id}, journal_)
                    .status != TransportStatus::acknowledged)
                return {};
            const auto old = current_->id;
            link.welcomed = true;
            link.deadline_ms.reset();
            current_ = handoff_;
            handoff_.reset();
            return {Close{old}};
        }
        auto result = astro::advance(transport_, {TransportEvent::welcome, link.id}, journal_);
        if (!result.subscribe)
            return {};
        link.welcomed = true;
        link.deadline_ms = now.elapsed_ms + ack_deadline_ms;
        return {Subscribe{link.id, std::move(result.subscribe->nonce),
                          std::move(result.subscribe->room)}};
    }
    if (type == "response") {
        if (on_handoff)
            return {};
        const auto nonce = string_member(*frame, "nonce");
        if (!frame->contains("error")) {
            const auto data = object_member(*frame, "data");
            const auto topic = data ? string_member(*data, "topic") : std::string{};
            const auto room = data ? string_member(*data, "room") : std::string{};
            const auto status =
                astro::advance(transport_,
                               {TransportEvent::subscribe_success, link.id, nonce, topic, room},
                               journal_)
                    .status;
            if (status == TransportStatus::acknowledged)
                acknowledge(now);
            else if (status == TransportStatus::source_binding_failure) {
                refusal_ = Refusal::channel_mismatch;
                if (showable_channel(room))
                    reported_channel_ = room;
                return lose(std::nullopt, std::nullopt, std::nullopt, After::idle, std::nullopt,
                            now);
            }
            return {};
        }
        // Classify only errors accepted by the pending subscription.
        const auto refusal = classify(string_member(*frame, "error"));
        auto event = TransportEvent::subscribe_refused;
        if (refusal == Refusal::deadline)
            event = TransportEvent::authorization_deadline;
        else if (refusal == Refusal::rate_limit)
            event = TransportEvent::rate_limit;
        const auto status = astro::advance(transport_, {event, link.id, nonce}, journal_).status;
        if (status != TransportStatus::retryable && status != TransportStatus::subscription_failed)
            return {};
        refusal_ = refusal;
        const bool retry = !ends_attempts(refusal);
        return lose(std::nullopt, std::nullopt, std::nullopt, retry ? After::retry : After::idle,
                    std::nullopt, now);
    }
    if (type == "reconnect") {
        const auto data = object_member(*frame, "data");
        auto token = data ? string_member(*data, "reconnect_token") : std::string{};
        if (on_handoff || token.empty() ||
            astro::advance(transport_, {TransportEvent::graceful_reconnect, last_connection_ + 1},
                           journal_)
                    .status != TransportStatus::acknowledged)
            return {};
        handoff_ = Link{++last_connection_, false, false, std::nullopt, std::nullopt, std::nullopt};
        return {Open{handoff_->id, std::move(token)}};
    }
    // Every other frame, readable or not: the seam decides current or retired delivery.
    if (astro::advance(transport_, {TransportEvent::delivery, link.id}, journal_).status ==
        TransportStatus::current_delivery)
        return {Deliver{link.id, std::string(text)}};
    return {};
}

CheckAnswer read_check_frame(std::string_view text, std::uint64_t connection,
                             const std::string &pending) {
    const auto frame = object_members(text);
    const auto type = frame ? string_member(*frame, "type") : std::string{};
    if (type.empty())
        return {CheckFrame::invalid};
    if (type == "welcome")
        return {CheckFrame::welcome};
    if (type != "response" || pending.empty())
        return {};
    const auto nonce = string_member(*frame, "nonce");
    if (nonce.empty())
        return {CheckFrame::invalid};
    if (nonce != pending)
        return {};
    if (frame->contains("error"))
        return {classify(string_member(*frame, "error")) == Refusal::unauthorized
                    ? CheckFrame::refused
                    : CheckFrame::invalid};
    const auto data = object_member(*frame, "data");
    if (!data || string_member(*data, "topic") != "channel.tips")
        return {CheckFrame::invalid};
    const auto room = string_member(*data, "room");
    if (room.empty())
        return {!data->contains("room") || member(*data, "room", wire::JsonKind::string)
                    ? CheckFrame::missing_channel
                    : CheckFrame::invalid};
    // The seam of the live session decides, on a state of this one answer.
    struct NoGaps final : astro::CoverageJournal {
        void record(astro::Gap) override {}
    } journal;
    astro::TransportState state;
    state.pending_generation = connection;
    state.pending_nonce = pending;
    const auto result = astro::advance(
        state, {TransportEvent::subscribe_success, connection, nonce, "channel.tips", room},
        journal);
    if (result.status != TransportStatus::acknowledged)
        return {CheckFrame::invalid};
    return {CheckFrame::accepted, room};
}

std::vector<Effect> Session::end(std::uint64_t connection, std::optional<std::uint16_t> close_code,
                                 const std::optional<std::string> &retry_after, const Now &now) {
    if (current_ && current_->id == connection)
        return lose(handoff_ ? GapReason::handoff_lost : GapReason::closed, close_code, connection,
                    After::retry, retry_after_ms(retry_after), now);
    if (handoff_ && handoff_->id == connection)
        return lose(GapReason::reconnect_rejected, std::nullopt, connection, After::retry,
                    retry_after_ms(retry_after), now);
    return {};
}

std::vector<Effect> Session::tick(const Now &now) {
    const auto due = [&now](const std::optional<std::int64_t> &deadline) {
        return deadline && now.elapsed_ms >= *deadline;
    };
    if (current_ && due(current_->deadline_ms)) {
        // Before the acknowledgement: the welcome or the ack deadline.
        if (current_->welcomed && transport_.pending_nonce) {
            const std::string nonce = *transport_.pending_nonce;
            (void)astro::advance(transport_,
                                 {TransportEvent::acknowledgement_timeout, current_->id, nonce},
                                 journal_);
        }
        return lose(GapReason::deadline, std::nullopt, std::nullopt, After::retry, std::nullopt,
                    now);
    }
    if (current_ && due(current_->pong_ms))
        return lose(GapReason::deadline, std::nullopt, std::nullopt, After::retry, std::nullopt,
                    now);
    if (handoff_ && due(handoff_->deadline_ms))
        return lose(GapReason::reconnect_rejected, std::nullopt, std::nullopt, After::retry,
                    std::nullopt, now);
    if (current_ && due(current_->ping_ms)) {
        current_->ping_ms = now.elapsed_ms + ping_interval_ms;
        current_->pong_ms = now.elapsed_ms + pong_deadline_ms;
        return {Ping{current_->id}};
    }
    if (!current_ && due(retry_at_ms_)) {
        retry_at_ms_.reset();
        refusal_.reset();
        reported_channel_.clear();
        current_ = Link{++last_connection_, false, false, std::nullopt, std::nullopt, std::nullopt};
        return {Open{current_->id, std::nullopt}};
    }
    return {};
}

// Close every open connection except the one the port reported ended. Only the loss of the
// acknowledged connection records a gap (369.8). Then retry or go idle.
std::vector<Effect> Session::lose(std::optional<GapReason> reason,
                                  std::optional<std::uint16_t> close_code,
                                  std::optional<std::uint64_t> ended, After after,
                                  std::optional<std::int64_t> retry_after, const Now &now) {
    std::vector<Effect> effects;
    if (current_ && current_->id != ended)
        effects.push_back(Close{current_->id});
    if (handoff_ && handoff_->id != ended)
        effects.push_back(Close{handoff_->id});
    if (reason && acknowledged()) {
        add_gap({*reason, *reason == GapReason::closed ? close_code : std::nullopt,
                 last_contact_utc_ms_, true, std::nullopt});
        (void)astro::advance(transport_, {TransportEvent::unexpected_disconnect, current_->id},
                             journal_);
    }
    current_.reset();
    handoff_.reset();
    if (after == After::retry) {
        retry_at_ms_ = now.elapsed_ms + std::max(backoff_ms_, retry_after.value_or(0));
        backoff_ms_ = std::min(backoff_ms_ * 2, max_backoff_ms);
    } else {
        retry_at_ms_.reset();
    }
    return effects;
}

bool Session::acknowledged() const {
    return current_ && transport_.tips_read && transport_.active_generation == current_->id;
}

// The current connection's subscription is acknowledged (Q5: validated in this run).
void Session::acknowledge(const Now &now) {
    current_->deadline_ms.reset();
    validated_ = true;
    backoff_ms_ = first_backoff_ms;
    if (!gaps_.empty() && gaps_.back().open) {
        gaps_.back().open = false;
        gaps_.back().end_utc_ms = now.utc_ms;
    }
    if (!baseline_) {
        baseline_ = true;
        if (resumed_)
            add_gap({GapReason::restart, std::nullopt, std::nullopt, false, now.utc_ms});
    }
}

void Session::add_gap(GapRecord record) {
    if (gaps_.size() == gap_limit) {
        gaps_.erase(gaps_.begin());
        ++dropped_gaps_;
    }
    gaps_.push_back(std::move(record));
}

std::optional<std::int64_t> Session::next_deadline_ms() const {
    std::optional<std::int64_t> earliest;
    const auto consider = [&earliest](const std::optional<std::int64_t> &deadline) {
        if (deadline && (!earliest || *deadline < *earliest))
            earliest = deadline;
    };
    if (current_) {
        consider(current_->deadline_ms);
        consider(current_->ping_ms);
        consider(current_->pong_ms);
    }
    if (handoff_)
        consider(handoff_->deadline_ms);
    consider(retry_at_ms_);
    return earliest;
}

ConnectorReport Session::report(const SetupFacts &facts) const {
    ConnectorReport report;
    if (!facts.credential_present || room_missing_)
        report.installation = ConnectorInstallation::missing;
    else if (validated_)
        report.installation = ConnectorInstallation::validated;
    if (!started_)
        report.connection = ConnectorConnection::unknown;
    else if (acknowledged())
        report.connection = ConnectorConnection::connected;
    else if (current_)
        report.connection = ConnectorConnection::connecting;
    else
        report.connection = ConnectorConnection::disconnected;
    if (!baseline_)
        report.gap = ConnectorGap::unknown;
    else if (gaps_.empty() && dropped_gaps_ == 0 &&
             std::ranges::all_of(journal_.counts, [](std::uint64_t count) { return count == 0; }))
        report.gap = ConnectorGap::none;
    else
        report.gap = ConnectorGap::unrecoverable;
    return report;
}

const std::vector<GapRecord> &Session::gaps() const { return gaps_; }

std::uint64_t Session::dropped_gaps() const { return dropped_gaps_; }

std::uint64_t Session::item_gaps(astro::Gap gap) const {
    return journal_.counts.at(static_cast<std::size_t>(gap));
}

astro::CoverageJournal &Session::journal() { return journal_; }

std::string subscribe_frame(const Subscribe &subscribe, std::span<const std::byte> jwt) {
    std::string frame;
    // An escape takes at most six bytes. No growth leaves a copy of the token behind.
    frame.reserve(128 + 6 * (subscribe.nonce.size() + jwt.size()));
    frame = R"({"type":"subscribe","nonce":)";
    append_json_string(frame, subscribe.nonce);
    frame += R"(,"data":{"topic":"channel.tips","token":)";
    append_json_string(frame, {reinterpret_cast<const char *>(jwt.data()), jwt.size()});
    frame += R"(,"token_type":"jwt"}})";
    return frame;
}

std::string connect_url(const Open &open) {
    std::string url(endpoint);
    if (!open.reconnect_token)
        return url;
    constexpr char hex[] = "0123456789ABCDEF";
    url += "?reconnect_token=";
    for (const char c : *open.reconnect_token) {
        const auto byte = static_cast<unsigned char>(c);
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' ||
                                c == '~';
        if (unreserved) {
            url += c;
        } else {
            url += '%';
            url += hex[byte >> 4];
            url += hex[byte & 0xf];
        }
    }
    return url;
}
} // namespace subathon::server::streamelements_astro_session
