// SPDX-License-Identifier: GPL-3.0-or-later
#include "scene_publication.hpp"
#include "setup_status.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_scene_drafts.hpp"

#include <limits>
#include <sodium.h>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/sqlite_application_plans.hpp>

namespace subathon::server::program {
namespace {
using Ports = ScenePublicationPorts;
using Request = ScenePublicationRequest;
using Failure = ScenePublicationFailure;
using Result = ScenePublicationResult;

// A throw rolls the work back, and the caller gets unavailable.
void require(bool ok) {
    if (!ok)
        throw SceneDraftStorageError("Invalid publication state");
}
QByteArray bytes(const std::string &text) { return QByteArray::fromStdString(text); }

struct Owner {
    std::string installation, account, session;
    std::uint64_t rights = 0; // the revision of the permission graph
    bool operator==(const Owner &) const = default;
};
// The enrolled owner behind the request, from the session and the whole graph of this transaction.
// With `before`, the owner of that first check, it reads the session again but of the graph only
// its head. Every change of the graph moves the revision there, and a second whole read of many
// rights would not fit into the statements of one work.
std::variant<Failure, Owner> owner(const SqliteWorkSession &s, const Ports &ports,
                                   const SessionLookupRequest &proof,
                                   const Owner *before = nullptr) {
    AccountSessionReadScope scope;
    randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
    SqliteAccountSessionUnit accounts(s, scope);
    Owner who;
    using enum milestone::Access;
    switch (milestone::authorize(
        ports.current(), proof, accounts, ports.clock, [&](const ResolvedAccountSession &actor) {
            if (before) {
                who = {actor.installation_ref, actor.account_ref, actor.session_ref,
                       before->rights};
                const auto head = s.execute({"SELECT 1 FROM main.subathon_permission_head WHERE "
                                             "installation_ref=? AND owner_ref=? AND revision=?",
                                             {bytes(who.installation), bytes(who.account),
                                              encode_plan_revision_uint64(who.rights)}});
                return who == *before && head.size() == 1 ? permit : unavailable;
            }
            const auto trust = combined_permission_graph_trust();
            const auto read = SqlitePermissionGraphUnit(s, actor.installation_ref, trust).load();
            const auto *graph = std::get_if<StoredPermissionGraph>(&read);
            const auto access = setup::owner(graph, actor.account_ref);
            if (access == permit)
                who = {actor.installation_ref, actor.account_ref, actor.session_ref,
                       graph->revision};
            return access;
        })) {
    case permit:
        return who;
    case unauthorized:
        return Failure::unauthorized;
    case denied:
        return Failure::denied;
    case unavailable:
        break;
    }
    return Failure::unavailable;
}

Failure refused(SceneFreezeRefusal why) {
    return why == SceneFreezeRefusal::unsupported      ? Failure::unsupported
           : why == SceneFreezeRefusal::resource_limit ? Failure::resource_limit
                                                       : Failure::unavailable;
}

// Appends the one row of a fresh publication. The number is always bound: SQLite would choose a
// missing one by itself.
void append(const SqliteWorkSession &s, const Ports &ports, const Request &r, const Owner &who,
            const PublicationId &id, const FrozenScene &frozen) {
    const auto last = s.execute({"SELECT coalesce(max(ordinal),0) FROM "
                                 "main.subathon_scene_publications",
                                 {}})
                          .front()
                          .front()
                          .toLongLong();
    require(last >= 0 && last < std::numeric_limits<qlonglong>::max());
    const auto now = ports.clock.sample_current();
    const auto *time = std::get_if<SessionClockSample>(&now);
    require(time);
    const auto *draft = std::get_if<DraftId>(&r.from);
    const auto *source = std::get_if<PublicationId>(&r.from);
    const QVariant none;
    (void)s.execute(
        {"INSERT INTO main.subathon_scene_publications(ordinal,installation_ref,scene_id,"
         "publication_id,revision_id,route,draft_id,source_id,expected_id,actor_ref,operation_ref,"
         "permission_revision,utc_ms,projections,byte_length,sha256,frozen) "
         "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
         {last + 1, bytes(who.installation), bytes(r.scene.bytes), bytes(id.bytes),
          bytes(r.revision.bytes), draft ? 1 : 2, draft ? QVariant(bytes(draft->bytes)) : none,
          source ? QVariant(bytes(source->bytes)) : none,
          r.expected ? QVariant(bytes(r.expected->bytes)) : none, bytes(who.account),
          bytes(r.operation), encode_plan_revision_uint64(who.rights), qlonglong(time->now_utc_ms),
          frozen.projections, qlonglong(frozen.text.size()), frozen.sha256, frozen.text}});
    require(s.execute({"SELECT changes()", {}}).front().front().toLongLong() == 1);
}

// Everything that the answer needs is read and written here under the writer's lock.
Result decide(const SqliteWorkSession &s, const Ports &ports, const Request &r, const Owner &who) {
    const auto installation = bytes(who.installation), scene = bytes(r.scene.bytes);
    const auto *draft = std::get_if<DraftId>(&r.from);
    if (const auto kept = find_publication(
            s, "installation_ref=? AND actor_ref=? AND route=? AND operation_ref=?",
            {installation, bytes(who.account), draft ? 1 : 2, bytes(r.operation)})) {
        if (kept->scene != r.scene || kept->from != r.from || kept->revision != r.revision ||
            kept->expected != r.expected)
            return Failure::conflict;
        return PublishedScene{kept->id, kept->revision, true};
    }
    const auto live = live_head(s, installation, r.scene);
    if (live.has_value() != r.expected.has_value() || (live && live->first != *r.expected))
        return Failure::conflict;

    if (draft) {
        const auto saved = find_scene_draft(s, installation, r.scene, *draft);
        if (!saved || saved->head != r.revision)
            return Failure::conflict;
    }
    const auto *source = std::get_if<PublicationId>(&r.from);
    const QString one = "installation_ref=? AND scene_id=? AND publication_id=?";
    if (source) {
        const auto earlier = find_publication(s, one, {installation, scene, bytes(source->bytes)});
        if (!earlier || earlier->revision != r.revision)
            return Failure::conflict;
    }
    const auto revision = find_scene_revision(s, installation, r.scene, r.revision);
    require(revision && (!draft || revision->draft == *draft));
    if (source) {
        // Only the exact text that this content gave then may be shown again.
        const auto again = freeze_scene(revision->content, *source, ports.profile);
        if (const auto *why = std::get_if<SceneFreezeRefusal>(&again))
            return refused(*why);
        const auto &first = std::get<FrozenScene>(again);
        require(s.execute({"SELECT 1 FROM main.subathon_scene_publications WHERE " + one +
                               " AND projections=? AND byte_length=? AND sha256=? AND frozen=?",
                           {installation, scene, bytes(source->bytes), first.projections,
                            qlonglong(first.text.size()), first.sha256, first.text}})
                    .size() == 1);
    }
    const auto id = ports.fresh();
    require(id.bytes.size() == 16);
    const auto frozen = freeze_scene(revision->content, id, ports.profile);
    if (const auto *why = std::get_if<SceneFreezeRefusal>(&frozen))
        return refused(*why);
    append(s, ports, r, who, id, std::get<FrozenScene>(frozen));
    return PublishedScene{id, r.revision, false};
}

QVariant run(const SqliteWorkContext &context, const Ports &ports, const Request &request,
             Result &answer) {
    const auto s = context.begin();
    require(detail::CatalogWriterAccess::verified_release(s));
    const auto first = owner(s, ports, request.session);
    const auto *who = std::get_if<Owner>(&first);
    auto result = who ? decide(s, ports, request, *who) : Result(std::get<Failure>(first));
    if (who) { // once more, directly before the commit or the answer
        const auto last = owner(s, ports, request.session, who);
        if (const auto *failure = std::get_if<Failure>(&last))
            result = *failure;
    }
    const auto *entry = std::get_if<PublishedScene>(&result);
    if (entry && !entry->replayed)
        s.commit();
    else
        s.rollback();
    answer = std::move(result);
    return true;
}

// Only a confirmed commit or a confirmed rollback releases the answer of the work.
Result settled(const SqliteWorkResult &work, Result answer, bool current) {
    const auto *entry = std::get_if<PublishedScene>(&answer);
    const bool committed = work.transaction == TransactionOutcome::committed;
    const bool known = entry && !entry->replayed
                           ? committed && work.error == WorkError::none && work.value
                           : work.transaction == TransactionOutcome::rolled_back &&
                                 work.error == WorkError::not_committed;
    if (work.transaction == TransactionOutcome::outcome_unknown ||
        work.error == WorkError::uncertain_outcome || (committed && !known))
        return Failure::outcome_unknown;
    if (!known || !current)
        return Failure::unavailable;
    return answer;
}
} // namespace

PublicationId random_publication_id() {
    std::string id(16, '\0');
    randombytes_buf(id.data(), id.size());
    return {std::move(id)};
}

StorageError enqueue_scene_publication(ScenePublicationPorts ports, ScenePublicationRequest request,
                                       ScenePublicationCompletion done) {
    auto &writer = ports.writer;
    if (!done)
        return writer.enqueue_work({}, {});
    auto answer = std::make_shared<Result>(Failure::unavailable);
    return writer.enqueue_work(
        [answer, ports, request = std::move(request)](SqliteWorkContext context) {
            return run(context, ports, request, *answer);
        },
        [answer, current = ports.current, done = std::move(done)](const SqliteWorkResult &work) {
            done(work, settled(work, std::move(*answer), current()));
        });
}
} // namespace subathon::server::program
