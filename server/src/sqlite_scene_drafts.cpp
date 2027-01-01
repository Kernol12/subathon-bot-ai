// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_scene_drafts.hpp"
#include "scene_draft_codec.hpp"
#include "sqlite_migration_inspection.hpp"
#include <map>

namespace subathon::server {
namespace {
using Tx = TransactionOutcome;
using Key = std::pair<SceneId, DraftId>;
using RevisionKey = std::pair<SceneId, SceneRevisionId>;

void require(bool ok) {
    if (!ok)
        throw SceneDraftStorageError("Invalid scene storage state");
}

QByteArray blob(const auto &id) {
    require(!id.bytes.empty() && id.bytes.size() <= SceneStructureLimits::identity_bytes);
    return QByteArray::fromStdString(id.bytes);
}

QVariant base_id(const SceneDraftBase &base) {
    if (const auto *id = std::get_if<PublicationId>(&base))
        return blob(*id);
    return {};
}

// Only translate failures after the writer has established a known rollback.
// The executor owns uncertainty and must see it unchanged.
template <class F> auto guarded(const SqliteWorkSession &session, F operation) {
    try {
        return operation();
    } catch (const SqliteWorkFailure &failure) {
        if (failure.error() == WorkError::uncertain_outcome)
            throw;
        if (session.cleanup() == WorkError::uncertain_outcome)
            throw SqliteWorkFailure(WorkError::uncertain_outcome);
        throw SceneDraftStorageError("SQLite scene work failed");
    } catch (...) {
        if (session.cleanup() == WorkError::uncertain_outcome)
            throw SqliteWorkFailure(WorkError::uncertain_outcome);
        throw;
    }
}

// The bounded statements of one open transaction, for drafts and for publications.
struct Reads {
    SqliteWorkSession session_;
    QByteArray installation_;

    void changed(const SqlStatement &statement) {
        (void)session_.execute(statement);
        const auto count = session_.execute({"SELECT changes()", {}});
        require(count.size() == 1 && count.front().front().toLongLong() == 1);
    }

    // Both queries run under BEGIN IMMEDIATE. First select only bounded metadata.
    // A malformed row must not disappear through a WHERE predicate or a join.
    std::optional<SqlRow> fetch(const QString &fields, const QString &source, const QString &valid,
                                const QVariantList &key, qsizetype columns, const QString &sizes) {
        const auto meta = session_.execute(
            {"SELECT CASE WHEN " + valid + " THEN " + sizes + " ELSE -1 END " + source, key});
        if (meta.empty())
            return {};
        require(meta.size() == 1);
        const auto bytes = meta.front().front().toLongLong();
        require(bytes > 0);
        session_.preflight_result(1, columns * 8 + bytes);
        const auto rows = session_.execute({"SELECT " + fields + " " + source, key});
        require(rows.size() == 1 && rows.front().size() == columns);
        return rows.front();
    }

    std::optional<SceneDraftRecord> readDraft(const SceneId &scene, const DraftId &id) {
        const auto row = fetch(
            "head_id,base_id",
            "FROM main.subathon_scene_drafts d WHERE installation_ref=? AND scene_id=? AND "
            "draft_id=?",
            "typeof(head_id)='blob' AND length(head_id) BETWEEN 1 AND 65536 AND "
            "(base_id IS NULL OR (typeof(base_id)='blob' AND length(base_id) BETWEEN 1 AND 65536)) "
            "AND EXISTS(SELECT 1 FROM main.subathon_scene_revisions r WHERE "
            "r.installation_ref=d.installation_ref AND r.scene_id=d.scene_id AND "
            "r.draft_id=d.draft_id AND r.revision_id=d.head_id)",
            {installation_, blob(scene), blob(id)}, 2,
            "length(head_id)+coalesce(length(base_id),0)");
        if (!row)
            return {};
        SceneDraftRecord draft{scene, id, {row->at(0).toByteArray().toStdString()}, KnownNoLive{}};
        if (!row->at(1).isNull())
            draft.base = PublicationId{row->at(1).toByteArray().toStdString()};
        return draft;
    }

    std::optional<SceneRevisionRecord> readRevision(const SceneId &scene,
                                                    const SceneRevisionId &id) {
        const auto row =
            fetch("draft_id,parent_id,content",
                  "FROM main.subathon_scene_revisions r WHERE installation_ref=? AND scene_id=? "
                  "AND revision_id=?",
                  "typeof(draft_id)='blob' AND length(draft_id) BETWEEN 1 AND 65536 AND "
                  "typeof(content)='blob' AND length(content) BETWEEN 1 AND 18874368 AND "
                  "EXISTS(SELECT 1 FROM main.subathon_scene_drafts d WHERE "
                  "d.installation_ref=r.installation_ref "
                  "AND d.scene_id=r.scene_id AND d.draft_id=r.draft_id) AND "
                  "(parent_id IS NULL OR (typeof(parent_id)='blob' AND length(parent_id) BETWEEN 1 "
                  "AND 65536 "
                  "AND parent_id<>revision_id AND EXISTS(SELECT 1 FROM "
                  "main.subathon_scene_revisions p WHERE "
                  "p.installation_ref=r.installation_ref AND p.scene_id=r.scene_id AND "
                  "p.draft_id=r.draft_id "
                  "AND p.revision_id=r.parent_id)))",
                  {installation_, blob(scene), blob(id)}, 3,
                  "length(draft_id)+coalesce(length(parent_id),0)+length(content)");
        if (!row)
            return {};
        auto content = scene_storage::decode(row->at(2).toByteArray());
        require(content.scene == scene && content.revision == id);
        SceneRevisionRecord revision{
            std::move(content), {row->at(0).toByteArray().toStdString()}, {}};
        if (!row->at(1).isNull())
            revision.parent = SceneRevisionId{row->at(1).toByteArray().toStdString()};
        return revision;
    }
};

class Transaction final : public SceneDraftTransaction, Reads {
    std::map<Key, std::optional<SceneDraftRecord>> drafts_;
    std::map<RevisionKey, std::optional<SceneRevisionRecord>> revisions_;
    const SceneRevisionRecord *pending_ = nullptr;
    bool paired_ = false;

  public:
    Transaction(SqliteWorkSession session, QByteArray installation)
        : Reads{session, std::move(installation)} {
        require((detail::CatalogWriterAccess::verified_release(session_) ||
                 detail::CatalogWriterAccess::verified_v32(session_) ||
                 detail::CatalogWriterAccess::verified_v33(session_) ||
                 detail::CatalogWriterAccess::verified_v34(session_) ||
                 detail::CatalogWriterAccess::verified_v35(session_) ||
                 detail::CatalogWriterAccess::verified_v36(session_) ||
                 detail::CatalogWriterAccess::verified_v37(session_) ||
                 detail::CatalogWriterAccess::verified_v38(session_)) &&
                !installation_.isEmpty() && installation_.size() <= 4096 &&
                session_.execute({"SELECT 1 FROM main.subathon_account_installation "
                                  "WHERE singleton=1 AND installation_ref=?",
                                  {installation_}})
                        .size() == 1);
    }
    ~Transaction() override { (void)session_.cleanup(); }

    std::optional<SceneDraftRecord> find_draft(const SceneId &scene, const DraftId &id) override {
        return guarded(session_, [&] {
            session_.preflight_result(0, 0);
            const auto [it, inserted] = drafts_.try_emplace(Key{scene, id});
            if (inserted)
                it->second = readDraft(scene, id);
            return it->second;
        });
    }
    std::optional<SceneRevisionRecord> find_revision(const SceneId &scene,
                                                     const SceneRevisionId &id) override {
        return guarded(session_, [&] {
            session_.preflight_result(0, 0);
            const auto [it, inserted] = revisions_.try_emplace(RevisionKey{scene, id});
            if (inserted)
                it->second = readRevision(scene, id);
            return it->second;
        });
    }
    SceneDraftBase live_base(const SceneId &scene) override {
        return guarded(session_, [&]() -> SceneDraftBase {
            if (auto live = live_head(session_, installation_, scene))
                return std::move(live->first);
            return KnownNoLive{};
        });
    }
    void insert_revision(const SceneRevisionRecord &revision) override {
        guarded(session_, [&] {
            require(!pending_);
            const auto &c = revision.content;
            changed({"INSERT INTO main.subathon_scene_revisions "
                     "(installation_ref,scene_id,revision_id,draft_id,parent_id,content) "
                     "VALUES(?,?,?,?,?,?)",
                     {installation_, blob(c.scene), blob(c.revision), blob(revision.draft),
                      revision.parent ? QVariant(blob(*revision.parent)) : QVariant{},
                      scene_storage::encode(c)}});
            auto &stored = revisions_[{c.scene, c.revision}];
            stored = revision;
            pending_ = &*stored;
        });
    }
    void put_draft(const SceneDraftRecord &draft) override {
        guarded(session_, [&] {
            require(pending_ && !paired_ && pending_->content.scene == draft.scene &&
                    pending_->draft == draft.draft && pending_->content.revision == draft.head);
            const auto scene = blob(draft.scene);
            const auto id = blob(draft.draft);
            const auto head = blob(draft.head);
            const auto base = base_id(draft.base);
            if (pending_->parent)
                changed({"UPDATE main.subathon_scene_drafts SET head_id=? WHERE installation_ref=? "
                         "AND scene_id=? AND draft_id=? AND head_id=? AND base_id IS ?",
                         {head, installation_, scene, id, blob(*pending_->parent), base}});
            else
                changed({"INSERT INTO main.subathon_scene_drafts "
                         "(installation_ref,scene_id,draft_id,head_id,base_id) VALUES(?,?,?,?,?)",
                         {installation_, scene, id, head, base}});
            drafts_[{draft.scene, draft.draft}] = draft;
            paired_ = true;
        });
    }
    void commit() override {
        guarded(session_, [&] {
            require(paired_);
            session_.commit();
        });
    }
};

using Reply = std::variant<std::monostate, SceneDraftResult, SceneDraftStorageError>;

Reply terminal(const SqliteWorkResult &work, Reply reply) {
    if (work.transaction == Tx::outcome_unknown || work.error == WorkError::uncertain_outcome)
        return {};
    if (auto *result = std::get_if<SceneDraftResult>(&reply)) {
        const auto *accepted = std::get_if<SceneDraftAccepted>(result);
        if (accepted && !accepted->replayed) {
            if (work.transaction == Tx::committed && work.error == WorkError::none && work.value)
                return reply;
        } else if ((work.transaction == Tx::rolled_back &&
                    work.error == WorkError::not_committed) ||
                   (work.transaction == Tx::not_started &&
                    work.error == WorkError::missing_transaction))
            return reply;
    }
    if (work.transaction == Tx::committed)
        return {};
    return SceneDraftStorageError("Scene request did not complete");
}

template <class Request>
StorageError enqueue(SqliteWriter &writer, const QByteArray &installation, Request request,
                     DraftCompletion done) {
    if (!done)
        return writer.enqueue_work({}, {});
    auto slot = std::make_shared<Reply>();
    return writer.enqueue_work(
        [slot, id = QByteArray(installation.constData(), installation.size()),
         request = std::move(request)](SqliteWorkContext context) -> QVariant {
            SqliteSceneDraftRepository repository(context, id);
            SceneDrafts service(repository);
            if constexpr (std::is_same_v<Request, CreateSceneDraft>)
                *slot = service.create(request);
            else
                *slot = service.edit(request);
            return true;
        },
        [slot, done = std::move(done)](SqliteWorkResult work) {
            auto reply = terminal(work, std::move(*slot));
            done(std::move(work), std::move(reply));
        });
}
} // namespace

std::optional<SceneDraftRecord> find_scene_draft(const SqliteWorkSession &session,
                                                 const QByteArray &installation,
                                                 const SceneId &scene, const DraftId &draft) {
    return Reads{session, installation}.readDraft(scene, draft);
}
std::optional<SceneRevisionRecord> find_scene_revision(const SqliteWorkSession &session,
                                                       const QByteArray &installation,
                                                       const SceneId &scene,
                                                       const SceneRevisionId &revision) {
    return Reads{session, installation}.readRevision(scene, revision);
}

std::optional<StoredPublication> find_publication(const SqliteWorkSession &session,
                                                  const QString &which, const QVariantList &key) {
    const auto id = [](const QString &column) {
        return "typeof(" + column + ")='blob' AND length(" + column + ") BETWEEN 1 AND 256";
    };
    // The row is chosen first and checked then, so damage never reads as absence.
    const QString earlier = "SELECT e.publication_id FROM main.subathon_scene_publications e WHERE "
                            "e.installation_ref=p.installation_ref AND e.scene_id=p.scene_id AND "
                            "e.ordinal<p.ordinal ";
    const QString valid =
        "ordinal>0 AND " + id("scene_id") + " AND " + id("publication_id") + " AND " +
        id("revision_id") + " AND (expected_id IS NULL OR " + id("expected_id") +
        ") AND expected_id IS (" + earlier +
        "ORDER BY e.ordinal DESC LIMIT 1) AND EXISTS(SELECT 1 FROM main.subathon_scene_revisions r "
        "WHERE r.installation_ref=p.installation_ref AND r.scene_id=p.scene_id AND "
        "r.revision_id=p.revision_id AND (route=2 OR r.draft_id=p.draft_id)) AND "
        "CASE route WHEN 1 THEN source_id IS NULL AND " +
        id("draft_id") + " WHEN 2 THEN draft_id IS NULL AND " + id("source_id") + " AND EXISTS(" +
        earlier + "AND e.publication_id=p.source_id AND e.revision_id=p.revision_id) ELSE 0 END";
    const auto row = Reads{session, {}}.fetch(
        "scene_id,publication_id,revision_id,coalesce(draft_id,source_id),expected_id,route",
        "FROM main.subathon_scene_publications p WHERE " + which, valid, key, 6,
        "length(scene_id)+length(publication_id)+length(revision_id)+"
        "length(coalesce(draft_id,source_id))+coalesce(length(expected_id),0)");
    if (!row)
        return {};
    const auto text = [&](qsizetype cell) { return row->at(cell).toByteArray().toStdString(); };
    StoredPublication found{{text(0)}, {text(1)}, {text(2)}, DraftId{text(3)}, {}};
    if (row->at(5).toInt() == 2)
        found.from = PublicationId{text(3)};
    if (!row->at(4).isNull())
        found.expected = PublicationId{text(4)};
    return found;
}

std::optional<SceneLiveHead> live_head(const SqliteWorkSession &session,
                                       const QByteArray &installation, const SceneId &scene) {
    const auto live =
        find_publication(session, "installation_ref=? AND scene_id=? ORDER BY ordinal DESC LIMIT 1",
                         {installation, blob(scene)});
    if (!live)
        return {};
    return SceneLiveHead{live->id, live->revision};
}

SqliteSceneDraftRepository::SqliteSceneDraftRepository(SqliteWorkContext context,
                                                       QByteArray installation)
    : context_(context), installation_(std::move(installation)) {}
std::unique_ptr<SceneDraftTransaction> SqliteSceneDraftRepository::begin() {
    SqliteWorkSession session;
    return guarded(session, [&] {
        session = context_.begin();
        return std::make_unique<Transaction>(session, installation_);
    });
}
StorageError enqueue_create(SqliteWriter &writer, QByteArray installation, CreateSceneDraft request,
                            DraftCompletion done) {
    return enqueue(writer, installation, std::move(request), std::move(done));
}
StorageError enqueue_edit(SqliteWriter &writer, QByteArray installation, EditSceneDraft request,
                          DraftCompletion done) {
    return enqueue(writer, installation, std::move(request), std::move(done));
}
} // namespace subathon::server
