// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-005b (#1348): the Twitch EventSub intake profile, its disjointness validator and the
// #335 Event -> Item mapping (335.1 D6; 341.1 S2, S5; advisor decision 1348.1). Contract: this
// header and tests/qt/api_006/TWITCH_INTAKE_EXAMPLES.md. Nothing here opens a connection, reads
// a clock or writes storage.
//
// First-connect cut (S2): positionless, deterministic and issued without a provider call. It
// means: nothing this source delivers under the cut's generation is from before the cut. That
// holds ONLY because the composer starts the EventSub session for a scope after that scope's
// activation has committed: EventSub delivers only events after a subscription exists and
// replays nothing (twitch_eventsub::documented(gap_replay) == none). So qualify_live_item never
// answers BeforeCut.
// Live frontier: none. EventSub proves no contiguous coverage (messages carry no sequence; a
// loss is only inferred from a session loss), so validate_live, attest_live and
// resolve_retained_live stay empty, Live refuses `unsupported`, CheckpointFirst refuses
// `unproved` and the source frontier stays absent. OpenGap therefore refuses `unproved` and no
// durable gap row is written here: durable gap rows belong to #1351 (1348.1 S5); the in-memory
// records of twitch_eventsub_session.hpp are the gap surface.
// History: every other cut purpose and every page refuse `unsupported`.
//
// Composition rules for the composer (#1306): activation commits before Start; Start.resumed
// means the source was activated in an earlier run; the Twitch member is primary and not
// aggregate; the registry binds profile() at the lane's planned generation; and
// OwnerInputs::disjointness, which serves every scope, dispatches the Twitch scope to
// validator(). History and Live outlive the registered profile.
#include <subathon/server/connector_intake_start.hpp>
#include <subathon/server/twitch_eventsub.hpp>

#include <array>
#include <memory>
#include <string_view>

namespace subathon::server::twitch_intake {
namespace intake = connector_intake;

// The Twitch scope (1348.1 Q1): {installation, provider, the #333 grant's broadcaster user_id,
// stream}. The composer supplies the installation and the broadcaster; the profile and the
// validator accept the Scope they are registered with.
inline constexpr std::string_view provider = "twitch";
inline constexpr std::string_view stream = "eventsub";
[[nodiscard]] intake::Scope scope(const QByteArray &installation,
                                  const QByteArray &broadcaster_user_id);

// The first-connect cut's format and proof. Its position namespace is identifier_namespace.
inline constexpr std::string_view cut_format = "twitch.eventsub.live-only.v1";
inline constexpr std::string_view cut_proof = "twitch.eventsub.first-connect.v1";
// The #335 receipt identifier namespace and the role to_item gives every item.
inline constexpr std::string_view identifier_namespace = "twitch.eventsub.message";
inline constexpr std::string_view item_role = "support";

// The type -> proof table (1348.1 Q2): an item proves disjointness only with the #335 proof
// bytes of its own event type (twitch_eventsub.hpp: facts.event_type is "twitch." + type text,
// the proof "twitch.eventsub:" + type text + ".v1").
struct TypeProof {
    twitch_eventsub::Type type;
    std::string_view event_type, proof;
};
inline constexpr std::array<TypeProof, 4> type_proofs{{
    {twitch_eventsub::Type::subscribe, "twitch.channel.subscribe",
     "twitch.eventsub:channel.subscribe.v1"},
    {twitch_eventsub::Type::subscription_gift, "twitch.channel.subscription.gift",
     "twitch.eventsub:channel.subscription.gift.v1"},
    {twitch_eventsub::Type::subscription_message, "twitch.channel.subscription.message",
     "twitch.eventsub:channel.subscription.message.v1"},
    {twitch_eventsub::Type::cheer, "twitch.channel.cheer", "twitch.eventsub:channel.cheer.v1"},
}};

// One broadcaster's registration, made by the composer.
struct Registration {
    intake::Scope scope;
    QByteArray registry_revision, profile_revision, cursor_contract, generation;
};

// observe_cut: a first_connect request whose source has the registered scope, profile revision
// and generation, with no prior frontier, gets {request echoed, {cut_format,
// identifier_namespace, no position, the request fence's generation, cut_proof}, inclusive};
// any other first_connect request gets `unproved`; every other purpose `unsupported`.
// fetch_page: `unsupported`, always.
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
//   equals, field by field, the one History issues for it. The cut does not depend on prior
//   state, so the before-fence is not compared; being deterministic, replay needs no
//   invocation handle.
// - qualify_live_item: NewSide iff the retained cut equals encode_cut() of the cut History
//   issues at the registered generation, the envelope's selection has the registered scope,
//   profile revision and generation, and the envelope position is empty; otherwise Unknown.
//   Never BeforeCut.
// - validate_live, attest_live and resolve_retained_live: empty.
[[nodiscard]] std::shared_ptr<const intake::StartupProfile> profile(const Registration &, History &,
                                                                    Live &);

// proved iff all hold, else unproved:
// - selection.scope is the registered scope and selection.profile the profile revision;
// - item.identifier_namespace is identifier_namespace and item.identifier non-empty;
// - item.award_class is "individual";
// - item.disjointness_proof is, as whole bytes, the proof of the type_proofs entry whose
//   event_type is item.facts.event_type.
// It proves only while no other member of the Twitch overlap set supplies support of these
// types: a chat source (#337) joining that set needs a new profile revision that stops proving
// the overlapped types.
[[nodiscard]] intake::DisjointnessValidator validator(const Registration &);

// The #335 Event -> intake Item mapping (1348.1 Q3): key intake_key, role item_role,
// identifier namespace and identifier from receipt.identity (namespace, message_id), facts
// receipt.facts, empty position and membership proof, no activity, source time absent,
// evidence, kind support, award_class, disjointness_proof and normalized from the Event, no
// aggregate metric. The arrival stays with the caller's capture.
[[nodiscard]] intake::Item to_item(const twitch_eventsub::Event &);

} // namespace subathon::server::twitch_intake
