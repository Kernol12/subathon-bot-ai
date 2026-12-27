// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "program.hpp"
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/streamelements_astro_session.hpp>
#include <subathon/server/twitch_eventsub_session.hpp>

namespace subathon::server::program::provider {
using Features = decltype(ConnectorCapabilities::features);
struct Grant {
    ConnectorConsent consent{};
    ConnectorInstallation installation{};
    bool missing_bits{}, missing_subscriptions{};
    Features features;
};
template <class Reason> struct Interval {
    Reason reason;
    std::optional<std::int64_t> start, end;
    bool open{};
};
template <class Reason> struct Driver {
    ConnectorConnection connection{};
    ConnectorGap gap{};
    Features features;
    std::uint64_t dropped{};
    std::vector<Interval<Reason>> records;
};
struct Snapshot {
    Grant grant;
    std::optional<bool> token;
    Driver<twitch_eventsub_session::GapReason> twitch;
    Driver<streamelements_astro_session::GapReason> astro;
    // Includes retired items and one interruption per non-restart interval.
    std::uint64_t item_gaps{};
    bool astro_restart{};
    // Why StreamElements refused the last driver; absent when it did not.
    std::optional<streamelements_astro_session::Refusal> refusal;
    // The other channel ID beside channel_mismatch; empty when there is none to show.
    std::string reported_channel;
};
using Reader = std::function<Snapshot()>;
struct Links {
    std::optional<bool> twitch, astro;
};
// `twitch` adds a callback address that the file does not have (#1844).
Links links(const ServerFileConfiguration &, const Snapshot &, bool twitch = false);
inline const char *boolean(std::optional<bool> value) {
    return !value ? "null" : *value ? "true" : "false";
}
api_negotiation::Reply project(const ServerFileConfiguration &, const Snapshot &,
                               bool twitch = false);
} // namespace subathon::server::program::provider
