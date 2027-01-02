// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1078: the StreamElements Astro intake profile and the #369 Attempt -> Item mapping (advisor
// decisions 1078.1 to 1078.3; the #1348 design of 1348.1 S2 and Q5). Contract: this header and
// tests/qt/api_006/STREAMELEMENTS_INTAKE_EXAMPLES.md. Nothing here opens a connection, reads a
// clock or writes storage.
//
// #1587, docs/contracts/streamelements-live-tips-v1.md: the server program sends live_item(), whose
// proof validator() accepts, and its tips are credited by the rules. What follows here is about
// to_item() alone, without a rule cut.
//
// No credit (1078.1 Q1 = (b), fail closed). to_item gives an EMPTY disjointness_proof and NO
// activity, so connector intake classifies it `audit_only` (connector_intake_live.cpp classify) and
// settles it observed only, with no contribution.
//
// Specification gap (1078.1, an owner item). Whether Astro delivers tips created before the
// channel.tips subscription, at subscribe or on a reconnect-token resume, and whether it
// replays after a gap, is neither documented (spec l.482, l.496) nor observed; replay after a
// gap is UNKNOWN (374.3; streamelements_astro_session.hpp). Nothing here assumes either way.
// Without the live proof, to_item() stays audit only. The program sends live_item() with a rule cut
// (#1587).
//
// First-connect cut: positionless, deterministic and issued without a provider call, as in
// #1348; its format, proof and position namespace are this profile's parameters (1348.1 Q5).
// It lets a configuration with a StreamElements lane activate. It does not claim that no tip
// delivered under it predates it.
// qualify_live_item (1078.3): NewSide for a matching cut, envelope and empty position, else
// Unknown. Here NewSide only routes the tip to the receipt unit, which writes its receipt; any
// other answer ends the item unrecorded (connector_intake_live.cpp, the lane gate before
// run_item_units). For to_item() alone, the empty proof and absent activity keep the tip
// `audit_only` even on NewSide.
// Live frontier: none. Live refuses `unsupported`, so CheckpointFirst refuses `unproved` and no
// durable gap row is written here (gap rows: #1351, 1348.1 S5).
// History: every other cut purpose and every page refuse `temporarily_unavailable`, which
// connector intake shows as `unavailable` (import and catch-up are cut for the MVP, #1303;
// 374.2 Q6, 1078.1 Q3). streamelements_history::HistoryRefusal is unchanged.
//
// Composition (#1306): activation commits before the Astro session starts; the registry binds
// profile() at the lane's planned generation. History and Live outlive the registered profile.
#include <subathon/server/connector_intake_start.hpp>
#include <subathon/server/streamelements_astro.hpp>

#include <memory>
#include <string_view>

namespace subathon::server::streamelements_intake {
namespace intake = connector_intake;

// The StreamElements scope: {installation, provider, the canonical Astro channel, stream}. The
// channel is the acknowledged room, which #369 also uses as the receipt origin's source
// account. The composer supplies the installation and the channel.
inline constexpr std::string_view provider = "streamelements";
inline constexpr std::string_view stream = "astro";
[[nodiscard]] intake::Scope scope(const QByteArray &installation, const QByteArray &channel);

// The first-connect cut's format and proof (a cut proof, not a disjointness proof). Its
// position namespace is identifier_namespace.
inline constexpr std::string_view cut_format = "streamelements.astro.live-only.v1";
inline constexpr std::string_view cut_proof = "streamelements.astro.first-connect.v1";
// The #369 receipt identifier namespace (streamelements_astro.cpp) and the role of every item.
inline constexpr std::string_view identifier_namespace = "streamelements.tip";
inline constexpr std::string_view item_role = "support";
// #369 defines no rule-input document for a tip, and the owner needs non-empty normalized
// bytes. This fixed tag holds no tip data, so it adds no replay conflict beyond identity and
// facts.
inline constexpr std::string_view normalized_tag = "streamelements.astro.tip.v1";
// #1587: the tag and the disjointness proof of a live item for the rules.
inline constexpr std::string_view live_tag = "streamelements.astro.tip.v2";
inline constexpr std::string_view live_proof = "streamelements.astro:channel.tips.v1";

// One channel's registration, made by the composer.
struct Registration {
    intake::Scope scope;
    QByteArray registry_revision, profile_revision, cursor_contract, generation;
};

// observe_cut: a first_connect request whose source has the registered scope, profile revision
// and generation, with no prior frontier, gets {request echoed, {cut_format,
// identifier_namespace, no position, the request fence's generation, cut_proof}, inclusive};
// any other first_connect request gets `unproved`; every other purpose
// `temporarily_unavailable`.
// fetch_page: `temporarily_unavailable`, always.
class History final : public intake::ConnectorHistoryAdapter {
  public:
    explicit History(Registration registration);
    intake::CutResult observe_cut(const intake::CutRequest &) override;
    std::variant<intake::Page, intake::HistoryFailure>
    fetch_page(const intake::HistoryRequest &) override;

  private:
    Registration registration_;
};

// observe_progress: `unsupported`, always.
class Live final : public intake::ConnectorLiveProgressPort {
  public:
    intake::LiveProgressResult observe_progress(const intake::LiveProgressRequest &) override;
};

// The StartupProfile of the registration: scope, registry and profile revisions, cursor
// contract and generation from it; history and live borrowed.
// - validate_cut and attest_cut: true iff History would accept the request and the observation
//   equals, field by field, the one History issues for it. The before-fence is not compared.
// - qualify_live_item: NewSide iff the retained cut equals encode_cut() of the cut History
//   issues at the registered generation, the envelope's selection has the registered scope,
//   profile revision and generation, and the envelope position is empty; otherwise Unknown.
//   Never BeforeCut.
// - validate_live, attest_live and resolve_retained_live: empty.
[[nodiscard]] std::shared_ptr<const intake::StartupProfile> profile(const Registration &, History &,
                                                                    Live &);

// The #369 Attempt -> intake Item mapping (1078.1 Q2 = (a)): key receipt.identity's
// identifier_namespace + ":" + its opaque_id, role item_role, identifier namespace and
// identifier from receipt.identity, facts receipt.facts, empty position, membership proof and
// disjointness proof, NO activity (transactionId is a payment link reference with no documented
// uniqueness domain, 369.1, never an activity identity), source time reliable or absent as the
// Attempt's, evidence from the Attempt, kind support, award class "individual", no aggregate
// metric, normalized normalized_tag. The arrival stays with the caller's capture; installation,
// stream, policy, moderation, reported provider and delivery id are not Item fields.
[[nodiscard]] intake::Item to_item(const streamelements_astro::Attempt &);

// #1587, contract section 2. `item` of to_item() with the live tag and proof, nothing else changed.
[[nodiscard]] intake::Item live_item(intake::Item item);
// The complete shape of a live item. The rule handover checks the stored one with it again.
[[nodiscard]] inline bool live_shape(const intake::Item &item) {
    const auto is = [](const QByteArray &value, std::string_view text) {
        return QByteArrayView(value) == QByteArrayView(text);
    };
    const auto &facts = item.facts;
    return is(item.normalized, live_tag) && is(item.disjointness_proof, live_proof) &&
           is(item.role, item_role) && is(item.identifier_namespace, identifier_namespace) &&
           item.identifier && !item.identifier->isEmpty() &&
           item.key == item.identifier_namespace + ':' + *item.identifier &&
           item.kind == ContributionObservationKind::support && item.award_class == "individual" &&
           item.position.isEmpty() && item.membership_proof.isEmpty() && !item.activity &&
           !item.aggregate_metric && !facts.activity_reference &&
           facts.event_type == "streamelements.tip.completed" && facts.schema_version == 1 &&
           facts.payment_reference &&
           facts.payment_reference->identifier_namespace == "streamelements.transaction" &&
           !facts.payment_reference->opaque_id.empty() && facts.money;
}
// Proved for exactly this shape under the registered scope, profile and generation.
[[nodiscard]] intake::DisjointnessValidator validator(const Registration &);
// Section 3, for OwnerInputs::recorded: a live `item` as to_item() gave it, if `normalized` is the
// tag of a tip recorded before #1587.
[[nodiscard]] std::optional<intake::Item> recorded_form(const QByteArray &normalized,
                                                        const intake::Item &item);

} // namespace subathon::server::streamelements_intake
