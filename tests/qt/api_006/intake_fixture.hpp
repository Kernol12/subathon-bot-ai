// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../api_031/fixture.hpp"
#include "../storage_026/receipt_fixture.hpp"
#include "../storage_026/transition_fixture.hpp"
#include "../support/acct_004_award_ports.hpp"

#include <subathon/server/connector_history_profile.hpp>
#include <subathon/server/connector_intake.hpp>
#include <subathon/server/reference_runtime.hpp>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

#include <QtEndian>
#include <map>

namespace api_006_fixture {
namespace intake = subathon::server::connector_intake;
namespace storage = storage_026_fixture;
using namespace subathon::server;
namespace core = subathon::core;
using storage::blob8;
using storage::check;
using storage::require;
using storage::SqlRows;

constexpr StorageLimits work_profile{64, 256, 65536, 2097152, 1536, 4194304};
// C-3 (148 A / 175 A L271-273, see README.md): Review executes only on the shipped Review
// limits. Rows reopen with this profile just before building their Review service (a reopen
// retires writer-bound owners) and return to work_profile before any later intake work.
constexpr StorageLimits review_profile{64, 768, 65536, 8585216, 768, 16105472};
inline const intake::Selection source{{"install", "P", "A", "S"}, {1, 9, 1, "g3"}, "history-v1"};
inline const QByteArray cursor{"cursor-contract"};

// Independent encoders and readers for the protected BE32 framing (#760, #780).
inline QByteArray frame(const QByteArray &bytes) { return storage::frame_fields({bytes}); }
inline QByteArray cut_frame(intake::Endpoint boundary, const intake::QualifiedCut &cut) {
    return QByteArray("CUT1") + char(boundary) + frame(cut.format) + frame(cut.position_namespace) +
           (cut.position ? QByteArray(1, '\1') + frame(*cut.position) : QByteArray(1, '\0')) +
           frame(cut.qualified_generation) + frame(cut.proof);
}
struct Reader {
    QByteArrayView bytes;
    bool ok{true};
    QByteArray take(qsizetype size) {
        ok = ok && size >= 0 && bytes.size() >= size;
        if (!ok)
            return {};
        const auto value = bytes.first(size).toByteArray();
        bytes = bytes.sliced(size);
        return value;
    }
    QByteArray field() {
        const auto size = take(4);
        return ok ? take(qFromBigEndian<quint32>(size.constData())) : QByteArray{};
    }
};
// The retained parts of an IOP1 operation intent that a page request rebinds.
struct RetainedIntent {
    intake::HistoryInterval interval;
    std::optional<QByteArray> continuation;
    intake::QualifiedCut upper;
};
inline std::optional<RetainedIntent> read_intent(const QByteArray &intent) {
    Reader r{intent};
    const auto magic = r.take(5);
    const bool importing = magic == QByteArray("IOP1\1", 5);
    if (!importing && magic != QByteArray("IOP1\0", 5))
        return {};
    for (int field = 0; field < 4; ++field)
        r.field();
    r.take(16);
    const auto tags = r.take(2);
    RetainedIntent retained{{}, {}, {}};
    if (r.ok)
        retained.interval = {intake::Endpoint(tags[0]), intake::Endpoint(tags[1]), r.field(),
                             r.field()};
    for (int field = 0; field < (importing ? 5 : 3); ++field)
        r.field();
    if (importing)
        r.take(8);
    if (r.take(1) == QByteArray(1, '\1'))
        retained.continuation = r.field();
    const auto cut_bytes = r.field();
    Reader cut{cut_bytes};
    const bool cut_magic = cut.take(5).startsWith("CUT1");
    retained.upper.format = cut.field();
    retained.upper.position_namespace = cut.field();
    if (cut.take(1) == QByteArray(1, '\1'))
        retained.upper.position = cut.field();
    retained.upper.qualified_generation = cut.field();
    retained.upper.proof = cut.field();
    if (!r.ok || !r.bytes.isEmpty() || !cut_magic || !cut.ok || !cut.bytes.isEmpty())
        return {};
    return retained;
}

// The fixture's key-v1 profile orders positions as decimal markers (a test-known fact).
inline std::optional<double> marker(const QByteArray &position) {
    bool ok = false;
    const auto value = position.toDouble(&ok);
    return ok ? std::optional{value} : std::nullopt;
}

inline bool same_cut(const intake::CutObservation &a, const intake::CutObservation &b) {
    return api_031_fixture::same_cut_request(a.request, b.request) &&
           cut_frame(a.boundary, a.cut) == cut_frame(b.boundary, b.cut);
}
inline bool same_request(const intake::HistoryRequest &a, const intake::HistoryRequest &b) {
    return a.source.scope == b.source.scope && a.source.fence == b.source.fence &&
           a.source.profile == b.source.profile && a.operation == b.operation &&
           a.ordinal == b.ordinal && a.continuation == b.continuation && a.frontier == b.frontier &&
           a.interval.start == b.interval.start && a.interval.end == b.interval.end &&
           a.interval.membership_basis == b.interval.membership_basis &&
           a.interval.order_basis == b.interval.order_basis &&
           cut_frame(a.interval.end, a.upper) == cut_frame(b.interval.end, b.upper) &&
           a.resolved_start_ms == b.resolved_start_ms;
}
inline bool same_page(const intake::Page &a, const intake::Page &b) {
    const auto range = [](const std::optional<intake::RangeProof> &x,
                          const std::optional<intake::RangeProof> &y) {
        return x.has_value() == y.has_value() &&
               (!x || (x->meaning == y->meaning && x->lower == y->lower && x->upper == y->upper &&
                       x->proof == y->proof && x->loss_reason == y->loss_reason));
    };
    const auto item = [](const intake::Item &x, const intake::Item &y) {
        return x.key == y.key && x.role == y.role &&
               x.identifier_namespace == y.identifier_namespace && x.identifier == y.identifier &&
               x.facts == y.facts && x.position == y.position &&
               x.membership_proof == y.membership_proof &&
               x.disjointness_proof == y.disjointness_proof && x.activity == y.activity &&
               x.source_time == y.source_time && x.evidence == y.evidence && x.kind == y.kind &&
               x.award_class == y.award_class && x.aggregate_metric == y.aggregate_metric &&
               x.normalized == y.normalized;
    };
    return same_request(a.request, b.request) && a.next == b.next &&
           range(a.coverage, b.coverage) && std::ranges::equal(a.items, b.items, item);
}

// 175 A L93-99: a request-keyed transcript. The fixture keys each expected cut from readback
// before the owner runs (V288S2-1); only those are answered, issued and later validated.
class History final : public intake::ConnectorHistoryAdapter {
  public:
    struct Expected {
        intake::CutRequest request;
        intake::Fence before;
        QByteArray upper, proof; // this invocation's own cut facts (V288S2-4)
    };
    QList<Expected> expected;
    QList<intake::Fence> issued_before;
    bool available{true};
    QByteArray upper{"10"};
    QByteArray proof{"ordered-profile-proof"};
    int cuts{}, pages{};
    std::optional<intake::Page> current_page;
    QList<intake::CutObservation> issued;
    QList<intake::Page> fetched;

    intake::CutResult observe_cut(const intake::CutRequest &request) override {
        ++cuts;
        if (!available)
            return intake::HistoryFailure::unknown_capability;
        const auto key = std::ranges::find_if(expected, [&](const auto &e) {
            return api_031_fixture::same_cut_request(request, e.request);
        });
        if (key == expected.end())
            return intake::HistoryFailure::unproved;
        const auto &want = key->request;
        issued.append(
            {want,
             {"key-v1", "S/history", key->upper, want.source.fence.generation, key->proof},
             want.purpose == intake::CutPurpose::import_upper ? intake::Endpoint::exclusive
                                                              : intake::Endpoint::inclusive});
        issued_before.append(key->before);
        return issued.last();
    }

    std::variant<intake::Page, intake::HistoryFailure>
    fetch_page(const intake::HistoryRequest &) override {
        ++pages;
        if (!current_page)
            return intake::HistoryFailure::temporarily_unavailable;
        fetched.append(*current_page);
        return *current_page;
    }

    // The cut issued for the expected request and before-fence, last (live) or any (replay).
    bool validates(const intake::Fence &before, const intake::CutRequest &request,
                   const intake::CutObservation &result, bool replay = false) const {
        for (auto i = replay ? 0 : std::max<qsizetype>(issued.size() - 1, 0); i < issued.size();
             ++i)
            if (issued_before[i] == before && same_cut(issued[i], result) &&
                api_031_fixture::same_cut_request(request, issued[i].request))
                return !result.cut.proof.isEmpty();
        return false;
    }
    // Pre-cut relation of a live envelope to a retained CUT1 this transcript issued.
    intake::StartupPreCutRelation relation(const QByteArray &retained,
                                           const intake::LiveItemEnvelope &item) const {
        for (const auto &cut : issued) {
            if (cut_frame(cut.boundary, cut.cut) != retained ||
                item.selection.scope != cut.request.source.scope || !cut.cut.position)
                continue;
            const auto bound = marker(*cut.cut.position), observed = marker(item.position);
            if (!bound || !observed)
                break;
            return *observed <= *bound ? intake::StartupPreCutRelation::BeforeCut
                                       : intake::StartupPreCutRelation::NewSide;
        }
        return intake::StartupPreCutRelation::Unknown;
    }
};

// The handoff target's own installed adapter (#780 requires distinct sides). It answers
// only its enrolled scope, through the fixture's expectations (V288S2-1, V288S2-4), keeps
// its own record of the cuts it issued and serves no pages, so A's evidence cannot
// satisfy B (T288S2G-4).
class PeerHistory final : public intake::ConnectorHistoryAdapter {
  public:
    explicit PeerHistory(History &shared) : history(shared) {}
    History &history;
    std::optional<intake::Scope> scope;
    QList<intake::CutObservation> issued;
    intake::CutResult observe_cut(const intake::CutRequest &request) override {
        if (!scope || request.source.scope != *scope)
            return intake::HistoryFailure::unproved;
        auto result = history.observe_cut(request);
        if (const auto *cut = std::get_if<intake::CutObservation>(&result))
            issued.append(*cut);
        return result;
    }
    std::variant<intake::Page, intake::HistoryFailure>
    fetch_page(const intake::HistoryRequest &) override {
        return intake::HistoryFailure::unsupported;
    }
};

// F5 (175 A L138-171): the live port answers only a progress request the fixture derived
// from authorized readback, with the exact closed prefix it offered.
class Live final : public intake::ConnectorLiveProgressPort {
  public:
    int lives{};
    void offer(intake::LiveProgressObservation fact) { retained.append(std::move(fact)); }

    intake::LiveProgressResult
    observe_progress(const intake::LiveProgressRequest &request) override {
        ++lives;
        last.reset();
        for (const auto &fact : retained)
            if (fact.request == request)
                last = fact;
        if (!last)
            return intake::HistoryFailure::unproved;
        return *last;
    }
    // F5: (cut, 11], exclusive then inclusive and ordered; an equal-endpoint prefix is empty.
    bool validates(const intake::LiveProgressRequest &request,
                   const intake::LiveProgressObservation &result) const {
        const auto lower = marker(result.lower.position.value_or(QByteArray{}));
        const auto upper = marker(result.upper.position.value_or(QByteArray{}));
        return last && same(*last, request, result) &&
               result.lower.boundary == intake::Endpoint::exclusive &&
               result.upper.boundary == intake::Endpoint::inclusive &&
               result.upper.position == QByteArray("11") && lower && upper && *lower <= *upper &&
               (*lower < *upper || result.dispositions.isEmpty());
    }
    bool attests(const intake::LiveProgressRequest &request,
                 const intake::LiveProgressObservation &result) const {
        return std::ranges::any_of(retained,
                                   [&](const auto &fact) { return same(fact, request, result); });
    }
    std::optional<intake::LiveProgressObservation>
    resolve(const intake::LiveProgressRequest &request, const QByteArray &proof) const {
        const auto match = [&](const auto &fact) {
            return fact.request == request && fact.proof == proof;
        };
        if (std::ranges::count_if(retained, match) != 1)
            return {};
        return *std::ranges::find_if(retained, match);
    }

  private:
    QList<intake::LiveProgressObservation> retained;
    std::optional<intake::LiveProgressObservation> last;

    static bool same(const intake::LiveProgressObservation &fact,
                     const intake::LiveProgressRequest &request,
                     const intake::LiveProgressObservation &result) {
        const auto claim = [](const auto &x, const auto &y) {
            return x.scope == y.scope && x.generation == y.generation &&
                   x.intake_ref == y.intake_ref && x.normalized == y.normalized &&
                   x.provenance == y.provenance && x.arrival_ms == y.arrival_ms &&
                   x.history == y.history && x.phase == y.phase && x.disposition == y.disposition &&
                   x.quarantine_bytes == y.quarantine_bytes && x.attempt == y.attempt;
        };
        return request == fact.request && result.request == fact.request &&
               result.coverage == fact.coverage && result.lower == fact.lower &&
               result.upper == fact.upper && result.ordered_inputs == fact.ordered_inputs &&
               std::ranges::equal(result.dispositions, fact.dispositions, claim) &&
               result.proof == fact.proof;
    }
};

// The installed profile registry. Each scope has one binding for its current generation;
// the fixture rebinds it when an approved successor generation becomes current.
class Registry final : public intake::StartupProfileRegistry {
  public:
    Registry(History &adapter, Live &port) : history(adapter), live(port) {}

    void bind(const intake::Scope &scope, const QByteArray &generation,
              intake::ConnectorHistoryAdapter *adapter = nullptr) {
        if (outside.contains(key(scope)))
            return;
        auto &binding = bindings[key(scope)];
        if (!adapter)
            adapter = binding ? &binding->history : &history;
        binding = std::make_shared<const intake::StartupProfile>(intake::StartupProfile{
            scope, "api006.registry." + generation, source.profile, cursor, generation, *adapter,
            live,
            [this](const auto &before, const auto &request, const auto &observed) {
                return history.validates(before, request, observed);
            },
            [this](const auto &request, const auto &observed) {
                return live.validates(request, observed);
            },
            [this](const auto &before, const auto &request, const auto &retained) {
                return history.validates(before, request, retained, true);
            },
            [this](const auto &request, const auto &retained) {
                return live.attests(request, retained);
            },
            [this](const auto &retained, const auto &item) {
                return history.relation(retained, item);
            },
            [this](const auto &request, const auto &proof) {
                return live.resolve(request, proof);
            }});
    }

    // #1348 test seam (advisor decision 1348.1): bind an outside profile, possibly null, for
    // the scope. The scope keeps it: the generation bind above leaves it unchanged. Every
    // other scope keeps the fixture's own profile, the default.
    void bind(const intake::Scope &scope, std::shared_ptr<const intake::StartupProfile> profile) {
        outside.insert(key(scope));
        bindings[key(scope)] = std::move(profile);
    }

    std::shared_ptr<const intake::StartupProfile> select(const intake::Scope &scope,
                                                         const QByteArray &profile,
                                                         const QByteArray &contract) override {
        if (profile != source.profile || contract != cursor)
            return {};
        return bindings.contains(key(scope)) ? bindings[key(scope)] : nullptr;
    }

    static QByteArray key(const intake::Scope &scope) {
        return frame(scope.installation) + frame(scope.provider) + frame(scope.account) +
               frame(scope.stream);
    }

  private:
    History &history;
    Live &live;
    std::map<QByteArray, std::shared_ptr<const intake::StartupProfile>> bindings;
    QSet<QByteArray> outside;
};

// Enrollment grants (#815) bind the scope and the successor policy revision. The fixture
// grants them separately from the current startup authority for S10's B (175 A L229-230).
class EnrollmentAuthority final : public intake::StartupAuthority {
  public:
    intake::StartupDecision resolve(const SqliteWorkSession &,
                                    const intake::StartupAuthorityRequest &request) override {
        if (!request.policy_revision || (request.action != intake::StartupAction::enroll_source &&
                                         request.action != intake::StartupAction::inspect))
            return intake::StartupUnavailable{};
        return intake::StartupPermit{
            request.action,      request.scope,          "operator", "account-rev", "1", "operator",
            "operator/D-enroll", request.policy_revision};
    }
};

inline intake::Item item(QByteArray key = "L", QByteArray position = "12") {
    return {key,
            "delivery",
            "N",
            key,
            {"support", 1, 1000, {}, {}, core::ReceiptMoney{"12.34", "CHF"}, {}, {}},
            position,
            "ordered-membership",
            {},
            VerifiedActivityLink{{{"P", "A"}, "S/link", "K"}, "synthetic-verification"},
            intake::SourceTimeQuality::reliable,
            core::PaymentEvidence::confirmed,
            ContributionObservationKind::support,
            "individual",
            {},
            storage::normalized_item(18)};
}

// 175 A correction C-1 (937.OQ-1, see README.md): the frozen seeded head keeps its
// values and is retained in the shipped service's SAS1 format instead of `test.fixture`.
// The codec also needs an initial clock observation: no basis, no segments, and the
// lineage and policy revision of the ACCT-004 award ports (#937).
inline constexpr auto seed_observation = "api006.obs.seed";
inline constexpr std::int64_t seed_utc_ms = 1795300000000;
inline ApplicationStateSnapshot service_head(const ApplicationStateSnapshot &frozen) {
    return encode_reference_state({frozen,
                                   std::nullopt,
                                   {acct_004_award::lineage,
                                    seed_observation,
                                    frozen.configuration_ref,
                                    acct_004_award::policy_revision,
                                    frozen.token,
                                    seed_utc_ms,
                                    {}},
                                   acct_004_award::policy_revision});
}

// C-9 (288.14): a Review-mode policy-1 document written by shipped #811 register_first
// (connector_intake_start.cpp:240-246) on the reviewed api_031 fixture's own store, at
// cfg-1 like this fixture's configuration. Computed once per runner.
inline const QByteArray &shipped_review_policy() {
    static const QByteArray document = [] {
        api_031_fixture::Fixture registered;
        const auto outcome = registered.submit(registered.register_request());
        require(outcome.admission == StorageError::none && outcome.work && outcome.result &&
                    outcome.result->status == intake::IntakeStatus::committed,
                "Shipped #811 registers a Review policy 1 for C-9");
        storage::finance::normal(*outcome.work);
        const auto rows =
            registered.store.rows("SELECT document FROM main.subathon_intake_policies");
        require(rows.size() == 1, "Exactly one shipped policy document");
        return rows.front().front().toByteArray();
    }();
    return document;
}

struct Fixture {
    storage::Populated store{80000, 0, 90, 3, service_head};
    History history;
    intake::Authorization authority{intake::Authorization::allowed};
    qint64 arrival{8000};
    bool missing_rate{};
    bool awaiting_evidence{};
    bool ordinary_review{};
    // ACCT-012 S1: settlement admission captured for every item; the default is the
    // pre-correction state, so existing rows are unchanged.
    core::SettlementAdmission settlement_admission{};
    core::SettlementGate settlement{core::SettlementGate::clear}; // #1046 X1-X4: captured gate
    int requested_ms{};
    std::optional<intake::ZoneBasis> zone;
    intake::OwnerInputs inputs{
        [this](intake::Action, const intake::Scope &scope) {
            if (scope.installation != source.scope.installation || scope.provider != "P" ||
                (scope.account != "A" && scope.account != "B") ||
                (scope.stream != "S" && scope.stream != "other"))
                return intake::Authorization::denied;
            return authority;
        },
        history,
        [this](const intake::Item &input) {
            const bool from_history = input.key == "H";
            const auto suffix = from_history ? "H" : "L";
            const auto valuation = from_history ? "VH" : "VL";
            const auto units = requested_ms ? requested_ms : (from_history ? 120000 : 60000);
            core::ContributionConditions conditions;
            conditions.review = ordinary_review ? core::ContributionReview::pending
                                                : core::ContributionReview::not_required;
            conditions.valuation = {
                true, input.facts.money,
                missing_rate ? std::nullopt : std::optional<std::string>{valuation}, missing_rate};
            conditions.settlement = settlement;
            conditions.settlement_admission = settlement_admission;
            conditions.evidence_admission = {
                awaiting_evidence ? core::EvidencePolicy::require_evidence_review
                                  : core::EvidencePolicy::accept_provider_report,
                "arrival-evidence-policy",
                awaiting_evidence
                    ? std::optional<core::EvidenceReviewDecision>{{core::EvidenceReviewChoice::
                                                                       await_confirmation,
                                                                   "await-confirmation",
                                                                   "operator"}}
                    : std::nullopt};
            core::PlanValuation plan{core::PlanValuationState::missing_historical, {}};
            if (!missing_rate && input.facts.money)
                plan = {core::PlanValuationState::resolved,
                        core::HistoricalValuation{valuation,
                                                  *input.facts.money,
                                                  "CHF",
                                                  "1.00",
                                                  {},
                                                  "snapshot",
                                                  "fixture-feed",
                                                  40,
                                                  41,
                                                  {}}};
            return intake::CapturedSupport{
                {arrival, "connection", "cfg", std::string("arrival-") + suffix},
                conditions,
                plan,
                {{"arrival-rule", std::string("rule-") + suffix, true, "selected at arrival"}},
                {{"modifier-definition", std::string("modifier-") + suffix, "main", "arrival-group",
                  "product", "multiply", from_history ? "2" : "1"}},
                {storage::finance::request(core::RequestedUnit::milliseconds, units, "main")}};
        },
        [this](const QByteArray &id, const QByteArray &basis, QDate) {
            if (basis != "frozen-zone-rules")
                return std::optional<intake::ZoneBasis>{};
            if (id == "UTC")
                return std::optional{intake::ZoneBasis{0, {}}};
            return id == "Synthetic/Frozen" ? zone : std::nullopt;
        },
        // #1002 (PR #1080 "Fixture validator"): the profile registered for the scope proves
        // only the bytes its current revision declares. It ignores `Selection::profile`
        // (C1002-2) and counts every consultation.
        [this](const intake::Selection &, const intake::Item &input) {
            ++disjointness_calls;
            return declared_proofs.value(disjointness_revision).contains(input.disjointness_proof)
                       ? intake::DisjointnessVerdict::proved
                       : intake::DisjointnessVerdict::unproved;
        }};
    // The fixture's own declared proof bytes per registered profile revision. The frozen
    // live rows use only `proved-partition` (policy_tests.cpp:142, :411; phase_tests.cpp:327).
    // C1002-2 revision seam: changing `disjointness_revision` switches the validator the
    // registered profile supplies; registry binding, Selection, fence and cut stay unchanged.
    QMap<QByteArray, QList<QByteArray>> declared_proofs{{"r1", {"proved-partition"}}};
    QByteArray disjointness_revision{"r1"};
    int disjointness_calls{};
    // D7 seam (PR #1080, R1002-4): replaces the overlap that validate() derives for each
    // history slot, which otherwise reads `disjoint` from any non-empty proof bytes.
    std::optional<intake::Overlap> slot_overlap;
    // #1079 seam: the canonical receipt identity the profile proves for a page item, by intake
    // key. The test declares it; validate() never derives it. No entry leaves the slot without.
    std::map<QByteArray, core::ReceiptIdentity> canonical_witness;

    // 175 A owner composition (288.5), rebuilt per call so no owner outlives its writer (F7).
    // Transcripts, registry, ports and configuration are the fixture's and survive reopen.
    Live live;
    Registry registry{history, live};
    PeerHistory peer{history};
    api_031_fixture::Authority startup_authority;
    EnrollmentAuthority enrollment_authority;
    intake::StartupConfiguration configuration{"install", "cfg-1", "operator", {}};
    const intake::StartupExecutionAccount execution_account{"install", "operator"};
    const ApplicationPrincipalBinding execution{ApplicationPrincipalKind::automation, "install",
                                                "operator"};
    acct_004_award::AwardPorts award;
    std::map<QByteArray, std::unique_ptr<intake::HistoryProfile>> profiles;
    // Owner-approved successor generation for a transition away from each generation.
    QMap<QByteArray, QByteArray> successors{{"g3", "g4"}, {"g4", "g5"}, {"g0", "gLegacy"}};
    std::optional<qint64> gap_observed;
    std::optional<intake::Fence> handoff_from;
    quint64 handoff_attempts{};
    intake::HandoffValidators handoff{
        [this](const intake::ObservedCut &observed) -> std::optional<intake::OldEnvelope> {
            const auto &cut = observed.observation;
            if (!handoff_from || !fresh(observed) || !cut.cut.position ||
                observed.adapter != &history ||
                (peer.scope && cut.request.source.scope == *peer.scope))
                return {};
            const auto upper = *cut.cut.position;
            const bool legacy = cut.request.purpose == intake::CutPurpose::legacy_adoption;
            return intake::OldEnvelope{
                observed,           upper,
                *handoff_from,      beyond(cut.request.source.scope, upper, true),
                ++handoff_attempts, legacy ? std::optional{next_marker(upper)} : std::nullopt};
        },
        [this](const intake::ObservedCut &observed) -> std::optional<intake::NewSide> {
            // Only a cut the peer itself issued for its enrolled scope; B's own envelope.
            const auto &cut = observed.observation;
            if (observed.adapter != &peer || !cut.cut.position || cut.cut.proof.isEmpty() ||
                cut.request.source.scope != peer.scope ||
                std::ranges::none_of(peer.issued,
                                     [&](const auto &own) { return same_cut(own, cut); }))
                return {};
            const auto lower = *observed.observation.cut.position;
            if (!beyond(observed.observation.request.source.scope, lower, false))
                return {};
            return intake::NewSide{observed, lower, next_marker(lower), handoff_attempts};
        },
        [this](const intake::OldEnvelope &old,
               const std::optional<intake::NewSide> &next) -> std::optional<QByteArray> {
            const bool paired =
                next && next->attempt == old.attempt && next->exclusive_lower == old.eligible_upper;
            if (history.proof.isEmpty() || (old.legacy_eligible_first ? next.has_value() : !paired))
                return {};
            return history.proof;
        }};
    std::optional<intake::IntakeOutcome> last;

    // v26 (#1046, 1046.17): the same store values on the production head shape (fresh store and
    // W1, fresh_head_fixture.hpp). The v20 constructor below and its closure require are unchanged.
    explicit Fixture(const storage::finance::FreshHead &fresh)
        : store{fresh, 80000, 0, 90, 3, service_head} {
        store.facts.current->cap = 100000;
        store.install();
        store.db.reopen(work_profile);
        require(inputs.current_authority(intake::Action::inspect, source.scope) ==
                    intake::Authorization::allowed,
                "Current synthetic authority binds exact fixture scope");
        bootstrap_accounts();
        store.db.write([](const auto &work) {
            SqliteRetainedContextStore retained(work);
            for (const auto &suffix : {"L", "H"})
                require(retained.retain(
                            {{RetainedKind::arrival_context, std::string("arrival-") + suffix},
                             QByteArray("arrival-capture-") + suffix,
                             ConfigurationReference{"cfg"}}) == RetainDisposition::inserted,
                        "Distinct real retained parent for each arrival");
        });
    }

    explicit Fixture(bool preseed = false, bool bind_page = true) {
        store.facts.current->cap = 100000;
        store.install();
        storage::advance(store.db);
        store.db.reopen(work_profile);
        auto shipped = connector_intake_repository_manifest();
        // Protected v20 manifestLimits:manifest-bytes supplies this exact budget.
        constexpr qsizetype v20_manifest_bytes = 1594845;
        require(storage::tally(shipped) == v20_manifest_bytes,
                "Compiled v20 manifest matches the independent UTF-8 budget");
        MigrationLimits limits;
        limits.manifest_utf8_bytes = v20_manifest_bytes;
        storage::report(
            storage::migrate(store.db.writer(),
                             {MigrationMode::inspect, std::move(shipped), limits, {}}),
            CatalogState::current, 20, 20, 0);
        require(store.db.rows(storage::history_query) ==
                    storage::expected_history(storage::successor()),
                "Exact installed v20 closure includes all protected v19 entries");
        require(inputs.current_authority(intake::Action::inspect, source.scope) ==
                    intake::Authorization::allowed,
                "Current synthetic authority binds exact fixture scope");
        bootstrap_accounts();
        if (preseed) {
            storage::stage_scope(store.db, "main");
            registry.bind(source.scope, "g3");
            storage::mutate(store.db, "UPDATE main.subathon_intake_sources SET frontier=X'3131'");
            storage::mutate(store.db,
                            "UPDATE main.subathon_intake_gaps SET start_frontier=X'3131'");
            seed_gap_upper(); // C-7 (288.13)
            seed_policy();    // C-9 (288.14)
            if (bind_page) {
                seed_catch_up(1, 1); // C-6 (288.8)
                storage::anchor_page(
                    store.db, storage::page_admission(1, {storage::normalized_item(18)}).binding);
            }
        }
        store.db.write([](const auto &work) {
            SqliteRetainedContextStore retained(work);
            for (const auto &suffix : {"L", "H"})
                require(retained.retain(
                            {{RetainedKind::arrival_context, std::string("arrival-") + suffix},
                             QByteArray("arrival-capture-") + suffix,
                             ConfigurationReference{"cfg"}}) == RetainDisposition::inserted,
                        "Distinct real retained parent for each arrival");
        });
    }

    // 175 A L73-92: #811 authority rows, copied from tests/qt/api_031/fixture.hpp:643-690
    // but reusing the installation Populated::install() committed (epoch "epoch").
    void bootstrap_accounts() {
        store.db.write([&](const auto &s) {
            const StoredInstallationFacts install{{"install", "epoch"}, "revision"};
            const StoredAccountFacts op{{"install", "operator", "account-epoch", true},
                                        "account-rev"};
            SqliteAccountSessionUnit accounts(s, {{}});
            const auto staged = LifecycleWriteResult::staged;
            require(accounts.insert_account(op) == staged &&
                        accounts.insert_account(
                            {{"install", "owner", "owner-epoch", true}, "owner-rev"}) == staged,
                    "Protected producer staged the operator and a distinct owner");
            // Public synthetic verifier from the frozen account/session fixture.
            const StoredLocalCredential local{
                "install",
                {"operator", "auth-rev",
                 "$argon2id$v=19$m=4882,t=2,p=1$bA81arsiXysd3WbTRzmEOw$"
                 "Nm8QBM+7RH1DXo9rvp5cwKEOOOfD2g6JuxlXihoNcpE"}};
            require(accounts.replace_local_credential({}, local, op, install) == staged,
                    "Protected account unit staged the synthetic credential");
            const AcceptedSessionAuthentication accepted{
                "install",  "operator",       "sign-in",
                "epoch",    "account-epoch",  "account-rev",
                "auth-rev", "acceptance-rev", AcceptedSignInMethod::local_password,
                1000};
            const SessionRecordFacts record{"install",
                                            "operator",
                                            "session",
                                            "epoch",
                                            "account-epoch",
                                            "session-rev",
                                            api_031_fixture::session_lookup.digest,
                                            SessionRecordState::active,
                                            1000,
                                            1000,
                                            86401000};
            require(accounts.insert_session(record, SessionRetention::normal, accepted) == staged,
                    "Protected session unit staged the trusted synthetic sign-in acceptance");
            SqlitePermissionGraphUnit permissions(s, "install", startup_authority.catalog);
            require(permissions.bootstrap("owner", api_031_fixture::graph(true, true, true),
                                          api_031_fixture::graph(false, false)) ==
                        PermissionGraphWrite::staged,
                    "Protected permission unit stages current scoped grants and a distinct graph");
        });
    }

    // 288.8 (A4): seed O with real IOP1 from the shipped stage_operation (page()'s interval
    // and upper cut), then storage_026 catchup()'s ordinal, revision and slots.
    void seed_catch_up(int next = 1, int slot_count = 0);
    // C-7 (288.13): raw position, no encoder applies. The seeded G's upper_cut is page()'s
    // upper position, which shipped #780 compares raw (connector_history_profile.cpp:307-313,
    // :804-812); only that column changes, on exactly one row.
    void seed_gap_upper();
    // C-9 (288.14): seeded catch-up policy encoded with the shipped #811 encoder; an
    // undecodable retained policy fails closed in the owner. Only policy 1's document changes.
    void seed_policy() {
        const auto &document = shipped_review_policy();
        store.db.write([&](const auto &s) {
            (void)s.execute({"UPDATE main.subathon_intake_policies SET document=? "
                             "WHERE installation=? AND revision=?",
                             {document, source.scope.installation, source.fence.policy_revision}});
            require(s.execute({"SELECT changes()", {}}).front().front().toInt() == 1,
                    "C-9 sets the document of exactly one seeded policy");
        });
    }

    // The registered #780 profile for the scope's current binding.
    const intake::HistoryProfile *profile(const intake::Scope &scope) {
        const auto snapshot = registry.select(scope, source.profile, cursor);
        if (!snapshot)
            return nullptr;
        auto &slot = profiles[Registry::key(scope)];
        if (!slot)
            slot.reset(new intake::HistoryProfile{
                registry, snapshot,
                [this](const intake::PageInvocation &invocation) { return validate(invocation); },
                [this](const intake::RetainedPageRequest &request) {
                    return reconstruct(request);
                }});
        slot->snapshot = snapshot;
        return slot.get();
    }

    // A3 (288.5): #780 page evidence derived only from facts the test set on each item.
    std::optional<intake::HistoryEvidence> validate(const intake::PageInvocation &invocation);
    std::optional<intake::RetainedHistoryPage> reconstruct(const intake::RetainedPageRequest &);
    QList<intake::RetainedHistoryPage> qualified_pages;

    bool fresh(const intake::ObservedCut &observed) const {
        return !observed.observation.cut.proof.isEmpty() &&
               std::ranges::any_of(history.issued, [&](const auto &cut) {
                   return same_cut(cut, observed.observation);
               });
    }
    // 175 A L229-235 envelope facts from the test's own inputs: the furthest marker a scope's
    // path could admit (its submitted items and uppers, or the frozen legacy envelope).
    std::map<QByteArray, double> envelope;
    void widen(const intake::Scope &scope, const QByteArray &position) {
        auto &bound = envelope[Registry::key(scope)];
        bound = std::max(bound, marker(position).value_or(bound));
    }
    // An old side's cut covers its envelope; a new side's starts beyond its own.
    bool beyond(const intake::Scope &scope, const QByteArray &position, bool old_side) {
        const auto value = marker(position);
        const double bound = envelope[Registry::key(scope)];
        return value && (old_side ? *value >= bound : *value > bound);
    }
    static QByteArray next_marker(const QByteArray &position) {
        return QByteArray::number(qlonglong(marker(position).value_or(0)) + 1);
    }

    // Authorized readback of the source head: epoch, revision, policy, generation, frontier.
    SqlRow head(const intake::Scope &scope) {
        const auto rows =
            store.db.rows("SELECT epoch,revision,policy_revision,generation,"
                          "frontier FROM main.subathon_intake_sources WHERE "
                          "installation=? AND provider=? AND account=? AND stream=?",
                          {scope.installation, scope.provider, scope.account, scope.stream});
        require(rows.size() == 1 && rows.front().size() == 5, "Read the exact source head");
        return rows.front();
    }
    intake::Fence fence(const intake::Scope &scope) {
        const auto row = head(scope);
        return {row[0].toLongLong(), row[1].toLongLong(), row[2].toLongLong(),
                row[3].toByteArray()};
    }
    qint64 policy_head() {
        return store.db.rows("SELECT max(revision) FROM main.subathon_intake_policies")[0][0]
            .toLongLong();
    }
    // V288S2-1: the owner must ask for this cut: the read-back head (or, with a successor,
    // its next fence at the next installation policy) and the retained frontier.
    // D1 (288.12): at OpenGap the gap-upper cut is selected at the fence G produces, same
    // epoch and policy at the next revision and the approved successor generation.
    void expect_cut(const intake::Scope &scope, intake::CutPurpose purpose,
                    const std::optional<QByteArray> &successor = {}) {
        const auto row = head(scope);
        const auto before = fence(scope);
        auto selected = before;
        if (successor && purpose == intake::CutPurpose::gap_upper)
            selected = {before.epoch, before.revision + 1, before.policy_revision, *successor};
        else if (successor)
            selected = {before.epoch + 1, before.revision + 1, policy_head() + 1, *successor};
        const auto frontier = row[4].isNull() ? std::nullopt : std::optional{row[4].toByteArray()};
        // Each scope other than A gets its own proof bytes, as api_031/fixture.hpp:210 does.
        const auto proof = history.proof.isEmpty() || scope == source.scope
                               ? history.proof
                               : history.proof + "/" + scope.account + "/" + scope.stream;
        history.expected.append(
            {{{scope, selected, source.profile}, purpose, frontier}, before, history.upper, proof});
    }

    // 175 A L59-65: drive an owner entry from the outer harness and wait for its single
    // completion on the owner thread, with the owner loop free to dispatch.
    template <class Start>
    intake::IntakeResult complete(const intake::StartupBinding &binding, Start start) {
        intake::StartupOwner startup(store.db.writer(), configuration, registry, startup_authority,
                                     binding);
        auto ports = award.ports();
        intake::IntakeOwner owner{
            store.db.writer(),
            startup,
            inputs,
            [this](const intake::Scope &scope) { return profile(scope); },
            [this](const intake::Scope &, const intake::Fence &from) {
                return successors.contains(from.generation)
                           ? std::optional{successors[from.generation]}
                           : std::nullopt;
            },
            [this](const intake::GapInvocation &invocation) -> std::optional<intake::GapEvidence> {
                if (!gap_observed || invocation.binding.scope != source.scope ||
                    invocation.binding.gap_ref != "G")
                    return {};
                return intake::GapEvidence{"server-observed-loss", gap_observed};
            },
            [this](quint64 identity, const intake::CutObservation &observed) {
                return identity != 0 && !history.issued.isEmpty() &&
                       same_cut(history.issued.last(), observed);
            },
            handoff,
            ports,
            execution};
        struct State {
            std::optional<intake::IntakeOutcome> outcome;
            QThread *thread{};
            int count{};
        };
        const auto state = std::make_shared<State>();
        const auto admission = start(owner, [state](intake::IntakeOutcome outcome) {
            ++state->count;
            state->thread = QThread::currentThread();
            state->outcome.emplace(std::move(outcome));
        });
        require(admission == StorageError::none && state->count == 0,
                "Owner entry admits the request and completes later");
        require(QTest::qWaitFor([state] { return state->outcome.has_value(); }, 10000) &&
                    state->count == 1 && state->thread == QThread::currentThread(),
                "Owner entry completes once on the authoritative Qt owner thread");
        last = state->outcome;
        return state->outcome->result.value_or(intake::IntakeResult{});
    }

    // A #811 startup call with its own acknowledged completion.
    template <class Start>
    intake::StartupOutcome startup(const intake::StartupBinding &binding,
                                   intake::StartupAuthority &authority, Start start) {
        intake::StartupOwner owner(store.db.writer(), configuration, registry, authority, binding);
        const auto state = std::make_shared<std::optional<intake::StartupOutcome>>();
        const auto admission =
            start(owner, [state](intake::StartupOutcome outcome) { state->emplace(outcome); });
        require(admission == StorageError::none && !state->has_value() &&
                    QTest::qWaitFor([state] { return state->has_value(); }, 10000),
                "Startup call is admitted and completes asynchronously");
        return std::move(**state);
    }
    static void committed(const intake::StartupOutcome &outcome, const char *message) {
        require(outcome.admission == StorageError::none && outcome.work && outcome.result &&
                    outcome.result->status == intake::IntakeStatus::committed,
                message);
        storage::finance::normal(*outcome.work);
    }

    // Every command other than first-connect uses the selected overload. Background
    // intake (items, pages, gap and catch-up) runs on the configured execution account.
    intake::IntakeResult submit(const intake::Command &command,
                                const intake::Selection &selection = source) {
        history.expected.clear();
        if (const auto *item = std::get_if<intake::Item>(&command))
            widen(selection.scope, item->position);
        if (std::holds_alternative<intake::OpenGap>(command))
            if (const auto next = successors.value(fence(selection.scope).generation);
                !next.isEmpty())
                expect_cut(selection.scope, intake::CutPurpose::gap_upper, next);
        if (const auto *page = std::get_if<intake::Page>(&command)) {
            history.current_page = *page; // A3: the adapter returns the page the test sends
            for (const auto &item : page->items)
                widen(selection.scope, item.position);
            widen(selection.scope, page->request.upper.position.value_or(QByteArray{}));
        }
        const auto *transition = std::get_if<intake::Baseline>(&command);
        if (transition && transition->purpose != intake::CutPurpose::first_connect) {
            // As in activate(), approve the mode; the registry offers each side's successor.
            configuration.mode = transition->mode;
            handoff_from =
                fence(transition->previous ? transition->previous->scope : selection.scope);
            for (const auto &member : transition->members)
                if (const auto next = successors.value(fence(member.scope).generation);
                    !next.isEmpty()) {
                    registry.bind(member.scope, next);
                    expect_cut(member.scope, transition->purpose, next);
                }
        }
        const auto *history_start = std::get_if<intake::BeginHistory>(&command);
        if (history_start)
            expect_cut(selection.scope, history_start->purpose == intake::HistoryPurpose::import
                                            ? intake::CutPurpose::import_upper
                                            : intake::CutPurpose::gap_upper);
        const bool settings =
            transition || std::holds_alternative<intake::Inspect>(command) ||
            (history_start && history_start->purpose == intake::HistoryPurpose::import);
        const auto result =
            complete(settings ? intake::StartupBinding{api_031_fixture::session_lookup}
                              : intake::StartupBinding{execution_account},
                     [&](auto &owner, auto done) {
                         return intake::submit(owner, selection, command, std::move(done));
                     });
        if (std::holds_alternative<intake::OpenGap>(command) &&
            result.status == intake::IntakeStatus::committed)
            registry.bind(selection.scope, fence(selection.scope).generation);
        return result;
    }

    // 288.6 (C1, 175 A L35-36): the first call registers the baseline's cohort through #811;
    // each call activates the read-back pending fences. F3: the trusted configuration
    // approves the baseline's mode as this attempt's successor under the same cfg-1.
    intake::IntakeResult activate(const intake::Baseline &baseline,
                                  const QByteArray &planned = "g3") {
        if (configuration.lanes.isEmpty())
            register_cohort(baseline, planned);
        configuration.mode = baseline.mode;
        history.expected.clear();
        intake::ActivateRequest request{1, configuration.revision, baseline.mode, {}};
        for (const auto &lane : configuration.lanes) {
            const auto &scope = lane.member.scope;
            expect_cut(scope, intake::CutPurpose::first_connect, lane.planned_generation);
            request.sources.append(
                {scope, fence(scope), lane.planned_generation, activation_ref(scope), {}});
        }
        return complete(api_031_fixture::session_lookup, [&](auto &owner, auto done) {
            return intake::submit(owner, request, std::move(done));
        });
    }

    // F4 (175 A L219-227): register through #811 at gLegacy, adopt from the pending fence.
    intake::IntakeResult adopt(const intake::Baseline &adoption) {
        if (configuration.lanes.isEmpty())
            register_cohort(adoption, "gLegacy");
        widen(source.scope, "10"); // the frozen legacy award envelope, inclusive 10 (L222-225)
        return submit(adoption, {source.scope, fence(source.scope), source.profile});
    }

    static QByteArray activation_ref(const intake::Scope &scope) {
        return scope == source.scope ? QByteArray("B0")
                                     : "B0." + scope.account + "." + scope.stream;
    }

    // 175 A L80-85: one lane per member, enrolled at g0 with the approved planned generation.
    // #811 derives each member document from its lane.
    void register_cohort(const intake::Baseline &baseline, const QByteArray &planned) {
        intake::RegisterRequest request{"install", configuration.revision, {}, {}, {}, {}};
        for (const auto &member : baseline.members) {
            intake::StartupLane lane{member,         member.document, "g0", planned,
                                     source.profile, cursor,          true};
            lane.member.document = frame(lane.lane_ref) + frame(configuration.execution_principal) +
                                   frame(lane.profile_revision) + frame(lane.cursor_contract);
            configuration.lanes.append(lane);
            registry.bind(member.scope, planned);
            request.cohort.append(member.scope);
            request.members.append(lane.member);
            request.enrollment.append({member.scope, lane.enrollment_generation});
        }
        committed(startup(api_031_fixture::session_lookup, startup_authority,
                          [&](auto &owner, auto done) {
                              return intake::register_first(owner, request, std::move(done));
                          }),
                  "Register the configured cohort through #811 with an absent policy head");
    }

    // F5 (175 A L138-190): #811 CheckpointFirst closes (first cut, 11] before OpenGap;
    // `claimed` are the test-authored live items in it, with the fixture's captured arrival;
    // generation, provenance, disposition and attempt come from owning readback (V288S2-5).
    void checkpoint(const QList<intake::Item> &claimed = {});

    // F4 (175 A L229-237, 180 B): #815 enrolls B after policy 1 as a non-awarding lane on
    // its own adapter at gen_B = g4. Returns B's read-back head (its fence for the handoff).
    intake::Selection enroll(const intake::Scope &scope);

    // F6 (175 A L241-256, ACCT-009 section 3): every field is fixed by the test, including
    // the persisted head token read back now, which binds the policy and clock ports; the
    // clock is ACCT-009's t_award = s0 + 4000 with zero elapsed (award_fixture.hpp:23).
    void arm_award(const intake::Item &input, std::int64_t requested_ms) {
        const auto head = store.db.rows("SELECT token FROM main.subathon_app_head");
        require(head.size() == 1, "Exactly one persisted application head");
        award.arm(
            {input.key.toStdString(),
             execution,
             {{"P", "A"},
              (frame("S") + frame(input.role) + frame(input.identifier_namespace)).toStdString(),
              input.identifier.value_or(QByteArray{}).toStdString()},
             arrival,
             {storage::finance::request(core::RequestedUnit::milliseconds, requested_ms, "main")},
             head.front().front().toByteArray().toStdString()},
            {true, true, true},
            acct_004_award::AwardClockSample{"api006.obs." + input.key.toStdString(),
                                             seed_utc_ms + 4000, 0});
    }

    // F2 (175 A L191-206): a catch-up page is rebound from the authorized source and O
    // (operation, ordinal, interval, retained upper cut) and requires an absent token.
    intake::Page catch_up_page();
    // F1 (175 A L127-134): an import page clears the frontier, requires an absent initial
    // token and rebinds the retained upper cut from the import operation's IOP1.
    void rebind_import(intake::HistoryRequest &request);
    RetainedIntent retained(const QByteArray &operation);

    void no_award() {
        for (const auto *table :
             {"subathon_app_claims", "subathon_app_effects", "subathon_app_jobs"})
            require(store.db.rows(QString("SELECT count(*) FROM main.") + table) == SqlRows{{0}},
                    "No claim, applied effect or queued job exists");
    }

    auto cursors() {
        return store.db.rows(
            "SELECT o.next_ordinal,o.continuation,s.frontier,g.status "
            "FROM subathon_intake_operations o JOIN subathon_intake_sources s "
            "USING(installation,provider,account,stream) JOIN subathon_intake_gaps g "
            "USING(installation,provider,account,stream) WHERE o.purpose=0");
    }

    auto attempts() {
        return store.db.rows(
            "SELECT receipt_id,ordinal,server_timestamp_utc_ms,modifier_context_ref "
            "FROM main.subathon_receipt_attempts ORDER BY receipt_id,ordinal");
    }

    void arm_loss() {
        using namespace subathon::server::testing;
        require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    store.db.writer(), WorkControlFault::lose_next_commit_ack) ==
                    StorageError::none,
                "Idle owner targets the selected real COMMIT");
    }

    void stopped(const SqliteWorkResult &result) {
        require(!result.value && result.transaction == TransactionOutcome::outcome_unknown &&
                    result.error == WorkError::uncertain_outcome,
                "Real COMMIT acknowledgement loss suppresses result");
        require(store.db.writer().enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                    StorageError::shutting_down,
                "Original writer refuses suffix work after unknown outcome");
    }

    struct PhaseCompletion {
        bool entered{};
        std::optional<intake::IntakeResult> result;
        SqliteWorkResult work;
    };

    PhaseCompletion phase(QByteArray key, intake::Phase selected,
                          std::optional<intake::Item> received = {},
                          std::optional<intake::PageSlot> slot = {},
                          const std::function<bool()> &before_commit = {},
                          const intake::Selection &selection = source) {
        PhaseCompletion completion;
        completion.work = qt_test_support::run_work(
            store.db.writer(),
            [&](auto ctx) -> QVariant {
                completion.entered = true;
                completion.result = intake::run_phase(
                    ctx, inputs, {selection, key, selected, received, slot}, before_commit);
                return 1;
            },
            10000);
        require(completion.entered, "Owner work dispatch entered the selected phase");
        return completion;
    }

    static intake::IntakeResult result(const PhaseCompletion &completion,
                                       intake::IntakeStatus expected, const char *message) {
        require(completion.result && completion.result->status == expected, message);
        return *completion.result;
    }
};

inline intake::Baseline baseline(intake::CatchUpMode mode = intake::CatchUpMode::review) {
    return {intake::CutPurpose::first_connect,
            {{source.scope, "individual", "main", "overlap", true, "selected-primary"}},
            mode,
            {}};
}

inline intake::BeginHistory history_import(QDate day, QByteArray zone = "UTC") {
    return {"import", intake::HistoryPurpose::import, {}, day, zone, "frozen-zone-rules"};
}

inline intake::Page page(QList<intake::Item> items = {},
                         std::optional<intake::RangeProof> proof = {}) {
    return {{{source},
             "O",
             1,
             QByteArray("T"),
             QByteArray("11"),
             {intake::Endpoint::exclusive, intake::Endpoint::inclusive, "ordered-membership",
              "ordered-key"},
             {"key-v1", "S/history", QByteArray("14"), "g3", "upper-cut"},
             {}},
            std::move(items),
            QByteArray("token-opaque"),
            std::move(proof)};
}

inline void Fixture::seed_catch_up(int next, int slot_count) {
    const auto frozen = page().request;
    store.db.write([&](const auto &s) {
        require(intake::stage_operation(s, {source.scope,
                                            "O",
                                            1,
                                            1,
                                            "g3",
                                            QByteArray("T"),
                                            {},
                                            {},
                                            {},
                                            0,
                                            frozen.interval,
                                            frozen.upper,
                                            source.profile,
                                            "actor/decision",
                                            "actor/decision",
                                            intake::HistoryPurpose::catch_up,
                                            QByteArray("G"),
                                            source.fence.revision}) ==
                    intake::HistoryStatus::staged,
                "Shipped owner encodes the seeded catch-up intent as IOP1");
    });
    storage::mutate(store.db,
                    "UPDATE main.subathon_intake_operations SET revision=?,next_ordinal=?,"
                    "slots=? WHERE operation_ref=X'4f'",
                    {next + 1, next, slot_count});
}

inline void Fixture::seed_gap_upper() {
    const auto &scope = source.scope;
    store.db.write([&](const auto &s) {
        (void)s.execute({"UPDATE main.subathon_intake_gaps SET upper_cut=? WHERE installation=? "
                         "AND provider=? AND account=? AND stream=? AND epoch=? AND gap_ref=?",
                         {*page().request.upper.position, scope.installation, scope.provider,
                          scope.account, scope.stream, source.fence.epoch, QByteArray("G")}});
        require(s.execute({"SELECT changes()", {}}).front().front().toInt() == 1,
                "C-7 sets the upper cut of exactly one seeded gap");
    });
}

inline std::optional<intake::HistoryEvidence>
Fixture::validate(const intake::PageInvocation &invocation) {
    const auto &observed = invocation.observed;
    if (&invocation.adapter != &history || invocation.identity == 0 || history.fetched.isEmpty() ||
        !same_page(observed, history.fetched.last()))
        return {};
    const auto &request = invocation.binding.request;
    const auto &scope = request.source.scope;
    // The protected P frame of this page (#780), needed by each quarantine slot.
    QByteArray trailer;
    if (const auto &range = observed.coverage;
        range && invocation.binding.purpose == intake::HistoryPurpose::import)
        trailer = range->proof;
    else if (range)
        trailer = QByteArray("CV1") + char(range->meaning == intake::Coverage::lost) +
                  char(request.interval.start) + char(request.interval.end) +
                  frame(request.upper.format) + frame(request.upper.position_namespace) +
                  frame(range->lower) + frame(range->upper) + frame(range->loss_reason) +
                  frame(range->proof);
    QByteArray bytes = "P" + storage::be32(quint32(observed.items.size()));
    for (const auto &item : observed.items)
        bytes += frame(item.normalized);
    bytes += frame(observed.next.value_or(QByteArray{})) + frame(trailer);

    intake::HistoryEvidence evidence{{}, true, observed.coverage, {}};
    for (qsizetype index = 0; index < observed.items.size(); ++index) {
        const auto &item = observed.items[index];
        intake::SlotEvidence slot{item.membership_proof.isEmpty() ? intake::Membership::unknown
                                                                  : intake::Membership::member,
                                  item.activity ? intake::Overlap::verified_activity
                                  : !item.disjointness_proof.isEmpty()
                                      ? intake::Overlap::disjoint
                                      : intake::Overlap::unresolved};
        if (slot_overlap)
            slot.overlap = *slot_overlap;
        slot.activity = item.activity;
        slot.disjointness = item.disjointness_proof;
        if (canonical_witness.contains(item.key))
            slot.canonical_identity = canonical_witness.at(item.key);
        if (item.identifier)
            slot.receipt_identity = core::ReceiptIdentity{
                {scope.provider.toStdString(), scope.account.toStdString()},
                (frame(scope.stream) + frame(item.role) + frame(item.identifier_namespace))
                    .toStdString(),
                item.identifier->toStdString()};
        else
            evidence.quarantine.append(
                {scope, item.key, item.normalized, "unidentified", arrival, request.source.fence,
                 intake::QuarantinePageSlot{{request.operation, request.ordinal, index + 1},
                                            invocation.binding.operation_revision,
                                            invocation.binding.gap_revision,
                                            request.continuation.value_or(QByteArray{}),
                                            bytes}});
        evidence.slot_evidence.append(std::move(slot));
    }
    qualified_pages.append({observed, evidence});
    return evidence;
}

inline std::optional<intake::RetainedHistoryPage>
Fixture::reconstruct(const intake::RetainedPageRequest &selected) {
    for (const auto &retained : qualified_pages)
        if (same_request(retained.page.request, selected.original.request))
            return retained;
    return {};
}

inline RetainedIntent Fixture::retained(const QByteArray &operation) {
    const auto rows = store.db.rows("SELECT intent,continuation IS NULL FROM "
                                    "main.subathon_intake_operations WHERE operation_ref=?",
                                    {operation});
    require(rows.size() == 1, "Read back the authorized operation");
    const auto intent = read_intent(rows.front().front().toByteArray());
    require(intent && !intent->continuation && rows.front()[1].toBool(),
            "IOP1 and the working token both retain an absent initial token (F1, F2)");
    return *intent;
}

inline intake::Page Fixture::catch_up_page() {
    auto rebound = page();
    const auto selected = retained("O");
    const auto progress = store.db.rows(
        "SELECT o.next_ordinal,s.frontier FROM main.subathon_intake_operations o "
        "JOIN main.subathon_intake_sources s USING(installation,provider,account,stream) "
        "WHERE o.operation_ref=X'4f'");
    require(progress.size() == 1, "Read back O and its source frontier");
    rebound.request.source = {source.scope, fence(source.scope), source.profile};
    rebound.request.operation = "O";
    rebound.request.ordinal = progress.front()[0].toLongLong();
    rebound.request.frontier = progress.front()[1].toByteArray();
    rebound.request.interval = selected.interval;
    rebound.request.continuation.reset();
    rebound.request.upper = selected.upper;
    return rebound;
}

inline void Fixture::rebind_import(intake::HistoryRequest &request) {
    const auto selected = retained(request.operation);
    require(head(request.source.scope)[4].isNull(), "The import source frontier is SQL NULL");
    request.frontier.reset();
    request.continuation.reset();
    request.upper = selected.upper;
}

inline void Fixture::checkpoint(const QList<intake::Item> &claimed) {
    const auto head = fence(source.scope);
    const auto operations = store.db.rows(
        "SELECT purpose,epoch,policy_revision,generation,revision,outcome,intent,prior_cut,"
        "selected_cut FROM main.subathon_intake_operations WHERE operation_ref=X'4230'");
    require(operations.size() == 1, "Read back the acknowledged first activation B0");
    const auto &b0 = operations.front();
    const auto optional = [](const QVariant &value) {
        return value.isNull() ? std::optional<QByteArray>{} : std::optional{value.toByteArray()};
    };
    const intake::StartupOperation activation{"B0",
                                              source.scope,
                                              b0[0].toInt(),
                                              b0[1].toLongLong(),
                                              b0[2].toLongLong(),
                                              b0[3].toByteArray(),
                                              b0[4].toLongLong(),
                                              b0[5].toInt(),
                                              b0[6].toByteArray(),
                                              optional(b0[7]),
                                              optional(b0[8])};
    const auto first = std::ranges::find_if(history.issued, [](const auto &cut) {
        return cut.request.source.scope == source.scope &&
               cut.request.purpose == intake::CutPurpose::first_connect;
    });
    require(first != history.issued.end() && first->cut.position,
            "The transcript holds the qualified first cut");
    intake::LiveProgressObservation fact{
        {source.scope,
         head,
         "api006.registry." + head.generation,
         source.profile,
         cursor,
         activation,
         {}},
        intake::Coverage::contiguous,
        {intake::Endpoint::exclusive, "key-v1", "S/history", first->cut.position},
        {intake::Endpoint::inclusive, "key-v1", "S/history", QByteArray("11")},
        {},
        {},
        claimed.isEmpty() ? "live-closed-through-11" : "live-closed-through-11-with-items"};
    for (const auto &item : claimed) {
        const auto rows = store.db.rows(
            "SELECT generation,input,provenance,phase,disposition,quarantine_bytes,receipt_id,"
            "attempt_ordinal FROM main.subathon_intake_entries WHERE intake_ref=?",
            {item.key});
        require(rows.size() == 1 && !rows.front()[6].isNull(),
                "Owning readback has the committed live disposition and its attempt");
        const auto &row = rows.front();
        fact.ordered_inputs.append(item.normalized);
        fact.dispositions.append(
            {source.scope,
             row[0].toByteArray(),
             item.key,
             item.normalized,
             row[2].toByteArray(),
             arrival,
             {},
             row[3].toInt(),
             row[4].toInt(),
             row[5].isNull() ? std::optional<qint64>{} : std::optional{row[5].toLongLong()},
             intake::AttemptLocator{{qFromBigEndian<quint64>(row[6].toByteArray().constData())},
                                    row[7].toLongLong()}});
    }
    live.offer(fact);
    committed(startup(execution_account, startup_authority,
                      [&](auto &owner, auto done) {
                          return intake::checkpoint_first(
                              owner,
                              {source.scope, head, configuration.revision, "B0", {}, "K0", {}},
                              std::move(done));
                      }),
              "Commit the first live checkpoint K0 through #811");
}

inline intake::Selection Fixture::enroll(const intake::Scope &scope) {
    peer.scope = scope;
    // gen_B = "g4" (connector-later-enrollment-v1.md:42); its planned handoff generation is
    // the fixture-approved successor of g4 in `successors`, g5.
    registry.bind(scope, successors.value("g4"), &peer);
    intake::StartupLane lane{{scope, "individual", "main", "overlap", false, {}},
                             "target-lane",
                             "g4",
                             successors.value("g4"),
                             source.profile,
                             cursor,
                             true};
    lane.member.document = frame(lane.lane_ref) + frame(configuration.execution_principal) +
                           frame(lane.profile_revision) + frame(lane.cursor_contract);
    configuration.revision = "cfg-2";
    configuration.lanes.append(lane);
    committed(startup(api_031_fixture::session_lookup, enrollment_authority,
                      [&](auto &owner, auto done) {
                          return intake::enroll_source(owner,
                                                       {source.scope, fence(source.scope),
                                                        policy_head(), lane,
                                                        configuration.revision},
                                                       std::move(done));
                      }),
              "Enroll the handoff target after policy 1 through #815");
    return {scope, fence(scope), source.profile};
}

} // namespace api_006_fixture
