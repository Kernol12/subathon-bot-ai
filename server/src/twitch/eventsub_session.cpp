// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-005 (#341): the EventSub session state machine and the Helix create request and reply
// classifier. The rules are in twitch_eventsub_session.hpp; each is an examples row.
#include <algorithm>
#include <functional>
#include <subathon/server/twitch_eventsub_session.hpp>

#include "../exchange_rate_api_json.hpp"

namespace subathon::server::twitch_eventsub_session {
namespace {
namespace wire = exchange_rate_api::detail;

constexpr std::size_t frame_limit = 262144;
constexpr std::int64_t welcome_deadline_ms = 10000; // our own bound (D11)
constexpr std::int64_t keepalive_min_seconds = 10;  // our own bounds (D11)
constexpr std::int64_t keepalive_max_seconds = 600;
// Our own reserve on top of the keepalive time, for a frame that arrives late (D11).
constexpr std::int64_t keepalive_reserve_ms = 5000;
constexpr std::int64_t first_backoff_ms = 1000; // D12
constexpr std::int64_t max_backoff_ms = 60000;
constexpr std::size_t gap_limit = 256; // D8

constexpr std::array<Type, 4> all_types{Type::subscribe, Type::subscription_gift,
                                        Type::subscription_message, Type::cheer};

std::string_view type_text(Type type) {
    switch (type) {
    case Type::subscribe:
        return "channel.subscribe";
    case Type::subscription_gift:
        return "channel.subscription.gift";
    case Type::subscription_message:
        return "channel.subscription.message";
    case Type::cheer:
        return "channel.cheer";
    }
    return {};
}

// The members of one strict JSON object, or nothing when the text is not exactly one.
std::optional<wire::JsonFields> object_members(std::string_view json) {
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

std::optional<std::string> string_member(const wire::JsonFields &fields, std::string_view key) {
    const auto *field = member(fields, key, wire::JsonKind::string);
    return field ? std::optional<std::string>(field->text) : std::nullopt;
}

// payload.session of a frame's top-level members.
std::optional<wire::JsonFields> payload_session(const wire::JsonFields &frame) {
    const auto payload = object_member(frame, "payload");
    return payload ? object_member(*payload, "session") : std::nullopt;
}

// A valid frame: a strict JSON object of at most frame_limit bytes with a string
// metadata.message_type. Returns its members and the message type.
struct Frame {
    wire::JsonFields members;
    std::string message_type;
};
std::optional<Frame> read_frame(std::string_view text) {
    if (text.size() > frame_limit)
        return std::nullopt;
    auto members = object_members(text);
    if (!members)
        return std::nullopt;
    const auto metadata = object_member(*members, "metadata");
    if (!metadata)
        return std::nullopt;
    auto message_type = string_member(*metadata, "message_type");
    if (!message_type)
        return std::nullopt;
    return Frame{std::move(*members), std::move(*message_type)};
}

struct Welcome {
    std::string session_id;
    std::int64_t keepalive_ms;
};
// The id must be a non-empty string and the keepalive an integer 10..600 (D11).
std::optional<Welcome> read_welcome(const wire::JsonFields &frame) {
    const auto session = payload_session(frame);
    if (!session)
        return std::nullopt;
    auto id = string_member(*session, "id");
    const auto *keepalive = member(*session, "keepalive_timeout_seconds", wire::JsonKind::number);
    if (!id || id->empty() || !keepalive)
        return std::nullopt;
    const auto token = keepalive->token;
    if (token.empty() || token.size() > 3 || !std::ranges::all_of(token, wire::digit))
        return std::nullopt;
    std::int64_t seconds = 0;
    for (const char c : token)
        seconds = seconds * 10 + (c - '0');
    if (seconds < keepalive_min_seconds || seconds > keepalive_max_seconds)
        return std::nullopt;
    return Welcome{std::move(*id), seconds * 1000};
}

std::optional<std::string> read_reconnect_url(const wire::JsonFields &frame) {
    const auto session = payload_session(frame);
    auto url = session ? string_member(*session, "reconnect_url") : std::nullopt;
    if (!url || !url->starts_with(reconnect_prefix))
        return std::nullopt;
    return url;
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

std::string_view trim(std::string_view text) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && space(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && space(text.back()))
        text.remove_suffix(1);
    return text;
}
} // namespace

std::vector<Effect> Session::advance(const Input &input, const Now &now) {
    const auto open_link = [this](std::optional<Link> &slot, std::string url) -> Effect {
        slot = Link{++last_connection_, false, false, 0, std::nullopt};
        return Open{slot->id, std::move(url)};
    };
    const auto find = [this](std::uint64_t id) -> Link * {
        if (current_ && current_->id == id)
            return &*current_;
        if (handoff_ && handoff_->id == id)
            return &*handoff_;
        return nullptr;
    };
    const bool active = current_ || retry_at_ms_;

    if (const auto *start = std::get_if<Start>(&input)) {
        if (active)
            return {};
        started_ = true;
        token_generation_ = start->token_generation;
        resumed_ = start->resumed;
        return {open_link(current_, std::string(default_url))};
    }
    if (const auto *opened = std::get_if<Opened>(&input)) {
        if (auto *link = find(opened->connection); link && !link->opened) {
            link->opened = true;
            link->deadline_ms = now.elapsed_ms + welcome_deadline_ms;
        }
        return {};
    }
    if (const auto *text = std::get_if<Text>(&input)) {
        auto *link = find(text->connection);
        return link ? receive(*link, text->frame, now) : std::vector<Effect>{};
    }
    if (const auto *closed = std::get_if<Closed>(&input)) {
        if (current_ && current_->id == closed->connection)
            return lose(GapReason::closed, closed->code, true, After::retry, now);
        if (handoff_ && handoff_->id == closed->connection)
            handoff_.reset();
        return {};
    }
    if (const auto *reply = std::get_if<CreateReply>(&input)) {
        if (!current_ || current_->id != reply->connection || !current_->welcomed ||
            std::ranges::all_of(enabled_, std::identity{}))
            return {};
        switch (reply->outcome) {
        case CreateOutcome::enabled:
            enabled_[static_cast<std::size_t>(reply->type)] = true;
            if (std::ranges::all_of(enabled_, std::identity{}))
                enable(now);
            return {};
        case CreateOutcome::unauthorized:
            return lose(GapReason::create_failed, std::nullopt, false, After::retry, now, true);
        case CreateOutcome::no_token:
            return lose(GapReason::create_failed, std::nullopt, false, After::idle, now);
        case CreateOutcome::failed:
            return lose(GapReason::create_failed, std::nullopt, false, After::retry, now);
        }
        return {};
    }
    if (const auto *ended = std::get_if<TokenEnded>(&input)) {
        if (!active || ended->token_generation != token_generation_)
            return {};
        return lose(GapReason::token_ended, std::nullopt, false, After::idle, now);
    }
    if (std::holds_alternative<Tick>(input)) {
        if (current_ && current_->deadline_ms && now.elapsed_ms >= *current_->deadline_ms) {
            const auto reason =
                current_->welcomed ? GapReason::keepalive_expired : GapReason::welcome_expired;
            return lose(reason, std::nullopt, false, After::retry, now);
        }
        if (handoff_ && handoff_->deadline_ms && now.elapsed_ms >= *handoff_->deadline_ms)
            return fail_handoff();
        if (!current_ && retry_at_ms_ && now.elapsed_ms >= *retry_at_ms_) {
            retry_at_ms_.reset();
            return {open_link(current_, std::string(default_url))};
        }
        return {};
    }
    // Stop: Close all, idle, no gap (D18).
    std::vector<Effect> effects;
    if (current_)
        effects.push_back(Close{current_->id});
    if (handoff_)
        effects.push_back(Close{handoff_->id});
    current_.reset();
    handoff_.reset();
    enabled_ = {};
    retry_at_ms_.reset();
    return effects;
}

std::vector<Effect> Session::receive(Link &link, std::string_view text, const Now &now) {
    const bool on_handoff = handoff_ && handoff_->id == link.id;
    // A protocol error on a handoff connection fails only the handoff (D14).
    const auto protocol_error = [&] {
        return on_handoff ? fail_handoff()
                          : lose(GapReason::protocol_error, std::nullopt, false, After::retry, now);
    };
    const auto frame = read_frame(text);
    if (!frame)
        return protocol_error();
    last_contact_utc_ms_ = now.utc_ms;
    if (link.welcomed)
        link.deadline_ms = now.elapsed_ms + link.keepalive_ms + keepalive_reserve_ms;

    const auto &type = frame->message_type;
    if (type == "session_welcome") {
        const auto welcome = link.welcomed ? std::nullopt : read_welcome(frame->members);
        if (!welcome)
            return protocol_error();
        link.welcomed = true;
        link.keepalive_ms = welcome->keepalive_ms;
        link.deadline_ms = now.elapsed_ms + link.keepalive_ms + keepalive_reserve_ms;
        session_id_ = welcome->session_id;
        if (on_handoff) {
            const auto old = current_->id;
            current_ = handoff_;
            handoff_.reset();
            return {Close{old}};
        }
        std::vector<Effect> creates;
        for (const auto subscription : all_types)
            creates.push_back(Create{link.id, subscription, session_id_});
        return creates;
    }
    if (type == "notification") {
        if (!link.welcomed)
            return protocol_error();
        return {Deliver{link.id, std::string(text)}};
    }
    if (type == "session_reconnect") {
        // Before all four are enabled a handoff would drop the old connection's create
        // replies, so the session fails closed instead (341.2).
        if (!link.welcomed || handoff_ || !std::ranges::all_of(enabled_, std::identity{}))
            return protocol_error();
        auto url = read_reconnect_url(frame->members);
        if (!url)
            return protocol_error();
        handoff_ = Link{++last_connection_, false, false, 0, std::nullopt};
        return {Open{handoff_->id, std::move(*url)}};
    }
    if (type == "revocation")
        return lose(GapReason::revoked, std::nullopt, false, After::retry, now);
    // session_keepalive and unknown types: contact only, never mapped to a known type (D13).
    return {};
}

std::vector<Effect> Session::fail_handoff() {
    const auto id = handoff_->id;
    handoff_.reset();
    return {Close{id}};
}

std::vector<Effect> Session::lose(GapReason reason, std::optional<std::uint16_t> close_code,
                                  bool peer_closed, After after, const Now &now,
                                  bool report_rejected) {
    std::vector<Effect> effects;
    if (report_rejected)
        effects.push_back(ReportRejected{token_generation_});
    if (current_ && !peer_closed)
        effects.push_back(Close{current_->id});
    if (handoff_)
        effects.push_back(Close{handoff_->id});
    const bool gap_open = !gaps_.empty() && gaps_.back().open;
    if (baseline_ && !gap_open)
        add_gap({{all_types.begin(), all_types.end()},
                 reason,
                 reason == GapReason::closed ? close_code : std::nullopt,
                 last_contact_utc_ms_,
                 true,
                 std::nullopt});
    current_.reset();
    handoff_.reset();
    enabled_ = {};
    session_id_.clear();
    if (after == After::retry) {
        retry_at_ms_ = now.elapsed_ms + backoff_ms_;
        backoff_ms_ = std::min(backoff_ms_ * 2, max_backoff_ms);
    } else {
        retry_at_ms_.reset();
    }
    return effects;
}

// All four enabled on the current session.
void Session::enable(const Now &now) {
    backoff_ms_ = first_backoff_ms;
    if (!gaps_.empty() && gaps_.back().open) {
        gaps_.back().open = false;
        gaps_.back().end_utc_ms = now.utc_ms;
    }
    if (!baseline_) {
        baseline_ = true;
        if (resumed_)
            add_gap({{all_types.begin(), all_types.end()},
                     GapReason::restart,
                     std::nullopt,
                     std::nullopt,
                     false,
                     now.utc_ms});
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
    for (const auto &deadline : {current_ ? current_->deadline_ms : std::nullopt,
                                 handoff_ ? handoff_->deadline_ms : std::nullopt, retry_at_ms_})
        if (deadline && (!earliest || *deadline < *earliest))
            earliest = deadline;
    return earliest;
}

ConnectorReport Session::report(const ConnectorReport &grant) const {
    ConnectorReport report;
    report.installation = grant.installation;
    report.account_consent = grant.account_consent;
    report.capabilities.features[ConnectorFeature::gap_replay] = ConnectorSupport::unsupported;
    const bool connected =
        current_ && current_->welcomed && std::ranges::all_of(enabled_, std::identity{});
    if (!started_)
        report.connection = ConnectorConnection::unknown;
    else if (connected)
        report.connection = ConnectorConnection::connected;
    else if (current_)
        report.connection = ConnectorConnection::connecting;
    else
        report.connection = ConnectorConnection::disconnected;
    if (!baseline_)
        report.gap = ConnectorGap::unknown;
    else if (gaps_.empty() && dropped_gaps_ == 0)
        report.gap = ConnectorGap::none;
    else
        report.gap = ConnectorGap::unrecoverable;
    return report;
}

const std::vector<GapRecord> &Session::gaps() const { return gaps_; }

std::uint64_t Session::dropped_gaps() const { return dropped_gaps_; }

twitch::HttpRequest create_request(Type type, std::string_view broadcaster_user_id,
                                   std::string_view session_id) {
    twitch::HttpRequest request;
    request.method = "POST";
    request.url = "https://api.twitch.tv/helix/eventsub/subscriptions";
    request.headers = {{"Content-Type", "application/json"}};
    auto &body = request.form_body;
    body = R"({"type":)";
    append_json_string(body, type_text(type));
    body += R"(,"version":"1","condition":{"broadcaster_user_id":)";
    append_json_string(body, broadcaster_user_id);
    body += R"(},"transport":{"method":"websocket","session_id":)";
    append_json_string(body, session_id);
    body += "}}";
    return request;
}

CreateOutcome
classify_create(const std::variant<twitch::HttpResponse, twitch::TransportFailure> &reply,
                Type type, std::string_view session_id) {
    const auto *response = std::get_if<twitch::HttpResponse>(&reply);
    if (!response)
        return CreateOutcome::failed;
    if (response->status == 401)
        return CreateOutcome::unauthorized;
    if (response->status != 202)
        return CreateOutcome::failed;
    const auto body = object_members(response->body);
    const auto *data = body ? member(*body, "data", wire::JsonKind::array) : nullptr;
    if (!data)
        return CreateOutcome::failed;
    // Exactly one object: the array's inner text must read as one strict JSON object.
    auto inner = trim(data->token);
    inner = trim(inner.substr(1, inner.size() - 2));
    const auto subscription = object_members(inner);
    if (!subscription)
        return CreateOutcome::failed;
    const auto transport = object_member(*subscription, "transport");
    const bool enabled = string_member(*subscription, "type") == type_text(type) &&
                         string_member(*subscription, "version") == "1" &&
                         string_member(*subscription, "status") == "enabled" && transport &&
                         string_member(*transport, "session_id") == session_id;
    return enabled ? CreateOutcome::enabled : CreateOutcome::failed;
}

} // namespace subathon::server::twitch_eventsub_session
