// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <subathon/server/connector_intake.hpp>
#include <subathon/server/rule_chain_state.hpp>

namespace subathon::server::rule_intake {
namespace intake = connector_intake;
namespace rules = rule_chain_state;

// #1466 ER A. The trusted owner samples the cut in the original receipt's writer
// transaction. The single MVP author applies to every definition in that RCF1.
// Missing author stays unknown. A missing cut refuses admission.
struct Cut {
    bool paused;
    std::optional<std::string> author;
    // #1577: values the money of this new receipt in the same transaction. A failure that leaves it
    // undoes the receipt. Empty keeps the captured valuation.
    std::function<void(const SqliteWorkSession &, const intake::Item &, intake::CapturedSupport &)>
        valuation = {};
};
using Capture = std::function<std::optional<Cut>(const SqliteWorkSession &)>;

// Same authority, live fence, proof, admission and completion rules as intake::submit.
// On committed original support, persist custody (phase 0), pause as pending review,
// and an immutable capture linked to the receipt's configuration and normalized facts.
// Audit and duplicate attempts never enqueue credit. Exact replay does not resample,
// advance or dispatch. After credit, verify the existing unit and return exact_replay.
// No intake route may submit a marked original to OriginalApplicationService.
[[nodiscard]] StorageError receive(intake::IntakeOwner &, intake::Selection, intake::Item, Capture,
                                   intake::IntakeCompletion);

// Drive once per writer turn until no unfinished intake remains (no attempt in the
// committed result). Within the owner's installation, consider phase 0 before phase 1
// and receipts in ascending order within each phase, validating the owner, current
// resume authority, source fence and retained identity for each candidate. On a
// definitive pre-write denial, stale fence or identity or admission conflict, leave
// that receipt unchanged and continue to the next candidate, including in the same
// scope. Advance at most one receipt by one phase per writer turn and return its
// result. If only refused rows remain, return the first refusal without an attempt.
// Only an empty selection is idle. A failed selection, unavailable authority or
// abnormal writer completion stops the turn without advancing a suffix. Recheck
// refused rows on a fresh drive. Explicitly restoring resume authority resolves only
// that denial. A later eligible receipt may credit before a refused one.
// No redelivery required after restart.
// 0 -> 1 commits evidence and CID. 1 -> 2 commits eligible capture, otherwise 1 -> 3
// under review/evidence ownership. Only explicit authorized resolution can release a
// blocker. Unknown writer outcomes publish no success and stop the chain.
[[nodiscard]] StorageError advance(intake::IntakeOwner &, intake::IntakeCompletion);

// Read only in the caller's session. The host handles open attempts and retries.
// On a first pass recheck eligibility and claims, then commit the CID-subject bundle,
// pass, checkpoint and 2 -> 4 together. Reconcile by receipt, CID and operation on
// replay. Keep all existing receipt-only chains unchanged.
class PagedArrivals : public rules::ArrivalPort {
  public:
    [[nodiscard]] virtual std::vector<rules::Arrival> page_after(const SqliteWorkSession &,
                                                                 core::ReceiptId) = 0;
};

class Arrivals final : public PagedArrivals {
  public:
    // `current` gives the configuration for child admissions only, asked at each one (#1944). One
    // page (1–64) of phase 2 in receipt order. Continue strictly after the last receipt via
    // page_after, including past held work. A listing failure must not imply idle.
    using Current = std::function<rules::RootCapture()>;
    Arrivals(std::string installation, Current current, std::size_t page_size);
    // The same with one fixed configuration, which the caller keeps.
    Arrivals(std::string installation, const rules::RootCapture &current, std::size_t page_size);
    std::vector<rules::Arrival> pending(const SqliteWorkSession &) override;
    [[nodiscard]] std::vector<rules::Arrival> page_after(const SqliteWorkSession &,
                                                         core::ReceiptId) override;
    // Listing decodes Twitch facts through rule_input or reads the tip and adds known common facts.
    // Resolution uses the original RCF1 and author. A missing author gives none_resolves (C27). So
    // does a tip paused at receipt or without a payment registered to its own receipt.
    rules::Resolved resolve(const SqliteWorkSession &, core::ReceiptId) override;
    std::optional<rules::RootCapture> in_force(const SqliteWorkSession &) override;

    // Why a StreamElements tip is held, in the order of http-api-contribution-review-v1.md §3.
    enum class TipReason {
        evidence_review_required,
        settlement_review_required,
        settlement_record_only,
        missing_rate,
        valuation_unresolved,
        paused,
        repeated_payment_reference
    };
    // One verified original. In phase 3: Twitch support that was paused at its receipt, or a tip
    // with every reason that holds it (#1847). Whatever its stored data contradict is refused.
    struct Paused {
        rules::Arrival arrival;
        rules::RootCapture capture;
        std::string author;
        ApplicationBundleInputs inputs;
        std::vector<TipReason> reasons =
            {}; // Rising and at least one for a tip in phase 3, else empty.
    };
    [[nodiscard]] Paused reviewed(const SqliteWorkSession &, std::string_view installation,
                                  core::ContributionId, core::ReceiptId) const;
    // The automatic lookup verifies one eligible phase-2 original (r.phase=2, e.phase=3), which
    // the server may credit by itself. Its tip has no receipt blocker. The reviewed lookup still
    // requires phase 3. It says nothing about the attempts of that credit.
    [[nodiscard]] Paused automatic(const SqliteWorkSession &, std::string_view installation,
                                   core::ContributionId, core::ReceiptId) const;

  private:
    [[nodiscard]] Paused original(const SqliteWorkSession &, std::string_view installation,
                                  core::ContributionId, core::ReceiptId, bool automatic) const;
    QByteArray installation_;
    Current current_;
    std::size_t page_size_;
};
} // namespace subathon::server::rule_intake
