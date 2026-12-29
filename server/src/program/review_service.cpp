// SPDX-License-Identifier: GPL-3.0-or-later
#include "review_service.hpp"

#include "contribution_review_wire.hpp"
#include "json_text.hpp"
#include "review_bounds.hpp"
#include "setup_status.hpp"
#include <sodium.h>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/sqlite_account_sessions.hpp>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_receipts.hpp>
#include <subathon/server/streamelements_intake_profile.hpp>
#include <subathon/server/twitch_intake_profile.hpp>

namespace subathon::server::program::review {
namespace {
using credit::Access;
using review_detail::require;
constexpr std::size_t page_rows = 16, page_bytes = 65536;

std::string hex(std::string_view text) { return review_detail::bytes(text).toHex().toStdString(); }

// The signed-in owner of one call. Every check reads session, account and permission graph again
// on the borrowed session. The owner may see and decide every held contribution (board.315 A1), so
// the facts of a check change nothing.
class Owner final : public credit::Reviewer {
  public:
    Owner(const Ports &ports, const SessionLookupRequest &proof) : ports_(ports), proof_(proof) {}
    credit::Decision now(const SqliteWorkSession &s) {
        refused = Failure::unavailable;
        AccountSessionReadScope scope;
        randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
        SqliteAccountSessionUnit accounts(s, scope);
        std::string revision;
        const auto access = milestone::authorize(
            ports_.current(), proof_, accounts, ports_.clock,
            [&](const ResolvedAccountSession &actor) {
                const auto trust = combined_permission_graph_trust();
                const auto read =
                    SqlitePermissionGraphUnit(s, actor.installation_ref, trust).load();
                const auto *graph = std::get_if<StoredPermissionGraph>(&read);
                const auto owner = setup::owner(graph, actor.account_ref);
                if (owner == milestone::Access::permit) {
                    who = {ApplicationPrincipalKind::account, actor.installation_ref,
                           actor.account_ref};
                    revision = std::to_string(graph->revision);
                }
                return owner;
            });
        if (access == milestone::Access::permit)
            return {Access::permit, revision};
        if (access == milestone::Access::unavailable)
            return {};
        refused = access == milestone::Access::denied ? Failure::denied : Failure::unauthorized;
        return {Access::denied, {}};
    }
    // One read, only for an answer that this owner may have, ended by its rollback. Else `refused`.
    bool read(const std::function<void(const SqliteWorkSession &)> &body) {
        bool answered = false;
        const auto work = ports_.writer.run_idle_owner_work([&](const auto &context) -> QVariant {
            const auto s = context.begin();
            try {
                if (now(s).access == Access::permit) {
                    body(s);
                    answered = now(s).access == Access::permit;
                }
            } catch (...) {
                answered = false; // Unreadable or damaged.
            }
            (void)s.cleanup();
            return {};
        });
        return answered && work.transaction == TransactionOutcome::rolled_back &&
               work.error == WorkError::not_committed;
    }
    credit::Decision check(const SqliteWorkSession &s, credit::Check,
                           const ApplicationPrincipalBinding &asked, const SessionLookupRequest &,
                           const credit::Details *) override {
        return same(s, asked);
    }
    credit::Decision check_stored(const SqliteWorkSession &s, credit::Check,
                                  const ApplicationPrincipalBinding &asked,
                                  const SessionLookupRequest &,
                                  const credit::StoredDecision &) override {
        return same(s, asked);
    }
    credit::Decision check_resume(const SqliteWorkSession &s, credit::Check,
                                  const ApplicationPrincipalBinding &asked,
                                  const SessionLookupRequest &,
                                  const credit::AttemptFacts *) override {
        return same(s, asked);
    }
    ApplicationPrincipalBinding who;       // of the last permitted check
    Failure refused{Failure::unavailable}; // of the last check, unavailable after a permit

  private:
    credit::Decision same(const SqliteWorkSession &s, const ApplicationPrincipalBinding &asked) {
        const auto decision = now(s);
        return asked.kind == who.kind && asked.installation_ref == who.installation_ref &&
                       asked.principal_ref == who.principal_ref
                   ? decision
                   : credit::Decision{};
    }
    const Ports &ports_;
    const SessionLookupRequest &proof_;
};

RulePorts *host(const Ports &ports) {
    auto *rules = ports.current() ? ports.rules() : nullptr;
    return rules && !rules->stopped() ? rules : nullptr;
}

std::string number(auto value) { return quote(std::to_string(value)); }

Row shown(const RulePorts::Held &held) {
    const auto &original = held.original.inputs.current_contribution->contribution;
    const auto &facts = original.original_facts;
    Row row{{original.id, original.original_receipt_id},
            {},
            {},
            original.original_arrival.server_timestamp_utc_ms,
            facts.actor_display_name,
            {},
            {}};
    // The lookup has compared the type with the normalized input.
    if (facts.event_type == "streamelements.tip.completed") {
        row.kind = Kind::tip;
        row.tip = Tip{facts.money.value(), original.state.conditions.settlement_admission.reason,
                      held.original.reasons};
    } else if (facts.event_type == "twitch.channel.cheer")
        row.kind = Kind::cheer;
    else if (facts.event_type == "twitch.channel.subscription.gift")
        row.kind = Kind::gift_bundle;
    else if (facts.event_type == "twitch.channel.subscribe")
        row.kind = Kind::new_subscription;
    else {
        require(facts.event_type == "twitch.channel.subscription.message");
        row.kind = Kind::reported_resub;
    }
    for (const auto &fact : held.original.arrival.facts)
        if (const auto *count = std::get_if<core::RuleCount>(&fact))
            row.amount = count->value;
    require(row.amount.has_value() == (row.kind == Kind::cheer || row.kind == Kind::gift_bundle));
    require(!row.supporter_name || review_detail::utf8(*row.supporter_name));
    if (held.attempts.open)
        row.resume_unit = "U" + std::to_string(held.attempts.count);
    row.automatic = held.automatic;
    require(!row.automatic || row.resume_unit);
    return row;
}

Page held(const SqliteWorkSession &s, const RulePorts &rules, const std::string &installation,
          std::uint64_t after) {
    auto keys = s.execute(
        {"SELECT r.contribution_id,r.receipt_id FROM main.subathon_rule_intake r "
         "INDEXED BY subathon_rule_intake_work "
         "WHERE r.installation=? AND r.phase=3 AND r.receipt_id>? "
         // Not a rejected one, if the contribution and its only decision agree.
         "AND NOT(EXISTS(SELECT 1 FROM main.subathon_contributions c "
         "WHERE c.contribution_id=r.contribution_id AND c.original_receipt_id=r.receipt_id "
         "AND c.review=3 AND c.application=0) "
         "AND EXISTS(SELECT 1 FROM main.subathon_review_entries e "
         "WHERE e.contribution_id=r.contribution_id AND e.decision_kind=2 AND e.status=2 "
         "AND e.installation_ref=r.installation AND e.receipt_id=r.receipt_id "
         "AND e.application_scope IS NULL AND e.application_ref IS NULL) "
         "AND (SELECT count(*) FROM (SELECT 1 FROM main.subathon_review_entries e "
         "WHERE e.contribution_id=r.contribution_id AND e.decision_kind IS NOT NULL LIMIT 2))=1) "
         // Not one of another provider, if the receipt and its entry agree.
         "AND NOT EXISTS(SELECT 1 FROM main.subathon_receipts o "
         "JOIN main.subathon_intake_entries e USING(receipt_id,provider) "
         "WHERE o.receipt_id=r.receipt_id AND e.attempt_ordinal=r.attempt_ordinal "
         "AND e.installation=r.installation AND o.provider NOT IN (?,?)) "
         "ORDER BY r.receipt_id LIMIT ?",
         {review_detail::bytes(installation), encode_receipt_uint64(after),
          review_detail::bytes(twitch_intake::provider),
          review_detail::bytes(streamelements_intake::provider), qint64(page_rows + 1)}});
    // Automatic credits with an open attempt. The root of a receipt is its capture reference
    // without "/arrival", so the primary key finds the attempts. One that names the receipt under
    // another root is damage, which the full check below refuses. No index finds it, so this second
    // search reads all attempts of the installation, once for a page and only when a waiting row
    // has no open attempt under its own root.
    keys += s.execute({"SELECT r.contribution_id,r.receipt_id FROM main.subathon_rule_intake r "
                       "INDEXED BY subathon_rule_intake_work "
                       "WHERE r.installation=? AND r.phase=2 AND r.receipt_id>? "
                       "AND (EXISTS(SELECT 1 FROM main.subathon_rule_chain_attempts a "
                       "WHERE a.installation_ref=r.installation "
                       "AND a.root_ref=substr(r.capture_ref,1,length(r.capture_ref)-8) "
                       "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_units u "
                       "WHERE u.installation_ref=a.installation_ref AND u.root_ref=a.root_ref "
                       "AND u.unit_ref=a.unit_ref) "
                       "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_closures c "
                       "WHERE c.installation_ref=a.installation_ref AND c.root_ref=a.root_ref "
                       "AND c.unit_ref=a.unit_ref)) "
                       "OR r.receipt_id IN(SELECT a.receipt_id "
                       "FROM main.subathon_rule_chain_attempts a "
                       "WHERE a.installation_ref=? AND a.receipt_id IS NOT NULL "
                       "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_units u "
                       "WHERE u.installation_ref=a.installation_ref AND u.root_ref=a.root_ref "
                       "AND u.unit_ref=a.unit_ref) "
                       "AND NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_closures c "
                       "WHERE c.installation_ref=a.installation_ref AND c.root_ref=a.root_ref "
                       "AND c.unit_ref=a.unit_ref))) "
                       "ORDER BY r.receipt_id LIMIT ?",
                       {review_detail::bytes(installation), encode_receipt_uint64(after),
                        review_detail::bytes(installation), qint64(page_rows + 1)}});
    std::ranges::sort(keys, {},
                      [](const auto &key) { return decode_receipt_uint64(key[1].toByteArray()); });
    Page page;
    for (std::size_t i = 0; i < std::min<std::size_t>(keys.size(), page_rows); ++i) {
        const credit::Selector subject{decode_contribution_id(keys[i][0].toByteArray()),
                                       {decode_receipt_uint64(keys[i][1].toByteArray())}};
        auto longer = page;
        longer.items.push_back(shown(rules.owned_original(s, installation, subject)));
        longer.next.reset();
        if (i + 1 < std::size_t(keys.size()))
            longer.next = subject.receipt.value;
        if (body(longer).size() > page_bytes) {
            require(i != 0);
            break;
        }
        page = std::move(longer);
    }
    return page;
}

std::optional<Totals> totals(const std::vector<ApplicationEffect> &effects) {
    Totals sum;
    bool valid = true;
    const auto add = [&](std::int64_t &total, std::int64_t units) {
        valid = valid && !__builtin_add_overflow(total, units, &total);
    };
    for (const auto &effect : effects)
        for (const auto &c : effect.components) {
            using enum ApplicationComponentKind;
            if (c.kind == main_delta)
                add(sum.main_added_ms, c.units);
            else if (c.kind == debt_delta)
                valid = valid &&
                        !__builtin_sub_overflow(sum.debt_repaid_ms, c.units, &sum.debt_repaid_ms);
            else if (c.kind == cap_limited_time)
                add(sum.cap_loss_ms, c.units);
            else if (c.kind == score)
                add(sum.micro_points, c.units);
            else
                valid = false;
        }
    return valid ? std::optional(sum) : std::nullopt;
}
Result<Decided> answer(const credit::DecisionReply &reply, Failure refused) {
    using enum credit::DecisionStatus;
    switch (reply.status) {
    case applied:
    case rejected:
    case repeated: {
        if (reply.stored.value().intent == credit::Intent::reject)
            return Decided{rejected, {}, {}};
        const auto actual = totals(reply.stored->effects);
        return actual ? Result<Decided>(Decided{applied, actual, {}}) : Failure::unavailable;
    }
    case held:
    case finished:
        return Decided{reply.status,
                       {},
                       reply.details ? std::optional(reply.details->blockers) : std::nullopt};
    case needs_resume:
    case unsupported:
        return Decided{reply.status, {}, {}};
    case conflict:
    case stale:
        return Failure::conflict;
    case denied:
    case unavailable:
        return refused;
    case uncertain:
        return Failure::outcome_unknown;
    default:
        return Failure::unavailable;
    }
}
} // namespace

std::string body(const Page &page) {
    const auto tip = [](const Tip &t) {
        static constexpr const char *names[]{
            "evidence_review_required",  "settlement_review_required",
            "settlement_record_only",    "missing_rate",
            "valuation_unresolved",      "paused",
            "repeated_payment_reference"};
        std::string reasons;
        for (const auto reason : t.reasons)
            reasons += (reasons.empty() ? "" : ",") + quote(names[int(reason)]);
        const bool reported =
            t.settlement == core::UnresolvedSettlementReason::refund_coverage_unverified;
        return R"(,"tip":{"amount":)" + quote(t.money.original_decimal) + R"(,"currency":)" +
               quote(t.money.currency) + R"(,"settlement_reason":)" +
               quote(reported ? "refund_coverage_unverified" : "unclassified") + R"(,"reasons":[)" +
               reasons + "]}";
    };
    std::string out = R"({"items":[)";
    for (const auto &row : page.items) {
        static constexpr const char *kinds[]{"cheer", "gift_bundle", "new_subscription",
                                             "reported_resub", "tip"};
        if (&row != &page.items.front())
            out += ',';
        out += R"({"contribution_id":)" + number(row.subject.cid.value) + R"(,"receipt_id":)" +
               number(row.subject.receipt.value) + R"(,"kind":)" + quote(kinds[int(row.kind)]) +
               R"(,"amount":)" + (row.amount ? number(*row.amount) : "null") +
               R"(,"arrival_utc_ms":)" + number(row.arrival_utc_ms) + R"(,"supporter_name":)" +
               (row.supporter_name ? quote(*row.supporter_name) : "null") + R"(,"needs_resume":)" +
               (row.resume_unit ? "true" : "false") + R"(,"resume_unit":)" +
               (row.resume_unit ? quote(*row.resume_unit) : "null") +
               (row.automatic ? R"(,"automatic":true)" : "") +
               (row.tip ? tip(*row.tip) : std::string()) + '}';
    }
    return out + R"(],"next_after_receipt_id":)" + (page.next ? number(*page.next) : "null") + '}';
}

Result<Page> Service::list(const SessionLookupRequest &session,
                           std::optional<std::uint64_t> after) {
    if (after == 0u)
        return Failure::invalid;
    const auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    Page page;
    if (!owner.read([&](const auto &s) {
            page = held(s, *rules, owner.who.installation_ref, after.value_or(0));
        }))
        return owner.refused;
    return page;
}

Result<StopPage> Service::stopped(const SessionLookupRequest &session,
                                  std::optional<std::uint64_t> after) {
    if (after == 0u)
        return Failure::invalid;
    const auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    StopPage page;
    if (!owner.read([&](const auto &s) {
            const auto keys =
                s.execute({"SELECT contribution_id,receipt_id FROM main.subathon_rule_intake "
                           "INDEXED BY subathon_rule_intake_work "
                           "WHERE installation=? AND phase=2 AND receipt_id>? "
                           "ORDER BY receipt_id LIMIT ?",
                           {review_detail::bytes(owner.who.installation_ref),
                            encode_receipt_uint64(after.value_or(0)), qint64(page_rows + 1)}});
            std::vector<credit::Selector> subjects;
            for (const auto &key : keys.first(std::min<qsizetype>(keys.size(), page_rows)))
                subjects.push_back({decode_contribution_id(key[0].toByteArray()),
                                    {decode_receipt_uint64(key[1].toByteArray())}});
            page.stopped = rules->known_stops(s, owner.who.installation_ref, subjects);
            if (std::size_t(keys.size()) > page_rows)
                page.next = subjects.back().receipt.value;
        }))
        return owner.refused;
    return page;
}

Result<credit::Preview> Service::preview(const SessionLookupRequest &session,
                                         credit::Selector subject, credit::Intent intent,
                                         credit::Settle settle) {
    if (!subject.receipt.value || !chosen(intent, settle))
        return Failure::invalid;
    auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    if (!owner.read([](const auto &) {}))
        return owner.refused;
    auto view = rules->preview_review({owner.who, subject, intent, {}, settle}, session, &owner);
    using enum credit::Status;
    if (view.status == inert || view.status == denied || view.status == unavailable)
        return owner.refused;
    return view;
}

void Service::decide(const Decide &asked, std::function<void(Result<Decided>)> done) {
    if (!done)
        done = [](const auto &) {};
    if (!asked.subject.receipt.value || !operation(asked.operation_id) || !reasoned(asked.reason) ||
        !review_detail::utf8(asked.reason) || !chosen(asked.intent, asked.settle))
        return done(Failure::invalid);
    auto *rules = host(ports_);
    if (!rules)
        return done(Failure::unavailable);
    Owner owner(ports_, asked.session);
    if (!owner.read([](const auto &) {}))
        return done(owner.refused);
    const auto id = hex(asked.operation_id);
    bool credited = false;
    const auto reply =
        rules->decide_review({owner.who, asked.subject, asked.intent, asked.expected_revision, id,
                              id, asked.reason, asked.settle},
                             asked.session, &owner, &credited);
    auto result = answer(reply, owner.refused);
    if (credited && !rules->reread(ports_.reader))
        result = Failure::unavailable;
    done(std::move(result));
}

Result<Resumed> Service::resume(const SessionLookupRequest &session, credit::Selector subject,
                                const std::string &unit, const std::string &operation_id) {
    if (!subject.receipt.value || !numbered(unit) || !operation(operation_id))
        return Failure::invalid;
    auto *rules = host(ports_);
    if (!rules)
        return Failure::unavailable;
    Owner owner(ports_, session);
    if (!owner.read([](const auto &) {}))
        return owner.refused;
    const auto reply =
        rules->resume_owned({owner.who, subject, unit, hex(operation_id)}, session, &owner);
    using enum credit::ResumeStatus;
    switch (reply.status) {
    case resumed:
    case repeated:
        return Resumed{};
    case wrong_target:
        return Failure::conflict;
    case denied:
    case unavailable:
        return owner.refused;
    case uncertain:
        return Failure::outcome_unknown;
    default:
        return Failure::unavailable;
    }
}
} // namespace subathon::server::program::review
