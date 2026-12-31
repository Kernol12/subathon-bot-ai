// SPDX-License-Identifier: GPL-3.0-or-later
#include "contribution_review_wire.hpp"
#include "json_text.hpp"
#include "public_reply.hpp"
#include "review_routes.hpp"
#include "review_service.hpp"
#include <algorithm>

namespace subathon::server::program::review {
namespace {
using api_negotiation::Reply;
// The members of an object in the order of the contract, with encoded values.
using Fields = std::vector<std::pair<const char *, std::string>>;

std::string object(const Fields &fields) {
    std::string out;
    for (const auto &[name, value] : fields)
        out += (out.empty() ? "{\"" : ",\"") + std::string(name) + "\":" + value;
    return out + '}';
}
// Only for text without a character that JSON escapes.
std::string quote(std::string_view text) { return '"' + std::string(text) + '"'; }
std::string number(auto value) { return quote(std::to_string(value)); }
std::string hex(std::string_view text) {
    return quote(review_detail::bytes(text).toHex().toStdString());
}
std::string array(const auto &items, auto encode) {
    std::string out;
    for (const auto &item : items)
        out += (out.empty() ? "" : ",") + encode(item);
    return '[' + out + ']';
}
// Sorts its own copy: the consent basis uses the order of the rule host.
std::string names(std::vector<credit::Reason> blockers) {
    static constexpr const char *all[]{
        "evidence",  "valuation",        "settlement", "recovery",     "ordinary",
        "financial", "repeated_payment", "author_use", "author_grant", "authority_unavailable",
        "capacity",  "numeric",          "finished"};
    std::ranges::sort(blockers); // the contract has the order of the enum
    return array(blockers, [](auto reason) { return quote(all[std::size_t(reason)]); });
}
Fields about(const credit::Selector &subject) {
    return {{"contribution_id", number(subject.cid.value)},
            {"receipt_id", number(subject.receipt.value)}};
}
Fields about(const auto &request) {
    auto out = about(request.subject);
    out.emplace_back("intent",
                     request.intent == credit::Intent::accept ? "\"accept\"" : "\"reject\"");
    return out;
}
Fields totals(const auto &from) {
    return {{"main_added_ms", number(from.main_added_ms)},
            {"debt_repaid_ms", number(from.debt_repaid_ms)},
            {"cap_loss_ms", number(from.cap_loss_ms)},
            {"micro_points", number(from.micro_points)}};
}
std::string encode(const credit::Award &award) {
    auto out = totals(award);
    out.emplace_back("track_ref", hex(award.track_ref));
    out.emplace_back("crossings", array(award.crossings, [](const auto &crossing) {
                         return object(
                             {{"milestone_ref", hex(crossing.milestone_ref)},
                              {"target_micro_points", number(crossing.target_micro_points)}});
                     }));
    return object(out);
}
std::string encode(const credit::Fraction &value) {
    return object(
        {{"numerator", quote(value.numerator)}, {"denominator", quote(value.denominator)}});
}
std::string encode(const credit::Conversion &shown) {
    static constexpr const char *kinds[]{"fetched", "pinned", "temporary"};
    Fields out{{"currency", quote(shown.currency)},
               {"rate", encode(shown.rate)},
               {"value", encode(shown.value)}};
    if (shown.manual) // A decimal has no character that JSON escapes.
        out.emplace_back(shown.manual->inverse ? "manual_inverse_rate" : "manual_rate",
                         quote(shown.manual->decimal));
    else
        out.emplace_back(
            "sources", array(shown.sources, [](const auto &source) {
                return object(
                    {{"kind", quote(kinds[std::size_t(source.kind)])},
                     {"provider_ref",
                      source.provider_ref.empty() ? std::string("null") : hex(source.provider_ref)},
                     {"day", source.day.empty() ? std::string("null") : quote(source.day)}});
            }));
    return object(out);
}
// ---- Credited support (http-api-credited-support-v1.md) ----
std::string encode(const core::Exact &value) { // always reduced, with the sign above
    return encode(credit::Fraction{boost::multiprecision::numerator(value).str(),
                                   boost::multiprecision::denominator(value).str()});
}
std::string encode(const RefundTimerActual &timer) {
    return object({{"main_removed_ms", number(timer.main_removed)},
                   {"restored_ms", number(timer.restored)},
                   {"deficit_debt_ms", number(timer.deficit_debt)},
                   {"unapplied_main_ms", number(timer.unapplied_main)},
                   {"unapplied_restoration_ms", number(timer.unapplied_restoration)}});
}
std::string encode(const std::optional<FinancialTimerProjection> &shown) {
    static constexpr const char *dispositions[]{"applied", "held", "finished"};
    if (!shown)
        return "null";
    return object({{"disposition", quote(dispositions[std::size_t(shown->timer.disposition)])},
                   {"timer", encode(shown->timer.actual)},
                   {"time_debt_ms", number(shown->time_debt_ms)}});
}
std::string encode(const Refunds &refunds) {
    // By the enums. The list asks for all that is left and makes no choice, so the reasons of an
    // amount that a person states and `unsupported_choice` do not come up here.
    static constexpr const char *refusals[]{
        "exhausted",         "invalid_amount",         "wrong_currency",
        "exceeds_remaining", "original_time_overflow", "target_out_of_range",
        "score_overflow",    "resource_limit"},
        *statuses[]{"unavailable", "unsupported_choice", "choice_required", "debt_overflow",
                    "determined"};
    const auto &balance = refunds.balance;
    std::string time = "null";
    if (balance.time)
        time = object({{"main_ms", number(balance.time->main)},
                       {"restoration_ms", number(balance.time->restoration)},
                       {"unused_main_ms", number(refunds.unused_time.value().main)},
                       {"unused_restoration_ms", number(refunds.unused_time->restoration)}});
    auto unused = refunds.unused_units.begin(); // in the order of the units
    const auto units = array(balance.units, [&unused](const FinancialReversedUnits &unit) {
        const bool score = unit.kind == ApplicationComponentKind::score;
        return object({{"request_ordinal", number(unit.request_ordinal)},
                       {"kind", quote(score ? "score" : "whole_count")},
                       {"cumulative", number(unit.cumulative)},
                       {"unused", number(*unused++)}});
    });
    return object(
        {{"position", number(balance.position)},
         {"accepted_money", encode(balance.accepted_money)},
         {"remaining_money", encode(balance.remaining_money)},
         {"time", time},
         {"units", units},
         {"timer", encode(balance.timer)},
         {"timer_open", balance.timer_open ? "true" : "false"},
         {"refusal",
          refunds.refusal ? quote(refusals[std::size_t(*refunds.refusal)]) : std::string("null")},
         {"status", quote(statuses[std::size_t(refunds.all.status)])},
         {"outcome", encode(refunds.all.outcome)},
         {"stop", encode(refunds.all.stop)},
         {"carry", encode(refunds.all.carry)},
         {"offer", refunds.offer ? quote(refunds.offer->original_decimal) : std::string("null")}});
}
std::string encode(const CreditedTip &tip) {
    static constexpr const char *histories[]{"shown", "reversed", "unavailable"};
    const bool reported =
        tip.settlement == core::UnresolvedSettlementReason::refund_coverage_unverified;
    Fields out{
        {"amount", quote(tip.money.original_decimal)},
        {"currency", quote(tip.money.currency)},
        {"settlement_reason", quote(reported ? "refund_coverage_unverified" : "unclassified")},
        {"comparison_currency", quote(tip.comparison_currency)},
        {"comparison_money", encode(tip.comparison_money)},
        {"history", quote(histories[std::size_t(tip.history)])}};
    if (tip.refunds)
        out.emplace_back("refunds", encode(*tip.refunds));
    return object(out);
}
std::string encode(const CreditedRow &row) {
    static constexpr const char *kinds[]{"cheer", "gift_bundle", "new_subscription",
                                         "reported_resub", "tip"};
    auto out = about(row.subject);
    out.emplace_back("kind", quote(kinds[std::size_t(row.kind)]));
    out.emplace_back("amount", row.amount ? number(*row.amount) : std::string("null"));
    out.emplace_back("arrival_utc_ms", number(row.arrival_utc_ms));
    out.emplace_back("supporter_name",
                     row.supporter_name ? server::quote(*row.supporter_name) : std::string("null"));
    out.emplace_back("timed", row.timed ? "true" : "false");
    // The loss to the cap is a whole number that 64 bits may not hold.
    out.emplace_back(
        "actual", object({{"main_added_ms", number(row.actual.main_added_ms)},
                          {"debt_repaid_ms", number(row.actual.debt_repaid_ms)},
                          {"cap_loss_ms",
                           quote(boost::multiprecision::numerator(row.actual.cap_loss_ms).str())},
                          {"micro_points", number(row.actual.micro_points)}}));
    if (row.tip)
        out.emplace_back("tip", encode(*row.tip));
    return object(out);
}
// A preview and a decision name these four alike.
template <class Status> const char *undecided(Status status) {
    return status == Status::held           ? "held"
           : status == Status::finished     ? "finished"
           : status == Status::needs_resume ? "needs_resume"
           : status == Status::unsupported  ? "unsupported"
                                            : nullptr;
}
Reply ok(std::string body) {
    return {
        200, {public_reply::no_store, public_reply::json, public_reply::nosniff}, std::move(body)};
}
Reply reply(const StopPage &page) {
    static constexpr const char *reasons[]{"no_root_capture",   "capacity", "conflict",
                                           "begin_unavailable", "paused",   "writer_rollback"};
    const auto rows = array(page.stopped, [](const RulePorts::Stopped &row) {
        auto out = about(row.subject);
        out.emplace_back("provider", quote(row.provider));
        out.emplace_back("reason", quote(reasons[std::size_t(row.reason)]));
        return object(out);
    });
    return ok(object(
        {{"stopped", rows}, {"next_after_receipt_id", page.next ? number(*page.next) : "null"}}));
}
template <class T> Reply either(const Result<T> &result, auto encode) {
    const auto *why = std::get_if<Failure>(&result);
    return why ? reply(*why) : encode(std::get<T>(result));
}
} // namespace

Reply answer(const Call &call, std::function<RulePorts *()> rules) {
    Service service({call.writer, call.clock, call.reader, call.current, std::move(rules)});
    if (const auto *r = std::get_if<ListRequest>(&call.request); r && r->stopped)
        return either(service.stopped(call.session, r->after),
                      [](const StopPage &page) { return reply(page); });
    if (const auto *r = std::get_if<ListRequest>(&call.request))
        return either(service.list(call.session, r->after),
                      [](const Page &page) { return reply(page); });
    if (const auto *r = std::get_if<PreviewRequest>(&call.request))
        return either(service.preview(call.session, r->subject, r->intent, r->settle),
                      [&](const credit::Preview &view) { return reply(*r, view); });
    if (const auto *r = std::get_if<ResumeRequest>(&call.request))
        return either(service.resume(call.session, r->subject, r->unit, r->operation_id),
                      [&](Resumed) { return reply(*r); });
    if (const auto *r = std::get_if<CreditedRequest>(&call.request))
        return either(service.credited(call.session, r->after),
                      [](const CreditedPage &page) { return reply(page); });
    const auto &r = std::get<DecisionRequest>(call.request);
    auto out = reply(Failure::unavailable);
    service.decide({call.session, r.subject, r.intent, r.operation_id, r.expected_revision,
                    r.reason, r.settle},
                   [&](const Result<Decided> &result) { // before decide returns
                       out = either(result,
                                    [&](const Decided &decided) { return reply(r, decided); });
                   });
    return out;
}

Reply reply(Failure why) {
    switch (why) {
    case Failure::invalid:
        return public_reply::failure(400, "invalid_primitive");
    case Failure::unauthorized: {
        auto out = public_reply::failure(401, "not_authorized");
        out.headers.push_back({"WWW-Authenticate", "Bearer realm=\"subathon\""});
        return out;
    }
    case Failure::denied:
        return public_reply::failure(403, "not_authorized");
    case Failure::conflict:
        return public_reply::failure(409, "conflict");
    case Failure::outcome_unknown:
        return public_reply::failure(503, "outcome_unknown");
    default:
        return public_reply::failure(503, "unavailable");
    }
}
Reply reply(const Page &page) { return ok(body(page)); }
Reply reply(const CreditedPage &page) {
    // The size counts the mark that would follow this row, as a client gets it.
    std::string rows, sent = R"({"items":[],"next_after_receipt_id":null})";
    for (const auto &row : page.items) {
        const auto next =
            &row == &page.items.back() ? page.next : std::optional(row.subject.receipt.value);
        rows += (rows.empty() ? "" : ",") + encode(row);
        auto longer =
            object({{"items", '[' + rows + ']'},
                    {"next_after_receipt_id", next ? number(*next) : std::string("null")}});
        if (longer.size() > 65536) {
            if (&row == &page.items.front())
                return reply(Failure::unavailable);
            break;
        }
        sent = std::move(longer);
    }
    return ok(std::move(sent));
}
Reply reply(const PreviewRequest &request, const credit::Preview &view) {
    const auto *status = view.status == credit::Status::ready ? "ready" : undecided(view.status);
    if (!status)
        return reply(Failure::unavailable);
    const auto &details = view.details;
    auto out = about(request);
    out.emplace_back("status", quote(status));
    out.emplace_back("blockers", details ? names(details->blockers) : "null");
    out.emplace_back("award", details && details->award ? encode(*details->award) : "null");
    out.emplace_back(
        "expected_revision",
        view.basis ? hex({reinterpret_cast<const char *>(view.basis->data()), view.basis->size()})
                   : "null");
    if (view.conversion)
        out.emplace_back("conversion", encode(*view.conversion));
    auto body = object(out);
    // The bounds of the contract stay below this. Without a conversion nothing changes.
    if (view.conversion && body.size() > 65536)
        return reply(Failure::unavailable);
    return ok(std::move(body));
}
Reply reply(const DecisionRequest &request, const Decided &decided) {
    using enum credit::DecisionStatus;
    auto out = about(request);
    if (decided.status == applied || decided.status == rejected) {
        out.emplace_back("operation_id", hex(request.operation_id));
        out.emplace_back("status", decided.status == applied ? "\"applied\"" : "\"rejected\"");
        out.emplace_back("actual", decided.actual ? object(totals(*decided.actual)) : "null");
        return ok(object(out));
    }
    const auto *status = undecided(decided.status);
    if (!status)
        return reply(Failure::unavailable);
    out.emplace_back("status", quote(status));
    out.emplace_back("blockers", decided.blockers ? names(*decided.blockers) : "null");
    return ok(object(out));
}
Reply reply(const ResumeRequest &request) {
    auto out = about(request.subject);
    out.emplace_back("unit", quote(request.unit));
    out.emplace_back("operation_id", hex(request.operation_id));
    out.emplace_back("status", "\"resumed\"");
    return ok(object(out));
}
} // namespace subathon::server::program::review
