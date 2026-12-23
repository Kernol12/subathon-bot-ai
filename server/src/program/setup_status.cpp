// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_status.hpp"
#include "public_reply.hpp"

#include <algorithm>
#include <new>

namespace subathon::server::program::setup {
milestone::Access owner(const StoredPermissionGraph *graph, std::string_view account) {
    using milestone::Access;
    if (!graph || !graph->owner.account ||
        graph->owner.state != core::PermissionOwnerState::present)
        return Access::unavailable;
    return *graph->owner.account == account ? Access::permit : Access::denied;
}

namespace {
// Only fixed labels, booleans, decimal integers and the three checked currency
// letters enter this representation. No private configuration text is copied.
std::string encode(const ServerFileConfiguration &file, Observation facts, bool reached) {
    const bool twitch = file.twitch_installation_callback_url.has_value();
    const bool se = file.streamelements_channel_id.has_value();
    const auto rules = file.rules.data().rules.size();
    const auto milestones = file.milestones.targets.size();
    std::string body = R"({"steps":[)";
    auto step = [&](std::string_view name, std::string_view state) {
        if (body.back() != '[')
            body += ',';
        body += R"({"step":")";
        body += name;
        body += R"(","state":")";
        body += state;
        body += R"("})";
    };
    step("owner", "done");
    step("public_url", "done");
    step("language", "not_available");
    step("timezone", "not_available");
    step("reporting_currency", "done");
    step("services", twitch || se ? "not_available" : "open");
    step("timer", "done");
    step("rules", rules ? "done" : "open");
    step("milestones", milestones ? "done" : "open");
    step("scene", "not_available");
    step("simulation", "not_available");
    step("start", facts.started ? "done" : "open");

    body += R"(],"start_blockers":[)";
    if (reached)
        body += R"("hard_end_reached")";
    if (!facts.started && facts.denied) {
        if (reached)
            body += ',';
        body += R"("start_not_permitted")";
    }
    body += R"(],"reporting_currency":")" + file.currency;
    body += R"(","timer_initial_ms":")" + std::to_string(file.timer.initial_main_ms);
    body += R"(","timer_maximum_ms":)";
    const auto limit = file.timer.maximum_main_ms;
    body += limit ? '"' + std::to_string(*limit) + '"' : "null";
    body += R"(,"rule_count":")" + std::to_string(rules);
    body += R"(","milestone_count":")" + std::to_string(milestones);
    body += R"(","providers":[{"provider":"twitch","configured":)";
    body += twitch ? "true" : "false";
    body += R"(,"linked":)";
    body += provider::boolean(facts.links.twitch);
    body += R"(},{"provider":"streamelements","configured":)";
    body += se ? "true" : "false";
    body += R"(,"linked":)";
    body += provider::boolean(facts.links.astro);
    body += "}]}";
    return body;
}
} // namespace

api_negotiation::Reply project(const ServerFileConfiguration &file, Observation facts,
                               std::optional<detail::LiveUnavailable> reason,
                               std::optional<std::int64_t> utc_ms) {
    auto failure = public_reply::failure(503, "unavailable");
    if (reason && *reason != detail::LiveUnavailable::not_started)
        return failure;
    if (file.currency.size() != 3 ||
        !std::ranges::all_of(file.currency, [](char c) { return c >= 'A' && c <= 'Z'; }))
        return failure;

    const auto end = file.timer.config.hard_end_utc_ms;
    const bool check_end = !facts.started && end.has_value();
    if (check_end && !utc_ms)
        return failure;
    try {
        auto body = encode(file, facts, check_end && *end <= *utc_ms);
        if (body.size() <= 65536)
            return {200,
                    {public_reply::no_store, public_reply::json, public_reply::nosniff},
                    std::move(body)};
    } catch (const std::bad_alloc &) {
        // Return the preallocated failure without publishing partial status.
    }
    return failure;
}
} // namespace subathon::server::program::setup
