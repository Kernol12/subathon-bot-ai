// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <subathon/server/connector_lifecycle.hpp>
#include <utility>
#include <variant>
#include <vector>

namespace subathon::betterplace {

// #345, frozen r2. Only the offline observation and scheduling subset of 345.s2.
// The caller supplies an exact current reservation. No input confers intake authority.
enum class Route { detail, opinions };
enum class Intent { due, manual };
struct PublicPollSelection {
    std::string installation, fundraiser_id;
    std::int64_t epoch, source_revision, policy_revision;
    std::string generation, configuration_revision, profile_revision;
    std::string reservation;
    Route route;
    Intent intent;
    std::int64_t page{1}, per_page{16};
    // Optional trusted qualification bound to this selection, never a wire hint.
    std::optional<std::string> qualified_currency{};
    bool operator==(const PublicPollSelection &) const = default;
};

struct Elapsed {
    std::string basis;
    std::int64_t ms;
    bool operator==(const Elapsed &) const = default;
};

// One HTTPS GET. The transport has no redirect, cookie or authentication facility.
struct PublicRequest {
    PublicPollSelection selection;
    Elapsed sent;
    std::string url;
    std::size_t max_header_bytes, max_encoded_bytes, max_decoded_bytes;
    std::int64_t timeout_ms;
    bool operator==(const PublicRequest &) const = default;
};
struct PublicFrame {
    int status;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::size_t encoded_bytes;
};
enum class TransportFailure { timeout, cancelled, transport, framing, resource_limit };
struct PublicHttpResult {
    PublicRequest request;
    std::variant<PublicFrame, TransportFailure> result;
    std::optional<Elapsed> received;
    std::optional<std::int64_t> receipt_utc_ms;
};
class PublicHttpPort {
  public:
    virtual ~PublicHttpPort() = default;
    [[nodiscard]] virtual PublicHttpResult exchange(const PublicRequest &) = 0;
};

struct DetailObservation {
    PublicPollSelection selection;
    std::optional<std::int64_t> observed_utc_ms, donated_amount_in_cents, donations_count;
    bool operator==(const DetailObservation &) const = default;
};
struct PublicOpinion {
    // A reported list key only. Identity and activity qualification are still pending.
    std::string opinion_id;
    std::optional<std::int64_t> donated_amount_in_cents;
    server::ConnectorEventObservation observation;
};
enum class RoundStatus { more, complete, round_limit };
struct OpinionPage {
    PublicPollSelection selection;
    std::optional<std::int64_t> receipt_utc_ms;
    std::vector<PublicOpinion> rows;
    RoundStatus round;
};
enum class PollFailure {
    stale_selection,
    timeout,
    cancelled,
    transport,
    framing,
    resource_limit,
    expired,
    invalid_document,
    unproved_page,
    limited,
    unavailable,
    selection_unavailable,
    http_failure
};
using PollResult = std::variant<DetailObservation, OpinionPage, PollFailure>;
enum class DispatchRefusal {
    already_in_flight,
    not_due,
    reconciliation_required,
    elapsed_unavailable,
    stale_selection,
    selection_unavailable,
    resource_limit
};
using Dispatch = std::variant<PublicRequest, DispatchRefusal>;

struct RouteState {
    server::ConnectorConnection connection{server::ConnectorConnection::unknown};
    std::optional<Elapsed> last_success;
    unsigned failures{};
    std::optional<std::int64_t> provider_wait_ms, retry_at_ms;
};
// Bounded transport bookkeeping within one round only. No coverage or seen-item frontier.
struct OpinionRound {
    std::int64_t page, per_page, total_entries, total_pages;
    std::vector<std::string> ids;
    std::optional<std::int64_t> last_known_utc_ms;
    std::string last_timed_id;
    // Page two may continue only the same selected stream and profile.
    PublicPollSelection first_request;
};

// Serialized by the caller for one fundraiser across both routes and both intents.
// Caller replaces selection and supplied_gap. Same-scope reselection preserves waits.
struct PublicPollState final : server::ConnectorAdapter {
    std::optional<PublicPollSelection> selection;
    std::optional<server::ConnectorGap> supplied_gap;
    std::optional<PublicRequest> in_flight;
    std::optional<Elapsed> last_sample, last_send;
    RouteState detail, opinions;
    std::optional<OpinionRound> round;
    bool wait_unresolved{};
    std::optional<PublicPollSelection> unavailable_selection;

    [[nodiscard]] server::ConnectorReport report() const override;
};

// Reserve before exchange. Completion checks the full in-flight receipt and current
// selection first. Both calls update the supplied scheduling state in place.
[[nodiscard]] Dispatch next_public_poll(PublicPollState &, std::optional<Elapsed> now);
[[nodiscard]] PollResult complete_public_poll(PublicPollState &, PublicHttpResult);

} // namespace subathon::betterplace
