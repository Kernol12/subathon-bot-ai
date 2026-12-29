// SPDX-License-Identifier: GPL-3.0-or-later
#include "combined_permissions_internal.hpp"
#include "permission_graph_codec.hpp"
#include "rate_sync.hpp"
#include "sqlite_rate_override_codec.hpp"
#include "sqlite_rate_sync_codec.hpp"
#include "sqlite_successor_readers.hpp"
#include "tip_comparison_rates.hpp"

#include <QCryptographicHash>

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <set>
#include <subathon/core/permission_graph_validation.hpp>
#include <subathon/server/sqlite_credential_catalog.hpp>
#include <tuple>

namespace subathon::server {
namespace {
const QStringList rate_ddl{
    "CREATE TABLE subathon_rate_observations("
    "observation_ref BLOB PRIMARY KEY NOT NULL CHECK(typeof(observation_ref)='blob' AND "
    "length(observation_ref) BETWEEN 1 AND 256),"
    "format BLOB NOT NULL CHECK(typeof(format)='blob' AND length(format) BETWEEN 1 AND 128),"
    "document BLOB NOT NULL CHECK(typeof(document)='blob' AND length(document) BETWEEN 4 AND "
    "32768))",
    "CREATE TABLE subathon_rate_revisions("
    "snapshot_ref BLOB PRIMARY KEY NOT NULL CHECK(typeof(snapshot_ref)='blob' AND "
    "length(snapshot_ref) BETWEEN 1 AND 256),"
    "parent_ref BLOB UNIQUE REFERENCES subathon_rate_revisions(snapshot_ref) "
    "CHECK(parent_ref IS NULL OR (typeof(parent_ref)='blob' AND length(parent_ref) BETWEEN 1 AND "
    "256)),"
    "format BLOB NOT NULL CHECK(typeof(format)='blob' AND length(format) BETWEEN 1 AND 128),"
    "document BLOB NOT NULL CHECK(typeof(document)='blob' AND length(document) BETWEEN 4 AND "
    "32768),"
    "CHECK((snapshot_ref=X'45' AND parent_ref IS NULL) OR (snapshot_ref<>X'45' AND parent_ref IS "
    "NOT NULL AND snapshot_ref<>parent_ref)))",
    "CREATE TABLE subathon_rate_decisions("
    "decision_ref BLOB PRIMARY KEY NOT NULL CHECK(typeof(decision_ref)='blob' AND "
    "length(decision_ref) BETWEEN 1 AND 256),"
    "installation_ref BLOB NOT NULL CHECK(typeof(installation_ref)='blob' AND "
    "length(installation_ref) BETWEEN 1 AND 4096),"
    "operation_key BLOB NOT NULL CHECK(typeof(operation_key)='blob' AND length(operation_key) "
    "BETWEEN 1 AND 256),"
    "base_ref BLOB NOT NULL REFERENCES subathon_rate_revisions(snapshot_ref) "
    "CHECK(typeof(base_ref)='blob' AND length(base_ref) BETWEEN 1 AND 256),"
    "successor_ref BLOB UNIQUE NOT NULL REFERENCES subathon_rate_revisions(snapshot_ref) "
    "CHECK(typeof(successor_ref)='blob' AND length(successor_ref) BETWEEN 1 AND 256),"
    "intent_format BLOB NOT NULL CHECK(typeof(intent_format)='blob' AND length(intent_format) "
    "BETWEEN 1 AND 128),"
    "intent BLOB NOT NULL CHECK(typeof(intent)='blob' AND length(intent) BETWEEN 4 AND 229376),"
    "decision_format BLOB NOT NULL CHECK(typeof(decision_format)='blob' AND "
    "length(decision_format) BETWEEN 1 AND 128),"
    "decision BLOB NOT NULL CHECK(typeof(decision)='blob' AND length(decision) BETWEEN 4 AND "
    "32768),"
    "UNIQUE(installation_ref,operation_key), CHECK(base_ref<>successor_ref))",
    "CREATE TABLE subathon_rate_occurrences("
    "override_ref BLOB PRIMARY KEY NOT NULL CHECK(typeof(override_ref)='blob' AND "
    "length(override_ref) BETWEEN 1 AND 256),"
    "decision_ref BLOB UNIQUE NOT NULL REFERENCES subathon_rate_decisions(decision_ref) "
    "CHECK(typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 256),"
    "revision_ref BLOB NOT NULL REFERENCES subathon_rate_revisions(snapshot_ref) "
    "CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 256),"
    "body BLOB NOT NULL CHECK(typeof(body)='blob' AND length(body) BETWEEN 1 AND 5535))",
    "CREATE TABLE subathon_rate_head("
    "slot BLOB PRIMARY KEY NOT NULL CHECK(typeof(slot)='blob' AND slot=X'48'),"
    "revision_ref BLOB NOT NULL REFERENCES subathon_rate_revisions(snapshot_ref) "
    "CHECK(typeof(revision_ref)='blob' AND length(revision_ref) BETWEEN 1 AND 256))",
};

} // namespace

MigrationManifest rate_overrides_repository_manifest() {
    auto manifest = provider_credentials_repository_manifest();
    MigrationStep step{17, "rate-overrides-v1", rate_ddl, manifest.steps.back().expected_schema};
    const QStringList names{"subathon_rate_observations", "subathon_rate_revisions",
                            "subathon_rate_decisions", "subathon_rate_occurrences",
                            "subathon_rate_head"};
    const QList<int> indexes{1, 2, 3, 2, 1};
    for (qsizetype i = 0; i < names.size(); ++i) {
        const auto &name = names[i];
        step.expected_schema.append({"table", name, name, rate_ddl[i]});
        for (int index = 1; index <= indexes[i]; ++index)
            step.expected_schema.append(
                {"index", "sqlite_autoindex_" + name + '_' + QString::number(index), name, {}});
    }
    std::ranges::sort(step.expected_schema, [](const auto &a, const auto &b) {
        return std::tie(a.type, a.name) < std::tie(b.type, b.name);
    });
    step.sql.append(
        "INSERT INTO subathon_rate_revisions VALUES("
        "X'45',NULL,X'"
        "7375626174686f6e2e696e7465726e616c2e76616c756174696f6e2d736e617073686f742e7631',"
        "X'525356310000000145000000000000000000000000000000000000')");
    step.sql.append("INSERT INTO subathon_rate_head VALUES(X'48',X'45')");
    manifest.steps.append(std::move(step));
    manifest.supported_starting_versions.append(17);
    return manifest;
}

namespace {
using namespace rate_sql;
constexpr auto invalid_input = Refusal::invalid_proposal;
constexpr auto rate_operation = "rates.override.edit.v1";
// Reviewed rate operations have one resource slot, no quantities and no helper.
struct RateOperationShape {
    std::string_view operation;
    core::PermissionOperationClass classification;
    std::string_view resource_slot;

    bool operator==(const RateOperationShape &) const = default;

    bool matches(const core::PermissionOperationDefinition &definition) const {
        return definition.operation == operation && definition.classification == classification &&
               definition.resource_slots.size() == 1 &&
               definition.resource_slots.front() == resource_slot &&
               definition.quantity_slots.empty() && !definition.helper_target_slot;
    }
};

constexpr RateOperationShape rate_edit_v1_shape{rate_operation,
                                                core::PermissionOperationClass::ordinary, "pair"};

struct RateCatalogEnrollment {
    std::string_view revision;
    const char *trust_sha256_hex;
    RateOperationShape shape;
};

// Append reviewed revisions with their canonical full-trust SHA-256 and operation shape.
// Existing entries are immutable because retained audits store only the revision.
constexpr RateCatalogEnrollment rate_catalog_enrollments[]{
    {"permission-rates-v1", "5a3cca3bc37dd2d9db60065352145ae4561112441e9bd45f0be01cccb6352ce0",
     rate_edit_v1_shape},
    {"permission-combined-v1", "4aaf47be60150d4b1ee9f32c3d68560edda0aeb1da5fc44602cfaa9a64dc7948",
     rate_edit_v1_shape},
    {"permission-combined-v2", "b0fca09b3dcde65a9763cf33b3b5cb4356a45350ea06857edd9ed40c4dcbc949",
     rate_edit_v1_shape},
#ifdef SUBATHON_RATE_CATALOG_ENROLLMENT_FIXTURE
    {"permission-rates-fixture-843",
     "3cf08fb4299e4f4ee6f6882f016d60b709eccf3828dbcc2d8e6fc529a6c420f8", rate_edit_v1_shape},
#endif
};

const RateCatalogEnrollment *rate_catalog_enrollment(std::string_view revision) {
    const auto *entry =
        std::ranges::find(rate_catalog_enrollments, revision, &RateCatalogEnrollment::revision);
    return entry != std::end(rate_catalog_enrollments) && entry->shape == rate_edit_v1_shape
               ? entry
               : nullptr;
}

std::string pair_scope(std::string_view left, std::string_view right) {
    if (byte_less(right, left))
        std::swap(left, right);
    QByteArray framed;
    WireWriter writer(136, invalid_input, &framed);
    writer.bounded(left, 64);
    writer.bounded(right, 64);
    return framed.toHex().toStdString();
}

bool valid_scope(std::string_view scope) {
    // Decode lower-case hex into a fixed buffer before taking either field.
    if (scope.size() > 272 || scope.size() % 2)
        return false;
    std::array<char, 136> bytes{};
    const auto digit = [](char c) -> unsigned {
        if (c >= '0' && c <= '9')
            return c - '0';
        return c >= 'a' && c <= 'f' ? c - 'a' + 10 : 16;
    };
    for (std::size_t i = 0; i < scope.size(); i += 2) {
        const auto high = digit(scope[i]), low = digit(scope[i + 1]);
        if (high >= 16 || low >= 16)
            return false;
        bytes[i / 2] = static_cast<char>(high * 16 + low);
    }
    std::string_view rest(bytes.data(), scope.size() / 2);
    const auto field = [&]() -> std::string_view {
        if (rest.size() < 4)
            return {};
        std::uint32_t size = 0;
        for (unsigned char byte : rest.substr(0, 4))
            size = (size << 8) | byte;
        rest.remove_prefix(4);
        if (size == 0 || size > 64 || size > rest.size())
            return {};
        const auto value = rest.substr(0, size);
        rest.remove_prefix(size);
        return value;
    };
    const auto low = field();
    const auto high = field();
    return !low.empty() && !high.empty() && rest.empty() && byte_less(low, high);
}

void validate_rate_scopes(const core::PermissionEditableState &state) {
    const auto entries = [](const auto &rows) {
        for (const auto &entry : rows) {
            if (entry.operation != rate_operation)
                continue;
            require(entry.resources.size() == 1 && entry.resources.front().slot == "pair" &&
                        entry.quantities.empty(),
                    Refusal::denied);
            const auto &resource = entry.resources.front();
            if (resource.mode == core::PermissionResourceMode::any) {
                require(entry.effect == core::PermissionEffect::deny && resource.allowed.empty(),
                        Refusal::denied);
            } else {
                require(resource.mode == core::PermissionResourceMode::allowed_set &&
                            !resource.allowed.empty() &&
                            std::ranges::all_of(resource.allowed, valid_scope),
                        Refusal::denied);
            }
        }
    };
    for (const auto &role : state.roles)
        entries(role.entries);
    for (const auto &account : state.accounts)
        entries(account.individual_entries);
}

void validate_edit(const RateOverrideEdit &edit) {
    WireWriter scan(intent_bytes, invalid_input);
    edit_fields(scan, edit);
    const auto &manual = edit.override_input;
    require(manual.actor_ref && !manual.recorded_at_utc_ms &&
                manual.from_currency != manual.to_currency,
            invalid_input);
}

void validate_edit(const RateOverrideRemovalEdit &edit) {
    WireWriter scan(removal_intent_bytes, invalid_input);
    removal_edit_fields(scan, edit);
    require(byte_less(edit.pair.low_currency, edit.pair.high_currency), invalid_input);
}

AuthorityAudit authorize(const SqliteWorkSession &session, RateAuthoritySource &source,
                         const PermissionGraphTrust &trust, std::string_view installation,
                         std::string_view actor, std::string_view from, std::string_view to) {
    using namespace core;
    auto resolution = source.resolve(session);
    if (const auto *error = std::get_if<SessionFailure>(&resolution)) {
        if (*error == SessionFailure::resource_limit)
            throw Refusal::resource_limit;
        if (*error == SessionFailure::unavailable || *error == SessionFailure::invalid_stored_data)
            throw Refusal::unavailable;
        throw Refusal::denied;
    }
    if (const auto *error = std::get_if<PermissionGraphFailure>(&resolution))
        throw *error == PermissionGraphFailure::resource_limit ? Refusal::resource_limit
                                                               : Refusal::unavailable;
    const auto &facts = std::get<RateAuthorityFacts>(resolution);
    const auto &resolved = facts.session;
    const auto &graph = facts.graph;
    require(resolved.installation_ref == installation && actor == resolved.account_ref &&
                graph.installation == installation &&
                graph.current_installation.current.installation_ref == installation,
            Refusal::denied);
    require(graph.revision > 0 && graph.use.state == PermissionFactsState::complete &&
                graph.grant.state == PermissionFactsState::complete,
            Refusal::unavailable);
    const auto expected = reference_permission_graph_trust();
    const auto binding_matches = [](const auto &candidate, const auto &reviewed) {
        return candidate.operation == reviewed.operation &&
               candidate.target_slot == reviewed.target_slot;
    };
    require(binding_matches(trust.role_edit, expected.role_edit) &&
                binding_matches(trust.membership_edit, expected.membership_edit) &&
                binding_matches(trust.override_edit, expected.override_edit),
            Refusal::unavailable);
    const PermissionGraphLimits graph_limits;
    try {
        const auto canonical_trust = permission_graph::encode(trust, graph_limits);
        permission_graph::Encoder comparison{view(canonical_trust)};
        // The persisted full trust starts with its catalog. Compare that prefix against
        // the snapshot, then consume the management bindings to verify the whole encoding.
        comparison(graph.catalog, trust.role_edit, trust.membership_edit, trust.override_edit);
        comparison.finish();

        const auto *enrollment = rate_catalog_enrollment(graph.catalog.revision);
        require(enrollment &&
                    QCryptographicHash::hash(canonical_trust, QCryptographicHash::Sha256).toHex() ==
                        enrollment->trust_sha256_hex,
                Refusal::unavailable);
        const auto operation = std::ranges::find(graph.catalog.operations, rate_operation,
                                                 &PermissionOperationDefinition::operation);
        require(operation != graph.catalog.operations.end() &&
                    enrollment->shape.matches(*operation),
                Refusal::unavailable);
        // Bound both borrowed policy channels before inspecting or projecting them.
        permission_graph::Projection projection{graph_limits, graph_limits.selected_bytes};
        projection(graph.use, graph.grant, graph.current_installation, graph.current_accounts);
        permission_graph::data(!projection.empty);
    } catch (const PermissionGraphStorageFailure &failure) {
        throw failure.code() == PermissionGraphFailure::resource_limit ? Refusal::resource_limit
                                                                       : Refusal::unavailable;
    }
    validate_rate_scopes(graph.use);
    validate_rate_scopes(graph.grant);
    internal::validate_permission_graph(graph.catalog, graph.use);
    internal::validate_permission_graph(graph.catalog, graph.grant);

    std::set<std::string_view> roster;
    bool enabled = false;
    for (const auto &row : graph.current_accounts) {
        require(row.current.installation_ref == installation &&
                    roster.insert(row.current.account_ref).second,
                Refusal::unavailable);
        if (row.current.account_ref == resolved.account_ref)
            enabled = row.current.application_access_enabled;
    }
    require(enabled, Refusal::denied);
    for (const auto *channel : {&graph.use, &graph.grant}) {
        require(channel->accounts.size() == roster.size(), Refusal::unavailable);
        for (const auto &row : channel->accounts)
            require(roster.contains(row.account), Refusal::unavailable);
    }

    const auto account = std::ranges::find(graph.use.accounts, resolved.account_ref,
                                           &PermissionEditableAccount::account);
    require(account != graph.use.accounts.end(), Refusal::denied);
    PermissionPolicyFacts policy{PermissionFactsState::complete, account->assigned_roles,
                                 account->individual_entries};
    for (const auto &role : graph.use.roles) {
        if (std::ranges::find(account->assigned_roles, role.role) != account->assigned_roles.end())
            policy.entries.insert(policy.entries.end(), role.entries.begin(), role.entries.end());
    }
    const auto scope = pair_scope(from, to);
    // The session snapshot is also captured in the immutable audit.
    const auto permit = evaluate_effective_permission({resolved.account_ref,
                                                       resolved.snapshot_ref,
                                                       graph.catalog,
                                                       graph.owner,
                                                       std::move(policy),
                                                       {rate_operation, {{"pair", scope}}, {}}});
    const auto &decision = permit.data();
    require(decision.outcome == PermissionOutcome::permit && decision.witness_row &&
                *decision.witness_row < decision.sources.size(),
            Refusal::denied);
    const auto &witness = decision.sources[*decision.witness_row];
    require(witness.grant &&
                (witness.kind == PermissionSourceKind::role ||
                 witness.kind == PermissionSourceKind::individual) &&
                witness.role.has_value() == (witness.kind == PermissionSourceKind::role),
            Refusal::denied);
    // Bound the port's borrowed session refs before copying them into the audit.
    WireWriter scan(document_bytes, Refusal::unavailable);
    scan.bounded(resolved.session_ref, 4096);
    scan.bounded(resolved.record_revision_ref, 4096);
    return {resolved.account_ref,
            resolved.session_ref,
            resolved.record_revision_ref,
            resolved.snapshot_ref,
            decision.catalog_revision,
            graph.revision,
            witness.source,
            *witness.grant,
            witness.role,
            {}};
}

Audit authorize(const SqliteWorkSession &session, RateAuthoritySource &source,
                const PermissionGraphTrust &trust, const RateOverrideEdit &edit) {
    const auto &manual = edit.override_input;
    Audit audit{edit.installation,
                edit.operation,
                manual.decision_ref,
                edit.base,
                edit.successor,
                manual.override_ref,
                edit.replacement,
                authorize(session, source, trust, edit.installation, *manual.actor_ref,
                          manual.from_currency, manual.to_currency)};
    WireWriter scan(document_bytes, Refusal::unavailable);
    audit_fields(scan, audit);
    return audit;
}

RemovalAudit authorize(const SqliteWorkSession &session, RateAuthoritySource &source,
                       const PermissionGraphTrust &trust, const RateOverrideRemovalEdit &edit) {
    RemovalAudit audit{edit.installation,
                       edit.operation,
                       edit.decision,
                       edit.base,
                       edit.successor,
                       edit.pair,
                       edit.removed_override_ref,
                       authorize(session, source, trust, edit.installation, edit.actor,
                                 edit.pair.low_currency, edit.pair.high_currency)};
    WireWriter scan(removal_decision_bytes, Refusal::unavailable);
    scan.literal("RRD1");
    removal_audit_fields(scan, audit);
    return audit;
}

struct PreparedBasis {
    std::vector<core::FetchedRateObservation> facts;
    std::vector<QByteArray> documents;
};

void check_trace(const std::vector<RateSourceEdge> &edges, const PreparedBasis &basis,
                 Refusal invalid) {
    for (const auto &edge : edges)
        require(edge.observation_index < basis.facts.size() && edge.quote_ordinal > 0 &&
                    edge.quote_ordinal <= basis.facts[edge.observation_index].data().quotes.size(),
                invalid);
}

QByteArray observation_document(const auto &source, Refusal invalid) {
    return encode("ROB1", document_bytes, source, observation_fields, invalid);
}

PreparedBasis prepare_basis(const RateSourceBasis &basis, Refusal invalid = invalid_input) {
    fit(basis.observations.size() <= observation_count && basis.edges.size() <= edge_count);
    WireWriter scan(intent_bytes, invalid);
    scan.bounded(basis.policy_ref, 256);
    std::array<std::string_view, observation_count> refs{};
    auto next = refs.begin();
    std::size_t encoded = 0;
    // Preflight the complete basis before copying any model or document.
    for (const auto &source : basis.observations) {
        WireWriter measure(document_bytes, invalid);
        measure.literal("ROB1");
        observation_fields(measure, source);
        measure.observation_budget();
        charge(encoded, measure.size(), observation_count * document_bytes);
        require(std::find(refs.begin(), next, source.context.observation_ref) == next, invalid);
        *next++ = source.context.observation_ref;
    }
    for (const auto &edge : basis.edges)
        require(edge.observation_index < basis.observations.size() && edge.quote_ordinal > 0 &&
                    edge.quote_ordinal <= basis.observations[edge.observation_index].quotes.size(),
                invalid);
    PreparedBasis result;
    for (const auto &source : basis.observations) {
        result.facts.push_back(core::make_fetched_rate_observation(source, storage_limits));
        result.documents.push_back(observation_document(source, invalid));
    }
    return result;
}

QByteArray intent_document(const auto &edit, const RateSourceBasis &basis, std::string_view magic,
                           std::size_t maximum, auto edit_grammar, Refusal invalid) {
    fit(basis.observations.size() <= observation_count && basis.edges.size() <= edge_count);
    // Borrow the (checked) source identities and trace directly.
    const auto fields = [&](auto &wire, const auto &value) {
        edit_grammar(wire, value);
        wire.bounded(basis.policy_ref, 256);
        wire.list(basis.observations, observation_count,
                  [&](const auto &source) { wire.bounded(source.context.observation_ref, 256); });
        wire.list(basis.edges, edge_count, [&](const auto &edge) { wire.edge(edge); });
    };
    return encode(magic, maximum, edit, fields, invalid);
}

QByteArray intent_document(const RateOverrideEdit &edit, const RateSourceBasis &basis) {
    return intent_document(edit, basis, "RIN1", intent_bytes, edit_fields, invalid_input);
}

QByteArray intent_document(const RateOverrideRemovalEdit &edit, const RateSourceBasis &basis,
                           Refusal invalid = invalid_input) {
    return intent_document(edit, basis, "RRI1", removal_intent_bytes, removal_edit_fields, invalid);
}

QByteArray snapshot_document(const core::EffectiveRateSnapshot &snapshot) {
    return blob(core::encode_valuation_snapshot(snapshot).document);
}

QByteArray snapshot_document(const core::EffectiveRateSnapshotInput &candidate) {
    return snapshot_document(core::make_effective_rate_snapshot(candidate, storage_limits));
}

std::vector<core::RateOverrideFetchedEdge> indexed_edges(const PreparedBasis &basis,
                                                         const std::vector<RateSourceEdge> &trace) {
    std::vector<core::RateOverrideFetchedEdge> edges;
    edges.reserve(trace.size());
    for (const auto &edge : trace)
        edges.push_back({basis.facts[edge.observation_index], edge.quote_ordinal});
    return edges;
}

core::RateOverridePreview propose(const core::EffectiveRateSnapshot &base,
                                  const RateOverrideEdit &edit, const PreparedBasis &basis,
                                  const std::vector<RateSourceEdge> &trace) {
    return core::preview_rate_override(base, edit.override_input, indexed_edges(basis, trace),
                                       edit.successor, edit.replacement);
}

core::RateOverrideRemovalProposal propose(const core::EffectiveRateSnapshot &base,
                                          const RateOverrideRemovalEdit &edit,
                                          const PreparedBasis &basis,
                                          const std::vector<RateSourceEdge> &trace) {
    return core::preview_rate_override_removal(base, edit.pair, edit.removed_override_ref,
                                               indexed_edges(basis, trace), edit.successor);
}

bool has_removal_target(const core::EffectiveRateSnapshot &base,
                        const RateOverrideRemovalEdit &edit) {
    return std::ranges::any_of(base.data().overrides, [&](const auto &entry) {
        return entry.override_ref == edit.removed_override_ref &&
               ((entry.from_currency == edit.pair.low_currency &&
                 entry.to_currency == edit.pair.high_currency) ||
                (entry.to_currency == edit.pair.low_currency &&
                 entry.from_currency == edit.pair.high_currency));
    });
}

// Borrow the two integer backends to reject an oversized supplied rational
// before the public numerator/denominator accessors make owning copies.
template <class Rational> bool fitting_pair_storage(const Rational &rate) {
    const auto &backend = rate.backend();
    using boost::multiprecision::limb_type;
    constexpr auto limbs = 8192 / std::numeric_limits<limb_type>::digits + 1;
    if constexpr (requires {
                      backend.num();
                      backend.denom();
                  })
        return backend.num().size() <= limbs && backend.denom().size() <= limbs;
    else
        return backend.data().numerator().backend().size() <= limbs &&
               backend.data().denominator().backend().size() <= limbs;
}

// Candidate fields have already passed the tighter RSV1 profile. Continue the
// pure preview's raw byte and item accounting through replacement and deltas.
void check_preview_budget(const auto &preview, Refusal invalid) {
    constexpr core::RateSnapshotLimits limits;
    const auto &candidate = preview.candidate;
    WireWriter raw(intent_bytes, invalid);
    raw.bounded(candidate.snapshot_ref, 256);
    raw.optional_ref(candidate.parent_snapshot_ref, 256);
    raw.instant(candidate.constructed_at_utc_ms);
    std::size_t items = candidate.sources.size() + candidate.overrides.size() +
                        candidate.constraints.size() + candidate.components.size();
    for (const auto &source : candidate.sources) {
        observation_fields(raw, source);
        items += source.quotes.size();
    }
    for (const auto &override : candidate.overrides)
        override_fields(raw, override);
    std::size_t scalar_bytes = candidate.overrides.size() + candidate.constraints.size();
    for (const auto &constraint : candidate.constraints) {
        if (const auto *edge = std::get_if<core::FetchedRateConstraint>(&constraint)) {
            raw.bounded(edge->observation_ref, 256);
            scalar_bytes += 8;
        } else {
            raw.bounded(std::get<core::ManualRateConstraint>(constraint).override_ref, 256);
        }
    }
    for (const auto &component : candidate.components) {
        items += component.members.size();
        for (const auto &member : component.members) {
            raw.bounded(member.currency, 64);
            raw.bounded(member.numerator, 1234);
            raw.bounded(member.denominator, 1234);
        }
    }
    if constexpr (requires { preview.removed_override_ref; })
        raw.bounded(preview.removed_override_ref, 256);
    else
        raw.optional_ref(preview.replaced_override_ref, 256);
    charge(items, preview.affected_rates.size(), limits.items);
    auto bytes = raw.raw_size() + scalar_bytes;
    const auto exact = [&](const std::optional<core::Exact> &rate) {
        if (!rate)
            return;
        fit(fitting_pair_storage(*rate));
        const auto numerator = boost::multiprecision::numerator(*rate);
        const auto denominator = boost::multiprecision::denominator(*rate);
        require(numerator > 0, invalid);
        fit(boost::multiprecision::msb(numerator) < 8192 &&
            boost::multiprecision::msb(denominator) < 8192);
        charge(bytes, numerator.str().size(), limits.owned_bytes);
        charge(bytes, denominator.str().size(), limits.owned_bytes);
    };
    for (const auto &change : preview.affected_rates) {
        fit(change.from_currency.size() <= 64 && change.to_currency.size() <= 64);
        charge(bytes, change.from_currency.size() + change.to_currency.size(), limits.owned_bytes);
        exact(change.before);
        exact(change.after);
    }
}

bool same_changes(const std::vector<core::RatePairChange> &left,
                  const std::vector<core::RatePairChange> &right) {
    return std::ranges::equal(left, right, [](const auto &a, const auto &b) {
        return a.from_currency == b.from_currency && a.to_currency == b.to_currency &&
               a.before == b.before && a.after == b.after;
    });
}

bool matches_proposal(const core::RateOverridePreview &submitted,
                      const core::RateOverridePreview &computed, const QByteArray &canonical,
                      Refusal invalid) {
    const auto candidate = snapshot_document(submitted.candidate);
    check_preview_budget(submitted, invalid);
    return candidate == canonical &&
           submitted.replaced_override_ref == computed.replaced_override_ref &&
           same_changes(submitted.affected_rates, computed.affected_rates);
}

bool matches_proposal(const core::RateOverrideRemovalProposal &submitted,
                      const core::RateOverrideRemovalProposal &computed,
                      const QByteArray &canonical, Refusal invalid) {
    const auto candidate = snapshot_document(submitted.candidate);
    check_preview_budget(submitted, invalid);
    return candidate == canonical &&
           submitted.removed_override_ref == computed.removed_override_ref &&
           same_changes(submitted.affected_rates, computed.affected_rates);
}

RateReceiptSelection receipt(RateReceiptOrigin origin, const RateOverrideEdit &edit,
                             core::RateOverridePreview proposal) {
    return {origin,
            {edit.override_input.decision_ref, edit.base, edit.successor,
             edit.override_input.override_ref, edit.replacement,
             std::move(proposal.affected_rates)}};
}

RateRemovalReceiptSelection receipt(RateReceiptOrigin origin, const RateOverrideRemovalEdit &edit,
                                    core::RateOverrideRemovalProposal proposal) {
    return {origin,
            {edit.decision, edit.base, edit.successor, edit.pair, edit.removed_override_ref,
             std::move(proposal.affected_rates)}};
}

// A successful empty exact selection is the sole source of "absent." Metadata
// is read first, bounded to two rows, and only a fitting singleton may be hydrated.
struct Column {
    QString name;
    std::size_t minimum, maximum;
    bool nullable = false;
    QString tighter_limit{};
};

class RateRows {
  public:
    // X7 of STORAGE-036: an authenticated v22/v23 head skips the v21 top-row
    // marker, which is this family's only catalog check. With `reserve` (#1957) every read first
    // checks that this much remains of the budgets of the work.
    explicit RateRows(const SqliteWorkSession &session,
                      const detail::IntakeRecoveryRemaining *reserve = nullptr)
        : session_(session), sync_(detail::rate_sync_relation(session)), reserve_(reserve) {
        if (detail::routed_successor(session_))
            return;
        const auto marker = session_.execute(
            {"SELECT CASE WHEN typeof(version)='integer' AND "
             "((version=17 AND migration_id COLLATE BINARY='rate-overrides-v1') OR "
             "(version=18 AND migration_id COLLATE BINARY='milestone-target-edits-v1') OR "
             "(version=19 AND migration_id COLLATE BINARY='contribution-review-v1') OR "
             "(version=20 AND migration_id COLLATE BINARY='connector-intake-storage-v1') OR "
             "(version=21 AND migration_id COLLATE BINARY="
             "'milestone-slot-interruption-storage-v1')) "
             "THEN 1 ELSE 0 END "
             "FROM main.subathon_migration_history WHERE EXISTS(SELECT 1 FROM "
             "main.subathon_catalog "
             "WHERE singleton=1 AND typeof(catalog_format)='integer' AND catalog_format=1 "
             "AND store_identity='subathon.sqlite-store') ORDER BY version DESC LIMIT 1",
             {}});
        require(marker.size() == 1 && marker.front().front().toInt() == 1, Refusal::unavailable);
    }

    std::optional<SqlRow> selected(const QString &table, const QString &where,
                                   const QVariantList &keys,
                                   std::initializer_list<Column> columns) const {
        keep_reserve();
        QStringList metadata, payload;
        for (const auto &column : columns) {
            metadata.append("typeof(" + column.name + ")");
            metadata.append("length(CAST(" + column.name + " AS BLOB))");
            if (!column.tighter_limit.isEmpty())
                metadata.append(column.tighter_limit);
            payload.append(column.name);
        }
        const auto tail = " FROM main." + table + where + " LIMIT 2";
        const auto shape = session_.execute({"SELECT " + metadata.join(',') + tail, keys});
        if (shape.empty())
            return std::nullopt;
        require(shape.size() == 1 && shape.front().size() == metadata.size());
        qsizetype i = 0;
        for (const auto &column : columns) {
            const auto &type = shape.front()[i++];
            const auto &length = shape.front()[i++];
            auto maximum = column.maximum;
            if (!column.tighter_limit.isEmpty())
                maximum = static_cast<std::size_t>(shape.front()[i++].toULongLong());
            if (column.nullable && type == QString("null")) {
                require(length.isNull());
                continue;
            }
            require(type == QString("blob") && !length.isNull());
            const auto size = length.toLongLong();
            require(size >= static_cast<qlonglong>(column.minimum));
            fit(size <= static_cast<qlonglong>(maximum));
        }
        auto rows = session_.execute({"SELECT " + payload.join(',') + tail, keys});
        require(rows.size() == 1 && rows.front().size() == payload.size());
        qsizetype field = 0;
        i = 0;
        for (const auto &column : columns) {
            const auto &value = rows.front()[field++];
            const auto &length = shape.front()[i + 1];
            i += column.tighter_limit.isEmpty() ? 2 : 3;
            if (column.nullable && length.isNull())
                require(value.isNull());
            else
                require(value.metaType().id() == QMetaType::QByteArray &&
                        value.toByteArray().size() == length.toLongLong());
        }
        return std::move(rows.front());
    }

    std::optional<SqlRow> revision(std::string_view ref) const {
        return selected("subathon_rate_revisions", key_filter("snapshot_ref"), key(ref),
                        {{"snapshot_ref", 1, 256},
                         {"parent_ref", 1, 256, true},
                         {"format", 1, 128},
                         {"document", 4, document_bytes}});
    }
    std::optional<SqlRow> observation(std::string_view ref) const {
        return selected(
            "subathon_rate_observations", key_filter("observation_ref"), key(ref),
            {{"observation_ref", 1, 256}, {"format", 1, 128}, {"document", 4, document_bytes}});
    }
    std::optional<SqlRow> occurrence(const QString &column, std::string_view ref) const {
        return selected("subathon_rate_occurrences", key_filter(column), key(ref),
                        {{"override_ref", 1, 256},
                         {"decision_ref", 1, 256},
                         {"revision_ref", 1, 256},
                         {"body", 1, occurrence_bytes}});
    }
    std::optional<SqlRow> decision(const QString &where, const QVariantList &keys) const {
        // §3 preflight: removal formats always, sync formats only under the witness; any other
        // ID keeps the column cap, so unknown formats stay unsupported after the read.
        const auto limit = [this](const QString &column, std::string_view removal_id,
                                  std::size_t removal, std::string_view sync_id, std::size_t sync,
                                  std::size_t legacy) {
            auto sql = "CASE " + when(column, removal_id, removal);
            if (sync_)
                sql += when(column, sync_id, sync);
            return sql + " ELSE " + QString::number(legacy) + " END";
        };
        return selected(
            "subathon_rate_decisions", where, keys,
            {{"decision_ref", 1, 256},
             {"installation_ref", 1, 4096},
             {"operation_key", 1, 256},
             {"base_ref", 1, 256},
             {"successor_ref", 1, 256},
             {"intent_format", 1, 128},
             {"intent", 4, intent_bytes, false,
              limit("intent_format", removal_intent_format, removal_intent_bytes,
                    rate_sync::intent_format, rate_sync::intent_bytes, intent_bytes)},
             {"decision_format", 1, 128},
             {"decision", 4, document_bytes, false,
              limit("decision_format", removal_decision_format, removal_decision_bytes,
                    rate_sync::decision_format, rate_sync::decision_bytes, document_bytes)}});
    }
    // One row of the v24 sync occurrence relation; read only under the witness. An RSO1 body
    // over 784 bytes is a resource refusal, any other format keeps the column cap (§3).
    std::optional<SqlRow> sync_occurrence(const QString &column, std::string_view ref) const {
        return selected(
            "subathon_rate_sync_publication_occurrences", key_filter(column), key(ref),
            {{"decision_ref", 1, 256},
             {"revision_ref", 1, 256},
             {"observation_ref", 1, 256},
             {"format", 1, 128},
             {"body", 4, 32768, false,
              "CASE " + when("format", rate_sync::occurrence_format, rate_sync::occurrence_bytes) +
                  " ELSE 32768 END"}});
    }
    static QString when(const QString &column, std::string_view id, std::size_t bytes) {
        return " WHEN " + column + " = X'" + QString::fromLatin1(blob(id).toHex()) + "' THEN " +
               QString::number(bytes);
    }
    bool has(const QString &table, const QString &column, std::string_view ref) const {
        keep_reserve();
        const auto rows = session_.execute({"SELECT CASE WHEN typeof(" + column +
                                                ")='blob' THEN 1 ELSE 0 END FROM main." + table +
                                                key_filter(column) + " LIMIT 2",
                                            key(ref)});
        if (rows.empty())
            return false;
        require(rows.size() == 1 && rows.front().front().toInt() == 1);
        return true;
    }
    std::string head() const {
        const auto row =
            selected("subathon_rate_head", {}, {}, {{"slot", 1, 1}, {"revision_ref", 1, 256}});
        require(row && (*row)[0].toByteArray() == "H");
        return (*row)[1].toByteArray().toStdString();
    }
    static QString key_filter(const QString &column) { return " WHERE " + key_match(column); }
    static QString key_match(const QString &column) {
        // Detect wrong-class TEXT with the requested bytes rather than mistaking
        // a damaged selected key for a missing row.
        return column + " COLLATE BINARY IN (?,CAST(? AS TEXT))";
    }
    static QVariantList key(std::string_view ref) {
        auto bytes = blob(ref);
        return {bytes, bytes};
    }

    // RATES-016 §4: the store has the sync relation, so the sync format IDs are known.
    [[nodiscard]] bool sync() const { return sync_; }

  private:
    void keep_reserve() const {
        if (!reserve_)
            return;
        const auto left = detail::IntakeRecoveryWriterAccess::remaining(session_);
        fit(left.statements >= reserve_->statements && left.bound_bytes >= reserve_->bound_bytes &&
            left.result_rows >= reserve_->result_rows &&
            left.result_bytes >= reserve_->result_bytes);
    }
    const SqliteWorkSession &session_;
    bool sync_;
    const detail::IntakeRecoveryRemaining *reserve_;
};

void format(const QVariant &field, std::string_view expected) {
    require(view(field.toByteArray()) == expected, Refusal::unsupported_retained_data);
}

const QByteArray root_document =
    QByteArray::fromHex("525356310000000145000000000000000000000000000000000000");

struct Revision {
    core::EffectiveRateSnapshot snapshot;
    QByteArray document;
};

Revision read_revision(const RateRows &rows, std::string_view ref) {
    const auto row = rows.revision(ref);
    require(row && view((*row)[0].toByteArray()) == ref);
    format((*row)[2], core::valuation_snapshot_format_ref);
    auto document = (*row)[3].toByteArray();
    auto snapshot =
        core::decode_valuation_snapshot(core::valuation_snapshot_format_ref, view(document));
    const auto &model = snapshot.data();
    require(model.snapshot_ref == ref);
    if (ref == "E") {
        require((*row)[1].isNull() && document == root_document);
    } else {
        require(!(*row)[1].isNull() && model.parent_snapshot_ref &&
                *model.parent_snapshot_ref != ref &&
                view((*row)[1].toByteArray()) == *model.parent_snapshot_ref);
    }
    std::set<std::string> pairs;
    for (const auto &manual : model.overrides)
        require(pairs.insert(pair_scope(manual.from_currency, manual.to_currency)).second);
    return {std::move(snapshot), std::move(document)};
}

template <class IntentType, class AuditType> struct DecisionRecord {
    IntentType intent;
    AuditType audit;
    QByteArray intent_document;
};
using StoredDecision = DecisionRecord<Intent, Audit>;
using StoredRemoval = DecisionRecord<RemovalIntent, RemovalAudit>;
// RATES-016: a sync decision row, its RSI1 intent and RSD1 decision (rate-sync-codecs-v1.md §3).
struct StoredSync {
    RateSyncIntent intent;
    RateSyncDecision audit;
};
using StoredRateDecision = std::variant<StoredDecision, StoredRemoval, StoredSync>;

bool matches_decision_row(const SqlRow &row, const auto &audit) {
    return view(row[0].toByteArray()) == audit.decision &&
           view(row[1].toByteArray()) == audit.installation &&
           view(row[2].toByteArray()) == audit.operation &&
           view(row[3].toByteArray()) == audit.base &&
           view(row[4].toByteArray()) == audit.successor &&
           rate_catalog_enrollment(audit.authority.catalog) && audit.authority.graph_revision > 0 &&
           audit.base != audit.successor && audit.successor != "E";
}

StoredDecision read_introduction(const SqlRow &row) {
    auto intent_document = row[6].toByteArray();
    auto intent = decode<Intent>("RIN1", intent_bytes, intent_document, intent_fields);
    auto audit = decode<Audit>("RDC1", document_bytes, row[8].toByteArray(), audit_fields);
    const auto &edit = intent.edit;
    const auto &entry = edit.override_input;
    require(matches_decision_row(row, audit) && audit.installation == edit.installation &&
            audit.operation == edit.operation && audit.decision == entry.decision_ref &&
            audit.base == edit.base && audit.successor == edit.successor &&
            audit.introduced == entry.override_ref && audit.replaced == edit.replacement &&
            entry.actor_ref == audit.authority.account && !entry.recorded_at_utc_ms &&
            entry.from_currency != entry.to_currency);
    return {std::move(intent), std::move(audit), std::move(intent_document)};
}

StoredRemoval read_removal(const SqlRow &row) {
    auto document = row[6].toByteArray();
    auto intent =
        decode<RemovalIntent>("RRI1", removal_intent_bytes, document, removal_intent_fields);
    auto audit = decode<RemovalAudit>("RRD1", removal_decision_bytes, row[8].toByteArray(),
                                      removal_audit_fields);
    const auto &edit = intent.edit;
    require(matches_decision_row(row, audit) && audit.installation == edit.installation &&
            audit.operation == edit.operation && audit.decision == edit.decision &&
            audit.base == edit.base && audit.successor == edit.successor &&
            audit.pair.low_currency == edit.pair.low_currency &&
            audit.pair.high_currency == edit.pair.high_currency &&
            byte_less(edit.pair.low_currency, edit.pair.high_currency) &&
            audit.removed_override_ref == edit.removed_override_ref &&
            audit.authority.account == edit.actor);
    return {std::move(intent), std::move(audit), std::move(document)};
}

// §4 decode checks: both envelopes decode, their shared refs agree with each other and with
// columns 0-4, base != successor, the successor is not the root, the key decodes as RSK1, and
// the expired indices are strictly ascending (correction 01).
StoredSync read_sync(const SqlRow &row) {
    auto intent = rate_sync::decode_intent(row[6].toByteArray());
    auto audit = rate_sync::decode_decision(row[8].toByteArray());
    const auto shared = [](const auto &v) {
        return std::tie(v.installation, v.operation_key, v.decision, v.base, v.successor,
                        v.accepted_observation);
    };
    require(shared(intent) == shared(audit) && view(row[0].toByteArray()) == audit.decision &&
            view(row[1].toByteArray()) == audit.installation &&
            view(row[2].toByteArray()) == audit.operation_key &&
            view(row[3].toByteArray()) == audit.base &&
            view(row[4].toByteArray()) == audit.successor && audit.base != audit.successor &&
            audit.successor != "E");
    (void)rate_sync::decode_key(row[2].toByteArray());
    require(std::ranges::adjacent_find(audit.expired, std::greater_equal<>()) ==
            audit.expired.end());
    return {std::move(intent), std::move(audit)};
}

// Dispatch on the (intent format, decision format) pair. The sync pair is known only under
// the v24 witness; below it the sync IDs stay unknown, as before RATES-016 (§4, Q4).
StoredRateDecision read_decision(const RateRows &rows, const SqlRow &row) {
    const auto intent_id = row[5].toByteArray();
    const auto decision_id = row[7].toByteArray();
    if (view(intent_id) == intent_format && view(decision_id) == decision_format)
        return read_introduction(row);
    if (view(intent_id) == removal_intent_format && view(decision_id) == removal_decision_format)
        return read_removal(row);
    if (rows.sync() && view(intent_id) == rate_sync::intent_format &&
        view(decision_id) == rate_sync::decision_format)
        return read_sync(row);
    const auto known = [&](std::string_view id) {
        return id == intent_format || id == decision_format || id == removal_intent_format ||
               id == removal_decision_format ||
               (rows.sync() &&
                (id == rate_sync::intent_format || id == rate_sync::decision_format));
    };
    throw known(view(intent_id)) && known(view(decision_id)) ? Refusal::invalid_retained_data
                                                             : Refusal::unsupported_retained_data;
}

struct StoredObservation {
    core::FetchedRateObservation observation;
    QByteArray document;
};

StoredObservation read_observation(const SqlRow &row, std::string_view ref) {
    require(view(row[0].toByteArray()) == ref);
    format(row[1], observation_format);
    auto document = row[2].toByteArray();
    const auto input = decode<core::FetchedRateObservationInput>("ROB1", document_bytes, document,
                                                                 observation_fields);
    require(input.context.observation_ref == ref);
    return {core::make_fetched_rate_observation(input, storage_limits), std::move(document)};
}

class Closure {
  public:
    explicit Closure(const RateRows &rows) : rows_(rows) {}

    const StoredObservation &observation(std::string_view ref) {
        if (auto existing = observations_.find(ref); existing != observations_.end())
            return existing->second;
        const auto row = rows_.observation(ref);
        require(row.has_value());
        return observations_.emplace(ref, read_observation(*row, ref)).first->second;
    }

    void embedded_observations(const Revision &revision) {
        for (const auto &source : revision.snapshot.data().sources) {
            const auto &stored = observation(source.data().context.observation_ref);
            require(observation_document(source.data(), Refusal::invalid_retained_data) ==
                    stored.document);
        }
    }

    // Verify the introducing decision and exact body of every distinct
    // occurrence, including survivors. No recursive expansion of history.
    void occurrences(const Revision &revision, const StoredDecision *selected = nullptr) {
        for (const auto &manual : revision.snapshot.data().overrides) {
            auto body = encode("", occurrence_bytes, manual, override_fields,
                               Refusal::invalid_retained_data);
            if (const auto cached = occurrences_.find(manual.override_ref);
                cached != occurrences_.end()) {
                require(cached->second == body);
                continue;
            }
            const auto row = rows_.occurrence("override_ref", manual.override_ref);
            require(row && view((*row)[0].toByteArray()) == manual.override_ref &&
                    view((*row)[1].toByteArray()) == manual.decision_ref &&
                    (*row)[3].toByteArray() == body);
            const auto check_introduction = [&](const StoredDecision &decision) {
                require(decision.audit.decision == manual.decision_ref &&
                        decision.audit.introduced == manual.override_ref &&
                        view((*row)[2].toByteArray()) == decision.audit.successor &&
                        encode("", occurrence_bytes, decision.intent.edit.override_input,
                               override_fields, Refusal::invalid_retained_data) == body);
            };
            if (selected && selected->audit.decision == manual.decision_ref) {
                check_introduction(*selected);
            } else {
                const auto decision = rows_.decision(RateRows::key_filter("decision_ref"),
                                                     RateRows::key(manual.decision_ref));
                require(decision.has_value());
                const auto record = read_decision(rows_, *decision);
                const auto *introducing = std::get_if<StoredDecision>(&record);
                require(introducing != nullptr);
                check_introduction(*introducing);
                // Validate the separate relational target without opening an
                // ancestor document or following its own decision closure.
                require(rows_.has("subathon_rate_revisions", "snapshot_ref",
                                  introducing->audit.successor));
            }
            occurrences_.emplace(manual.override_ref, std::move(body));
        }
    }

    PreparedBasis basis(const auto &intent) {
        PreparedBasis result;
        std::size_t bytes = 0;
        std::set<std::string_view> refs;
        for (const auto &ref : intent.observations) {
            require(refs.insert(ref).second);
            const auto &stored = observation(ref);
            charge(bytes, view(stored.document).size(), observation_count * document_bytes);
            result.facts.push_back(stored.observation);
            result.documents.push_back(stored.document);
        }
        check_trace(intent.edges, result, Refusal::invalid_retained_data);
        return result;
    }

  private:
    const RateRows &rows_;
    std::map<std::string, StoredObservation, std::less<>> observations_;
    std::map<std::string, QByteArray, std::less<>> occurrences_;
};

template <class Proposal> struct VerifiedProposal {
    PreparedBasis basis;
    Proposal proposal;
    QByteArray successor_document;
};
using VerifiedDecision = VerifiedProposal<core::RateOverridePreview>;
using VerifiedRemoval = VerifiedProposal<core::RateOverrideRemovalProposal>;
struct VerifiedSync {};
using VerifiedRateDecision = std::variant<VerifiedDecision, VerifiedRemoval, VerifiedSync>;

constexpr auto sync_occurrences = "subathon_rate_sync_publication_occurrences";

// RATES-016 §4: under the witness no sync occurrence may name a manual decision or its
// successor.
void require_no_sync_occurrence(const RateRows &rows, std::string_view decision,
                                std::string_view successor) {
    if (rows.sync())
        require(!rows.has(sync_occurrences, "decision_ref", decision) &&
                !rows.has(sync_occurrences, "revision_ref", successor));
}

VerifiedDecision verify_decision(const RateRows &rows, Closure &closure,
                                 const StoredDecision &decision, const Revision &successor) {
    const auto &edit = decision.intent.edit;
    require_no_sync_occurrence(rows, decision.audit.decision, edit.successor);
    require(successor.snapshot.data().snapshot_ref == edit.successor &&
            successor.snapshot.data().parent_snapshot_ref == edit.base);
    const auto base = read_revision(rows, edit.base);
    const auto has_override = [](const Revision &rev, std::string_view ref) {
        return std::ranges::any_of(rev.snapshot.data().overrides,
                                   [&](const auto &entry) { return entry.override_ref == ref; });
    };
    require(!has_override(base, decision.audit.introduced) &&
            has_override(successor, decision.audit.introduced));
    if (edit.replacement)
        require(has_override(base, *edit.replacement) &&
                !has_override(successor, *edit.replacement));
    const auto intro = rows.occurrence("decision_ref", decision.audit.decision);
    require(intro && view((*intro)[0].toByteArray()) == decision.audit.introduced &&
            view((*intro)[1].toByteArray()) == decision.audit.decision &&
            view((*intro)[2].toByteArray()) == edit.successor);
    closure.occurrences(base, &decision);
    closure.occurrences(successor, &decision);
    auto basis = closure.basis(decision.intent);
    auto proposal = propose(base.snapshot, edit, basis, decision.intent.edges);
    require(snapshot_document(proposal.candidate) == successor.document &&
            proposal.replaced_override_ref == edit.replacement);
    return {std::move(basis), std::move(proposal), successor.document};
}

VerifiedRemoval verify_decision(const RateRows &rows, Closure &closure,
                                const StoredRemoval &decision, const Revision &successor) {
    const auto &edit = decision.intent.edit;
    require_no_sync_occurrence(rows, edit.decision, edit.successor);
    require(successor.snapshot.data().snapshot_ref == edit.successor &&
            successor.snapshot.data().parent_snapshot_ref == edit.base);
    const auto base = read_revision(rows, edit.base);
    require(has_removal_target(base.snapshot, edit) &&
            !rows.has("subathon_rate_occurrences", "decision_ref", edit.decision) &&
            !rows.has("subathon_rate_occurrences", "revision_ref", edit.successor));
    closure.occurrences(base);
    closure.occurrences(successor);
    auto basis = closure.basis(decision.intent);
    closure.embedded_observations(base);
    // Exact recomputation proves the target is absent, survivor bodies are
    // unchanged and every selected source is the complete retained ROB1 fact.
    auto proposal = propose(base.snapshot, edit, basis, decision.intent.edges);
    require(snapshot_document(proposal.candidate) == successor.document);
    return {std::move(basis), std::move(proposal), successor.document};
}

// The base's temporary overrides that the successor no longer carries, as indices in base order.
std::vector<std::uint32_t> expired_overrides(const auto &before, const auto &after) {
    std::vector<std::uint32_t> expired;
    for (std::size_t i = 0; i < before.size(); ++i)
        if (before[i].kind == core::RateOverrideKind::temporary &&
            std::ranges::none_of(after, [&](const auto &survivor) {
                return survivor.override_ref == before[i].override_ref;
            }))
            expired.push_back(static_cast<std::uint32_t>(i));
    return expired;
}

// The §4 sync verifier, steps 1-5, then logic contract correction 01. Every failure is invalid
// retained data without repair; typed preflight, codec and read refusals propagate.
VerifiedSync verify_decision(const RateRows &rows, Closure &closure, const StoredSync &decision,
                             const Revision &successor) {
    const auto &audit = decision.audit;
    // 1. The successor's parent is the base.
    require(successor.snapshot.data().snapshot_ref == audit.successor &&
            successor.snapshot.data().parent_snapshot_ref == audit.base);
    const auto base = read_revision(rows, audit.base);
    // 2. One occurrence row, the same by decision and by revision; RSO1 matches it and RSD1.
    const auto row = rows.sync_occurrence("decision_ref", audit.decision);
    require(row.has_value());
    require(rows.sync_occurrence("revision_ref", audit.successor) == row);
    format((*row)[3], rate_sync::occurrence_format);
    const auto body = rate_sync::decode_occurrence((*row)[4].toByteArray());
    require(body.decision == audit.decision && body.successor == audit.successor &&
            body.observation == audit.accepted_observation &&
            view((*row)[0].toByteArray()) == body.decision &&
            view((*row)[1].toByteArray()) == body.successor &&
            view((*row)[2].toByteArray()) == body.observation);
    // 3. No manual occurrence by this decision or on this successor.
    require(!rows.has("subathon_rate_occurrences", "decision_ref", audit.decision) &&
            !rows.has("subathon_rate_occurrences", "revision_ref", audit.successor));
    // 4. Manual occurrences, embedded sources, the accepted and every basis observation.
    closure.occurrences(base);
    closure.occurrences(successor);
    closure.embedded_observations(successor);
    const auto &accepted = closure.observation(audit.accepted_observation).observation;
    auto basis = closure.basis(decision.intent);
    // 5. Recompute the successor; its construction time is the receipt UTC, absent stays absent.
    auto candidate = core::propose_rate_update(
        base.snapshot, &accepted, indexed_edges(basis, decision.intent.edges), audit.successor);
    require(candidate.has_value());
    candidate->constructed_at_utc_ms = audit.accepted_at_utc_ms;
    require(snapshot_document(*candidate) == successor.document);
    // Correction 01: the expired indices are exactly these.
    require(expired_overrides(base.snapshot.data().overrides,
                              successor.snapshot.data().overrides) == audit.expired);
    return {};
}

VerifiedRateDecision verify_operation(const RateRows &rows, const StoredRateDecision &stored) {
    return std::visit(
        [&](const auto &decision) -> VerifiedRateDecision {
            const auto successor = read_revision(rows, decision.audit.successor);
            Closure closure(rows);
            return verify_decision(rows, closure, decision, successor);
        },
        stored);
}

// Revisions that share a closure read each manual rate and each observation once.
Revision verified_revision(const RateRows &rows, std::string_view ref, Closure &closure) {
    auto revision = read_revision(rows, ref);
    // V872C-1/-3: under the witness a revision that no decision introduces, the root included
    // and checked before it returns, is named by no sync occurrence.
    const auto unnamed = [&] {
        require(!rows.sync() || !rows.has(sync_occurrences, "revision_ref", ref));
    };
    if (ref == "E") {
        unnamed();
        return revision;
    }
    auto row = rows.decision(RateRows::key_filter("successor_ref"), RateRows::key(ref));
    if (row) {
        std::visit(
            [&](const auto &record) { (void)verify_decision(rows, closure, record, revision); },
            read_decision(rows, *row));
    } else {
        unnamed();
        // Accepted source updates can have no edit decision.
        const auto parent = read_revision(rows, *revision.snapshot.data().parent_snapshot_ref);
        for (const auto &survivor : revision.snapshot.data().overrides) {
            const auto &prior = parent.snapshot.data().overrides;
            const auto previous = std::ranges::find(prior, survivor.override_ref,
                                                    &core::ManualRateOverrideData::override_ref);
            require(previous != prior.end() &&
                    encode("", occurrence_bytes, *previous, override_fields,
                           Refusal::invalid_retained_data) ==
                        encode("", occurrence_bytes, survivor, override_fields,
                               Refusal::invalid_retained_data));
        }
        closure.embedded_observations(revision);
        closure.occurrences(revision);
    }
    return revision;
}

Revision verified_revision(const RateRows &rows, std::string_view ref) {
    Closure closure(rows);
    return verified_revision(rows, ref, closure);
}

Revision active_revision(const RateRows &rows) {
    const auto active = rows.head();
    require(!rows.has("subathon_rate_revisions", "parent_ref", active));
    if (active != "E")
        (void)read_revision(rows, "E");
    return verified_revision(rows, active);
}

std::optional<StoredRateDecision> operation(const RateRows &rows, const auto &edit) {
    auto keys = RateRows::key(edit.installation);
    keys.append(RateRows::key(edit.operation));
    const auto row = rows.decision(RateRows::key_filter("installation_ref") + " AND " +
                                       RateRows::key_match("operation_key"),
                                   keys);
    if (!row)
        return std::nullopt;
    auto stored = read_decision(rows, *row);
    std::visit(
        [&](const auto &decision) {
            const auto &audit = decision.audit;
            if constexpr (requires { audit.operation_key; })
                require(audit.installation == edit.installation &&
                        audit.operation_key == edit.operation);
            else
                require(audit.installation == edit.installation &&
                        audit.operation == edit.operation);
        },
        stored);
    return stored;
}

bool successor_or_decision_present(const RateRows &rows, std::string_view successor,
                                   std::string_view decision) {
    return rows.has("subathon_rate_revisions", "snapshot_ref", successor) ||
           rows.has("subathon_rate_decisions", "decision_ref", decision) ||
           rows.has("subathon_rate_decisions", "successor_ref", successor) ||
           rows.has("subathon_rate_occurrences", "decision_ref", decision) ||
           rows.has("subathon_rate_occurrences", "revision_ref", successor);
}

bool identity_present(const RateRows &rows, const RateOverrideEdit &edit) {
    return rows.has("subathon_rate_revisions", "snapshot_ref", edit.successor) ||
           rows.has("subathon_rate_decisions", "decision_ref", edit.override_input.decision_ref) ||
           rows.has("subathon_rate_decisions", "successor_ref", edit.successor) ||
           rows.has("subathon_rate_occurrences", "override_ref",
                    edit.override_input.override_ref) ||
           rows.has("subathon_rate_occurrences", "decision_ref",
                    edit.override_input.decision_ref) ||
           rows.has("subathon_rate_occurrences", "revision_ref", edit.successor);
}

void write_one(const SqliteWorkSession &session, const SqlStatement &statement) {
    const auto rows = session.execute(statement);
    // A late CAS miss or ignored insert is a work failure: let the owning unit
    // unwind and roll back instead of returning a committable typed refusal.
    if (rows.size() != 1 || rows.front().size() != 1 || rows.front().front().toInt() != 1)
        throw std::runtime_error("Rate override write cardinality changed");
}

template <class Body> auto model_context(Refusal invalid_model, Body body) {
    try {
        return body();
    } catch (const core::RateSnapshotFailure &failure) {
        throw failure.code() == core::RateSnapshotError::resource_limit ? Refusal::resource_limit
                                                                        : invalid_model;
    } catch (const core::ExactValuationFailure &failure) {
        switch (failure.code()) {
        case core::ExactValuationError::allocation_failure:
        case core::ExactValuationError::resource_limit:
            throw Refusal::resource_limit;
        case core::ExactValuationError::unsupported_format:
            throw Refusal::unsupported_retained_data;
        default:
            throw invalid_model;
        }
    }
}

template <class Result, class Body> Result rate_result(Refusal invalid_model, Body body) {
    try {
        return model_context(invalid_model, body);
    } catch (Refusal refusal) {
        return refusal;
    } catch (const core::EffectivePermissionFailure &failure) {
        using Error = core::EffectivePermissionError;
        switch (failure.code()) {
        case Error::input_limit:
        case Error::result_limit:
        case Error::allocation_failure:
            return Refusal::resource_limit;
        case Error::facts_unavailable:
            return Refusal::unavailable;
        default:
            return Refusal::denied;
        }
    } catch (const std::bad_alloc &) {
        return Refusal::resource_limit;
    }
}

template <class Body> auto retained(Body body) {
    return model_context(Refusal::invalid_retained_data, body);
}

void append_write(WriteBatch &statements, const QString &sql, QVariantList bindings) {
    statements.append({sql + " RETURNING 1", std::move(bindings)});
}

// Before save, collect inserts for new facts. During recovery, missing facts
// are consistent with absence and existing ones must match byte for byte.
void check_observations(const RateRows &rows, const PreparedBasis &basis, Refusal mismatch,
                        WriteBatch *statements = nullptr) {
    for (std::size_t i = 0; i < basis.facts.size(); ++i) {
        const auto &ref = basis.facts[i].data().context.observation_ref;
        if (const auto stored = rows.observation(ref)) {
            const auto document = retained([&] { return read_observation(*stored, ref).document; });
            require(document == basis.documents[i], mismatch);
        } else if (statements) {
            append_write(*statements, "INSERT INTO main.subathon_rate_observations VALUES(?,?,?)",
                         {blob(ref), blob(observation_format), basis.documents[i]});
        }
    }
}

template <class Selection> struct StagedRateWrite {
    Selection selection;
    WriteBatch statements;
};
template <class Selection>
using RateWritePlan = std::variant<StagedRateWrite<Selection>, Selection, Refusal>;

template <class Result, class Selection>
Result execute_rate_plan(const SqliteWorkSession &session, RateWritePlan<Selection> plan) {
    if (const auto *refusal = std::get_if<Refusal>(&plan))
        return *refusal;
    if (auto *selected = std::get_if<Selection>(&plan))
        return std::move(*selected);
    auto &write = std::get<StagedRateWrite<Selection>>(plan);
    for (const auto &statement : write.statements)
        write_one(session, statement);
    return std::move(write.selection);
}

RateReceiptSelection retry(const RateRows &rows, const RateOverrideEdit &edit,
                           const RateEditPreview &preview, const StoredRateDecision &record) {
    constexpr auto conflict = Refusal::identity_conflict;
    // Verify the retained closure before comparing the submitted intent and model.
    auto verified = verify_operation(rows, record);
    const auto *stored = std::get_if<StoredDecision>(&record);
    require(stored != nullptr, conflict);
    auto &original = std::get<VerifiedDecision>(verified);
    const auto &document = stored->intent_document;
    require(intent_document(edit, preview.basis) == document &&
                intent_document(preview.edit, preview.basis) == document,
            conflict);
    model_context(conflict, [&] {
        require(prepare_basis(preview.basis).documents == original.basis.documents &&
                    matches_proposal(preview.proposal, original.proposal,
                                     original.successor_document, conflict),
                conflict);
    });
    return receipt(RateReceiptOrigin::retained, stored->intent.edit, std::move(original.proposal));
}

RateRemovalReceiptSelection retry(const RateRows &rows, const RateOverrideRemovalEdit &edit,
                                  const RateRemovalPreview &preview,
                                  const StoredRateDecision &record) {
    constexpr auto conflict = Refusal::identity_conflict;
    auto verified = verify_operation(rows, record);
    const auto *stored = std::get_if<StoredRemoval>(&record);
    require(stored != nullptr, conflict);
    auto &original = std::get<VerifiedRemoval>(verified);
    const auto &document = stored->intent_document;
    require(intent_document(edit, preview.basis, conflict) == document &&
                intent_document(preview.edit, preview.basis, conflict) == document,
            conflict);
    model_context(conflict, [&] {
        require(prepare_basis(preview.basis, conflict).documents == original.basis.documents &&
                    matches_proposal(preview.proposal, original.proposal,
                                     original.successor_document, conflict),
                conflict);
    });
    return receipt(RateReceiptOrigin::retained, stored->intent.edit, std::move(original.proposal));
}

// #1791, the publishing step for the newest rates: correction 02 of
// rate-sync-publication-logic-v1.md.
using rate_sync::NewestRates;
using rate_sync::Published;

// Reads what the store has to prove. Whatever is wrong there is no fault of the proposal, so a
// stored value over a limit is damaged data too.
template <class Body> auto stored(Body body) {
    try {
        return retained(body);
    } catch (Refusal why) {
        throw why == Refusal::resource_limit ? Refusal::invalid_retained_data : why;
    }
}

// The basis of a verified revision, from the decision that introduced it. None if nobody can prove
// that it follows this policy.
std::optional<RateSourceBasis> introduced_basis(const RateRows &rows, std::string_view revision,
                                                const std::string &policy) {
    if (revision == "E")
        return RateSourceBasis{policy, {}, {}};
    const auto row = rows.decision(RateRows::key_filter("successor_ref"), RateRows::key(revision));
    if (!row)
        return std::nullopt;
    return std::visit(
        [&](const auto &decision) -> std::optional<RateSourceBasis> {
            const auto &intent = decision.intent;
            if (intent.policy != policy)
                return std::nullopt;
            RateSourceBasis basis{policy, {}, intent.edges};
            for (const auto &ref : intent.observations) {
                const auto source = rows.observation(ref);
                require(source.has_value());
                basis.observations.push_back(decode<core::FetchedRateObservationInput>(
                    "ROB1", document_bytes, (*source)[2].toByteArray(), observation_fields));
            }
            return basis;
        },
        read_decision(rows, *row));
}

// Whether both bases say the same, edge by edge and also where a manual rate hides an edge. The
// references and the fetch times do not count.
bool same_constraints(const RateSourceBasis &left, const RateSourceBasis &right) {
    const auto facts = [](const RateSourceBasis &basis, const RateSourceEdge &edge) {
        const auto &source = basis.observations.at(edge.observation_index);
        const auto &quote = source.quotes.at(static_cast<std::size_t>(edge.quote_ordinal - 1));
        const auto &context = source.context;
        return std::tie(quote.from_currency, quote.to_currency, quote.original_decimal,
                        context.provider_ref, context.configuration_ref,
                        context.source_rate_time.original_text, context.source_rate_time.utc_ms,
                        context.publication_time.original_text, context.publication_time.utc_ms);
    };
    return left.policy_ref == right.policy_ref &&
           std::ranges::equal(left.edges, right.edges, [&](const auto &a, const auto &b) {
               return facts(left, a) == facts(right, b);
           });
}

// One publication before it is written, or as it must be stored. The rows are whole, and empty if
// the rates of the base stay in force.
struct NewestPlan {
    PreparedBasis basis;
    Published answer;
    SqlRow revision{}, decision{}, occurrence{};
};
NewestPlan plan_newest(const NewestRates &rates) {
    auto basis = prepare_basis(rates.basis);
    require(!basis.facts.empty(), invalid_input);
    const auto &accepted = rates.basis.observations.front().context.observation_ref;
    const auto &base = rates.base.data();
    auto candidate =
        core::propose_rate_update(rates.base, &basis.facts.front(),
                                  indexed_edges(basis, rates.basis.edges), rates.refs.revision);
    require(candidate.has_value(), invalid_input);
    candidate->constructed_at_utc_ms = rates.receipt;
    auto expired = expired_overrides(base.overrides, candidate->overrides);
    // The same constraints and manual rates give the same effective rates.
    if (expired.empty() && same_constraints(rates.previous, rates.basis))
        return {std::move(basis), {accepted, base.snapshot_ref, {}, false, rates.refs.revision}};

    const auto &[next, decision] = rates.refs;
    const auto key = rate_sync::encode_key(rates.work);
    RateSyncIntent intent{
        rates.installation, key.toStdString(),      decision, base.snapshot_ref, next,
        accepted,           rates.basis.policy_ref, {},       rates.basis.edges};
    for (const auto &source : rates.basis.observations)
        intent.observations.push_back(source.context.observation_ref);
    const RateSyncDecision audit{
        rates.installation, intent.operation_key, decision,           base.snapshot_ref, next,
        accepted,           rates.evidence,       std::move(expired), rates.receipt};
    return {std::move(basis),
            {accepted, next, decision, true, next},
            {blob(next), blob(base.snapshot_ref), blob(core::valuation_snapshot_format_ref),
             snapshot_document(*candidate)},
            {blob(decision), blob(rates.installation), key, blob(base.snapshot_ref), blob(next),
             blob(rate_sync::intent_format), rate_sync::encode_intent(intent),
             blob(rate_sync::decision_format), rate_sync::encode_decision(audit)},
            {blob(decision), blob(next), blob(accepted), blob(rate_sync::occurrence_format),
             rate_sync::encode_occurrence({decision, next, accepted})}};
}

// The adapter's proposal for this reply on this base.
NewestRates newest_rates(const rate_sync::PublisherPorts &ports, const rate_sync::Proposal &p,
                         const core::EffectiveRateSnapshot &base, const RateSourceBasis &previous,
                         const rate_sync::NewRefs &refs) {
    auto result = ports.propose(p.fetch, p.fetch.admitted, base, previous, refs.revision);
    auto *latest = std::get_if<FrankfurterLatestProposal>(&result);
    require(latest != nullptr, invalid_input);
    return {ports.installation.toStdString(),
            p.work,
            latest->selected_observation.data().context.source_evidence_ref,
            p.at.utc,
            base,
            previous,
            std::move(latest->fetched_basis),
            refs};
}

// Every refusal comes before the first write.
Published write_newest(const SqliteWorkSession &session, const NewestRates &rates) {
    const auto plan = model_context(invalid_input, [&] { return plan_newest(rates); });
    const auto &[next, decision] = rates.refs;
    const RateRows rows(session);
    WriteBatch statements;
    stored([&] {
        check_observations(rows, plan.basis, Refusal::identity_conflict, &statements);
        require(!plan.answer.changed || !successor_or_decision_present(rows, next, decision),
                Refusal::identity_conflict);
    });
    if (plan.answer.changed) {
        append_write(statements, "INSERT INTO main.subathon_rate_revisions VALUES(?,?,?,?)",
                     plan.revision);
        append_write(statements,
                     "INSERT INTO main.subathon_rate_decisions VALUES(?,?,?,?,?,?,?,?,?)",
                     plan.decision);
        append_write(statements,
                     "INSERT INTO main.subathon_rate_sync_publication_occurrences "
                     "VALUES(?,?,?,?,?)",
                     plan.occurrence);
        append_write(statements,
                     "UPDATE main.subathon_rate_head SET revision_ref=? WHERE slot=X'48' "
                     "AND revision_ref=?",
                     {plan.revision[0], plan.revision[1]});
    }
    for (const auto &statement : statements)
        write_one(session, statement);
    return plan.answer;
}

std::optional<std::variant<Published, rate_sync::Unfit>>
publish_newest(const rate_sync::PublisherPorts &ports, const SqliteWorkSession &session,
               const rate_sync::Proposal &p) {
    if (!ports.allowed() || rate_sync::sync_key_lookup(session, view(ports.installation), p.work) !=
                                RateSyncKeyLookup(RateSyncKeyOutcome::absent))
        return std::nullopt;
    try {
        const RateRows rows(session);
        const auto base = stored([&] { return active_revision(rows).snapshot; });
        const auto previous =
            stored([&] { return introduced_basis(rows, base.data().snapshot_ref, ports.policy); });
        if (!previous)
            return rate_sync::Unfit{};
        return write_newest(session, model_context(invalid_input, [&] {
                                return newest_rates(ports, p, base, *previous, ports.refs());
                            }));
    } catch (Refusal why) {
        if (why == invalid_input || why == Refusal::resource_limit)
            return rate_sync::Unfit{};
        return std::nullopt;
    }
}

// Plans the same publication again on its own base and compares whole rows. The current head may
// have moved since.
bool newest_stored(const rate_sync::PublisherPorts &ports, const SqliteWorkSession &session,
                   const rate_sync::Proposal &p, const Published &answer) {
    try {
        return retained([&] {
            require(answer.changed == answer.decision.has_value());
            const RateRows rows(session);
            // One pass over both revisions, so that the proof fits where the publication did.
            Closure closure(rows);
            auto base = verified_revision(rows, answer.head, closure).snapshot;
            const rate_sync::NewRefs refs{answer.candidate, answer.decision.value_or("")};
            if (answer.changed) {
                const auto parent = base.data().parent_snapshot_ref;
                require(parent.has_value());
                base = verified_revision(rows, *parent, closure).snapshot;
            }
            const auto previous = introduced_basis(rows, base.data().snapshot_ref, ports.policy);
            require(previous.has_value());
            const auto plan = plan_newest(newest_rates(ports, p, base, *previous, refs));
            WriteBatch missing;
            check_observations(rows, plan.basis, Refusal::invalid_retained_data, &missing);
            require(missing.empty() && plan.answer == answer);
            if (answer.changed)
                require(rows.revision(refs.revision) == plan.revision &&
                        rows.decision(RateRows::key_filter("decision_ref"),
                                      RateRows::key(refs.decision)) == plan.decision &&
                        rows.sync_occurrence("decision_ref", refs.decision) == plan.occurrence);
            return true;
        });
    } catch (Refusal) {
        return false;
    }
}
} // namespace

RateSyncKeyLookup rate_sync::sync_key_lookup(const SqliteWorkSession &session,
                                             std::string_view installation,
                                             std::string_view work_ref) {
    return rate_result<RateSyncKeyLookup>(
        RateStoreRefusal::invalid_retained_data, [&]() -> RateSyncKeyLookup {
            const auto key = encode_key(work_ref);
            const RateRows rows(session);
            auto keys = RateRows::key(installation);
            keys.append(RateRows::key(view(key)));
            const auto row = rows.decision(RateRows::key_filter("installation_ref") + " AND " +
                                               RateRows::key_match("operation_key"),
                                           keys);
            if (!row)
                return RateSyncKeyOutcome::absent;
            const auto record = read_decision(rows, *row);
            (void)verify_operation(rows, record);
            return std::holds_alternative<StoredSync>(record) ? RateSyncKeyOutcome::sync
                                                              : RateSyncKeyOutcome::other_kind;
        });
}

std::variant<rate_sync::Published, RateStoreRefusal>
rate_sync::store_newest_rates(const SqliteWorkSession &session, const NewestRates &rates) {
    try {
        return write_newest(session, rates);
    } catch (RateStoreRefusal why) {
        return why;
    }
}

rate_sync::Publisher rate_sync::make_publisher(PublisherPorts ports) {
    return {[ports](const SqliteWorkSession &session, const Proposal &p) {
                return publish_newest(ports, session, p);
            },
            [ports](const SqliteWorkSession &session, const Proposal &p, const Published &answer) {
                return newest_stored(ports, session, p, answer);
            }};
}

RateRevisionResult SqliteRateOverrideUnit::head() const {
    return rate_result<RateRevisionResult>(Refusal::invalid_retained_data, [&] {
        return active_revision(RateRows(session_)).snapshot;
    });
}

RateRevisionResult detail::comparison_head(const SqliteWorkSession &session,
                                           const IntakeRecoveryRemaining &reserve) {
    return rate_result<RateRevisionResult>(Refusal::invalid_retained_data, [&] {
        return active_revision(RateRows(session, &reserve)).snapshot;
    });
}

RateRevisionResult SqliteRateOverrideUnit::revision(std::string_view ref) const {
    return rate_result<RateRevisionResult>(Refusal::invalid_retained_data, [&] {
        fit(ref.size() <= 256);
        require(!ref.empty());
        return verified_revision(RateRows(session_), ref).snapshot;
    });
}

RatePreviewResult SqliteRateOverrideUnit::preview(RateAuthoritySource &source,
                                                  const PermissionGraphTrust &trust,
                                                  const RateOverrideEdit &edit,
                                                  const RateSourceBasis &basis) const {
    return rate_result<RatePreviewResult>(invalid_input, [&]() -> RatePreviewResult {
        validate_edit(edit);
        (void)authorize(session_, source, trust, edit);
        const RateRows rows(session_);
        const auto base = retained([&] { return active_revision(rows).snapshot; });
        require(core::check_rate_preview_base(base, edit.base) ==
                    core::RatePreviewBaseStatus::current,
                Refusal::stale);
        require(edit.successor != "E" && !identity_present(rows, edit), Refusal::identity_conflict);
        const auto prepared = prepare_basis(basis);
        (void)intent_document(edit, basis);
        auto proposal = propose(base, edit, prepared, basis.edges);
        (void)snapshot_document(proposal.candidate);
        return RateEditPreview{edit, basis, std::move(proposal)};
    });
}

RateSaveResult
SqliteRateOverrideUnit::save(RateAuthoritySource &source, const PermissionGraphTrust &trust,
                             const RateOverrideEdit &edit, const RateEditPreview &preview,
                             const RateSourceBasis &current,
                             const std::function<std::optional<std::int64_t>()> &sample) const {
    // Complete all fallible typed validation before the first write. Only the
    // transaction owner observes COMMIT and may release the provisional receipt.
    using Plan = RateWritePlan<RateReceiptSelection>;
    auto plan = rate_result<Plan>(invalid_input, [&]() -> Plan {
        validate_edit(edit);
        auto audit = authorize(session_, source, trust, edit);
        const RateRows rows(session_);
        if (const auto stored = operation(rows, edit))
            return retained([&] { return retry(rows, edit, preview, *stored); });

        const auto base = retained([&] { return active_revision(rows).snapshot; });
        require(core::check_rate_preview_base(base, edit.base) ==
                    core::RatePreviewBaseStatus::current,
                Refusal::stale);
        require(edit.successor != "E" && !identity_present(rows, edit), Refusal::identity_conflict);
        const auto prepared = prepare_basis(current);
        const auto previewed = prepare_basis(preview.basis);
        auto intent = intent_document(edit, current);
        require(intent == intent_document(preview.edit, preview.basis) &&
                    prepared.documents == previewed.documents,
                Refusal::preview_changed);

        WriteBatch statements;
        const auto append = [&](const QString &sql, QVariantList bindings) {
            append_write(statements, sql, std::move(bindings));
        };
        check_observations(rows, prepared, Refusal::identity_conflict, &statements);

        auto proposal = propose(base, edit, prepared, current.edges);
        auto candidate = snapshot_document(proposal.candidate);
        require(model_context(Refusal::preview_changed,
                              [&] {
                                  return matches_proposal(preview.proposal, proposal, candidate,
                                                          Refusal::preview_changed);
                              }),
                Refusal::preview_changed);

        auto selection = receipt(RateReceiptOrigin::newly_staged, edit, std::move(proposal));
        const auto &refs = selection.receipt;
        const auto body =
            encode("", occurrence_bytes, edit.override_input, override_fields, invalid_input);
        audit.authority.accepted_at = sample();
        append("INSERT INTO main.subathon_rate_revisions VALUES(?,?,?,?)",
               {blob(refs.successor), blob(refs.base), blob(core::valuation_snapshot_format_ref),
                std::move(candidate)});
        append("INSERT INTO main.subathon_rate_decisions VALUES(?,?,?,?,?,?,?,?,?)",
               {blob(refs.decision), blob(audit.installation), blob(audit.operation),
                blob(refs.base), blob(refs.successor), blob(intent_format), std::move(intent),
                blob(decision_format),
                encode("RDC1", document_bytes, audit, audit_fields, Refusal::unavailable)});
        append("INSERT INTO main.subathon_rate_occurrences VALUES(?,?,?,?)",
               {blob(refs.introduced), blob(refs.decision), blob(refs.successor), body});
        append("UPDATE main.subathon_rate_head SET revision_ref=? WHERE slot=X'48' "
               "AND revision_ref=?",
               {blob(refs.successor), blob(refs.base)});
        return StagedRateWrite{std::move(selection), std::move(statements)};
    });
    return execute_rate_plan<RateSaveResult>(session_, std::move(plan));
}

RateRecoveryResult SqliteRateOverrideUnit::recover(RateAuthoritySource &source,
                                                   const PermissionGraphTrust &trust,
                                                   const RateOverrideEdit &edit,
                                                   const RateEditPreview &preview) const {
    return rate_result<RateRecoveryResult>(invalid_input, [&]() -> RateRecoveryResult {
        validate_edit(edit);
        (void)authorize(session_, source, trust, edit);
        const RateRows rows(session_);
        return retained([&]() -> RateRecoveryResult {
            if (const auto stored = operation(rows, edit))
                return retry(rows, edit, preview, *stored);
            require(intent_document(edit, preview.basis) ==
                        intent_document(preview.edit, preview.basis),
                    Refusal::identity_conflict);
            require(edit.successor != "E" && !identity_present(rows, edit) &&
                    rows.head() != edit.successor);
            const auto prepared = prepare_basis(preview.basis);
            const auto base = verified_revision(rows, edit.base);
            const auto proposal = model_context(Refusal::identity_conflict, [&] {
                return propose(base.snapshot, edit, prepared, preview.basis.edges);
            });
            require(model_context(Refusal::identity_conflict,
                                  [&] {
                                      return matches_proposal(preview.proposal, proposal,
                                                              snapshot_document(proposal.candidate),
                                                              Refusal::identity_conflict);
                                  }),
                    Refusal::identity_conflict);

            check_observations(rows, prepared, Refusal::invalid_retained_data);
            return RateAttemptAbsent{};
        });
    });
}

RateRemovalPreviewResult SqliteRateOverrideUnit::preview_removal(
    RateAuthoritySource &source, const PermissionGraphTrust &trust,
    const RateOverrideRemovalEdit &edit, const RateSourceBasis &basis) const {
    return rate_result<RateRemovalPreviewResult>(invalid_input, [&]() -> RateRemovalPreviewResult {
        validate_edit(edit);
        // The rate catalog check in RateRows is itself a protected read.
        (void)authorize(session_, source, trust, edit);
        const RateRows rows(session_);
        const auto base = retained([&] { return active_revision(rows); });
        require(base.snapshot.data().snapshot_ref == edit.base, Refusal::stale);
        require(has_removal_target(base.snapshot, edit), invalid_input);
        require(edit.successor != "E" &&
                    !successor_or_decision_present(rows, edit.successor, edit.decision),
                Refusal::identity_conflict);
        const auto prepared = prepare_basis(basis);
        (void)intent_document(edit, basis);
        auto proposal = propose(base.snapshot, edit, prepared, basis.edges);
        (void)snapshot_document(proposal.candidate);
        return RateRemovalPreview{edit, basis, std::move(proposal)};
    });
}

RateRemovalSaveResult SqliteRateOverrideUnit::save_removal(
    RateAuthoritySource &source, const PermissionGraphTrust &trust,
    const RateOverrideRemovalEdit &edit, const RateRemovalPreview &preview,
    const RateSourceBasis &current,
    const std::function<std::optional<std::int64_t>()> &sample) const {
    using Plan = RateWritePlan<RateRemovalReceiptSelection>;
    auto plan = rate_result<Plan>(invalid_input, [&]() -> Plan {
        validate_edit(edit);
        auto audit = authorize(session_, source, trust, edit);
        const RateRows rows(session_);
        if (const auto stored = operation(rows, edit))
            return retained([&] { return retry(rows, edit, preview, *stored); });

        const auto base = retained([&] { return active_revision(rows); });
        require(base.snapshot.data().snapshot_ref == edit.base, Refusal::stale);
        require(has_removal_target(base.snapshot, edit), invalid_input);
        require(edit.successor != "E" &&
                    !successor_or_decision_present(rows, edit.successor, edit.decision),
                Refusal::identity_conflict);

        constexpr auto changed = Refusal::preview_changed;
        require(preview.edit.actor == edit.actor, changed);
        auto intent = intent_document(edit, current);
        require(intent == intent_document(preview.edit, preview.basis, changed), changed);
        const auto prepared = prepare_basis(current);
        const auto previewed =
            model_context(changed, [&] { return prepare_basis(preview.basis, changed); });
        require(prepared.documents == previewed.documents, changed);

        WriteBatch statements;
        check_observations(rows, prepared, Refusal::identity_conflict, &statements);

        auto proposal = propose(base.snapshot, edit, prepared, current.edges);
        auto candidate = snapshot_document(proposal.candidate);
        require(model_context(changed,
                              [&] {
                                  return matches_proposal(preview.proposal, proposal, candidate,
                                                          changed);
                              }),
                changed);

        auto selection = receipt(RateReceiptOrigin::newly_staged, edit, std::move(proposal));
        audit.authority.accepted_at = sample();
        append_write(statements, "INSERT INTO main.subathon_rate_revisions VALUES(?,?,?,?)",
                     {blob(edit.successor), blob(edit.base),
                      blob(core::valuation_snapshot_format_ref), std::move(candidate)});
        append_write(statements,
                     "INSERT INTO main.subathon_rate_decisions VALUES(?,?,?,?,?,?,?,?,?)",
                     {blob(edit.decision), blob(edit.installation), blob(edit.operation),
                      blob(edit.base), blob(edit.successor), blob(removal_intent_format),
                      std::move(intent), blob(removal_decision_format),
                      encode("RRD1", removal_decision_bytes, audit, removal_audit_fields,
                             Refusal::unavailable)});
        append_write(statements,
                     "UPDATE main.subathon_rate_head SET revision_ref=? WHERE slot=X'48' "
                     "AND revision_ref=?",
                     {blob(edit.successor), blob(edit.base)});
        return StagedRateWrite{std::move(selection), std::move(statements)};
    });
    return execute_rate_plan<RateRemovalSaveResult>(session_, std::move(plan));
}

RateRemovalRecoveryResult SqliteRateOverrideUnit::recover_removal(
    RateAuthoritySource &source, const PermissionGraphTrust &trust,
    const RateOverrideRemovalEdit &edit, const RateRemovalPreview &preview) const {
    return rate_result<RateRemovalRecoveryResult>(
        invalid_input, [&]() -> RateRemovalRecoveryResult {
            validate_edit(edit);
            (void)authorize(session_, source, trust, edit);
            const RateRows rows(session_);
            return retained([&]() -> RateRemovalRecoveryResult {
                if (const auto stored = operation(rows, edit))
                    return retry(rows, edit, preview, *stored);

                constexpr auto conflict = Refusal::identity_conflict;
                require(intent_document(edit, preview.basis, conflict) ==
                            intent_document(preview.edit, preview.basis, conflict),
                        conflict);
                require(edit.successor != "E" &&
                        !successor_or_decision_present(rows, edit.successor, edit.decision) &&
                        rows.head() != edit.successor);
                const auto base = verified_revision(rows, edit.base);
                Closure closure(rows);
                closure.embedded_observations(base);
                const auto prepared =
                    model_context(conflict, [&] { return prepare_basis(preview.basis, conflict); });
                require(model_context(conflict,
                                      [&] {
                                          const auto proposal = propose(
                                              base.snapshot, edit, prepared, preview.basis.edges);
                                          return matches_proposal(
                                              preview.proposal, proposal,
                                              snapshot_document(proposal.candidate), conflict);
                                      }),
                        conflict);
                check_observations(rows, prepared, Refusal::invalid_retained_data);
                return RateAttemptAbsent{};
            });
        });
}

std::optional<RateReceiptSelection> finish_rate_receipt(std::optional<RateReceiptSelection> result,
                                                        const SqliteWorkResult &work) {
    if (work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
        work.value)
        return result;
    return std::nullopt;
}

std::optional<RateRemovalReceiptSelection>
finish_rate_removal_receipt(std::optional<RateRemovalReceiptSelection> result,
                            const SqliteWorkResult &work) {
    if (work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
        work.value)
        return result;
    return std::nullopt;
}
// Deployment must enforce the same typed pair domain as save and recovery.
bool detail::valid_rate_scopes(const core::PermissionEditableState &state) {
    try {
        validate_rate_scopes(state);
        return true;
    } catch (rate_sql::Refusal) {
        return false;
    }
}

} // namespace subathon::server
