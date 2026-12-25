// SPDX-License-Identifier: GPL-3.0-or-later
#include "public_reply.hpp"
#include "review_routes.hpp"
#include "review_service.hpp"

namespace subathon::server::program::review {
namespace {
// Stub of the tests commit: every answer is 503.
api_negotiation::Reply stub() { return public_reply::failure(503, "unavailable"); }
} // namespace
api_negotiation::Reply answer(const Call &, std::function<RulePorts *()>) { return stub(); }
api_negotiation::Reply reply(Failure) { return stub(); }
api_negotiation::Reply reply(const Page &) { return stub(); }
api_negotiation::Reply reply(const PreviewRequest &, const credit::Preview &) { return stub(); }
api_negotiation::Reply reply(const DecisionRequest &, const Decided &) { return stub(); }
api_negotiation::Reply reply(const ResumeRequest &) { return stub(); }
} // namespace subathon::server::program::review
