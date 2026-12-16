// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-005b (#1348): the Twitch EventSub intake profile, its disjointness validator and the
// #335 Event -> Item mapping. The contract is twitch_intake_profile.hpp (advisor decision 1348.1).
#include <subathon/server/twitch_intake_profile.hpp>

namespace subathon::server::twitch_intake {
namespace {

QByteArray bytes(std::string_view text) { return {text.data(), qsizetype(text.size())}; }

// The first-connect request History accepts for the registration.
bool accepted(const Registration &registration, const intake::CutRequest &request) {
    return request.purpose == intake::CutPurpose::first_connect && !request.prior_frontier &&
           request.source.scope == registration.scope &&
           request.source.profile == registration.profile_revision &&
           request.source.fence.generation == registration.generation;
}

intake::QualifiedCut first_cut(const QByteArray &generation) {
    return {bytes(cut_format), bytes(identifier_namespace), std::nullopt, generation,
            bytes(cut_proof)};
}

// The observation History issues for an accepted request.
intake::CutObservation issued(const intake::CutRequest &request) {
    return {request, first_cut(request.source.fence.generation), intake::Endpoint::inclusive};
}

bool same_request(const intake::CutRequest &a, const intake::CutRequest &b) {
    return a.source.scope == b.source.scope && a.source.fence == b.source.fence &&
           a.source.profile == b.source.profile && a.purpose == b.purpose &&
           a.prior_frontier == b.prior_frontier;
}

bool same_cut(const intake::QualifiedCut &a, const intake::QualifiedCut &b) {
    return a.format == b.format && a.position_namespace == b.position_namespace &&
           a.position == b.position && a.qualified_generation == b.qualified_generation &&
           a.proof == b.proof;
}

// validate_cut and attest_cut: the cut does not depend on prior state, so the before-fence is
// not compared.
bool witnessed(const Registration &registration, const intake::CutRequest &request,
               const intake::CutObservation &observed) {
    if (!accepted(registration, request))
        return false;
    const auto want = issued(request);
    return same_request(observed.request, want.request) && observed.boundary == want.boundary &&
           same_cut(observed.cut, want.cut);
}

} // namespace

intake::Scope scope(const QByteArray &installation, const QByteArray &broadcaster_user_id) {
    return {installation, bytes(provider), broadcaster_user_id, bytes(stream)};
}

History::History(Registration registration) : registration_(std::move(registration)) {}

intake::CutResult History::observe_cut(const intake::CutRequest &request) {
    if (request.purpose != intake::CutPurpose::first_connect)
        return intake::HistoryFailure::unsupported;
    if (!accepted(registration_, request))
        return intake::HistoryFailure::unproved;
    return issued(request);
}

std::variant<intake::Page, intake::HistoryFailure>
History::fetch_page(const intake::HistoryRequest &) {
    return intake::HistoryFailure::unsupported;
}

intake::LiveProgressResult Live::observe_progress(const intake::LiveProgressRequest &) {
    return intake::HistoryFailure::unsupported;
}

std::shared_ptr<const intake::StartupProfile> profile(const Registration &registration,
                                                      History &history, Live &live) {
    const auto witness = [registration](const intake::Fence &, const intake::CutRequest &request,
                                        const intake::CutObservation &observed) {
        return witnessed(registration, request, observed);
    };
    // The retained CUT1 bytes of the cut issued at the registered generation (the request is
    // not part of them).
    const auto retained = intake::encode_cut(intake::CutObservation{
        {}, first_cut(registration.generation), intake::Endpoint::inclusive});
    const auto qualify = [registration, retained](const QByteArray &cut,
                                                  const intake::LiveItemEnvelope &item) {
        const auto &selection = item.selection;
        return cut == retained && selection.scope == registration.scope &&
                       selection.profile == registration.profile_revision &&
                       selection.fence.generation == registration.generation &&
                       item.position.isEmpty()
                   ? intake::StartupPreCutRelation::NewSide
                   : intake::StartupPreCutRelation::Unknown;
    };
    return std::make_shared<const intake::StartupProfile>(
        intake::StartupProfile{registration.scope,
                               registration.registry_revision,
                               registration.profile_revision,
                               registration.cursor_contract,
                               registration.generation,
                               history,
                               live,
                               witness,
                               {},
                               witness,
                               {},
                               qualify,
                               {}});
}

intake::DisjointnessValidator validator(const Registration &registration) {
    return [registration](const intake::Selection &selection, const intake::Item &item) {
        if (selection.scope != registration.scope ||
            selection.profile != registration.profile_revision ||
            item.identifier_namespace != bytes(identifier_namespace) || !item.identifier ||
            item.identifier->isEmpty() || item.award_class != "individual")
            return intake::DisjointnessVerdict::unproved;
        for (const auto &entry : type_proofs)
            if (item.facts.event_type == entry.event_type)
                return item.disjointness_proof == bytes(entry.proof)
                           ? intake::DisjointnessVerdict::proved
                           : intake::DisjointnessVerdict::unproved;
        return intake::DisjointnessVerdict::unproved;
    };
}

intake::Item to_item(const twitch_eventsub::Event &event) {
    const auto &identity = event.receipt.identity;
    return {QByteArray::fromStdString(event.intake_key),
            bytes(item_role),
            QByteArray::fromStdString(identity.identifier_namespace),
            QByteArray::fromStdString(identity.opaque_id),
            event.receipt.facts,
            {},
            {},
            QByteArray::fromStdString(event.disjointness_proof),
            std::nullopt,
            intake::SourceTimeQuality::absent,
            event.evidence,
            ContributionObservationKind::support,
            QByteArray::fromStdString(event.award_class),
            std::nullopt,
            QByteArray::fromStdString(event.normalized)};
}

} // namespace subathon::server::twitch_intake
