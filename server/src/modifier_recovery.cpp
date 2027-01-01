// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/modifier_recovery.hpp>

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace subathon::server {
namespace {

bool well_formed(const ModifierRestartBinding &binding) {
    const auto &basis = binding.basis;
    const auto bounded = [](const std::string *ref) {
        return !ref->empty() && ref->size() <= core::recovery_max_reference_bytes;
    };
    return std::ranges::all_of(
               std::initializer_list<const std::string *>{
                   &basis.timer_lineage, &basis.checkpoint_ref, &basis.configuration_revision,
                   &basis.facts_bundle_ref, &binding.definition_ref,
                   &binding.definition_revision_ref, &binding.instance.instance_ref,
                   &binding.instance.revision_ref},
               bounded) &&
           (binding.mode == core::ModifierClockMode::ActiveSubathon ||
            binding.mode == core::ModifierClockMode::RealElapsed);
}

bool same_basis(const core::RecoveryBasis &left, const core::RecoveryBasis &right) {
    return left.timer_lineage == right.timer_lineage &&
           left.checkpoint_ref == right.checkpoint_ref &&
           left.configuration_revision == right.configuration_revision &&
           left.facts_bundle_ref == right.facts_bundle_ref;
}

// The captured definition counts, also after an edit of the current one.
bool bound(const core::ModifierInstance &saved, const ModifierRestartBinding &binding) {
    return saved.instance_ref == binding.instance.instance_ref &&
           saved.revision_ref == binding.instance.revision_ref &&
           saved.captured_definition.definition_ref == binding.definition_ref &&
           saved.captured_definition.revision_ref == binding.definition_revision_ref;
}

} // namespace

ModifierRestartResult preview_modifier_restart(const SqliteWorkSession &session,
                                               const core::DowntimeRecoveryInput &input,
                                               const ModifierRestartBinding &binding) {
    if (!well_formed(binding))
        return ModifierRestartRefusal::invalid;
    if (!same_basis(binding.basis, input.basis))
        return ModifierRestartRefusal::stale;
    const auto outcome = core::preview_downtime_recovery(input);
    if (const auto *refusal = std::get_if<core::RecoveryPreviewRefusal>(&outcome))
        return *refusal;
    const auto &preview = std::get<core::DowntimeRecoveryPreview>(outcome);

    const auto head = SqliteModifierActivationStore(session).live_instance(binding.definition_ref);
    if (!head || !bound(head->instance, binding))
        return ModifierRestartRefusal::stale;

    auto projection = core::project_modifier_restart(
        input, preview, {head->instance, head->instance.remaining_ms, *binding.mode});
    const bool unknown = !projection.value.remaining_ms;
    return ModifierRestartProposal{std::move(projection), preview.review_hold.has_value(), unknown};
}

} // namespace subathon::server
