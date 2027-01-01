// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1681, contract revision 8: the owner's list, preview, decision and Resume of held Twitch
// contributions and StreamElements tips (#1847), over reviewed_credit.hpp. Typed results only.
// List and Resume also cover the interrupted first automatic credit of either provider.
// review_reply.cpp maps them to HTTP (#1330).
//
// Every call runs on the Qt owner, in this order. The first refusal ends it.
// 1. Input. operation_id is 1 to 113 bytes, a reason 1 to 256 bytes of complete UTF-8, a unit "U"
//    and a canonical decimal from 1 to 4294967295, a receipt at least 1. Contribution 0 is an
//    ordinary one. Else invalid: nothing is read or written.
// 2. The pinned policy and the running rule host of either provider. Without one: unavailable.
//    The service starts no host and never waits for one. No provider has to be connected.
// 3. The session of the request, not a name from the client, gives the account. Missing, expired or
//    revoked: unauthorized. Not the enrolled owner: denied, for every pair, stored or not. An
//    unreadable session, clock or permission graph: unavailable. No grant is asked (board.315 A1).
//    Each check runs again in the transaction of each read and write, on the same borrowed session.
//    A transaction that only reads ends with its rollback.
// 4. The operation. A denial or a failure carries no fact. A denial credits nothing. A failure can
//    follow a credit that stays: see decide.
//
// list: the held originals of this installation, by receipt after the exclusive cursor: Twitch,
// paused on arrival, still pending, and tips with every reason that holds them. Between them the
// automatic originals with an open first attempt, `automatic` with their resume_unit. A tip of
// these has no reason. Both kinds are read in receipt order, at most 17 keys each.
// None with a final decision. One read, ended by its rollback. At
// most 16 rows, and only whole ones within 65,536 bytes of body(). `next` is the last receipt when
// more follow. A first row over that size: unavailable, no rows. The same for damaged or
// contradicting history of an original that this page inspected. It says nothing about later ones.
// The statement that selects them leaves an original out in two cases only. Rejected: the
// contribution is rejected and not applied, and its only decision is a Reject, status 2, of the
// same installation, contribution and receipt, without a link to an operation. Another provider:
// the receipt and the intake entry name the same one. If only one side says so, the original is
// selected and fails its check. The stored record of a Reject is not read here, but whenever its
// decision is used again.
// stopped: the automatic originals after the cursor whose credit stopped without one, and why
// (#1986). One read of at most 16 originals, ended by its rollback. `next` is the last one read
// when more follow, also without any row. One unproved original: unavailable for the whole page.
// preview: ready, held, finished, needs_resume or unsupported, with the details and basis of
// reviewed_credit.hpp. No write. The Accept of a tip carries the owner's choices (credit::Settle).
// Only a ready Accept preview with an explicit rate choice shows the conversion. The owner can ask
// for the recorded rate or supply one decimal in either direction for this tip alone.
// previews (#1677): one to five such previews by rising receipt, in one read. Each starts from the
// state that the ready Accepts before it would leave, and no other row changes that state. One that
// is not possible at all refuses them all. The last owner check is in the same read.
// decide: the operation ID in lowercase hex is both the work key and the decision ref. Applied and
// rejected also stand for the exact repeat, with the effects stored then. conflict: the consent is
// stale, the operation belongs to another request, or another operation decided this exact pair and
// its stored record is verified and may be disclosed. Any doubt about that record: unavailable.
// After every committed credit, also when the answer got lost, the live clock reads the committed
// head and arms its wake from it, and then the milestone progress is read from that head, all in
// the same turn. `done` runs once, after both and before decide returns, and may be empty. One
// failed read: unavailable. The credit stays, and the same request later returns the stored result.
// resume: closes only the named open unit of a pair, reviewed or automatic, without any credit.
// Only a reviewed Accept needs another preview after Resume.
// Until the credit or decision, an exact repeat answers the same and another operation on that unit
// is conflict. A wrong unit is conflict for a reviewed pair, and for an automatic one while an
// attempt is open, else unavailable. After a decision, or for an unproved pair: unavailable.
// A known rollback or an abnormal end after a COMMIT is unavailable, an unknown COMMIT or ROLLBACK
// of a command outcome_unknown. After an unknown or abnormal end the rule host stays stopped until
// a restart. For an automatic row it lets the server credit the original by itself, in a turn after
// the reply: no preview and no decision. Until then the exact repeat is answered, and after the
// credit every Resume is unavailable, as without an attempt that a Resume can close or closed.
// A list, a preview and the first check of a command only read: an unknown ROLLBACK
// there is unavailable.
//
// Examples. The timer is paused at 80,000 ms, the cap is 82,000 ms. 250 bits request 5,000 ms and
// 2,500,000 micro-points on a goal track at zero with targets m1, m2 and m3 at 1, 2 and 4 points.
//   Given the owner previews Accept, expected ready: 2,000 ms added, 0 repaid, 3,000 lost to the
//     cap, 2,500,000 micro-points, crossing m1 then m2. Nothing is written.
//   Given that consent and operation 01, expected applied {2000, 0, 3000, 2500000}. The clock is at
//     82,000 ms, still paused. The same request after a restart and another credit: the same
//     answer. The same operation with another reason: conflict.
//   Given a Reject with operation 02 instead, expected rejected without totals, and no list row.
//   Given two operations with consent for one pair, expected the first decides, the second gets
//     conflict. With the first record damaged it gets unavailable.
//   Given 17 held originals with receipts 1 to 17, expected 1 to 16 and next 16, then 17 and none.
//   Given an attempt U1 that was cut off, expected the row with resume_unit U1, a preview
//     needs_resume without a basis, and after its Resume an Accept in U2 with new consent.
//   Given a tip whose first automatic credit was cut off in U1, expected its `automatic` row
//     without a reason. The timer is still paused. After Resume the server credits the tip once
//     after the pause, at the clock and caps of that time. Then no row.
//   Given 500 bits by Ada at 1234 ms, contribution 7, receipt 12 and the open unit U1, expected
//     body() of one row: {"items":[{"contribution_id":"7","receipt_id":"12","kind":"cheer",
//     "amount":"500","arrival_utc_ms":"1234","supporter_name":"Ada","needs_resume":true,
//     "resume_unit":"U1"}],"next_after_receipt_id":null} without the line breaks and indents.
//
// refund_preview checks a credited StreamElements tip by contribution and receipt for the enrolled
// owner. It takes positive money in the original currency up to all that is left: the offer of the
// list, sent back unchanged, or any exact amount that the owner enters. The preview writes nothing
// and grants no authority. Check again before disclosure and return only after confirmed rollback.
// Show the position, exact accepted and remaining amounts, requested time and points, projected
// timer effects and resulting debt. Preserve absence separately from zero. Show both choices on a
// shortfall and no revision for an impossible choice. Preserve the calculation’s refusal reason. No
// actionable result is available with missing facts or before Start. While the timer runs, the time
// removed, the unapplied time and the debt of a shortfall can still change until the confirmation.
// The report holds the actual effects.
// refund records the owner’s report. It sends no money and makes no claim about provider evidence.
// Require the same pair, money, position and preview revision, an explicit Stop or Carry, an
// operation ID and a reason as for decide. Never select a policy by default. Recheck the owner,
// payment, state and effects in the recording transaction. A stale confirmation changes nothing.
// Return the immutable report receipt, actor, UTC milliseconds, reason, position, money, policy,
// requested and actual effects and resulting debt. Replay requires current execution and disclosure
// rights. An exact repeat returns that result even after other work or restart. Changed intent on
// that key or a competing confirmation at the old position is conflict. Unverified history is
// unavailable.
// A refusal rolls back everything including the new receipt. An unknown command commit or rollback
// is outcome_unknown. Only an acknowledged commit with its verified result permits success. Refresh
// clock and milestones after a new commit. A failed refresh leaves the record in place and gives
// unavailable. Never retry automatically.
// refund_history reads one confirmed tip’s latest (zero) or numbered refund with any later timer
// resolution. Apply both owner checks and confirmed rollback as for credited. Only a proven empty
// history at zero gives no entry. An unproved selection is unavailable. Only the current enrolled
// owner can read a credited StreamElements tip by contribution and original receipt. Do not walk
// the history and set no limit on positions. The lookup of the selected entry still reads the
// earlier progress of the same tip. Zero selects the latest and a positive position selects exactly
// that refund. A negative position or zero receipt is invalid. Missing, contradictory or unreadable
// selected facts give unavailable without a partial answer. Keep the original pair, refund receipt,
// resulting position, source amount spelling and currency, recorded UTC milliseconds, requested
// effects, actual timer disposition and legs, and resulting debt. A verified owner report
// identifies you or another owner at the time and includes reason and explicit policy, even without
// time. Any damaged report is unavailable. For another verified refund the origin is unknown and
// actor, reason and policy are absent. Keep any subsequent timer resolution separate from the
// recorded effects.
#include "intake.hpp"
#include <subathon/server/sqlite_financial_refunds.hpp>

namespace subathon::server::program::review {
namespace credit = reviewed_credit;
enum class Failure { invalid, unauthorized, denied, conflict, unavailable, outcome_unknown };
template <class T> using Result = std::variant<Failure, T>;

enum class Kind { cheer, gift_bundle, new_subscription, reported_resub, tip };
// The money as it was received, and why it is held.
struct Tip {
    core::ReceiptMoney money;
    core::UnresolvedSettlementReason settlement{};
    std::vector<rule_intake::Arrivals::TipReason> reasons; // Empty only in an automatic row.
};
struct Row {
    credit::Selector subject;
    Kind kind{};
    std::optional<std::uint64_t> amount; // Bits or gifts. Never a count for a subscription or tip.
    std::int64_t arrival_utc_ms{};       // The server's time of arrival. Not the provider's.
    std::optional<std::string> supporter_name; // Exact, as shown at arrival. Absent if anonymous.
    std::optional<std::string> resume_unit;    // The open unit of a cut off attempt.
    std::optional<Tip> tip = {};               // Of kind tip only.
    bool automatic{}; // The server credits it itself after a Resume. Then resume_unit is set.
};
struct Page {
    std::vector<Row> items;
    std::optional<std::uint64_t> next;
};
// The list reply, which the size limit counts. Integers are decimal strings. Text stays UTF-8 with
// \" and \\, and \u00xx below 0x20.
std::string body(const Page &);

struct StopPage {
    std::vector<RulePorts::Stopped> stopped;
    std::optional<std::uint64_t> next;
};

struct Totals {
    std::int64_t main_added_ms{}, debt_repaid_ms{}, cap_loss_ms{}, micro_points{};
    bool operator==(const Totals &) const = default;
};

// credited (#2029): the credited originals of this installation and what is left to refund, by
// sqlite-refund-entitlements-v1.md, "Credited support". One read, ended by its rollback, of at most
// 16 whole rows by receipt. A page can end earlier, for space or for the work of the writer. `next`
// is the last receipt when more follow. One contradicting row: unavailable for the whole page.
struct Refunds {
    FinancialPaymentBalance balance;                 // In the currency of the tip.
    std::optional<RefundTimeAllocation> unused_time; // Credited and not requested back yet.
    std::vector<std::int64_t> unused_units;          // The same, in the order of balance.units.
    std::optional<FinancialQuoteRefusal> refusal;    // Of all that is left, not of a smaller part.
    FinancialRefundPreview all{};                    // Of all that is left, without a choice.
    std::optional<core::ReceiptMoney>
        offer; // All that is left as a receipt states it, if possible.
};
struct CreditedTip {
    core::ReceiptMoney money;
    core::Exact comparison_money; // In the currency of the credited plan, never rounded.
    std::string comparison_currency;
    core::UnresolvedSettlementReason settlement{}; // `unclassified` is settled.
    enum class History { shown, reversed, unavailable } history{};
    std::optional<Refunds> refunds; // Of `shown` only.
};
// What one credit really did. Its time additions can lose more to the cap than 64 bits hold.
struct CreditedTotals {
    std::int64_t main_added_ms{}, debt_repaid_ms{};
    core::Exact cap_loss_ms; // whole and never cut off
    std::int64_t micro_points{};
};
struct CreditedRow {
    credit::Selector subject;
    Kind kind{};
    std::optional<std::uint64_t> amount{}; // As in Row, like the name and the arrival.
    std::int64_t arrival_utc_ms{};
    std::optional<std::string> supporter_name{};
    CreditedTotals actual{};
    bool timed{};                     // False: the credit has no time at all, not one of zero.
    std::optional<CreditedTip> tip{}; // Of kind tip only. Nothing else has known money.
};
struct CreditedPage {
    std::vector<CreditedRow> items;
    std::optional<std::uint64_t> next;
};
// What one refund takes back, never negative.
struct RefundRequest {
    struct Units {
        std::int64_t request_ordinal;
        ApplicationComponentKind kind;
        std::int64_t units;
    };
    std::optional<RefundTimeAllocation> time{}; // absent without a time basis
    std::vector<Units> units{};                 // each score or count, by original ordinal
};
struct RefundPreview {
    std::int64_t position{};
    core::Exact accepted_money, remaining_money; // in the original currency
    RefundRequest asked{};                       // empty with a refusal
    std::optional<FinancialQuoteRefusal> refusal{};
    FinancialRefundPreview effects{};
    std::optional<credit::Basis> expected_revision{}; // only of a possible refund
};
struct Refund {
    SessionLookupRequest session;
    credit::Selector subject;
    core::ReceiptMoney money{};
    std::int64_t position{};
    credit::Basis expected_revision{};
    std::optional<core::RefundDeficitPolicy> policy{}; // Stop or Carry
    std::string operation_id{};                        // decoded bytes
    std::string reason{};
};
struct RefundReport {
    core::ReceiptId receipt; // of this report
    std::string actor_ref, reason;
    std::int64_t recorded_utc_ms, position;
    core::ReceiptMoney money;
    core::RefundDeficitPolicy policy;
    RefundRequest asked;
    std::optional<RefundTimerOutcome> timer; // absent without a time basis
    std::int64_t time_debt_ms;
};
// The recorded refund that refund_history selects, or only the pair before the first one.
struct RefundHistory {
    struct Report { // of an owner
        enum class Actor { you, another_owner } actor{};
        std::string reason;
        core::RefundDeficitPolicy policy{};
    };
    struct Entry {
        core::ReceiptId receipt; // of this refund
        std::int64_t position, recorded_utc_ms;
        core::ReceiptMoney money;
        RefundRequest asked;
        std::optional<RefundTimerOutcome> timer; // when recorded, absent without a time basis
        std::int64_t time_debt_ms;
        std::optional<Report> report; // absent: the origin is unknown
    };
    credit::Selector subject;
    std::optional<Entry> entry{};
    std::optional<FinancialTimerProjection> resolution{}; // later, of an entry that was held
};
struct Decided {
    credit::DecisionStatus status{}; // applied, rejected, held, finished, needs_resume, unsupported
    std::optional<Totals> actual{};  // Applied only, zero for no matching rule.
    std::optional<std::vector<credit::Reason>> blockers{}; // held and finished only
    bool operator==(const Decided &) const = default;
};
struct Decide {
    SessionLookupRequest session;
    credit::Selector subject;
    credit::Intent intent;
    std::string operation_id; // decoded bytes
    credit::Basis expected_revision;
    std::string reason;
    credit::Settle settle{};
};
struct Resumed {};

struct Ports {
    SqliteWriter &writer;
    CurrentSessionClock &clock; // sampled on the writer's thread
    SqliteReader &reader;       // for the milestone progress
    std::function<bool()> current;
    std::function<RulePorts *()> rules; // Intake::idle_rules, asked again for every call
};
// Keeps no session and no proof between calls. The ports outlive it.
class Service final {
  public:
    explicit Service(Ports ports) : ports_(std::move(ports)) {}
    Result<Page> list(const SessionLookupRequest &, std::optional<std::uint64_t> after = {});
    Result<StopPage> stopped(const SessionLookupRequest &, std::optional<std::uint64_t> after);
    Result<CreditedPage> credited(const SessionLookupRequest &,
                                  std::optional<std::uint64_t> after = {});
    Result<RefundPreview> refund_preview(const SessionLookupRequest &, credit::Selector,
                                         const core::ReceiptMoney &);
    Result<RefundReport> refund(const Refund &);
    Result<RefundHistory> refund_history(const SessionLookupRequest &, credit::Selector,
                                         std::int64_t position);
    Result<credit::Preview> preview(const SessionLookupRequest &, credit::Selector, credit::Intent,
                                    credit::Settle = {});
    // The service sets the accounts of these requests.
    Result<std::vector<credit::Preview>> previews(const SessionLookupRequest &,
                                                  std::vector<credit::Request>);
    void decide(const Decide &, std::function<void(Result<Decided>)> done);
    Result<Resumed> resume(const SessionLookupRequest &, credit::Selector, const std::string &unit,
                           const std::string &operation_id);

  private:
    Ports ports_;
};
} // namespace subathon::server::program::review
