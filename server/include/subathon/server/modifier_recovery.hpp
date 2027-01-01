// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <subathon/core/modifier_clock.hpp>
#include <subathon/server/sqlite_modifier_activations.hpp>

namespace subathon::server {

// Revision 1: docs/contracts/modifier-restart-v1.md. Trusted facts of the clock owner, taken from
// the same checkpoint as the downtime input. An absent mode is refused, never guessed.
struct ModifierRestartBinding {
    core::RecoveryBasis basis;
    std::string definition_ref;
    std::string definition_revision_ref; // The revision the instance captured.
    ModifierInstanceKey instance;
    std::optional<core::ModifierClockMode> mode;
};

enum class ModifierRestartRefusal { invalid, stale };

struct ModifierRestartProposal {
    core::ModifierRecoveryProjection projection;
    // Either flag blocks a dependent eligibility decision. Neither clears another hold.
    bool timer_review_pending;
    bool remaining_unknown;
};

using ModifierRestartResult =
    std::variant<ModifierRestartProposal, ModifierRestartRefusal, core::RecoveryPreviewRefusal>;

// Read-only in the caller's active session, which stays the caller's to finish. The result is
// provisional until normal committed completion. Storage and writer failures propagate as thrown
// by SqliteModifierActivationStore::live_instance. Nothing in the shipped program calls this yet.
[[nodiscard]] ModifierRestartResult preview_modifier_restart(const SqliteWorkSession &,
                                                             const core::DowntimeRecoveryInput &,
                                                             const ModifierRestartBinding &);

} // namespace subathon::server
