// SPDX-License-Identifier: GPL-3.0-or-later
#include "streamelements_observer.hpp"
#include "../exchange_rate_api_json.hpp"
#include <QCryptographicHash>
#include <QDebug>
#include <format>
#include <subathon/core/exact_decimal.hpp>

namespace subathon::server::program {
namespace a = streamelements_astro_session;
namespace se = streamelements_intake;
namespace wire = exchange_rate_api::detail;
namespace {
using Kind = wire::JsonKind;
using Fields = wire::JsonFields;
using Field = const wire::JsonField *;

Field field(const Fields &fields, std::string_view key) {
    auto it = fields.find(key);
    return it == fields.end() ? nullptr : &it->second;
}

Fields object(const Fields &fields, std::string_view key) {
    auto f = field(fields, key);
    return f && f->kind == Kind::object ? wire::ReplyJson(f->token).read_members() : Fields{};
}

std::string_view value(Field f) {
    return f && f->kind == Kind::string ? std::string_view(f->text) : std::string_view{};
}

const char *presence(Field f) {
    return !f ? "missing" : f->kind == Kind::string ? "present" : "wrong_type";
}

const char *match(Field f, std::string_view expected) {
    if (!f || value(f).empty())
        return "missing";
    return value(f) == expected ? "match" : "other";
}

const char *amount(Field f) {
    if (!f || f->kind != Kind::number)
        return f ? "wrong_type" : "missing";
    auto token = f->token;
    if (token.front() == '-' ||
        token.substr(0, token.find_first_of("eE")).find_first_of("123456789") == token.npos)
        return "nonpositive";
    try {
        (void)core::parse_decimal(token);
        return "usable";
    } catch (const std::length_error &) {
        return "too_large";
    } catch (const std::invalid_argument &) {
        return "unknown";
    }
}

const char *currencyCode(Field f, std::string_view expected) {
    if (!f || f->kind != Kind::string)
        return presence(f);
    if (!wire::currency_code(value(f)))
        return "bad_form";
    return value(f) == expected ? "same" : "other";
}

const char *moderation(Field f) {
    if (!f)
        return "missing";
    for (auto code : {"allowed", "pending", "rejected"})
        if (value(f) == code)
            return code;
    return "unknown";
}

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
} // namespace

thread_local StreamElementsObserver *StreamElementsObserver::binding{};
StreamElementsObserver::Scope::Scope(StreamElementsObserver *next) noexcept
    : previous(std::exchange(binding, next)) {}
StreamElementsObserver::Scope::~Scope() { binding = previous; }

StreamElementsObserver::StreamElementsObserver(std::string_view configured) noexcept {
    observe([&] {
        currency = configured;
        write("ready");
    });
}

void StreamElementsObserver::write(const std::string &event) {
    qInfo("%s", std::format("sbt-se-observer v1 seq={} event={}", ++sequence, event).c_str());
}

void StreamElementsObserver::activation(IntakeState s, IntakeReason r,
                                        std::optional<bool> resumed) noexcept {
    observe([&] {
        constexpr std::array states{"unknown",   "waiting", "refused", "admitted",
                                    "committed", "held",    "unknown"};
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

void StreamElementsObserver::advance(const a::Input &input, const a::Session &session,
                                     const std::vector<a::Effect> &effects, Time utc) noexcept {
    observe([&] {
        auto open = [&](Number id, const char *outcome) {
            write(std::format("open connection={} path={} outcome={}", id,
                              id == handoff ? "handoff"
                              : id == 1     ? "first"
                                            : "retry",
                              outcome));
        };
        auto close = [&](Number id, const char *outcome, const char *code) {
            write(std::format("close connection={} outcome={} code={}", id, outcome, code));
            if (connection == id) {
                connection = 0;
                acknowledged = false;
            }
            if (handoff == id)
                handoff = 0;
        };
        if (auto s = std::get_if<a::Start>(&input)) {
            if (!std::exchange(started, true))
                start = utc;
            room = s->configured_room;
        } else if (auto o = std::get_if<a::Opened>(&input))
            open(o->connection, "opened");
        else if (auto t = std::get_if<a::Text>(&input))
            text(*t, session, effects, utc);
        else if (auto f = std::get_if<a::Failed>(&input)) {
            open(f->connection, "failed");
            close(f->connection, "failed", closeCode(f->close_code));
        } else if (auto c = std::get_if<a::Closed>(&input))
            close(c->connection, "closed", closeCode(c->close_code));
        for (auto &effect : effects) {
            if (auto o = std::get_if<a::Open>(&effect)) {
                if (o->reconnect_token)
                    handoff = o->connection;
                else
                    connection = o->connection;
                open(o->connection, "requested");
            } else if (auto c = std::get_if<a::Close>(&effect))
                close(c->connection, "by_us", "none");
        }
    });
}

void StreamElementsObserver::subscribe(const a::Subscribe &s, bool used) noexcept {
    // `channel` compares our own effect with the setting; the request names no channel.
    observe([&] {
        write(std::format(
            "subscribe connection={} credential={} channel={} nonce={} topic=not_observable",
            s.connection, used ? "available" : "missing", s.room == room ? "match" : "other",
            s.nonce == nonce ? "reused" : "new"));
        nonce = s.nonce;
    });
}

void StreamElementsObserver::state(const a::Session &session, bool hasCredentialCallback) noexcept {
    observe([&] {
        auto report = session.report({hasCredentialCallback});
        constexpr std::array setup{"unknown", "missing", "validated"};
        constexpr std::array links{"unknown", "disconnected", "connecting", "connected"};
        constexpr std::array gaps{"unknown", "unknown", "unrecoverable", "unknown", "none"};
        constexpr std::array reasons{"closed", "deadline", "reconnect_rejected", "handoff_lost",
                                     "restart"};
        auto gap = session.gaps().empty() ? nullptr : &session.gaps().back();
        auto line = std::format("state setup={} connection={} gap={} interval={} reason={}",
                                setup.at(size_t(report.installation)),
                                links.at(size_t(report.connection)), gaps.at(size_t(report.gap)),
                                !gap        ? "none"
                                : gap->open ? "open"
                                            : "closed",
                                gap ? reasons.at(size_t(gap->reason)) : "none");
        if (line != lastState)
            write(lastState = std::move(line));
    });
}

std::string StreamElementsObserver::compare(History &history, std::string_view id) {
    if (id.empty() || count > history.size())
        return "unknown";
    auto digest =
        QCryptographicHash::hash(QByteArrayView(id.data(), id.size()), QCryptographicHash::Sha256);
    for (Number i = 0; i < count - 1; ++i)
        if (history[i] == digest)
            return std::to_string(i + 1);
    history[count - 1] = std::move(digest);
    return "none";
}

void StreamElementsObserver::text(const a::Text &t, const a::Session &session,
                                  const std::vector<a::Effect> &effects, Time utc) {
    Fields root;
    bool readable = t.frame.size() <= wire::body_limit;
    if (readable) {
        try {
            root = wire::ReplyJson(t.frame).read_members();
        } catch (exchange_rate_api::FailureKind) {
            readable = false;
        }
    }
    auto type = value(field(root, "type"));
    auto id = t.connection;
    auto effect = effects.empty() ? nullptr : &effects.front();
    if (type == "reconnect") {
        // Do not decode data on a directive. Only the resulting Open proves a move.
        bool move = effect && std::holds_alternative<a::Open>(*effect);
        return write(
            std::format("directive connection={} move={}", id, move ? "started" : "not_started"));
    }
    if (type == "welcome") {
        bool takeover = effect && std::holds_alternative<a::Close>(*effect);
        if (takeover)
            connection = std::exchange(handoff, 0);
        return write(std::format("welcome connection={} kind={}", id,
                                 takeover ? "handoff"
                                 : effect ? "first"
                                          : "repeat"));
    }
    auto data = object(root, "data");
    bool retired = id != connection && id != handoff;
    if (type == "response") {
        bool late = retired || (id == connection && acknowledged);
        bool matched = !late && id == connection &&
                       session.report({true}).connection == ConnectorConnection::connected;
        if (matched) {
            acknowledged = true;
            ack = utc;
        }
        auto line = std::format("ack connection={} outcome={} channel={}", id,
                                late      ? "late"
                                : matched ? "matched"
                                          : "unmatched",
                                match(field(data, "room"), room));
        // Only the response that closed this connection names its refusal, never the channel ID.
        auto close = effect ? std::get_if<a::Close>(effect) : nullptr;
        if (auto refusal = session.refusal(); refusal && close && close->connection == id)
            line += std::format(" refusal={}", a::refusal_words.at(size_t(*refusal)));
        return write(line);
    }

    bool delivered = effect && std::holds_alternative<a::Deliver>(*effect);
    auto line = std::format("arrival arrival={} connection={} phase={} ", ++count, id,
                            retired     ? "retired"
                            : delivered ? "after_ack"
                                        : "before_ack");
    if (!readable)
        line += "shape=unreadable topic=unknown channel=unknown tip=unknown payment=unknown "
                "same_tip=unknown same_payment=unknown amount=unknown currency=unknown "
                "status=unknown moderation=unknown created=unknown";
    else {
        auto donation = object(data, "donation");
        auto tip = field(data, "_id"), payment = field(data, "transactionId"),
             status = field(data, "status");
        auto channel = field(data, "channel"), outer = field(root, "room");
        auto channelMatch = value(outer).empty() || value(channel).empty()   ? "missing"
                            : value(outer) == room && value(channel) == room ? "match"
                                                                             : "other";
        auto paid = status && status->kind == Kind::string
                        ? (value(status) == "success" ? "success" : "other")
                        : presence(status);
        line += std::format(
            "shape={} topic={} channel={} tip={} payment={} same_tip={} same_payment={} "
            "amount={} currency={} status={} moderation={} created={}",
            type == "message" ? "message" : "other", match(field(root, "topic"), "channel.tips"),
            channelMatch, presence(tip), presence(payment), compare(tips, value(tip)),
            compare(payments, value(payment)), amount(field(donation, "amount")),
            currencyCode(field(donation, "currency"), currency), paid,
            moderation(field(data, "approved")), presence(field(data, "createdAt")));
    }
    write(line);
    // Only the two callbacks for this submission share its clock snapshot.
    active = std::make_shared<Arrival>(Arrival{count, ack, {}, {}});
    if (!session.gaps().empty()) {
        active->gapStart = session.gaps().back().start_utc_ms;
        active->gapEnd = session.gaps().back().end_utc_ms;
    }
    if (!delivered || !utc)
        admission(StorageError::invalid_work);
}

void StreamElementsObserver::valuation(const Call &call, Time created) noexcept {
    if (call) {
        call->observed = true;
        call->created = created;
    }
}

void StreamElementsObserver::admission(const se::DeliveryAdmission &admitted) noexcept {
    observe([&] {
        auto call = std::exchange(active, {});
        if (call && admitted != se::DeliveryAdmission{StorageError::none}) {
            auto status = std::get_if<streamelements_astro::Status>(&admitted);
            result(*call, true, status ? std::optional(*status) : std::nullopt, nullptr);
        }
    });
}

void StreamElementsObserver::complete(const Call &call, const se::DeliveryOutcome &out) noexcept {
    observe([&] {
        if (call)
            result(*call, false, out.verdict, out.intake.result ? &*out.intake.result : nullptr);
    });
}

void StreamElementsObserver::result(const Arrival &call, bool refused,
                                    std::optional<streamelements_astro::Status> verdict,
                                    const connector_intake::IntakeResult *facts) {
    constexpr std::array statuses{
        "admitted", "retry",          "conflict",     "held",
        "recorded", "pending_review", "coverage_gap", "source_binding_failure",
        "ignored"};
    auto hold = refused || facts ? "none" : "unknown";
    auto contribution = hold;
    if (facts) {
        if (facts->hold)
            hold = *facts->hold == connector_intake::HoldReason::numeric_overflow
                       ? "numeric_overflow"
                       : "repeated_payment_reference";
        if (facts->contribution)
            contribution = "present";
    }
    auto order = [&](Time boundary) {
        if (!call.created || !boundary || call.created == boundary)
            return "unknown";
        return call.created < boundary ? "before" : "after";
    };
    auto gap = "unknown";
    if (call.created && call.gapStart && call.gapEnd && call.gapStart < call.gapEnd) {
        if (call.created < call.gapStart)
            gap = "before";
        else if (call.created > call.gapEnd)
            gap = "after";
        else if (call.created != call.gapStart && call.created != call.gapEnd)
            gap = "inside";
    }
    write(std::format("result arrival={} outcome={} verdict={} hold={} contribution={} time={} "
                      "start={} ack={} gap={}",
                      call.number,
                      refused   ? "refused"
                      : verdict ? "committed"
                                : "unknown",
                      verdict ? statuses.at(size_t(*verdict)) : "unknown", hold, contribution,
                      !call.observed ? "not_observed"
                      : call.created ? "read"
                                     : "not_read",
                      order(start), order(call.ack), gap));
}

void StreamElementsObserver::end() noexcept {
    observe([&] {
        write(std::format("end arrivals={}", count));
        silent = true;
    });
}
} // namespace subathon::server::program
