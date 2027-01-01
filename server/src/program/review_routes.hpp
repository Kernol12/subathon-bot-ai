// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1330: the owner's four routes for held Twitch contributions and StreamElements tips
// (docs/contracts/http-api-contribution-review-v1.md), the read of credited support and the three
// routes of a reported refund (#2029, docs/contracts/http-api-credited-support-v1.md and
// http-api-support-refund-v1.md) over the service in review_service.hpp.
// Most programs that link the Host do not link the service. So the Host decodes a request and
// hands it to a port, and only review_reply.cpp, beside the service, makes the answer.
#include "protected_post.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <subathon/core/receipt.hpp>
#include <subathon/core/time_debt.hpp>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/reviewed_credit.hpp>
#include <subathon/server/sqlite_writer.hpp>
#include <variant>
#include <vector>

namespace subathon::server::program {
class RulePorts;
}
namespace subathon::server::program::review {
namespace credit = reviewed_credit;
inline constexpr std::string_view capability = "api.contribution-review.v1",
                                  credited_capability = "api.credited-support.v1",
                                  refund_capability = "api.support-refund.v1",
                                  previews_capability = "api.review-previews.v1";
// Of review_service.hpp.
enum class Failure;
struct Page;
struct CreditedPage;
struct Decided;

struct ListRequest {
    std::optional<std::uint64_t> after;
    bool stopped =
        false; // The stopped automatic credits instead of the held contributions (#1986).
};
struct PreviewRequest {
    credit::Selector subject;
    credit::Intent intent;
    credit::Settle settle{}; // Only with an Accept, as in a decision.
};
// #1677: one to five of them by rising receipt, and no ID twice.
struct PreviewsRequest {
    std::vector<PreviewRequest> items;
};
struct DecisionRequest {
    credit::Selector subject;
    credit::Intent intent;
    std::string operation_id; // decoded bytes
    credit::Basis expected_revision;
    std::string reason;
    credit::Settle settle{};
};
struct ResumeRequest {
    credit::Selector subject;
    std::string unit, operation_id; // the operation in decoded bytes
};
struct CreditedRequest {
    std::optional<std::uint64_t> after;
};
struct RefundPreviewRequest {
    credit::Selector subject;
    core::ReceiptMoney money;
};
struct RefundRecordRequest : RefundPreviewRequest {
    std::int64_t position;
    std::string operation_id; // decoded bytes
    credit::Basis expected_revision;
    std::string reason;
    core::RefundDeficitPolicy policy;
};
struct RefundHistoryRequest {
    credit::Selector subject;
    std::int64_t position; // zero for the latest
};
using Request =
    std::variant<ListRequest, PreviewRequest, DecisionRequest, ResumeRequest, CreditedRequest,
                 RefundPreviewRequest, RefundRecordRequest, RefundHistoryRequest, PreviewsRequest>;

// The nine POSTs in this order, each with the check of its closed body for the IO owner.
enum class Route {
    list,
    preview,
    decision,
    resume,
    credited,
    refund_preview,
    refund,
    history,
    previews
};
const std::array<protected_post::PostRoute, 9> &routes();
// The same check, which also gives the request. `out` is a new Request.
std::optional<auth_body::BodyCause> decode(Route, std::span<const std::byte> body, Request &out);

// One request on the Qt owner. The references are borrowed for the call only.
struct Call {
    SqliteWriter &writer;
    CurrentSessionClock &clock;
    SqliteReader &reader;
    std::function<bool()> current; // the pinned policy
    SessionLookupRequest session;
    Request request;
};
// Answers before it returns. An empty port means 503 `unavailable`.
using Port = std::function<api_negotiation::Reply(const Call &)>;

// The port's work: one service for this call, with the rule host that `rules` gives now.
api_negotiation::Reply answer(const Call &, std::function<RulePorts *()> rules);
// The bodies and codes of the contract, §§3 to 6.
api_negotiation::Reply reply(Failure);
api_negotiation::Reply reply(const Page &);
// The longest run of whole rows within 65,536 bytes. Without room for the first: unavailable.
api_negotiation::Reply reply(const CreditedPage &);
api_negotiation::Reply reply(const PreviewRequest &, const credit::Preview &);
api_negotiation::Reply reply(const DecisionRequest &, const Decided &);
api_negotiation::Reply reply(const ResumeRequest &);
} // namespace subathon::server::program::review
