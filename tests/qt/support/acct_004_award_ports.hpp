// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// ACCT-009 (#937, contract r4 in PR #951): five ports that let the shipped
// OriginalApplicationService apply exactly one armed intake-path award at a time.
//
// Access seals the first command that passes its checks; policy, clock, actions and
// references then serve only that sealed command on the armed head. Every refusal
// below writes nothing: the service rejects it before any write or rolls the unit back.
#include "application_port_fake.hpp"

#include <optional>
#include <stdexcept>

namespace acct_004_award {
namespace core = subathon::core;
using namespace subathon::server;

// §2 literals the ports return. The suite keeps its own copies as oracles.
inline constexpr auto configuration = "cfg";
inline constexpr auto lineage = "acct009.clock-lineage";                     // L_clk
inline constexpr auto refused_head = "acct009.clock-refused";                // K_refuse
inline constexpr auto permission_revision = "acct009.grants.r1";             // R_perm
inline constexpr auto policy_revision = "acct009.policy.r1";                 // R_pol
inline constexpr auto pause_recovery_revision = "acct009.pause-recovery.r1"; // R_pause
inline constexpr auto policy_mismatch = "acct009.policy-mismatch";           // R_deny
inline constexpr auto actions_explanation = "acct009.no-actions";            // R_act
inline constexpr auto clock_unarmed = "acct009.clock-unarmed";               // R_noclk
inline constexpr std::int64_t maximum_main_ms = 100000;
// Format of the sealed bytes (encode_original_application_command).
inline constexpr auto command_format = "subathon.internal.application-command.v1";

// Every field is fixed by the test, never read from intake.
struct AwardCase {
    std::string id;                              // <case> in F_<case>_<purpose>
    ApplicationPrincipalBinding principal;       // P_exec
    core::ReceiptIdentity receipt;               // identity of the submitted item
    std::int64_t arrival_utc_ms{0};              // captured arrival
    std::vector<core::RequestedEffect> requests; // exact captured request
    std::string live_head_token;                 // read back from the head before submit
};
// Original-author USE and GRANT, and execution USE. Any false grant is denied.
struct AwardGrants {
    bool author_use{false}, author_grant{false}, execution_use{false};
};
// One segment {elapsed_ms, utc_ms, paused false} observed at utc_ms.
struct AwardClockSample {
    std::string observation_ref; // O_<case>
    std::int64_t utc_ms{0}, elapsed_ms{0};
};
// Owned by the test harness and bound to no writer, so it survives a reopen.
struct AwardEvidence {
    std::optional<QByteArray> sealed_command; // encode_original_application_command document
    int samples_served{0};                    // armed samples returned; refusals are not counted
    int refusals_served{0};                   // refusal observations (K_refuse) returned
    std::vector<std::string> issued_refs;     // F_<case>_<purpose>, in issue order
    std::vector<ApplicationCalculatedProposal> proposals; // seen by actions, never judged
};

// Clock state: E3c's deliberate absence (unarmed) is distinct from a spent sample.
enum class AwardClockState { unarmed, armed, spent };

class AwardPorts final : public qt_test_support::ApplicationPortFake {
  public:
    // Replaces the case, grants and sample and clears the seal. No sample: unarmed, and
    // observe returns ApplicationUnavailable{R_noclk} (E3c, contract r4 l.152).
    void arm(AwardCase award, AwardGrants grants, std::optional<AwardClockSample> sample) {
        case_ = std::move(award);
        grants_ = grants;
        clock_ = sample ? AwardClockState::armed : AwardClockState::unarmed;
        sample_ = std::move(sample);
        evidence_ = {};
    }
    // After a reopen, on ports armed with no sample: access allows only this exact
    // command. A restored seal is a spent sample ("The sample is spent on use", contract
    // r4 l.26): the clock becomes spent and gets K_refuse, never a hold (937.5).
    void restore_seal(QByteArray sealed_command) {
        evidence_.sealed_command = std::move(sealed_command);
        clock_ = AwardClockState::spent;
    }
    [[nodiscard]] const AwardEvidence &evidence() const { return evidence_; }

    // Access (authority, §1/§3): unarmed is unknown. The principal must be the armed
    // P_exec, the command a plain captured original, and every grant true; otherwise
    // denied, before sealing. The first passing command is sealed; after that only
    // the sealed bytes are allowed.
    AccessDecision check(const ApplicationReferenceReadView &,
                         const OriginalApplicationCommand &command) override {
        if (!case_)
            return ApplicationAccessUnknown{};
        const auto &p = command.principal;
        const auto &armed = case_->principal;
        const bool known = p.kind == armed.kind && p.installation_ref == armed.installation_ref &&
                           p.principal_ref == armed.principal_ref &&
                           command.subject_kind == ApplicationSubjectKind::contribution &&
                           command.purpose == OriginalApplicationPurpose::captured_original &&
                           command.preview_mode == ApplicationPreviewMode::revalidate_current &&
                           command.choices.empty();
        if (!known || !grants_.author_use || !grants_.author_grant || !grants_.execution_use)
            return ApplicationAccessDenied{};
        auto bytes = encode_original_application_command(command).document;
        if (!evidence_.sealed_command)
            evidence_.sealed_command = std::move(bytes);
        else if (*evidence_.sealed_command != bytes)
            return ApplicationAccessDenied{};
        return ApplicationAccessAllowed{permission_revision};
    }
    bool disclose_application(const ApplicationReferenceReadView &,
                              const OriginalApplicationCommand &command,
                              const RecordedApplicationBundle &) override {
        return is_sealed(command);
    }
    bool disclose_holds(const ApplicationReferenceReadView &,
                        const OriginalApplicationCommand &command,
                        const ApplicationHoldActiveSet &) override {
        return is_sealed(command);
    }

    // Policy: echoes the sealed key, selector and plan and the ARMED head token (never
    // the live one, so a moved head fails the service's check, E1b). Admission is
    // allow_active only for the sealed command whose captured event identity, arrival
    // and requests equal the armed case; otherwise deny_with_reason R_deny (E1d).
    PolicyResolution resolve(const ApplicationReferenceReadView &,
                             const OriginalApplicationCommand &command,
                             const ApplicationBundleInputs &inputs,
                             const AccessDecision &) override {
        const auto &armed = case_.value();
        const auto sealed = sealed_fields().value_or(command);
        BoundApplicationPolicy p;
        p.operation = sealed.operation;
        p.source = {sealed.subject_kind, sealed.receipt_id, sealed.contribution_id};
        p.plan = sealed.plan;
        p.checked_state_token = armed.live_head_token;
        p.configuration_ref = configuration;
        p.permission_revision_ref = permission_revision;
        p.policy_revision_ref = policy_revision;
        p.maximum_main_ms = maximum_main_ms;
        p.pause_recovery_revision = pause_recovery_revision;
        const auto &captured = inputs.selected_plan.captured;
        const bool match = is_sealed(command) && captured.event.identity == armed.receipt &&
                           captured.event.arrival.server_timestamp_utc_ms == armed.arrival_utc_ms &&
                           captured.requested_effects == armed.requests;
        using A = ApplicationPolicyAdmission;
        if (match)
            p.admission = {A::allow_active, std::nullopt};
        else
            p.admission = {A::deny_with_reason, policy_mismatch};
        return p;
    }

    // Clock. Branch order (T937-7): a command other than the sealed one, or a head other
    // than the armed one, gets the refusal observation K_refuse in every state, so it
    // can never record a hold. Then: unarmed -> ApplicationUnavailable{R_noclk} (E3c);
    // spent -> K_refuse (E1e, restored seal); armed -> serve the sample once and move
    // armed -> spent.
    ClockResolution observe(const ApplicationReferenceReadView &,
                            const OriginalApplicationCommand &command,
                            const ApplicationBundleInputs &inputs,
                            const BoundApplicationPolicy &) override {
        const auto &armed = case_.value();
        if (!is_sealed(command)) // command mismatch
            return refusal();
        if (inputs.current_state.token != armed.live_head_token) // head mismatch
            return refusal();
        if (clock_ == AwardClockState::unarmed)
            return ApplicationUnavailable{clock_unarmed};
        if (clock_ == AwardClockState::spent)
            return refusal();
        clock_ = AwardClockState::spent; // armed -> spent: the sample is spent on use
        ++evidence_.samples_served;
        return observation(*sample_, armed.live_head_token);
    }

    // Actions: no jobs, explanation R_act. Records the proposal and does not judge it.
    ActionResolution prepare(const ApplicationReferenceReadView &,
                             const OriginalApplicationCommand &command,
                             const ApplicationBundleInputs &, const BoundApplicationPolicy &,
                             const ApplicationCalculatedProposal &proposal) override {
        if (!is_sealed(command)) // unreachable behind access and clock; rolls the unit back
            throw std::logic_error("ACCT-009 actions: command is not the sealed command");
        evidence_.proposals.push_back(proposal);
        return PreparedApplicationActions{{}, actions_explanation};
    }

    // References (C937T-1): issues F_<case>_<purpose> only when the binding's operation,
    // selector, plan and persisted_head_token equal the sealed command and the armed
    // head; the binding is echoed unchanged. Otherwise unavailable, which the service
    // reports as not_ready before any write.
    ReferenceResolution issue(ApplicationReferencePurpose purpose,
                              const ApplicationReferenceBinding &binding) override {
        const auto sealed = sealed_fields();
        if (!case_ || !sealed ||
            binding.operation.operation_scope != sealed->operation.operation_scope ||
            binding.operation.operation_ref != sealed->operation.operation_ref ||
            binding.source.subject_kind != sealed->subject_kind ||
            !(binding.source.receipt_id == sealed->receipt_id) ||
            binding.source.contribution_id != sealed->contribution_id ||
            binding.plan.plan_ref != sealed->plan.plan_ref ||
            binding.plan.revision != sealed->plan.revision ||
            binding.persisted_head_token != case_->live_head_token)
            return ApplicationUnavailable{policy_mismatch};
        auto reference = "acct009.ref." + case_->id + "." + purpose_name(purpose);
        evidence_.issued_refs.push_back(reference);
        return IssuedApplicationReference{binding, std::move(reference)};
    }

  private:
    // True only for the exact sealed bytes.
    [[nodiscard]] bool is_sealed(const OriginalApplicationCommand &command) const {
        return evidence_.sealed_command &&
               encode_original_application_command(command).document == *evidence_.sealed_command;
    }
    // The sealed command's fields, decoded from the recorded bytes (also after a reopen).
    [[nodiscard]] std::optional<OriginalApplicationCommand> sealed_fields() const {
        if (!evidence_.sealed_command)
            return std::nullopt;
        return decode_original_application_command({command_format, *evidence_.sealed_command});
    }
    [[nodiscard]] ApplicationClockObservation observation(const AwardClockSample &s,
                                                          std::string head) const {
        return {lineage,
                s.observation_ref,
                configuration,
                policy_revision,
                std::move(head),
                s.utc_ms,
                {{s.elapsed_ms, s.utc_ms, false}}};
    }
    // The armed values with checked_head_token K_refuse, which is never a head token;
    // check_clock rejects it as invalid_binding. Empty values when no sample is held.
    ClockResolution refusal() {
        ++evidence_.refusals_served;
        return observation(sample_.value_or(AwardClockSample{}), refused_head);
    }
    static std::string purpose_name(ApplicationReferencePurpose purpose) {
        switch (purpose) {
        case ApplicationReferencePurpose::advanced_state:
            return "advanced_state";
        case ApplicationReferencePurpose::after_state:
            return "after_state";
        case ApplicationReferencePurpose::hold:
            return "hold";
        case ApplicationReferencePurpose::detection:
            return "detection";
        case ApplicationReferencePurpose::hold_version:
            return "hold_version";
        }
        throw std::logic_error("ACCT-009 references: unknown purpose");
    }

    std::optional<AwardCase> case_;
    AwardGrants grants_;
    std::optional<AwardClockSample> sample_;
    AwardClockState clock_{AwardClockState::unarmed}; // serving the sample sets spent
    AwardEvidence evidence_;
};

} // namespace acct_004_award
