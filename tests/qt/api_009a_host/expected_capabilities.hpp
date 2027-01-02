// SPDX-License-Identifier: GPL-3.0-or-later
// What ordinary service with the verified edge offers: the names of http-api-v1 §6 in the order of
// that table, written by hand. Every host row that compares the full offer takes it from here; a
// row that tests a part of it or another offer keeps its own text. Not offered here are
// api.timer-editorial.v1, api.scenes.v1, api.scene-links.v1 and api.restore-review.v1.
// This independent test expectation never includes or reads the product registry.
#pragma once
#include <string>
#include <vector>

namespace expected_offer {
inline const std::vector<std::string> &capabilities() {
    static const std::vector<std::string> names{
        "api.milestone-progress.v1",  "api.timer-lifecycle.v1",
        "api.owner-setup.v1",         "api.login.v1",
        "api.setup-status.v1",        "api.setup-trial.v1",
        "api.provider-status.v1",     "api.overlay-links.v1",
        "api.twitch-setup.v1",        "api.streamelements-setup.v1",
        "api.contribution-review.v1", "api.setup-time.v1",
        "api.setup-rules.v1",         "api.milestone-details.v1",
        "api.setup-milestones.v1",    "api.backup-status.v1",
        "api.backup-settings.v1",     "api.backup-now.v1",
        "api.timer-adjustment.v1",    "api.credited-support.v1",
        "api.timer-debt.v1",          "api.support-refund.v1",
        "api.rates.v1",               "api.review-previews.v1",
        "api.live-rules.v1",          "api.setup-trial-kinds.v1",
        "api.own-sessions.v1"};
    return names;
}
// The JSON body of the 200 reply to a negotiation, compact as on the wire (http-api-v1 §3).
inline std::string body() {
    std::string names, separator;
    for (const auto &name : capabilities()) {
        names += separator + '"' + name + '"';
        separator = ",";
    }
    return R"({"selected_version":"api.v1","capabilities":[)" + names + "]}";
}
} // namespace expected_offer
