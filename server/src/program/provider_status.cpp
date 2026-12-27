// SPDX-License-Identifier: GPL-3.0-or-later
#include "provider_status.hpp"
#include "public_reply.hpp"
#include <array>

namespace subathon::server::program::provider {
namespace {
// Only fixed protocol names, exact decimal strings and a checked channel ID enter this encoding.
constexpr std::array features{
    "history",       "gap_replay",    "refunds",      "application_registration",
    "api_key_setup", "webhook_setup", "browser_link", "public_client_setup",
    "send_chat"};
constexpr std::array support{"unknown", "unsupported", "supported"};
constexpr std::array health{"unknown", "setup_required", "disconnected", "connecting", "connected"};
constexpr std::array gaps{"unknown", "open", "unrecoverable", "recovered", "none"};

const char *reason(twitch_eventsub_session::GapReason value) {
    constexpr std::array codes{"closed",  "keepalive_expired", "welcome_expired", "protocol_error",
                               "revoked", "token_ended",       "create_failed",   "restart"};
    return codes.at(static_cast<size_t>(value));
}
const char *reason(streamelements_astro_session::GapReason value) {
    constexpr std::array codes{"closed", "deadline", "reconnect_rejected", "handoff_lost",
                               "restart"};
    return codes.at(static_cast<size_t>(value));
}

struct Report final : ConnectorAdapter {
    ConnectorReport facts;
    ConnectorReport report() const override { return facts; }
};

const char *missing(const Grant &grant) {
    if (grant.consent == ConnectorConsent::missing)
        return R"(["bits:read","channel:read:subscriptions"])";
    if (grant.consent != ConnectorConsent::granted)
        return "null";
    if (grant.missing_bits && grant.missing_subscriptions)
        return R"(["bits:read","channel:read:subscriptions"])";
    if (grant.missing_bits)
        return R"(["bits:read"])";
    return grant.missing_subscriptions ? R"(["channel:read:subscriptions"])" : "[]";
}

std::string time(std::optional<std::int64_t> value) {
    return value ? '"' + std::to_string(*value) + '"' : "null";
}

// The increment is bounded by the 256 retained records (one for Astro).
std::string count(std::uint64_t base, size_t increment) {
    if (increment <= UINT64_MAX - base)
        return std::to_string(base + increment);
    auto digits = std::to_string(base);
    for (auto i = digits.rbegin(); increment && i != digits.rend(); ++i) {
        increment += *i - '0';
        *i = char('0' + increment % 10);
        increment /= 10;
    }
    return digits;
}

template <class Reason>
void append(std::string &body, const Driver<Reason> &driver, Report &report,
            std::optional<bool> linked, const char *grants, const std::string &total) {
    report.facts.connection = driver.connection;
    auto &caps = report.facts.capabilities;
    caps.features.insert(driver.features.begin(), driver.features.end());
    body += R"(,"linked":)";
    body += boolean(linked);
    body += R"(,"health":")";
    body += health.at(static_cast<size_t>(read_connector_status(report, {}).health));
    body += R"(","missing_grants":)";
    body += grants;
    body += R"(,"capabilities":{)";
    for (size_t i = 0; i < features.size(); ++i) {
        if (i)
            body += ',';
        body += '"';
        body += features[i];
        body += R"(":")";
        body +=
            support.at(static_cast<size_t>(caps.feature_support(static_cast<ConnectorFeature>(i))));
        body += '"';
    }
    body += R"(},"gap":")";
    body += gaps.at(static_cast<size_t>(driver.gap));
    body += R"(","gap_count":)";
    body += driver.gap == ConnectorGap::unknown ? "null" : '"' + total + '"';
    body += R"(,"recent_gaps":[)";
    const auto n = driver.records.size();
    for (size_t i = 0; i < 16 && i < n; ++i) {
        const auto &record = driver.records[n - i - 1];
        if (i)
            body += ',';
        body += R"({"reason":")";
        body += reason(record.reason);
        body +=
            R"(","started_at_ms":)" + time(record.start) + R"(,"ended_at_ms":)" + time(record.end);
        body += R"(,"open":)";
        body += boolean(record.open);
        body += '}';
    }
    body += ']';
}
} // namespace

Links links(const ServerFileConfiguration &file, const Snapshot &s, bool twitch) {
    Links result;
    if (twitch || file.twitch_installation_callback_url) {
        if (s.grant.consent == ConnectorConsent::granted)
            result.twitch = true;
        if (s.grant.consent == ConnectorConsent::missing)
            result.twitch = false;
    }
    if (file.streamelements_channel_id)
        result.astro = s.token;
    return result;
}

api_negotiation::Reply project(const ServerFileConfiguration &file, const Snapshot &s, bool made) {
    const auto linked = links(file, s, made);
    const Snapshot unknown;
    const bool tw = made || file.twitch_installation_callback_url.has_value();
    const bool se = file.streamelements_channel_id.has_value();
    const auto &grant = tw ? s.grant : unknown.grant;
    const auto &twitch = tw ? s.twitch : unknown.twitch;
    std::string body = R"({"providers":[{"provider":"twitch","configured":)";
    body += boolean(tw);
    Report broadcaster;
    broadcaster.facts.installation = grant.installation;
    broadcaster.facts.capabilities.features = grant.features;
    append(body, twitch, broadcaster, linked.twitch, missing(grant),
           count(twitch.dropped, twitch.records.size()));
    body += R"(},{"provider":"streamelements","configured":)";
    body += boolean(se);
    Report token;
    if (linked.astro == false)
        token.facts.installation = ConnectorInstallation::missing;
    // Each lost interval already contributed one reconnect_interruption to item_gaps.
    // Only the initial restart is additional, even after it falls out of the list.
    append(body, se ? s.astro : unknown.astro, token, linked.astro, "null",
           count(s.item_gaps, s.astro_restart));
    // Only beside a known link: an unreadable token masks it while the old driver goes on.
    if (s.refusal && linked.astro == true &&
        s.astro.connection == ConnectorConnection::disconnected) {
        body += R"(,"refusal":")";
        body += streamelements_astro_session::refusal_words.at(static_cast<size_t>(*s.refusal));
        body += '"';
        // Checked again here, because this text goes into the reply without escapes.
        if (*s.refusal == streamelements_astro_session::Refusal::channel_mismatch &&
            streamelements_astro_session::showable_channel(s.reported_channel))
            body += R"(,"reported_channel_id":")" + s.reported_channel + '"';
    }
    body += "}]}";
    if (body.size() > 65536)
        return public_reply::failure(503, "unavailable");
    return {
        200, {public_reply::no_store, public_reply::json, public_reply::nosniff}, std::move(body)};
}
} // namespace subathon::server::program::provider
