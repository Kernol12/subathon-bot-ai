// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// ACCT-009 (#937, contract r4 in PR #951): five ports that let the shipped
// OriginalApplicationService apply exactly one armed intake-path award at a time.
//
// TESTS-STAGE STUB. Access answers ApplicationAccessUnknown, which the service maps
// to `denied` before any other port is called; the other ports are unreachable and
// throw. The implementation stage replaces the bodies and keeps this interface.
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

    AccessDecision check(const ApplicationReferenceReadView &,
                         const OriginalApplicationCommand &) override {
        return ApplicationAccessUnknown{};
    }
    bool disclose_application(const ApplicationReferenceReadView &,
                              const OriginalApplicationCommand &,
                              const RecordedApplicationBundle &) override {
        return false;
    }
    bool disclose_holds(const ApplicationReferenceReadView &, const OriginalApplicationCommand &,
                        const ApplicationHoldActiveSet &) override {
        return false;
    }
    PolicyResolution resolve(const ApplicationReferenceReadView &,
                             const OriginalApplicationCommand &, const ApplicationBundleInputs &,
                             const AccessDecision &) override {
        unreachable();
    }
    ClockResolution observe(const ApplicationReferenceReadView &,
                            const OriginalApplicationCommand &, const ApplicationBundleInputs &,
                            const BoundApplicationPolicy &) override {
        unreachable();
    }
    ActionResolution prepare(const ApplicationReferenceReadView &,
                             const OriginalApplicationCommand &, const ApplicationBundleInputs &,
                             const BoundApplicationPolicy &,
                             const ApplicationCalculatedProposal &) override {
        unreachable();
    }
    ReferenceResolution issue(ApplicationReferencePurpose,
                              const ApplicationReferenceBinding &) override {
        unreachable();
    }

  private:
    [[noreturn]] static void unreachable() {
        throw std::logic_error("ACCT-009 stub: award port behind access is not implemented");
    }

    std::optional<AwardCase> case_;
    AwardGrants grants_;
    std::optional<AwardClockSample> sample_;
    AwardClockState clock_{AwardClockState::unarmed}; // serving the sample sets spent
    AwardEvidence evidence_;
};

} // namespace acct_004_award
