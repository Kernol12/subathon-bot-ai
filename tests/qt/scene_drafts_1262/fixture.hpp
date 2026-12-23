// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../fixtures/scene_document_fixtures.hpp"
#include "../support/sqlite_account_sessions_fixture.hpp"
#include "program/writer_profile.hpp"
#include "sqlite_scene_drafts.hpp"
#include "sqlite_successor_catalog.hpp"

namespace scene_sql {
using namespace subathon::tests::scene;
using namespace subathon::server;
using qt_test_support::require;
namespace raw = account_sessions_fixture;
using raw::scenario;
using Tx = TransactionOutcome;
using Fault = SceneDraftFault;

inline SceneContent empty(std::string id = "A", std::string scene = "S") {
    return {std::string(scene_document_model_version),
            {scene},
            {id},
            "",
            {SceneOutput::native},
            {},
            {{"1"}, {"1"}, SceneFit::aspect_fit, {"0"}, {"0"}, false},
            {},
            {},
            {},
            {},
            {}};
}
// §3, empty forest. Only the two one-byte IDs vary between examples.
inline QByteArray blank(char id = 'A', char scene = 'S') {
    using namespace Qt::Literals::StringLiterals;
    return "SCD\1\0\0\0\032subathon.scene-document.v1\0\0\0\1"_ba + scene + "\0\0\0\1"_ba + id +
           QByteArray::fromHex(
               "00000000 00000001 00 00000000 0000000131 0000000131 00 0000000130 0000000130 00"
               "00000000 00000000 00000000 00000000 00000000");
}
inline const PublicationId live{std::string("L\0x", 3)};
inline CreateSceneDraft create(SceneDraftBase base = KnownNoLive{}) {
    return {{"S"}, {"D"}, base, empty()};
}
inline EditSceneDraft edit(std::string head = "A", std::string next = "B") {
    return {{"S"}, {"D"}, {head}, empty(next)};
}
inline SceneDraftAccepted accepted(std::string id, bool replay = false,
                                   SceneDraftBase base = KnownNoLive{}, std::string scene = "S") {
    return {{{scene}, {"D"}, {id}, base}, replay};
}
struct Answer {
    int count = 0;
    SqliteWorkResult work;
    std::variant<std::monostate, SceneDraftResult, SceneDraftStorageError> value;
    DraftCompletion done() {
        return [this](auto w, auto v) {
            ++count;
            work = std::move(w);
            value = std::move(v);
        };
    }
    void wait() {
        require(QTest::qWaitFor([&] { return count > 0; }, 10000) && count == 1, "One completion");
    }
    void expect(const SceneDraftResult &expected, Tx tx = Tx::committed) const {
        const auto *result = std::get_if<SceneDraftResult>(&value);
        require(result && *result == expected, "Whole scene result");
        auto error = tx == Tx::committed     ? WorkError::none
                     : tx == Tx::not_started ? WorkError::missing_transaction
                                             : WorkError::not_committed;
        require(work.transaction == tx && work.error == error &&
                    work.value.has_value() == (tx == Tx::committed),
                "Writer completion matches scene result");
    }
};
using Tables = std::pair<SqlRows, SqlRows>;
inline void append(Tables &rows, QByteArray id, QVariant parent = {}, QVariant base = {},
                   QByteArray scene = "S", QByteArray content = {}) {
    SqlRow draft{QByteArray("I"), scene, QByteArray("D"), id, base};
    if (parent.isNull())
        rows.first.append(draft);
    else
        rows.first.last() = draft;
    rows.second.append({QByteArray("I"), scene, id, QByteArray("D"), parent,
                        content.isNull() ? blank(id[0], scene[0]) : content});
}
inline bool same(const Tables &a, const Tables &b) {
    auto equal = [](const SqlRows &x, const SqlRows &y) {
        if (x.size() != y.size())
            return false;
        for (int i = 0; i < x.size(); ++i) {
            if (x[i].size() != y[i].size())
                return false;
            for (int j = 0; j < x[i].size(); ++j) {
                const auto &v = x[i][j], &w = y[i][j];
                if (v.isNull() != w.isNull() ||
                    (!v.isNull() && (v.metaType() != w.metaType() || v != w)))
                    return false;
            }
        }
        return true;
    };
    return equal(a.first, b.first) && equal(a.second, b.second);
}
struct Store {
    QTemporaryDir dir;
    QString path = dir.filePath("scene.sqlite");
    SqliteWriter writer;
    void open(StorageLimits limits = program::production_profile.writer) {
        require(writer.open(path, limits) == StorageError::none, "Open writer");
    }
    void init(StorageLimits limits = program::production_profile.writer) {
        open(limits);
        std::optional<MigrationResult> r;
        require(detail::enqueue_fresh_store(writer, {}, [&](auto result) { r = std::move(result); })
                            .error == StorageError::none &&
                    QTest::qWaitFor([&] { return r.has_value(); }) && r->report &&
                    r->work.transaction == Tx::committed,
                "Fresh catalog");
        open(limits);
        sql("INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')");
    }
    SqlRows sql(const QString &query) { return raw::Observer(path).rows(query); }
    Tables rows() {
        return {sql("SELECT * FROM subathon_scene_drafts ORDER BY scene_id,draft_id"),
                sql("SELECT * FROM subathon_scene_revisions ORDER BY scene_id,revision_id")};
    }
    Answer call(auto request) {
        Answer reply;
        StorageError status;
        if constexpr (std::is_same_v<decltype(request), CreateSceneDraft>)
            status = enqueue_create(writer, "I", std::move(request), reply.done());
        else
            status = enqueue_edit(writer, "I", std::move(request), reply.done());
        require(status == StorageError::none, "Writer admits the scene request");
        reply.wait();
        return reply;
    }
    void read(const SceneRevisionRecord &expected, SceneDraftBase base = KnownNoLive{}) {
        std::optional<SceneRevisionRecord> revision;
        std::optional<SceneDraftRecord> draft;
        const auto &c = expected.content;
        auto work = raw::outcome(writer, [&](auto ctx) {
            SqliteSceneDraftRepository repository(ctx, "I");
            auto tx = repository.begin();
            draft = tx->find_draft(c.scene, expected.draft);
            revision = tx->find_revision(c.scene, c.revision);
            return 1;
        });
        require(work.transaction == Tx::rolled_back && work.error == WorkError::not_committed &&
                    !work.value &&
                    draft == SceneDraftRecord{c.scene, expected.draft, c.revision, base} &&
                    revision == expected,
                "Owned draft and revision survive read");
    }
};
} // namespace scene_sql
