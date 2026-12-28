// SPDX-License-Identifier: GPL-3.0-or-later
#include "twitch_observer.hpp"
#include "../exchange_rate_api_json.hpp"
#include <QCryptographicHash>
#include <QDebug>
#include <charconv>
#include <format>
#include <stdexcept>

namespace subathon::server::program {
namespace session = twitch_eventsub_session;
namespace eventsub = twitch_eventsub;
namespace wire = exchange_rate_api::detail;
namespace {
using Fields = wire::JsonFields;
using Field = const wire::JsonField *;
using Kind = wire::JsonKind;
constexpr std::array types{"subscribe", "gift", "message", "cheer"};
constexpr std::array<std::string_view, 4> names{"channel.subscribe", "channel.subscription.gift",
                                                "channel.subscription.message", "channel.cheer"};
constexpr auto na = "not_applicable";

Field field(const Fields &fields, std::string_view key) {
    auto it = fields.find(key);
    return it == fields.end() ? nullptr : &it->second;
}
Fields object(const Fields &fields, std::string_view key) {
    auto f = field(fields, key);
    return f && f->kind == Kind::object ? wire::ReplyJson(f->token).read_members() : Fields{};
}
bool string(Field f) { return f && f->kind == Kind::string; }
const char *yes(bool flag) { return flag ? "yes" : "no"; }
const char *equal(Field f, std::string_view expected) {
    return string(f) ? yes(f->text == expected) : "unknown";
}
const char *presence(Field f) { return !f ? "missing" : string(f) ? "present" : "wrong_type"; }
const char *closeCode(std::optional<std::uint16_t> code) {
    if (!code)
        return "none";
    switch (*code) {
    case 1000:
        return "1000";
    case 1001:
        return "1001";
    case 1009:
        return "1009";
    default:
        return "other";
    }
}

const char *keepalive(Field f) {
    if (!f || f->kind != Kind::number)
        return f ? "wrong_type" : "missing";
    auto t = f->token;
    bool valid =
        std::ranges::all_of(t, wire::digit) && (t.size() == 2 || (t.size() == 3 && t <= "600"));
    return valid ? "present" : "outside";
}

const char *refusalCode(eventsub::Refusal reason) {
    using enum eventsub::Refusal;
    switch (reason) {
    case malformed:
        return "malformed";
    case unsupported_type:
        return "unsupported_type";
    case unsupported_version:
        return "unsupported_version";
    case envelope_mismatch:
        return "envelope_mismatch";
    case missing_identity:
        return "missing_identity";
    case source_binding_failure:
        return "source_binding_failure";
    case missing_field:
        return "missing_field";
    case invalid_count:
        return "invalid_count";
    case not_notification:
        break; // The session only delivers notifications.
    }
    throw std::logic_error("unexpected EventSub refusal");
}

const char *statusCode(connector_intake::IntakeStatus status) {
    using enum connector_intake::IntakeStatus;
    switch (status) {
    case committed:
        return "committed";
    case exact_replay:
        return "repeat";
    case record_only:
        return "record_only";
    case pending_review:
    case held:
        return "held";
    case baseline_only:
    case pending_original:
    case linked:
    case applied:
        return "unknown";
    case not_implemented:
    case denied:
    case unavailable:
    case invalid_input:
    case stale:
    case conflict:
    case busy:
    case unproved:
    case unsupported:
    case invalid_import_date:
    case limit_exceeded:
    case quarantine_full:
        return "refused";
    }
    return "unknown";
}

std::string checks(const twitch::HttpResponse &reply, const session::Create &command) {
    constexpr auto unreadable =
        "type_check=unreadable version=unreadable status=unreadable session=unreadable";
    try {
        auto root = wire::ReplyJson(reply.body).read_members();
        auto data = field(root, "data");
        if (!data || data->kind != Kind::array)
            return unreadable;
        // Reading the array interior as one complete object also rejects extra entries.
        auto item = wire::ReplyJson(data->token.substr(1, data->token.size() - 2)).read_members();
        auto transport = object(item, "transport");
        auto match = [](Field f, std::string_view expected) {
            return !string(f) ? "missing" : f->text == expected ? "match" : "other";
        };
        return std::format("type_check={} version={} status={} session={}",
                           match(field(item, "type"), names.at(size_t(command.type))),
                           match(field(item, "version"), "1"),
                           match(field(item, "status"), "enabled"),
                           match(field(transport, "session_id"), command.session_id));
    } catch (exchange_rate_api::FailureKind) {
        return unreadable;
    }
}

const char *shape(Field f, Kind kind) {
    if (!f)
        return "missing";
    if (f->token == "null")
        return "null";
    return f->kind == kind ? "present" : "wrong_type";
}
const char *flag(Field f) {
    return !f ? "unknown" : f->token == "true" ? "yes" : f->token == "false" ? "no" : "unknown";
}
const char *tierCode(Field f) {
    if (!string(f))
        return na;
    return f->text == "1000" || f->text == "2000" || f->text == "3000" ? "known" : "other";
}
const char *countCode(Field f) {
    if (!f || f->kind != Kind::number)
        return shape(f, Kind::number);
    auto t = f->token;
    if (t.find_first_of(".eE") != t.npos)
        return "noninteger";
    if (t == "0" || t.front() == '-')
        return "nonpositive";
    std::uint64_t number{};
    auto parsed = std::from_chars(t.data(), t.data() + t.size(), number);
    return parsed.ec == std::errc{} ? "usable" : "too_large";
}

std::string members(std::uint64_t n, const Fields &event, std::string_view type) {
    bool subscribe = type == "subscribe", gift = type == "gift", message = type == "message",
         cheer = type == "cheer";
    auto tier = field(event, "tier"), recipient = field(event, "is_gift"),
         anon = field(event, "is_anonymous");
    auto total = field(event, "total"), bits = field(event, "bits");
    auto month = [&](auto key) { return message ? shape(field(event, key), Kind::number) : na; };
    bool hasTier = subscribe || gift || message;
    std::string_view count = gift ? countCode(total) : cheer ? countCode(bits) : na;
    return std::format(
        "members arrival={} broadcaster_user_id={} user_id={} user_name={} tier={} is_gift={} "
        "is_anonymous={} total={} bits={} cumulative_months={} streak_months={} duration_months={} "
        "anonymous={} gift={} tier_text={} count={} one={}",
        n, shape(field(event, "broadcaster_user_id"), Kind::string),
        shape(field(event, "user_id"), Kind::string),
        shape(field(event, "user_name"), Kind::string), hasTier ? shape(tier, Kind::string) : na,
        subscribe ? shape(recipient, Kind::literal) : na,
        gift || cheer ? shape(anon, Kind::literal) : na, gift ? shape(total, Kind::number) : na,
        cheer ? shape(bits, Kind::number) : na, month("cumulative_months"), month("streak_months"),
        month("duration_months"), gift || cheer ? flag(anon) : "unknown",
        subscribe ? flag(recipient) : "unknown", hasTier ? tierCode(tier) : na, count,
        gift && count == "usable" ? yes(total->token == "1") : "unknown");
}
} // namespace

thread_local TwitchObserver *TwitchObserver::binding{};
TwitchObserver::Scope::Scope(TwitchObserver *next) noexcept
    : previous(std::exchange(binding, next)) {}
TwitchObserver::Scope::~Scope() { binding = previous; }
TwitchObserver *TwitchObserver::current() noexcept { return binding; }
TwitchObserver::TwitchObserver() noexcept {
    observe([&] { write("ready"); });
}
void TwitchObserver::write(const std::string &event) {
    if (!silent)
        qInfo("%s", std::format("sbt-tw-observer v1 seq={} event={}", ++sequence, event).c_str());
}

void TwitchObserver::activation(IntakeState s, IntakeReason r,
                                std::optional<bool> resumed) noexcept {
    observe([&] {
        constexpr std::array states{"unknown",   "waiting", "refused", "admitted",
                                    "committed", "held",    "unknown", "unknown"};
        constexpr std::array reasons{"none", "missing_identity", "source_changed", "authority",
                                     "key",  "limits",           "storage"};
        auto line = std::format("activation state={} reason={} mode={}", states.at(size_t(s)),
                                reasons.at(size_t(r)),
                                !resumed   ? "unknown"
                                : *resumed ? "resumed"
                                           : "new");
        if (line != lastActivation)
            write(lastActivation = std::move(line));
    });
}

void TwitchObserver::subscription(const session::Create &command, const Reply *reply) noexcept {
    observe([&] {
        auto http = reply ? std::get_if<twitch::HttpResponse>(reply) : nullptr;
        auto code = !reply                ? "not_sent"
                    : !http               ? "no_reply"
                    : http->status == 202 ? "202"
                    : http->status == 401 ? "401"
                                          : "other";
        auto detail = http && http->status == 202
                          ? checks(*http, command)
                          : "type_check=not_applicable version=not_applicable "
                            "status=not_applicable session=not_applicable";
        write(std::format("subscription connection={} type={} reply={} {}", command.connection,
                          types.at(size_t(command.type)), code, detail));
    });
}

void TwitchObserver::text(const session::Text &t, const Effects &effects) {
    const auto id = t.connection;
    if ((id != connection && id != handoff) || t.frame.size() > wire::body_limit)
        return;
    Fields root;
    try {
        root = wire::ReplyJson(t.frame).read_members();
    } catch (exchange_rate_api::FailureKind) {
        return; // The session reports a protocol error, not an unknown message.
    }
    auto metadata = object(root, "metadata");
    auto type = field(metadata, "message_type");
    if (!string(type))
        return;
    auto first = effects.empty() ? nullptr : &effects.front();
    if (type->text == "session_welcome") {
        auto fields = object(object(root, "payload"), "session");
        auto sid = field(fields, "id");
        auto closing = first ? std::get_if<session::Close>(first) : nullptr;
        bool accepted = first && (std::holds_alternative<session::Create>(*first) ||
                                  (id == handoff && closing && closing->connection == connection));
        write(std::format("welcome connection={} kind={} outcome={} id={} keepalive={}", id,
                          id == handoff ? "handoff"
                          : welcomed    ? "repeat"
                                        : "first",
                          accepted ? "accepted" : "refused",
                          string(sid) && sid->text.empty() ? "empty" : presence(sid),
                          keepalive(field(fields, "keepalive_timeout_seconds"))));
        if (accepted)
            welcomed = true;
    } else if (type->text == "session_reconnect") {
        auto fields = object(object(root, "payload"), "session");
        auto url = field(fields, "reconnect_url");
        write(std::format(
            "reconnect connection={} address={} prefix={} move={}", id, presence(url),
            string(url) ? yes(url->text.starts_with(session::reconnect_prefix)) : "unknown",
            first && std::holds_alternative<session::Open>(*first) ? "started" : "not_started"));
    } else if (type->text == "session_keepalive")
        ++contacts[id].keepalives;
    else if (type->text != "notification" && type->text != "revocation")
        ++contacts[id].unknown;
}

void TwitchObserver::close(Number id, const char *outcome, const char *code) {
    // Keep nonzero counts across our Close for a late peer report at the driver seam.
    auto it = contacts.find(id);
    auto counts = it == contacts.end() ? Counts{} : it->second;
    write(std::format("close connection={} outcome={} role={} code={} keepalives={} unknown={}", id,
                      outcome,
                      id == connection ? "current"
                      : id == handoff  ? "handoff"
                                       : "retired",
                      code, counts.keepalives, counts.unknown));
    if (id == connection)
        connection = 0;
    if (id == handoff)
        handoff = 0;
}

void TwitchObserver::advance(const session::Input &input, const Effects &effects,
                             bool failed) noexcept {
    observe([&] {
        auto open = [&](Number id, const char *outcome) {
            write(std::format("open connection={} path={} outcome={}", id,
                              id == handoff ? "handoff"
                              : id == 1     ? "first"
                                            : "retry",
                              outcome));
        };
        if (auto o = std::get_if<session::Opened>(&input))
            open(o->connection, "opened");
        else if (auto c = std::get_if<session::Closed>(&input)) {
            if (failed)
                open(c->connection, "failed");
            close(c->connection, failed ? "failed" : "closed", closeCode(c->code));
            contacts.erase(c->connection);
        } else if (auto t = std::get_if<session::Text>(&input)) {
            if (effects.empty() || !std::holds_alternative<session::Deliver>(effects.front()))
                text(*t, effects);
        }
        for (auto &effect : effects) {
            if (auto o = std::get_if<session::Open>(&effect)) {
                contacts.erase(o->connection); // the next driver uses the same numbers again
                if (connection)
                    handoff = o->connection;
                else {
                    connection = o->connection;
                    welcomed = false;
                }
                open(o->connection, "requested");
            } else if (auto c = std::get_if<session::Close>(&effect))
                close(c->connection, "by_us", "none");
        }
        // Only a successful takeover closes the current link but leaves the new one.
        if (!connection && handoff)
            connection = std::exchange(handoff, 0);
    });
}

void TwitchObserver::state(const Session &s) noexcept {
    observe([&] {
        auto report = s.report({});
        constexpr std::array links{"unknown", "disconnected", "connecting", "connected"};
        constexpr std::array gaps{"unknown", "unknown", "unrecoverable", "unknown", "none"};
        constexpr std::array reasons{
            "closed",  "keepalive_expired", "welcome_expired", "protocol_error",
            "revoked", "token_ended",       "create_failed",   "restart"};
        auto gap = s.gaps().empty() ? nullptr : &s.gaps().back();
        auto line =
            std::format("state connection={} enabled={} gap={} reason={} code={} start={} "
                        "end={} interval={} dropped={}",
                        links.at(size_t(report.connection)),
                        yes(report.connection == ConnectorConnection::connected),
                        gaps.at(size_t(report.gap)), gap ? reasons.at(size_t(gap->reason)) : "none",
                        gap ? closeCode(gap->close_code) : "none",
                        gap && gap->start_utc_ms ? "known" : "unknown",
                        gap && gap->end_utc_ms ? "known" : "unknown",
                        !gap        ? "none"
                        : gap->open ? "open"
                                    : "closed",
                        s.dropped_gaps());
        if (line != lastState)
            write(lastState = std::move(line));
    });
}

std::string TwitchObserver::compare(Number n, std::string_view id) {
    if (id.empty() || n > messages.size())
        return "unknown";
    auto digest =
        QCryptographicHash::hash(QByteArrayView(id.data(), id.size()), QCryptographicHash::Sha256);
    if (digest.size() != 32)
        throw std::runtime_error("message digest unavailable");
    for (Number i = 0; i < n - 1; ++i)
        if (messages[i] == digest)
            return std::to_string(i + 1);
    messages[n - 1] = std::move(digest);
    return "none";
}

void TwitchObserver::notification(const session::Deliver &frame, std::string_view broadcaster,
                                  const Normalized *normalized, bool hasTime) noexcept {
    observe([&] {
        auto n = ++count;
        auto root = wire::ReplyJson(frame.frame).read_members();
        auto meta = object(root, "metadata"), payload = object(root, "payload");
        auto sub = object(payload, "subscription"), event = object(payload, "event");
        auto condition = object(sub, "condition");
        auto type = field(sub, "type"), version = field(sub, "version");
        auto mt = field(meta, "subscription_type"), mv = field(meta, "subscription_version");
        auto id = field(meta, "message_id");
        auto code = "unknown";
        if (string(type)) {
            auto it = std::ranges::find(names, type->text);
            if (it != names.end())
                code = types.at(size_t(it - names.begin()));
        }
        auto envelope = string(mt) && string(mv) && string(type) && string(version)
                            ? yes(type->text == mt->text && version->text == mv->text)
                            : "unknown";
        constexpr std::array classes{"new_subscription", "gift_recipient", "reported_resub",
                                     "gift_bundle", "cheer"};
        auto value = normalized ? std::get_if<eventsub::Event>(normalized) : nullptr;
        auto refusal = normalized ? std::get_if<eventsub::Refusal>(normalized) : nullptr;
        write(std::format(
            "arrival arrival={} connection={} type={} version={} envelope={} condition={} "
            "broadcaster={} message={} same={} class={} refusal={}",
            n, frame.connection, code, equal(version, "1"), envelope,
            equal(field(condition, "broadcaster_user_id"), broadcaster),
            equal(field(event, "broadcaster_user_id"), broadcaster),
            string(id) && id->text.empty() ? "missing" : presence(id),
            string(id) ? compare(n, id->text) : "unknown",
            value        ? classes.at(size_t(value->classification))
            : normalized ? "unknown"
                         : "not_observable",
            refusal      ? refusalCode(*refusal)
            : normalized ? "none"
                         : "not_observable"));
        write(members(n, event, code));
        if (!normalized)
            result(n, hasTime ? "no_grant" : "no_time");
        else if (refusal)
            result(n, "refused");
    });
}

std::uint64_t TwitchObserver::arrival() const noexcept { return count.load(); }
void TwitchObserver::result(Number n, const char *outcome) {
    if (n)
        write(std::format("result arrival={} outcome={} rule=unknown", n, outcome));
}
void TwitchObserver::refused(Number n) noexcept {
    observe([&] { result(n, "refused"); });
}
void TwitchObserver::complete(Number n, const connector_intake::IntakeOutcome &o,
                              bool acknowledged) noexcept {
    observe([&] {
        result(n, o.admission != StorageError::none ? "refused"
                  : acknowledged && o.result        ? statusCode(o.result->status)
                                                    : "unknown");
    });
}
void TwitchObserver::end() noexcept {
    observe([&] {
        write(std::format("end arrivals={}", count.load()));
        silent = true;
    });
}
} // namespace subathon::server::program
