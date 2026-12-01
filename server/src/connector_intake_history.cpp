// SPDX-License-Identifier: GPL-3.0-or-later
// History routes of the 175 A owner (#288): explicit import, history pages, and source
// handoff or legacy adoption. Each route rebinds its request from authorized durable state
// (175 A F1/F2) and qualifies through the shipped #780 owner entries, which run on the
// idle owner queue from an owner-thread step.
#include "connector_intake_owner_p.hpp"

#include "sqlite_connector_intake_private.hpp"

#include <QDateTime>
#include <QTimeZone>
#include <QtEndian>
#include <algorithm>
#include <limits>

namespace subathon::server::connector_intake {
namespace owner {
namespace {

using Status = IntakeStatus;

// Interval tags of the history-v1 profile (#780 contract-fix2.md). Import: "inclusive/
// exclusive date-membership/position-order" (:210, owner decision 288.16). Catch-up:
// "ordered-membership/ordered-key, history-v1 as the IOP1 capability, actor/decision for
// retained/current authority" (:205).
const HistoryInterval import_interval{Endpoint::inclusive, Endpoint::exclusive, "date-membership",
                                      "position-order"};
const HistoryInterval catch_up_interval{Endpoint::exclusive, Endpoint::inclusive,
                                        "ordered-membership", "ordered-key"};
const QByteArray retained_authority{"actor/decision"};

QList<QVariant> scope_values(const Scope &scope) {
    return {scope.installation, scope.provider, scope.account, scope.stream};
}

Status history_status(HistoryStatus status) {
    switch (status) {
    case HistoryStatus::staged:
        return Status::committed;
    case HistoryStatus::exact_replay:
        return Status::exact_replay;
    case HistoryStatus::invalid_authority:
        return Status::denied;
    case HistoryStatus::intake_limit:
        return Status::limit_exceeded;
    case HistoryStatus::stale:
        return Status::stale;
    case HistoryStatus::busy:
        return Status::busy;
    case HistoryStatus::incomplete_prefix:
    case HistoryStatus::unproved_range:
        return Status::unproved;
    case HistoryStatus::quarantine_full:
        return Status::quarantine_full;
    case HistoryStatus::wrong_scope:
    case HistoryStatus::conflict:
        break;
    }
    return Status::conflict;
}

Status cut_failure(HistoryFailure failure) {
    switch (failure) {
    case HistoryFailure::unsupported:
        return Status::unsupported;
    case HistoryFailure::temporarily_unavailable:
        return Status::unavailable;
    case HistoryFailure::unknown_capability:
    case HistoryFailure::unproved:
        break;
    }
    return Status::unproved;
}

QByteArray cut_document(const CutObservation &observed) {
    const auto frame = [](const QByteArray &bytes) {
        const auto size = qToBigEndian(quint32(bytes.size()));
        return QByteArray(reinterpret_cast<const char *>(&size), sizeof(size)) + bytes;
    };
    const auto &cut = observed.cut;
    return QByteArray("CUT1") + char(observed.boundary) + frame(cut.format) +
           frame(cut.position_namespace) +
           (cut.position ? QByteArray(1, '\1') + frame(*cut.position) : QByteArray(1, '\0')) +
           frame(cut.qualified_generation) + frame(cut.proof);
}

struct SourceRow {
    Fence fence;
    QByteArray cursor;
    std::optional<QByteArray> frontier, cut;
};

std::optional<SourceRow> read_source(const SqliteWorkSession &session, const Scope &scope) {
    const auto rows =
        session.execute({"SELECT epoch,revision,policy_revision,generation,document,frontier,cut "
                         "FROM main.subathon_intake_sources "
                         "WHERE installation=? AND provider=? AND account=? AND stream=?",
                         scope_values(scope)});
    if (rows.size() != 1)
        return {};
    const auto &r = rows.front();
    const auto optional = [](const QVariant &value) {
        return value.isNull() ? std::optional<QByteArray>{}
                              : std::optional{value.toByteArray().isNull() ? QByteArray("", 0)
                                                                           : value.toByteArray()};
    };
    return SourceRow{{r[0].toLongLong(), r[1].toLongLong(), r[2].toLongLong(), r[3].toByteArray()},
                     r[4].toByteArray(),
                     optional(r[5]),
                     optional(r[6])};
}

// The retained parts of an IOP1 operation intent (sqlite_connector_intake_history.cpp
// operation_document) that rebind a page request or an exact import retry.
struct RetainedIntent {
    HistoryPurpose purpose;
    HistoryInterval interval;
    QByteArray local_date, zone_id, zone_basis, capability;
    qint64 start{};
    std::optional<QByteArray> continuation, gap;
    QualifiedCut upper;
    Endpoint boundary{Endpoint::inclusive};
};

std::optional<RetainedIntent> decode_intent(QByteArrayView bytes) {
    struct Invalid {};
    const auto take = [&](qsizetype size) {
        if (size < 0 || size > bytes.size())
            throw Invalid{};
        const auto part = bytes.first(size);
        bytes = bytes.sliced(size);
        return part;
    };
    const auto field = [&] { return take(qFromBigEndian<quint32>(take(4).data())).toByteArray(); };
    const auto optional = [&]() -> std::optional<QByteArray> {
        const auto tag = take(1).front();
        if (tag != '\0' && tag != '\1')
            throw Invalid{};
        return tag == '\1' ? std::optional{field()} : std::nullopt;
    };
    try {
        if (take(4) != QByteArrayView("IOP1"))
            return {};
        RetainedIntent intent;
        // Only the known purpose and endpoint tags decode.
        const auto tag = [&](std::initializer_list<char> known) {
            const auto value = take(1).front();
            if (std::find(known.begin(), known.end(), value) == known.end())
                throw Invalid{};
            return value;
        };
        intent.purpose =
            HistoryPurpose(tag({char(HistoryPurpose::catch_up), char(HistoryPurpose::import)}));
        for (int part = 0; part < 4; ++part)
            (void)field(); // Scope.
        (void)take(16);    // Epoch and policy revision.
        const std::initializer_list<char> endpoints{char(Endpoint::inclusive),
                                                    char(Endpoint::exclusive)};
        intent.interval.start = Endpoint(tag(endpoints));
        intent.interval.end = Endpoint(tag(endpoints));
        intent.interval.membership_basis = field();
        intent.interval.order_basis = field();
        intent.capability = field();
        (void)field(); // Retained authority.
        if (intent.purpose == HistoryPurpose::import) {
            intent.local_date = field();
            intent.zone_id = field();
            intent.zone_basis = field();
            intent.start = qFromBigEndian<qint64>(take(8).data());
        } else {
            intent.gap = field();
        }
        intent.continuation = optional();
        bytes = field();
        if (take(4) != QByteArrayView("CUT1"))
            return {};
        intent.boundary = Endpoint(tag(endpoints));
        intent.upper.format = field();
        intent.upper.position_namespace = field();
        intent.upper.position = optional();
        intent.upper.qualified_generation = field();
        intent.upper.proof = field();
        if (!bytes.isEmpty())
            return {};
        return intent;
    } catch (const Invalid &) {
        return {};
    }
}

// The first real instant of a civil date under the selected zone basis, exactly as #780
// resolves it (connector_history_profile.cpp local_start), so the admitted intent matches.
std::optional<qint64> resolve_start(const OwnerInputs &inputs, QDate date, const QByteArray &zone,
                                    const QByteArray &basis) {
    if (!date.isValid() || !inputs.zone)
        return {};
    const auto rules = inputs.zone(zone, basis, date);
    if (!rules || rules->transitions.size() > 1024)
        return {};
    const auto day = QDateTime(date, QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
    constexpr qint64 day_length = 86400000;
    constexpr int offset_limit = 86400;
    auto offset = rules->initial_offset_seconds;
    qint64 lower = std::numeric_limits<qint64>::min();
    std::optional<qint64> first;
    const auto consider = [&](qint64 upper) {
        if (offset < -offset_limit || offset > offset_limit)
            return false;
        const auto candidate = std::max(lower, day - qint64(offset) * 1000);
        if (candidate < upper && candidate < day + day_length - qint64(offset) * 1000 &&
            (!first || candidate < *first))
            first = candidate;
        return true;
    };
    for (const auto &transition : rules->transitions) {
        if (transition.utc_ms <= lower || !consider(transition.utc_ms))
            return {};
        lower = transition.utc_ms;
        offset = transition.offset_after_seconds;
    }
    return consider(std::numeric_limits<qint64>::max()) ? first : std::nullopt;
}

// The authorized registered profile of a scope at its current generation.
const HistoryProfile *current_profile(const ChainPtr &chain, const Scope &scope,
                                      const QByteArray &generation) {
    const auto *profile = chain->owner.history ? chain->owner.history(scope) : nullptr;
    return profile && profile->snapshot && profile->snapshot->scope == scope &&
                   profile->snapshot->generation == generation
               ? profile
               : nullptr;
}

// Current authority, rechecked inside each readback turn before any read (175 A L90-91).
Status readback_authority(const ChainPtr &chain, Action action, const Scope &scope) {
    if (!chain->owner.inputs.current_authority)
        return Status::unavailable;
    switch (chain->owner.inputs.current_authority(action, scope)) {
    case Authorization::allowed:
        return Status::committed;
    case Authorization::denied:
        return Status::denied;
    case Authorization::unavailable:
        break;
    }
    return Status::unavailable;
}

// One candidate observation from the registered adapter; #780 qualifies its own.
std::variant<CutObservation, Status> observe(const HistoryProfile &profile,
                                             const CutRequest &request) {
    auto observed = profile.snapshot->history.observe_cut(request);
    if (const auto *failure = std::get_if<HistoryFailure>(&observed))
        return cut_failure(*failure);
    return std::get<CutObservation>(std::move(observed));
}

// --- Explicit import (r3 L48, 175 A F1). -------------------------------------------------

struct ImportFacts {
    Status refusal{Status::committed};
    std::optional<SourceRow> source;
    std::optional<RetainedIntent> retained;
};

void run_import(const ChainPtr &chain, BeginHistory begin) {
    auto facts = std::make_shared<ImportFacts>();
    chain->turn(
        [chain, begin, facts](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            const auto &scope = chain->selection.scope;
            facts->refusal = readback_authority(chain, Action::import, scope);
            if (facts->refusal == Status::committed)
                facts->source = read_source(session, scope);
            if (facts->refusal == Status::committed &&
                (!facts->source || facts->source->fence != chain->selection.fence)) {
                facts->refusal = Status::stale;
            } else if (facts->refusal == Status::committed) {
                // One installation-wide operation key (r3 S7).
                const auto rows = session.execute(
                    {"SELECT provider,account,stream,purpose,intent FROM "
                     "main.subathon_intake_operations WHERE installation=? AND operation_ref=?",
                     {scope.installation, begin.key}});
                if (!rows.isEmpty()) {
                    const auto &r = rows.front();
                    const bool same_scope = r[0].toByteArray() == scope.provider &&
                                            r[1].toByteArray() == scope.account &&
                                            r[2].toByteArray() == scope.stream;
                    // Retained same-scope intent is disclosed (as a match or a mismatch)
                    // only under current Inspect authority, as #780 does (V288I-4).
                    if (same_scope)
                        facts->refusal = readback_authority(chain, Action::inspect, scope);
                    if (facts->refusal == Status::committed) {
                        facts->retained = decode_intent(r[4].toByteArray());
                        if (!same_scope || r[3].toInt() != int(HistoryPurpose::import) ||
                            !facts->retained)
                            facts->refusal = Status::conflict;
                    }
                }
            }
            session.commit();
            return true;
        },
        [chain, begin, facts](SqliteWorkResult work) {
            if (facts->refusal != Status::committed) {
                chain->finish({facts->refusal}, std::move(work));
                return;
            }
            chain->later([chain, begin, facts] {
                const auto &selection = chain->selection;
                const auto &source = *facts->source;
                const QByteArray date = begin.local_date
                                            ? begin.local_date->toString(Qt::ISODate).toUtf8()
                                            : QByteArray{};
                std::optional<qint64> start;
                if (const auto &retained = facts->retained) {
                    // An exact retry reuses the retained date, zone and UTC bound; a different
                    // one conflicts on the same key (r3 S7, #780 E5).
                    if (retained->local_date != date || retained->zone_id != begin.zone_id ||
                        retained->zone_basis != begin.zone_basis) {
                        chain->refuse(Status::conflict);
                        return;
                    }
                    start = retained->start;
                } else if (!(start = resolve_start(chain->owner.inputs,
                                                   begin.local_date.value_or(QDate{}),
                                                   begin.zone_id, begin.zone_basis))) {
                    chain->refuse(Status::invalid_import_date);
                    return;
                }
                const auto *profile =
                    current_profile(chain, selection.scope, source.fence.generation);
                if (!profile) {
                    chain->refuse(Status::stale);
                    return;
                }
                const Selection current{selection.scope, source.fence, selection.profile};
                const CutRequest selected{current, CutPurpose::import_upper, source.frontier};
                // The candidate echo is the retained cut on an exact retry, never a fresh
                // reading (288.20); otherwise the adapter's own observation, which #780
                // observes again and qualifies. Route authority is reacquired right before
                // the candidate observation.
                if (const auto access = readback_authority(chain, Action::import, selection.scope);
                    access != Status::committed) {
                    chain->refuse(access);
                    return;
                }
                std::variant<CutObservation, Status> observed =
                    facts->retained
                        ? std::variant<CutObservation, Status>{CutObservation{
                              selected, facts->retained->upper, facts->retained->boundary}}
                        : observe(*profile, selected);
                if (const auto *status = std::get_if<Status>(&observed)) {
                    chain->refuse(*status);
                    return;
                }
                const auto &echo = std::get<CutObservation>(observed);
                const OperationIntent intent{selection.scope,
                                             begin.key,
                                             source.fence.epoch,
                                             source.fence.policy_revision,
                                             source.fence.generation,
                                             std::nullopt,
                                             date,
                                             begin.zone_id,
                                             begin.zone_basis,
                                             *start,
                                             import_interval,
                                             echo.cut,
                                             selection.profile,
                                             retained_authority,
                                             retained_authority,
                                             HistoryPurpose::import,
                                             std::nullopt,
                                             source.fence.revision};
                // Refuse an over-limit intent before #780 makes a second cut call (#288 S9).
                const auto checked = detail::checked_operation_document(intent);
                if (const auto *error = std::get_if<HistoryStatus>(&checked)) {
                    chain->refuse(history_status(*error));
                    return;
                }
                const HistoryRequest candidate{current,      begin.key,       1,
                                               std::nullopt, source.frontier, import_interval,
                                               echo.cut,     *start};
                const auto status =
                    open_history_import(chain->owner.writer, chain->owner.inputs, *profile,
                                        {selected, intent, source.cursor, source.fence}, candidate,
                                        echo, chain->owner.cut);
                IntakeResult result{status};
                if (status == Status::committed || status == Status::exact_replay)
                    result.resolved_utc_start = *start;
                chain->finish(result);
            });
        });
}

// The #780 page bounds, enforced before a submission is framed or compared.
bool within_page_bounds(const Page &page) {
    if (page.items.size() > 16 || (page.next && page.next->size() > detail::reference_limit))
        return false;
    qsizetype bytes = 5;
    for (const auto &item : page.items) {
        if (!detail::bounded(item.normalized, detail::item_limit))
            return false;
        bytes += item.normalized.size() + 4;
    }
    return bytes <= detail::page_limit;
}

// Field-for-field equality of a complete typed page submission.
bool same_page(const Page &a, const Page &b) {
    const auto cut = [](const QualifiedCut &x, const QualifiedCut &y) {
        return x.format == y.format && x.position_namespace == y.position_namespace &&
               x.position == y.position && x.qualified_generation == y.qualified_generation &&
               x.proof == y.proof;
    };
    const auto &p = a.request, &q = b.request;
    const bool request = p.source.scope == q.source.scope && p.source.fence == q.source.fence &&
                         p.source.profile == q.source.profile && p.operation == q.operation &&
                         p.ordinal == q.ordinal && p.continuation == q.continuation &&
                         p.frontier == q.frontier && p.interval.start == q.interval.start &&
                         p.interval.end == q.interval.end &&
                         p.interval.membership_basis == q.interval.membership_basis &&
                         p.interval.order_basis == q.interval.order_basis &&
                         cut(p.upper, q.upper) && p.resolved_start_ms == q.resolved_start_ms;
    const auto item = [](const Item &x, const Item &y) {
        return x.key == y.key && x.role == y.role &&
               x.identifier_namespace == y.identifier_namespace && x.identifier == y.identifier &&
               x.facts == y.facts && x.position == y.position &&
               x.membership_proof == y.membership_proof &&
               x.disjointness_proof == y.disjointness_proof && x.activity == y.activity &&
               x.source_time == y.source_time && x.evidence == y.evidence && x.kind == y.kind &&
               x.award_class == y.award_class && x.aggregate_metric == y.aggregate_metric &&
               x.normalized == y.normalized;
    };
    const auto range = [](const std::optional<RangeProof> &x, const std::optional<RangeProof> &y) {
        return x.has_value() == y.has_value() &&
               (!x || (x->meaning == y->meaning && x->lower == y->lower && x->upper == y->upper &&
                       x->proof == y->proof && x->loss_reason == y->loss_reason));
    };
    return request && std::ranges::equal(a.items, b.items, item) && a.next == b.next &&
           range(a.coverage, b.coverage);
}

// The protected P frame of a page (#780 project, connector_history_profile.cpp): item
// count, each normalized item, the next token and the coverage trailer (CV1 for catch-up,
// the range proof for import).
QByteArray page_document(const Page &page, const RetainedIntent &intent) {
    const auto frame = [](const QByteArray &bytes) {
        const auto size = qToBigEndian(quint32(bytes.size()));
        return QByteArray(reinterpret_cast<const char *>(&size), sizeof(size)) + bytes;
    };
    QByteArray trailer;
    if (const auto &range = page.coverage) {
        if (intent.purpose == HistoryPurpose::import)
            trailer = range->proof;
        else
            trailer = QByteArray("CV1") + char(range->meaning == Coverage::lost ? 1 : 0) +
                      char(intent.interval.start) + char(intent.interval.end) +
                      frame(intent.upper.format) + frame(intent.upper.position_namespace) +
                      frame(range->lower) + frame(range->upper) + frame(range->loss_reason) +
                      frame(range->proof);
    }
    const auto count = qToBigEndian(quint32(page.items.size()));
    QByteArray document =
        QByteArray("P") + QByteArray(reinterpret_cast<const char *>(&count), sizeof(count));
    for (const auto &item : page.items)
        document += frame(item.normalized);
    return document + frame(page.next.value_or(QByteArray{})) + frame(trailer);
}

// --- History pages (#780 page owner, 175 A F1/F2). --------------------------------------

struct PageFacts {
    Status refusal{Status::committed};
    std::optional<SourceRow> source;
    std::optional<RetainedIntent> intent;
    QByteArray intent_bytes;
    std::optional<QByteArray> gap, continuation;
    qint64 operation_revision{}, next_ordinal{}, gap_revision{};
    std::optional<QByteArray> retained_page, retained_continuation;
    // The current ordinal's page is already bound and not yet finalized.
    bool bound{};
    QByteArray bound_page;
};

struct PageRun {
    Page page;
    AdmittedHistoryRequest binding;
    PageQualification qualified;
    qint64 next{};
};

void finish_page(const ChainPtr &chain, std::shared_ptr<PageRun> run) {
    chain->later([chain, run] {
        const auto outcome = finalize_history_page(chain->owner.writer, chain->owner.inputs,
                                                   *run->qualified.qualified);
        chain->finish(
            {outcome.status == Status::exact_replay ? Status::committed : outcome.status});
    });
}

// Each slot after the durable prefix runs its own item units; unidentified input takes
// its bounded quarantine slot (r3 L50).
void next_slot(const ChainPtr &chain, std::shared_ptr<PageRun> run) {
    if (run->next >= run->page.items.size()) {
        finish_page(chain, run);
        return;
    }
    const auto index = run->next++;
    const auto &item = run->page.items[index];
    const auto &request = run->binding.request;
    const PageSlot slot{request.operation, request.ordinal, index + 1};
    const auto accepted = [](Status status) {
        switch (status) {
        case Status::committed:
        case Status::exact_replay:
        case Status::held:
        case Status::linked:
        case Status::pending_original:
        case Status::pending_review:
        case Status::record_only:
        case Status::applied:
            return true;
        default:
            return false;
        }
    };
    if (!item.identifier) {
        auto status = std::make_shared<QuarantineStatus>(QuarantineStatus::stale);
        auto access = std::make_shared<Status>(Status::committed);
        chain->turn(
            [chain, run, slot, item, status, access](SqliteWorkContext context) -> QVariant {
                const auto session = context.begin();
                const auto &binding = run->binding;
                *access = readback_authority(chain, Action::page, binding.request.source.scope);
                if (*access != Status::committed) {
                    session.commit();
                    return true;
                }
                auto args = scope_values(binding.request.source.scope);
                args.append({binding.request.operation, binding.request.ordinal});
                const auto rows = session.execute(
                    {"SELECT page FROM main.subathon_intake_pages p JOIN "
                     "main.subathon_intake_operations o USING(installation,operation_ref) "
                     "WHERE o.installation=? AND o.provider=? AND o.account=? AND o.stream=? "
                     "AND o.operation_ref=? AND p.ordinal=?",
                     args});
                // A resumed slot keeps its retained arrival instead of sampling again.
                auto key = scope_values(binding.request.source.scope);
                key.append(item.key);
                const auto retained = session.execute(
                    {"SELECT arrival_ms FROM main.subathon_intake_entries WHERE installation=? "
                     "AND provider=? AND account=? AND stream=? AND intake_ref=?",
                     key});
                const auto arrived =
                    retained.size() == 1
                        ? retained.front().front().toLongLong()
                        : chain->owner.inputs.capture(item).arrival.server_timestamp_utc_ms;
                if (rows.size() == 1)
                    *status = stage_quarantine(
                        session,
                        {binding.request.source.scope, item.key, item.normalized, "unidentified",
                         arrived, binding.request.source.fence,
                         QuarantinePageSlot{slot, binding.operation_revision, binding.gap_revision,
                                            binding.request.continuation.value_or(QByteArray{}),
                                            rows.front().front().toByteArray()}});
                // A staged slot commits; a replay or a refusal before any write ends as an
                // acknowledged read-only turn.
                session.commit();
                return true;
            },
            [chain, run, status, access](SqliteWorkResult work) {
                if (*access != Status::committed) {
                    chain->finish({*access}, std::move(work));
                    return;
                }
                if (*status != QuarantineStatus::staged &&
                    *status != QuarantineStatus::exact_replay) {
                    chain->finish({*status == QuarantineStatus::quarantine_full
                                       ? Status::quarantine_full
                                       : Status::conflict},
                                  std::move(work));
                    return;
                }
                next_slot(chain, run);
            });
        return;
    }
    PhaseInput receipt{request.source, item.key};
    receipt.slot = slot;
    receipt.slot_evidence = run->qualified.slot_evidence.value(index);
    run_item_units(chain, item, std::move(receipt), false,
                   [chain, run, accepted](IntakeResult result, IntakeTerminal terminal) {
                       if (!accepted(result.status)) {
                           chain->finish(result, std::move(terminal));
                           return;
                       }
                       next_slot(chain, run);
                   });
}

void page_route(const ChainPtr &chain, Page page) {
    auto facts = std::make_shared<PageFacts>();
    chain->turn(
        [chain, page, facts](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            const auto &scope = chain->selection.scope;
            facts->refusal = readback_authority(chain, Action::page, scope);
            if (facts->refusal != Status::committed) {
                session.commit();
                return true;
            }
            facts->source = read_source(session, scope);
            auto args = scope_values(scope);
            args.append(page.request.operation);
            const auto rows = session.execute(
                {"SELECT revision,intent,gap_ref,next_ordinal,continuation,epoch,policy_revision "
                 "FROM main.subathon_intake_operations WHERE installation=? AND provider=? AND "
                 "account=? AND stream=? AND operation_ref=?",
                 args});
            if (!facts->source || facts->source->fence != chain->selection.fence ||
                rows.size() != 1) {
                facts->refusal = Status::stale;
            } else {
                const auto &r = rows.front();
                facts->operation_revision = r[0].toLongLong();
                facts->intent_bytes = r[1].toByteArray();
                facts->intent = decode_intent(facts->intent_bytes);
                if (!r[2].isNull())
                    facts->gap = r[2].toByteArray();
                facts->next_ordinal = r[3].toLongLong();
                if (!r[4].isNull())
                    facts->continuation =
                        r[4].toByteArray().isNull() ? QByteArray("", 0) : r[4].toByteArray();
                if (!facts->intent)
                    facts->refusal = Status::unproved;
                if (facts->gap) {
                    auto gap = scope_values(scope);
                    gap.append({r[5], *facts->gap, r[6]});
                    const auto revision = session.execute(
                        {"SELECT revision FROM main.subathon_intake_gaps WHERE installation=? AND "
                         "provider=? AND account=? AND stream=? AND epoch=? AND gap_ref=? AND "
                         "policy_revision=?",
                         gap});
                    if (revision.size() == 1)
                        facts->gap_revision = revision.front().front().toLongLong();
                }
                {
                    auto key = scope_values(scope);
                    key.append({page.request.operation, facts->next_ordinal});
                    const auto current = session.execute(
                        {"SELECT p.outcome,p.page FROM main.subathon_intake_pages p JOIN "
                         "main.subathon_intake_operations o USING(installation,operation_ref) "
                         "WHERE o.installation=? AND o.provider=? AND o.account=? AND o.stream=? "
                         "AND o.operation_ref=? AND p.ordinal=?",
                         key});
                    facts->bound = current.size() == 1 && current.front().front().toInt() == 0;
                    if (facts->bound)
                        facts->bound_page = current.front()[1].toByteArray();
                }
                if (page.request.ordinal < facts->next_ordinal) {
                    auto key = scope_values(scope);
                    key.append({page.request.operation, page.request.ordinal});
                    const auto retained = session.execute(
                        {"SELECT p.page,p.expected_continuation FROM main.subathon_intake_pages p "
                         "JOIN "
                         "main.subathon_intake_operations o USING(installation,operation_ref) "
                         "WHERE o.installation=? AND o.provider=? AND o.account=? AND o.stream=? "
                         "AND o.operation_ref=? AND p.ordinal=?",
                         key});
                    if (retained.size() == 1)
                        facts->retained_page = retained.front().front().toByteArray();
                    if (retained.size() == 1 && !retained.front()[1].isNull())
                        facts->retained_continuation = retained.front()[1].toByteArray();
                }
            }
            session.commit();
            return true;
        },
        [chain, page, facts](SqliteWorkResult work) {
            if (facts->refusal != Status::committed) {
                chain->finish({facts->refusal}, std::move(work));
                return;
            }
            chain->later([chain, page, facts] {
                const auto &selection = chain->selection;
                const auto &source = *facts->source;
                const auto *profile =
                    current_profile(chain, selection.scope, source.fence.generation);
                if (!profile) {
                    chain->refuse(Status::stale);
                    return;
                }
                const auto &intent = *facts->intent;
                const bool importing = intent.purpose == HistoryPurpose::import;
                // Page-route order (288.30): shape first. The endpoint kinds are fixed by the
                // purpose and the exact UTC start belongs to import only (r3 L178, L251).
                const auto &interval = page.request.interval;
                if (interval.start != (importing ? Endpoint::inclusive : Endpoint::exclusive) ||
                    interval.end != (importing ? Endpoint::exclusive : Endpoint::inclusive) ||
                    page.request.resolved_start_ms.has_value() != importing) {
                    chain->refuse(Status::invalid_input);
                    return;
                }
                // Rebind from the authorized source and operation; the command is an echo.
                AdmittedHistoryRequest binding{
                    {{selection.scope, source.fence, selection.profile},
                     page.request.operation,
                     facts->next_ordinal,
                     facts->continuation,
                     importing ? std::nullopt : source.frontier,
                     intent.interval,
                     intent.upper,
                     importing ? std::optional{intent.start} : std::nullopt},
                    intent.purpose,
                    source.cursor,
                    facts->intent_bytes,
                    facts->gap,
                    facts->operation_revision,
                    facts->gap_revision,
                    profile->snapshot->registry_revision};
                // Whether the page equals its stored record: the request rebuilt from durable
                // state and the stored P frame. With no reconstructible qualification, an
                // unchanged page is a stale basis and a changed one a conflict (V288I-23).
                const auto unchanged = [&](HistoryRequest stored,
                                           const std::optional<QByteArray> &continuation,
                                           const QByteArray &bytes) {
                    stored.source = {selection.scope, page.request.source.fence, intent.capability};
                    stored.ordinal = page.request.ordinal;
                    stored.continuation = continuation;
                    auto expected = page;
                    expected.request = std::move(stored);
                    return same_page(expected, page) && page_document(page, intent) == bytes;
                };
                if (facts->retained_page) {
                    // An earlier page replays only with its complete immutable input, under
                    // current Inspect authority: within the page bounds, field for field equal
                    // to the authorized reconstruction of its retained qualification, and
                    // framing to the stored page (V288I-1, V288I-7).
                    if (const auto access =
                            readback_authority(chain, Action::inspect, selection.scope);
                        access != Status::committed) {
                        chain->refuse(access);
                        return;
                    }
                    if (!within_page_bounds(page)) {
                        chain->refuse(Status::limit_exceeded);
                        return;
                    }
                    auto original = binding;
                    original.request = page.request;
                    original.operation_revision -= facts->next_ordinal - page.request.ordinal;
                    auto current = original;
                    current.request.source.fence = source.fence;
                    const RetainedPageRequest retained{
                        original, current, *facts->retained_page, {}};
                    const auto recovered =
                        profile->reconstruct ? profile->reconstruct(retained) : std::nullopt;
                    // A catch-up page's lower coverage bound is its frontier before.
                    auto stored = binding.request;
                    if (!importing)
                        stored.frontier = page.coverage ? std::optional{page.coverage->lower}
                                                        : page.request.frontier;
                    if (!recovered) {
                        chain->refuse(
                            unchanged(stored, facts->retained_continuation, *facts->retained_page)
                                ? Status::stale
                                : Status::conflict);
                        return;
                    }
                    if (!same_page(recovered->page, page) ||
                        page_document(page, intent) != *facts->retained_page) {
                        chain->refuse(Status::conflict);
                        return;
                    }
                    const auto replay = reconstruct_history_page(
                        chain->owner.writer, chain->owner.inputs, *profile, retained);
                    chain->finish({replay.status == Status::committed ? Status::exact_replay
                                                                      : replay.status});
                    return;
                }
                if (facts->bound) {
                    // A page bound in an earlier run resumes only with the same complete typed
                    // submission as its retained qualification, under current Inspect
                    // authority (288.20 exact repeat).
                    if (const auto access =
                            readback_authority(chain, Action::inspect, selection.scope);
                        access != Status::committed) {
                        chain->refuse(access);
                        return;
                    }
                    const auto recovered =
                        profile->reconstruct
                            ? profile->reconstruct({binding, binding, facts->bound_page, {}})
                            : std::nullopt;
                    if (!within_page_bounds(page)) {
                        chain->refuse(Status::limit_exceeded);
                        return;
                    }
                    if (!recovered) {
                        chain->refuse(
                            unchanged(binding.request, facts->continuation, facts->bound_page)
                                ? Status::stale
                                : Status::conflict);
                        return;
                    }
                    if (!same_page(recovered->page, page) ||
                        page_document(page, intent) != facts->bound_page) {
                        chain->refuse(Status::conflict);
                        return;
                    }
                }
                auto run = std::make_shared<PageRun>(PageRun{page, binding, {}, 0});
                run->qualified =
                    qualify_history_page(chain->owner.writer, chain->owner.inputs, *profile,
                                         binding, {page, intent.purpose, facts->gap});
                if (run->qualified.status != Status::committed || !run->qualified.qualified) {
                    chain->refuse(run->qualified.status);
                    return;
                }
                // Recovery selects its unfinished phase from durable readback: a page bound
                // in an earlier run is not bound again (bind would compare a fresh sample
                // with retained quarantine slots), and every slot replays its units from the
                // retained receipt and capture so a pending evidence, capture or application
                // unit resumes before finalization (V288I-9).
                if (!facts->bound) {
                    const auto bound = bind_history_page(chain->owner.writer, chain->owner.inputs,
                                                         *run->qualified.qualified);
                    if (bound.status != Status::committed && bound.status != Status::exact_replay) {
                        chain->refuse(bound.status);
                        return;
                    }
                }
                run->next = 0;
                next_slot(chain, run);
            });
        });
}

// --- Handoff and legacy adoption (#780 commit_history_handoff, 175 A F4). ---------------

struct Side {
    Scope scope;
    SourceRow source;
    QByteArray successor;
    const HistoryProfile *profile{};
    CutRequest request;
};

struct TransitionFacts {
    Status refusal{Status::committed};
    QList<std::optional<SourceRow>> sources;
    qint64 policy_head{};
};

void transition_route(const ChainPtr &chain, Baseline transition) {
    const bool legacy = transition.purpose == CutPurpose::legacy_adoption;
    // Baseline.mode is an echo of the trusted configuration's approved successor mode
    // (175 A L93-94), refused as #811 does (connector_intake_start.cpp:1279, :1340).
    if ((!legacy && (transition.purpose != CutPurpose::new_only_handoff || !transition.previous)) ||
        transition.mode != chain->owner.startup.configuration.mode) {
        chain->refuse(Status::invalid_input);
        return;
    }
    // Side 0 is the old (or adopted) source, side 1 the handoff target.
    QList<Scope> scopes{legacy ? chain->selection.scope : transition.previous->scope};
    if (!legacy)
        scopes.append(chain->selection.scope);
    auto facts = std::make_shared<TransitionFacts>();
    chain->turn(
        [chain, scopes, facts](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            for (const auto &scope : scopes)
                if (const auto access = readback_authority(chain, Action::baseline, scope);
                    access != Status::committed && facts->refusal == Status::committed)
                    facts->refusal = access;
            if (facts->refusal != Status::committed) {
                session.commit();
                return true;
            }
            for (const auto &scope : scopes)
                facts->sources.append(read_source(session, scope));
            const auto rows = session.execute(
                {"SELECT max(revision) FROM main.subathon_intake_policies WHERE installation=?",
                 {chain->selection.scope.installation}});
            facts->policy_head = rows.isEmpty() ? 0 : rows.front().front().toLongLong();
            session.commit();
            return true;
        },
        [chain, transition, scopes, facts, legacy](SqliteWorkResult work) {
            if (facts->refusal != Status::committed) {
                chain->finish({facts->refusal}, std::move(work));
                return;
            }
            // Each selection echo must match its side's actual retained head.
            const auto &target = facts->sources.back();
            if (!target || target->fence != chain->selection.fence ||
                (!legacy && (!facts->sources.front() ||
                             facts->sources.front()->fence != transition.previous->fence))) {
                chain->finish({Status::stale}, std::move(work));
                return;
            }
            chain->later([chain, transition, scopes, facts, legacy] {
                QList<Side> sides;
                for (qsizetype i = 0; i < scopes.size(); ++i) {
                    const auto &source = *facts->sources[i];
                    const auto successor = chain->owner.successor
                                               ? chain->owner.successor(scopes[i], source.fence)
                                               : std::nullopt;
                    if (!successor) {
                        chain->refuse(Status::unproved);
                        return;
                    }
                    const Fence next{source.fence.epoch + 1, source.fence.revision + 1,
                                     facts->policy_head + 1, *successor};
                    const auto *profile = current_profile(chain, scopes[i], *successor);
                    if (!profile) {
                        chain->refuse(Status::stale);
                        return;
                    }
                    sides.append({scopes[i],
                                  source,
                                  *successor,
                                  profile,
                                  {{scopes[i], next, chain->selection.profile},
                                   transition.purpose,
                                   source.frontier}});
                }
                // Candidate echoes come from one observation of each side's own adapter;
                // #780 observes again and qualifies its own invocations.
                QList<CutObservation> echoes;
                QList<ObservedCut> observed;
                // The full baseline scope set (every side and member, as #780 authorizes it)
                // is checked first and reacquired immediately before each adapter call, so no
                // side is observed after any applicable authority lapses (V288I-4, V288I-10).
                const auto all_authorized = [&]() {
                    for (const auto &side : sides)
                        if (const auto access =
                                readback_authority(chain, Action::baseline, side.scope);
                            access != Status::committed)
                            return access;
                    for (const auto &member : transition.members)
                        if (const auto access =
                                readback_authority(chain, Action::baseline, member.scope);
                            access != Status::committed)
                            return access;
                    return Status::committed;
                };
                for (const auto &side : sides) {
                    if (const auto access = all_authorized(); access != Status::committed) {
                        chain->refuse(access);
                        return;
                    }
                    auto &adapter = side.profile->snapshot->history;
                    auto cut = adapter.observe_cut(side.request);
                    if (const auto *failure = std::get_if<HistoryFailure>(&cut)) {
                        chain->refuse(cut_failure(*failure));
                        return;
                    }
                    echoes.append(std::get<CutObservation>(cut));
                    observed.append({side.profile->cut_invocations + 1, &adapter, echoes.back()});
                }
                const auto &validators = chain->owner.handoff;
                const auto old =
                    validators.old_side ? validators.old_side(observed.front()) : std::nullopt;
                std::optional<NewSide> incoming;
                if (!legacy && old && validators.new_side)
                    incoming = validators.new_side(observed.back());
                const auto proof = old && validators.relation && (legacy || incoming)
                                       ? validators.relation(*old, incoming)
                                       : std::nullopt;
                if (!proof || proof->isEmpty()) {
                    chain->refuse(Status::unproved);
                    return;
                }
                const auto &configuration = chain->owner.startup.configuration;
                const auto mode = configuration.mode == CatchUpMode::review ? "review"
                                  : configuration.mode == CatchUpMode::automatic
                                      ? "automatic"
                                      : "record_without_credit";
                const auto frame = [](const QByteArray &bytes) {
                    const auto size = qToBigEndian(quint32(bytes.size()));
                    return QByteArray(reinterpret_cast<const char *>(&size), sizeof(size)) + bytes;
                };
                const auto purpose = legacy ? SourcePurpose::adoption : SourcePurpose::handoff;
                // One operation key per side: its scope and the approved successor.
                const auto history_ref = [&](const Side &side) {
                    return QByteArray(legacy ? "adoption:" : "handoff:") +
                           (frame(side.scope.provider) + frame(side.scope.account) +
                            frame(side.scope.stream))
                               .toHex() +
                           ":" + side.successor;
                };
                const auto &old_side = sides.front();
                SourceChange change{old_side.scope,
                                    old_side.source.fence,
                                    old_side.successor,
                                    frame(mode) + frame(configuration.revision) +
                                        frame(retained_authority),
                                    transition.members,
                                    cut_document(echoes.front()),
                                    history_ref(old_side),
                                    retained_authority,
                                    old_side.source.cursor,
                                    *proof,
                                    purpose,
                                    facts->policy_head};
                QList<const HistoryProfile *> profiles{old_side.profile};
                AdmittedHandoff admitted{
                    {}, {old_side.request}, {old_side.source.cut.value_or(QByteArray{})}};
                if (!legacy) {
                    const auto &next = sides.back();
                    change.affected_sources.append({next.scope, next.source.fence, next.successor,
                                                    cut_document(echoes.back()), history_ref(next),
                                                    retained_authority, next.source.cursor, *proof,
                                                    purpose});
                    profiles.append(next.profile);
                    admitted.selected.append(next.request);
                    admitted.prior_cuts.append(next.source.cut.value_or(QByteArray{}));
                }
                admitted.change = std::move(change);
                if (const auto access = all_authorized(); access != Status::committed) {
                    chain->refuse(access);
                    return;
                }
                const auto outcome =
                    commit_history_handoff(chain->owner.writer, chain->owner.inputs, profiles,
                                           admitted, echoes, validators);
                // Any decisive unit that is not normally acknowledged (rollback or veto, COMMIT
                // ack loss, post-COMMIT throw) relays its actual completion with no result
                // (175 A L53-57). A refusal before that unit carries only its status.
                if (outcome.work && !acknowledged(*outcome.work)) {
                    chain->stop(*outcome.work);
                    return;
                }
                if (outcome.status != Status::committed) {
                    chain->refuse(outcome.status);
                    return;
                }
                std::optional<IntakeTerminal> terminal;
                if (outcome.work)
                    terminal = *outcome.work;
                chain->finish({outcome.status}, std::move(terminal));
            });
        });
}

// --- Connection gap and its catch-up (r3 L49, 175 A L175-190, README C-8). --------------

// Reads the selected source in a read-only turn, then continues on the owner thread.
// With `key`, the same turn also reads that installation-wide operation: a same-scope
// operation is disclosed only under current Inspect authority, and any other one is a
// conflict.
void with_source(const ChainPtr &chain, Action action,
                 std::function<void(const SourceRow &, const std::optional<RetainedIntent> &)> next,
                 std::optional<QByteArray> key = {}) {
    auto source = std::make_shared<std::optional<SourceRow>>();
    auto access = std::make_shared<Status>(Status::committed);
    auto retained = std::make_shared<std::optional<RetainedIntent>>();
    chain->turn(
        [chain, source, access, action, key, retained](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            const auto &scope = chain->selection.scope;
            *access = readback_authority(chain, action, scope);
            if (*access == Status::committed)
                *source = read_source(session, scope);
            if (*access == Status::committed && key) {
                const auto rows = session.execute(
                    {"SELECT provider,account,stream,intent FROM main.subathon_intake_operations "
                     "WHERE installation=? AND operation_ref=?",
                     {scope.installation, *key}});
                if (!rows.isEmpty()) {
                    const auto &r = rows.front();
                    if (r[0].toByteArray() != scope.provider ||
                        r[1].toByteArray() != scope.account || r[2].toByteArray() != scope.stream)
                        *access = Status::conflict;
                    else if ((*access = readback_authority(chain, Action::inspect, scope)) ==
                                 Status::committed &&
                             !(*retained = decode_intent(r[3].toByteArray())))
                        *access = Status::conflict;
                }
            }
            session.commit();
            return true;
        },
        [chain, source, access, retained, next = std::move(next)](SqliteWorkResult work) {
            if (*access != Status::committed) {
                chain->finish({*access}, std::move(work));
                return;
            }
            if (!*source || (*source)->fence != chain->selection.fence) {
                chain->finish({Status::stale}, std::move(work));
                return;
            }
            chain->later([source, retained, next] { next(**source, *retained); });
        });
}

// OpenGap: G opens at the last contiguous live frontier. The owner selects G's upper with
// its own gap-upper observation at the fence G produces (README C-8, #780 :753, :804-812).
void gap_route(const ChainPtr &chain, OpenGap gap) {
    with_source(chain, Action::gap, [chain, gap](const SourceRow &source, const auto &) {
        const auto &scope = chain->selection.scope;
        const auto *profile = current_profile(chain, scope, source.fence.generation);
        const auto successor =
            chain->owner.successor ? chain->owner.successor(scope, source.fence) : std::nullopt;
        if (!profile || !successor || !source.frontier) {
            chain->refuse(!profile ? Status::stale : Status::unproved);
            return;
        }
        const CutRequest selected{{scope,
                                   {source.fence.epoch, source.fence.revision + 1,
                                    source.fence.policy_revision, *successor},
                                   chain->selection.profile},
                                  CutPurpose::gap_upper,
                                  source.frontier};
        if (const auto access = readback_authority(chain, Action::gap, scope);
            access != Status::committed) {
            chain->refuse(access);
            return;
        }
        const auto observed = observe(*profile, selected);
        if (const auto *status = std::get_if<Status>(&observed)) {
            chain->refuse(*status);
            return;
        }
        const auto &cut = std::get<CutObservation>(observed);
        const auto &snapshot = *profile->snapshot;
        if (cut.boundary != Endpoint::inclusive || !cut.cut.position || !snapshot.validate_cut ||
            !snapshot.validate_cut(source.fence, selected, cut)) {
            chain->refuse(Status::unproved);
            return;
        }
        const GapOpening opening{scope,
                                 source.fence,
                                 gap.key,
                                 *successor,
                                 *source.frontier,
                                 *cut.cut.position,
                                 source.cursor,
                                 {},
                                 cut_document(cut)};
        chain->finish({open_history_gap(chain->owner.writer, chain->owner.inputs, *profile, opening,
                                        gap, chain->owner.gap)});
    });
}

// BeginGapCatchUp: O binds the open G, the source's contiguous frontier and a qualified
// inclusive upper, with an authoritative absent initial token (175 A F2).
void catch_up_route(const ChainPtr &chain, BeginHistory begin) {
    with_source(
        chain, Action::catch_up,
        [chain, begin](const SourceRow &source, const std::optional<RetainedIntent> &retained) {
            const auto &scope = chain->selection.scope;
            const auto *profile = current_profile(chain, scope, source.fence.generation);
            if (!profile) {
                chain->refuse(Status::stale);
                return;
            }
            const Selection current{scope, source.fence, chain->selection.profile};
            const CutRequest selected{current, CutPurpose::gap_upper, source.frontier};
            if (const auto access = readback_authority(chain, Action::catch_up, scope);
                access != Status::committed) {
                chain->refuse(access);
                return;
            }
            // An exact retry compares its command with the retained intent and uses the
            // retained cut as its echo, never a fresh reading (288.20); #780 then takes its
            // retained path without a cut call.
            if (retained &&
                (retained->purpose != HistoryPurpose::catch_up || retained->gap != begin.gap)) {
                chain->refuse(Status::conflict);
                return;
            }
            const auto observed = retained ? std::variant<CutObservation, Status>{CutObservation{
                                                 selected, retained->upper, retained->boundary}}
                                           : observe(*profile, selected);
            if (const auto *status = std::get_if<Status>(&observed)) {
                chain->refuse(*status);
                return;
            }
            const auto &echo = std::get<CutObservation>(observed);
            const OperationIntent intent{scope,
                                         begin.key,
                                         source.fence.epoch,
                                         source.fence.policy_revision,
                                         source.fence.generation,
                                         std::nullopt,
                                         {},
                                         {},
                                         {},
                                         0,
                                         catch_up_interval,
                                         echo.cut,
                                         chain->selection.profile,
                                         retained_authority,
                                         retained_authority,
                                         HistoryPurpose::catch_up,
                                         begin.gap,
                                         source.fence.revision};
            if (const auto checked = detail::checked_operation_document(intent);
                std::holds_alternative<HistoryStatus>(checked)) {
                chain->refuse(history_status(std::get<HistoryStatus>(checked)));
                return;
            }
            // G's retained before-fence is not stored (the gap row has no source revision), so
            // the predecessor is revision - 1, the same identity #780 checks
            // (source.fence.revision - 1 == predecessor.revision); no schema change here.
            const Fence predecessor{source.fence.epoch, source.fence.revision - 1,
                                    source.fence.policy_revision, source.fence.generation};
            chain->finish({begin_history_catch_up(
                chain->owner.writer, chain->owner.inputs, *profile,
                {selected, intent, source.cursor, predecessor}, echo, chain->owner.cut)});
        },
        begin.key);
}
} // namespace

void run_history(const ChainPtr &chain, BeginHistory begin) {
    // A field foreign to the purpose is an invalid shape, refused before any read on first
    // requests and retries alike (r3 L178, L251; V288I-12): the gap ref is catch-up only,
    // the local date and zone are import only.
    const bool importing = begin.purpose == HistoryPurpose::import;
    if (importing ? begin.gap.has_value()
                  : (!begin.gap || begin.local_date || !begin.zone_id.isEmpty() ||
                     !begin.zone_basis.isEmpty())) {
        chain->refuse(Status::invalid_input);
        return;
    }
    if (importing) {
        run_import(chain, std::move(begin));
        return;
    }
    catch_up_route(chain, std::move(begin));
}

void run_gap(const ChainPtr &chain, OpenGap gap) { gap_route(chain, std::move(gap)); }

void run_page(const ChainPtr &chain, Page page) { page_route(chain, std::move(page)); }
void run_transition(const ChainPtr &chain, Baseline transition) {
    transition_route(chain, std::move(transition));
}

} // namespace owner
} // namespace subathon::server::connector_intake
