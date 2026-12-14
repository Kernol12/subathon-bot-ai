// SPDX-License-Identifier: GPL-3.0-or-later
#include "polling_private.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <tuple>

namespace subathon::betterplace {
namespace {
using Integer = std::int64_t;
using Failure = PollFailure;
using Refusal = DispatchRefusal;
using Connection = server::ConnectorConnection;
constexpr std::size_t header_limit = 8192, body_limit = 262144;
constexpr Integer timeout = 10000, spacing = 60000;
constexpr std::array<Integer, 4> retry_delays{60000, 300000, 900000, 3600000};

bool valid_selection(const PublicPollSelection &s) {
    if (s.fundraiser_id.empty() || s.fundraiser_id.size() > 19 || s.fundraiser_id.front() == '0')
        return false;
    Integer id{};
    const auto end = s.fundraiser_id.data() + s.fundraiser_id.size();
    const auto parsed = std::from_chars(s.fundraiser_id.data(), end, id);
    if (parsed.ec != std::errc{} || parsed.ptr != end || id <= 0)
        return false;
    if (s.qualified_currency &&
        (s.qualified_currency->size() != 3 ||
         !std::ranges::all_of(*s.qualified_currency, [](char c) { return c >= 'A' && c <= 'Z'; })))
        return false;
    return !s.installation.empty() && !s.generation.empty() && !s.configuration_revision.empty() &&
           !s.profile_revision.empty() && !s.reservation.empty() && s.epoch >= 0 &&
           s.source_revision >= 0 && s.policy_revision >= 0 &&
           (s.intent == Intent::due || s.intent == Intent::manual) &&
           (s.route == Route::detail || s.route == Route::opinions) && s.page > 0 && s.per_page > 0;
}

bool within_limits(const PublicPollSelection &s) {
    if (s.route == Route::opinions && (s.page > static_cast<Integer>(detail::round_limit) ||
                                       s.per_page > static_cast<Integer>(detail::page_limit)))
        return false;
    // Bound opaque inputs before copying a selection into a dispatch or projection.
    for (const auto *ref : {&s.installation, &s.generation, &s.configuration_revision,
                            &s.profile_revision, &s.reservation})
        if (ref->size() > 4096)
            return false;
    return true;
}

std::string target(const PublicPollSelection &selection) {
    auto url =
        "https://api.betterplace.org/de/api_v4/fundraising_events/" + selection.fundraiser_id;
    if (selection.route == Route::detail)
        return url + ".json";
    return url + "/opinions.json?order=confirmed_at%3ADESC%7Cid%3ADESC&page=" +
           std::to_string(selection.page) + "&per_page=" + std::to_string(selection.per_page);
}

// A new reservation or a switch of intent/route cannot restore denied access.
auto source(const PublicPollSelection &s) {
    return std::tie(s.installation, s.fundraiser_id, s.epoch, s.generation, s.source_revision,
                    s.policy_revision, s.configuration_revision, s.profile_revision);
}

bool follows(const Elapsed &sample, const std::optional<Elapsed> &previous) {
    return !sample.basis.empty() && sample.basis.size() <= 4096 && sample.ms >= 0 &&
           (!previous ||
            (previous->ms >= 0 && sample.basis == previous->basis && sample.ms >= previous->ms));
}

Failure transport_error(TransportFailure failure) {
    switch (failure) {
    case TransportFailure::timeout:
        return Failure::timeout;
    case TransportFailure::cancelled:
        return Failure::cancelled;
    case TransportFailure::transport:
        return Failure::transport;
    case TransportFailure::framing:
        return Failure::framing;
    case TransportFailure::resource_limit:
        return Failure::resource_limit;
    }
    return Failure::transport;
}

PollResult validate(const PublicHttpResult &reply, bool timed, detail::RetryAfter &wait,
                    std::optional<OpinionRound> &round) {
    if (const auto *failure = std::get_if<TransportFailure>(&reply.result))
        return transport_error(*failure);
    const auto &frame = std::get<PublicFrame>(reply.result);
    if (frame.body.size() > body_limit || frame.encoded_bytes > body_limit ||
        frame.headers.size() > header_limit)
        return Failure::resource_limit;
    auto remaining = header_limit;
    for (const auto &[name, value] : frame.headers) {
        if (name.empty())
            return Failure::framing;
        if (name.size() > remaining || value.size() > remaining - name.size())
            return Failure::resource_limit;
        remaining -= name.size() + value.size();
    }
    if (timed && reply.received->ms - reply.request.sent.ms >= timeout)
        return Failure::expired;
    if (frame.status == 429 || frame.status == 503)
        wait = detail::retry_after(frame, reply.receipt_utc_ms);
    if (frame.status == 429)
        return Failure::limited;
    if (frame.status >= 500 && frame.status <= 599)
        return Failure::unavailable;
    if (frame.status == 401 || frame.status == 403 || frame.status == 404)
        return Failure::selection_unavailable;
    if (frame.status != 200)
        return Failure::http_failure;
    if (!timed)
        return Failure::framing;
    const auto &selection = reply.request.selection;
    if (selection.route == Route::opinions && round &&
        (source(round->first_request) != source(selection) ||
         round->first_request.qualified_currency != selection.qualified_currency))
        round.reset();
    return detail::project(selection, frame.body, reply.receipt_utc_ms, round);
}

void failed(PublicPollState &state, RouteState &route, const PublicHttpResult &reply,
            Failure failure, detail::RetryAfter wait) {
    if (failure == Failure::cancelled)
        return;
    route.connection = Connection::disconnected;
    if (failure == Failure::selection_unavailable)
        state.unavailable_selection = reply.request.selection;
    const auto index = std::min<std::size_t>(route.failures, retry_delays.size() - 1);
    route.failures = static_cast<unsigned>(index + 1);
    route.provider_wait_ms = wait.delay_ms;
    const auto delay = std::max(retry_delays[index], wait.delay_ms.value_or(0));
    if (!reply.received || state.wait_unresolved || wait.unresolved ||
        reply.received->ms > std::numeric_limits<Integer>::max() - delay) {
        state.wait_unresolved = true;
        route.retry_at_ms.reset();
    } else {
        route.retry_at_ms = reply.received->ms + delay;
    }
}
} // namespace

Dispatch next_public_poll(PublicPollState &state, std::optional<Elapsed> now) {
    if (state.in_flight)
        return Refusal::already_in_flight;
    if (!state.selection || !valid_selection(*state.selection))
        return Refusal::selection_unavailable;
    const auto &selection = *state.selection;
    if (!within_limits(selection))
        return Refusal::resource_limit;
    if (state.unavailable_selection && source(*state.unavailable_selection) == source(selection))
        return Refusal::selection_unavailable;
    if (state.wait_unresolved || !now || !follows(*now, state.last_sample) ||
        !follows(*now, state.last_send))
        return Refusal::elapsed_unavailable;
    state.last_sample = now;
    if ((state.last_send && now->ms - state.last_send->ms < spacing) ||
        now->ms < state.detail.retry_at_ms.value_or(0) ||
        now->ms < state.opinions.retry_at_ms.value_or(0))
        return Refusal::not_due;
    PublicRequest request{selection,  *now,   target(selection), header_limit, body_limit,
                          body_limit, timeout};
    state.unavailable_selection.reset();
    state.in_flight = request;
    state.last_send = std::move(now);
    return request;
}

PollResult complete_public_poll(PublicPollState &state, PublicHttpResult reply) {
    // A foreign receipt cannot consume the pending request. A superseded request
    // may finish, but none of its response facts enter the new selection.
    if (!state.in_flight || *state.in_flight != reply.request)
        return Failure::stale_selection;
    state.in_flight.reset();
    const auto &request = reply.request;
    if (!state.selection || request.selection != *state.selection ||
        !valid_selection(request.selection) || !within_limits(request.selection) ||
        request.url != target(request.selection) || request.max_header_bytes != header_limit ||
        request.max_encoded_bytes != body_limit || request.max_decoded_bytes != body_limit ||
        request.timeout_ms != timeout)
        return Failure::stale_selection;

    const bool timed = reply.received && follows(*reply.received, state.last_sample) &&
                       request.sent.ms >= 0 && reply.received->basis == request.sent.basis &&
                       reply.received->ms >= request.sent.ms;
    if (timed)
        state.last_sample = reply.received;
    else
        state.wait_unresolved = true;
    detail::RetryAfter wait;
    auto result = validate(reply, timed, wait, state.round);
    auto &route = request.selection.route == Route::detail ? state.detail : state.opinions;
    if (const auto *failure = std::get_if<Failure>(&result))
        failed(state, route, reply, *failure, wait);
    else
        route = RouteState{Connection::connected, reply.received, 0, {}, {}};
    return result;
}

server::ConnectorReport PublicPollState::report() const {
    using namespace server;
    ConnectorReport report;
    auto &event = report.capabilities.events[betterplace::detail::opinion_type];
    event.support = ConnectorSupport::supported;
    event.fields[ConnectorEventField::source_timestamp] = ConnectorSupport::supported;
    event.fields[ConnectorEventField::actor_display_name] = ConnectorSupport::supported;
    report.account_consent = ConnectorConsent::not_required;
    if (!selection || !valid_selection(*selection)) {
        report.installation = ConnectorInstallation::missing;
        return report;
    }
    report.installation = ConnectorInstallation::not_required;
    report.gap = supplied_gap.value_or(ConnectorGap::unknown);
    if (detail.connection == Connection::disconnected ||
        opinions.connection == Connection::disconnected)
        report.connection = Connection::disconnected;
    else if (detail.connection == Connection::connected ||
             opinions.connection == Connection::connected)
        report.connection = Connection::connected;
    else if (in_flight)
        report.connection = Connection::connecting;
    return report;
}
} // namespace subathon::betterplace
