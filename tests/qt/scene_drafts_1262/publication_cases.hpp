// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #445 part B2: a saved scene is published or restored in one transaction (B01-B10 of its brief).
// Every row is written by hand from sqlite-scene-publications-v1 and the example SC01 of
// http-api-scenes-v1. Only Env::send knows the product's interface.
#include "../api_009a/start_fixture.hpp"
#include "../support/restart_store_copy.hpp"
#include "live_fixture.hpp"
#if __has_include("program/scene_publication.hpp")
#include "program/scene_publication.hpp"
#endif

namespace scene_publication {
using namespace scene_sql;
using api009a3::StartRig;
inline std::string id(char byte) { return std::string(16, byte); }
// The ids of SC01, and those that the brief adds. X is its operation, T another scene.
inline const std::string S = id('\x11'), a = id('\x22'), b = id('\x33'), D = id('\x44'),
                         P = id('\x55'), Q = id('\x66'), R = id('\x77'), U = id('\x88'),
                         T = id('\x99'), V = id('\xaa'), X = id('\xcc');

inline QByteArray bytes(const std::string &text) { return QByteArray::fromStdString(text); }
inline QByteArray hex(const std::string &text) { return bytes(text).toHex(); }
inline QByteArray sha256(const QByteArray &text) {
    return QCryptographicHash::hash(text, QCryptographicHash::Sha256);
}
inline QString example(const char *name) {
    return QString(SCENE_EXAMPLES) + "/scene-" + name + ".json";
}

// The empty browser scene of SC01.
inline SceneContent content(const std::string &revision, const std::string &scene = S,
                            const std::string &label = {}) {
    auto c = empty(revision, scene);
    c.label = label;
    c.intended_outputs = {SceneOutput::browser};
    c.canvas = {{"1920"}, {"1080"}, SceneFit::aspect_fit, {"0.5"}, {"0.5"}, true};
    return c;
}
// Its stored bytes: browser() of live_fixture.hpp with these ids and this label.
inline QByteArray stored(const std::string &revision, const std::string &scene,
                         const std::string &label) {
    const auto one = browser('S');
    const auto sized = [](const std::string &text) {
        return QByteArray(3, '\0') + char(text.size()) + bytes(text);
    };
    return one.first(34) + sized(scene) + sized(revision) + sized(label) + one.sliced(34 + 14);
}

// One request with the publication id that the server would draw for it. The default is the
// first publish of SC01.
struct Command {
    std::string id = P;
    int route = 1; // 1 publishes the draft `from`, 2 restores the publication `from`
    std::string operation = X, scene = S, from = D, revision = a;
    std::optional<std::string> expected = {};
    char account = 'A';
};
inline SqlRow row(qlonglong ordinal, const Command &c, qlonglong utc = 2000) {
    auto text = restart_store::file_bytes(example("frozen"));
    text.replace(hex(P), hex(c.id)).replace(hex(a), hex(c.revision)).replace(hex(S), hex(c.scene));
    const QVariant from = bytes(c.from), none;
    SqlRow out{ordinal, QByteArray("I"), bytes(c.scene), bytes(c.id), bytes(c.revision)};
    out << qlonglong(c.route) << (c.route == 1 ? from : none) << (c.route == 2 ? from : none)
        << (c.expected ? QVariant(bytes(*c.expected)) : none) << QByteArray(1, c.account)
        << bytes(c.operation) << QByteArray::fromHex("0000000000000004") << utc << qlonglong(0)
        << qlonglong(826) << sha256(text) << text;
    return out;
}

struct Clock final : CurrentSessionClock {
    static constexpr std::int64_t expired = 86401000; // the end of both seeded sessions
    std::int64_t now = 2000;
    int calls = 0, expire_at = 0; // only the sample with this number is expired
    SessionClockResolution sample_current() override {
        return SessionClockSample{++calls == expire_at ? expired : now};
    }
};

struct Seen {
    bool admitted = false;
    int count = 0;
    std::string said, publication, revision;
    SqliteWorkResult work;
};
enum class Evidence { browser, missing, incompatible };

// A prepared store with the owner A, the other account B, permission revision 4 and the saved
// draft D at a. `rows` and `published` are all rows that the three scene tables must hold.
struct Env {
    StartRig rig;
    std::unique_ptr<Store> db;
    Clock clock;
    bool pinned = true;
    Evidence evidence = Evidence::browser;
    Tables rows;
    SqlRows published;

    explicit Env(const std::string &label = {}, bool timer = false) {
        rig.prepare();
        if (timer)
            api009a_seed::started(rig.db, rig.settings(), 1000);
        reopen();
        save(content(a, S, label), D);
    }
    void reopen() {
        db.reset();
        db = std::make_unique<Store>();
        db->path = rig.db;
        db->open();
    }
    // A new draft on absence. Its rows sort after the earlier ones.
    void save(const SceneContent &c, const std::string &draft) {
        db->call(CreateSceneDraft{c.scene, {draft}, KnownNoLive{}, c})
            .expect(SceneDraftAccepted{{c.scene, {draft}, c.revision, KnownNoLive{}}, false});
        const auto scene = bytes(c.scene.bytes), head = bytes(c.revision.bytes);
        rows.first.append({QByteArray("I"), scene, bytes(draft), head, QVariant{}});
        rows.second.append({QByteArray("I"), scene, head, bytes(draft), QVariant{},
                            stored(c.revision.bytes, c.scene.bytes, c.label)});
    }
    void edit() { // D moves from a to b
        db->call(EditSceneDraft{{S}, {D}, {a}, content(b)})
            .expect(SceneDraftAccepted{{{S}, {D}, {b}, KnownNoLive{}}, false});
        rows.first[0][3] = bytes(b);
        rows.second.append(
            {QByteArray("I"), bytes(S), bytes(b), bytes(D), bytes(a), stored(b, S, {})});
    }
    void seed(const SqlRow &row) {
        write(db->path, {insert("publications", row)});
        published.append(row);
    }

    std::shared_ptr<Seen> send(const Command &c) {
        auto seen = std::make_shared<Seen>();
#if __has_include("program/scene_publication.hpp")
        using namespace subathon::server::program;
        constexpr SceneProfile profiles[]{SceneProfile::empty_browser, SceneProfile::missing,
                                          SceneProfile::none};
        ScenePublicationRequest request{c.operation,  {c.scene}, DraftId{c.from},
                                        {c.revision}, {},        StartRig::lookup(c.account)};
        if (c.route == 2)
            request.from = PublicationId{c.from};
        if (c.expected)
            request.expected = PublicationId{*c.expected};
        const auto admission = enqueue_scene_publication(
            {db->writer, clock, [this] { return pinned; },
             [fresh = c.id] { return PublicationId{fresh}; }, profiles[int(evidence)]},
            std::move(request),
            [seen](const SqliteWorkResult &work, ScenePublicationResult result) {
                ++seen->count;
                seen->work = work;
                if (const auto *entry = std::get_if<PublishedScene>(&result)) {
                    seen->said = entry->replayed ? "replayed" : "fresh";
                    seen->publication = entry->publication.bytes;
                    seen->revision = entry->revision.bytes;
                    return;
                }
                constexpr const char *names[]{"unauthorized", "denied",         "conflict",
                                              "unsupported",  "resource_limit", "unavailable",
                                              "unknown"};
                seen->said = names[int(std::get<ScenePublicationFailure>(result))];
            });
        require(admission == StorageError::none, "The writer admits the publication");
        seen->admitted = true;
#else
        (void)c; // Nothing publishes yet, so nothing is seen.
#endif
        return seen;
    }
    // One completion with this answer, pair and end of the transaction, and exactly the expected
    // rows. After an unknown outcome the caller looks at the copy of a restart.
    void expect(const Seen &seen, const std::string &said, const std::string &what,
                const Command &entry = {}) {
        require(!seen.admitted || QTest::qWaitFor([&] { return seen.count > 0; }, 10000),
                what + ": completes");
        QCoreApplication::processEvents();
        const bool pair = said == "fresh" || said == "replayed";
        require(seen.count == 1 && seen.said == said &&
                    seen.publication + seen.revision ==
                        (pair ? entry.id + entry.revision : std::string()),
                what + ", but " + (seen.count ? seen.said : std::string("nothing")) + " is seen");
        const bool fresh = said == "fresh", unknown = said == "unknown";
        require(seen.work.transaction == (fresh     ? Tx::committed
                                          : unknown ? Tx::outcome_unknown
                                                    : Tx::rolled_back) &&
                    (said == "unavailable" ||
                     seen.work.error == (fresh     ? WorkError::none
                                         : unknown ? WorkError::uncertain_outcome
                                                   : WorkError::not_committed)) &&
                    seen.work.value.has_value() == fresh,
                what + ": end of the transaction");
        if (said != "unknown")
            kept(*db, rows, published);
    }
    void fresh(const Command &c, const std::string &what) {
        published.append(row(published.size() + 1, c, clock.now));
        expect(*send(c), "fresh", what, c);
    }
    // The server would draw V now, but the answer is the first pair.
    void replayed(Command c, const std::string &what) {
        const auto entry = c;
        c.id = V;
        expect(*send(c), "replayed", what, entry);
    }
    void refused(const Command &c, const std::string &said, const std::string &what) {
        expect(*send(c), said, what);
    }
    // Every row outside the three scene tables: the clock, its history and the actions.
    std::vector<SqlRows> others() {
        std::vector<SqlRows> all;
        for (const auto &table :
             db->sql("SELECT name FROM sqlite_schema WHERE type='table' AND name NOT LIKE "
                     "'subathon_scene_%' ORDER BY name"))
            all.push_back(db->sql("SELECT * FROM \"" + table[0].toString() + "\""));
        return all;
    }
};

inline void first() {
    const auto text = [](const std::string &id) { return QString::fromLatin1(hex(id)); };
    const QJsonObject request{{"operation_id", text(X)},
                              {"scene_ref", text(S)},
                              {"draft_ref", text(D)},
                              {"revision_ref", text(a)},
                              {"expected_revision", QJsonValue::Null}};
    const auto state = raw::load(example("state"));
    const auto literal = row(1, {});
    require(raw::load(example("publish")) == request && state["scene_bytes"].toString() == "826" &&
                literal[16].toByteArray().size() == 826 &&
                literal[15].toByteArray().toHex() == state["revision"].toString().toLatin1(),
            "SC01 is the first publish, with 826 bytes and the digest of scene-state.json");
    Env e;
    e.fresh({}, "B01: a fresh P,a and one row");
}

// P,a then Q,a then R,b and the restored U,a.
inline void publish_all(Env &e, const std::string &slot) {
    e.fresh({}, slot + ": a fresh P,a");
    e.fresh({.id = Q, .operation = id(1), .expected = P}, slot + ": Q,a again");
    e.edit();
    e.fresh({.id = R, .operation = id(2), .revision = b, .expected = Q}, slot + ": R,b");
    e.fresh({.id = U, .route = 2, .from = P, .expected = R}, slot + ": U,a restored from P");
}
inline void history() {
    Env e({}, true);
    const auto before = e.others();
    publish_all(e, "B02");
    std::optional<SceneLiveHead> live;
    (void)raw::outcome(e.db->writer, [&](auto context) -> QVariant {
        live = live_head(context.begin(), "I", {S});
        return {};
    });
    require(live == SceneLiveHead{{U}, {a}}, "B02: only U is live");
    require(e.others() == before, "B02: no clock, action or other row moves");
}

inline void stale() {
    Env e;
    e.fresh({}, "B03: a fresh P,a");
    const Command won{.id = Q, .operation = id(1), .expected = P};
    const auto one = e.send(won), two = e.send({.id = R, .operation = id(2), .expected = P});
    e.published.append(row(2, won));
    e.expect(*one, "fresh", "B03: the first of two queued publishes wins", won);
    e.expect(*two, "conflict", "B03: the second conflicts");
    const auto conflict = [&](const Command &c, const char *what) {
        e.refused(c, "conflict", what);
    };
    conflict({.id = R, .route = 2, .operation = id(3), .from = P, .expected = P},
             "B03: a restore that expects the earlier publication conflicts");
    e.fresh({.id = R, .route = 2, .operation = id(4), .from = P, .expected = Q},
            "B03: the current restore");
    conflict({.operation = id(5), .expected = P}, "B03: P is not live again with its content");
    e.edit();
    conflict({.operation = id(6), .expected = R}, "B03: a is stale");
    conflict({.route = 2, .operation = id(7), .from = P, .revision = b, .expected = R},
             "B03: P never had b");
    conflict({.route = 2, .operation = id(8), .from = V, .expected = R},
             "B03: no such publication");
    conflict({.operation = id(9), .from = V, .expected = R}, "B03: no such draft");
}

inline void replay() {
    Env e;
    publish_all(e, "B04");
    e.fresh({.id = V, .operation = id(3), .revision = b, .expected = U}, "B04: V,b after U");
    e.reopen();
    for (const Command &first :
         {Command{}, Command{.id = U, .route = 2, .from = P, .expected = R}}) {
        const auto route = "B04, route " + std::to_string(first.route);
        e.replayed(first, route + ": X gives its first pair again");
        using Change = std::pair<std::string Command::*, std::string>;
        for (const auto &[member, other] : {Change{&Command::scene, T}, Change{&Command::from, Q},
                                            Change{&Command::revision, b}}) {
            auto changed = first;
            changed.*member = other;
            e.refused(changed, "conflict", route + ": another scene, target or revision");
        }
        auto changed = first;
        changed.expected = V; // live now
        e.refused(changed, "conflict", route + ": another expectation");
    }
}

inline void authority() {
    Env e;
    e.fresh({}, "B05: a fresh P,a");
    const int publish_samples = std::exchange(e.clock.calls, 0);
    e.replayed({}, "B05: X replays");
    const int replay_samples = e.clock.calls;
    const Command next{.id = Q, .operation = id(1), .expected = P};
    const auto last = [&](const Command &c, int samples, const std::string &what) {
        e.clock.calls = 0;
        e.clock.expire_at = samples;
        e.refused(c, "unauthorized", what);
        e.clock.expire_at = 0;
    };
    last(next, publish_samples, "B05: A expires at the last check of fresh work");
    require(replay_samples > 1, "B05: a replay has a last check");
    last({}, replay_samples, "B05: A expires at the last check of a replay");

    const auto both = [&](const std::string &said, const std::string &what, char account = 'A') {
        for (auto c : {next, Command{}}) {
            c.account = account;
            e.refused(c, said, "B05: " + what + ", operation " + hex(c.operation).toStdString());
        }
    };
    both("denied", "B is not the owner", 'B');
    e.clock.now = Clock::expired;
    both("unauthorized", "A is expired");
    e.clock.now = 2000;
    const QString state = "UPDATE subathon_account_sessions SET state=%1 WHERE account_ref=X'41'";
    e.db->sql(state.arg(1));
    both("unauthorized", "A is revoked");
    e.db->sql(state.arg(0));
    e.pinned = false;
    both("unavailable", "the policy changed");
    e.pinned = true;
    e.db->sql("UPDATE subathon_permission_head SET catalog=X'00'");
    both("unavailable", "the permission graph is unreadable");
}

inline void unsupported() {
    Env e;
    const char *names[]{"native alone", "both outputs", "an unknown feature", "a shape"};
    auto native = content(id(1)), both = content(id(2)), feature = content(id(3)),
         shape = content(id(4));
    native.intended_outputs = {SceneOutput::native};
    both.intended_outputs = {SceneOutput::native, SceneOutput::browser};
    feature.required_features = {"example.rectangle.v1"};
    shape.roots = {{"A"}};
    shape.nodes = {shape_node("A")};
    shape.styles = {paint_style()};
    for (const auto &c : {native, both, feature, shape})
        e.save(c, c.revision.bytes); // the draft has the id of its revision
    e.rows = e.db->rows();
    e.seed(row(1, {}));
    for (int i = 1; i <= 4; ++i)
        e.refused(
            {.operation = id(char(i)), .from = id(char(i)), .revision = id(char(i)), .expected = P},
            "unsupported", std::string("B06: ") + names[i - 1] + " is unsupported");
    e.evidence = Evidence::missing;
    e.refused({.id = Q, .operation = id(5), .expected = P}, "unavailable",
              "B06: nothing is known about the browser");
    e.evidence = Evidence::incompatible;
    e.refused({.id = Q, .route = 2, .from = P, .expected = P}, "unsupported",
              "B06: the restored scene is known to be unsupported");
}

inline void damaged() {
    const Command restore{.id = Q, .route = 2, .from = P, .expected = P};
    for (const std::string what : {"label", "digest", "frozen id", "mask", "nothing"}) {
        Env e(what == "label" ? "Other" : "");
        auto source = row(1, {});
        if (what == "digest")
            source[15] = QByteArray(32, '\1');
        if (what == "frozen id") {
            const auto text = source[16].toByteArray().replace(hex(P), hex(R));
            source[16] = text;
            source[15] = sha256(text);
        }
        if (what == "mask")
            source[13] = qlonglong(1);
        e.seed(source);
        if (what == "nothing")
            e.fresh(restore, "B07: a sound P is restored");
        else
            e.refused(restore, "unavailable", "B07: unavailable for another " + what);
    }
}

inline void ordinal() {
    Env e;
    // SQLite gives the trigger -1 for a number that the writer left out.
    const QString guard =
        "CREATE TRIGGER guard BEFORE INSERT ON subathon_scene_publications WHEN "
        "typeof(NEW.ordinal)<>'integer' OR NEW.ordinal<>(SELECT coalesce(max(ordinal),0)+1 "
        "FROM subathon_scene_publications) BEGIN SELECT RAISE(ABORT,'ordinal guard'); END";
    e.db->sql(guard);
    e.fresh({}, "B08: a guarded fresh P,a at 1");
    e.db->sql("DROP TRIGGER guard"); // A store with a foreign trigger does not open.
    e.reopen();
    e.db->sql(guard);
    e.save(content(a, T), D);
    e.clock.now = 1900;
    e.fresh({.id = Q, .operation = id(1), .scene = T}, "B08: T at 2");
    e.clock.now = 1800;
    e.fresh({.id = R, .route = 2, .from = P, .expected = P}, "B08: a restore in S at 3");
    e.clock.now = 1700;
    e.fresh({.id = U, .operation = id(2), .expected = R}, "B08: S at 4");

    Env full;
    full.save(content(a, T), D);
    full.seed(
        row(std::numeric_limits<qlonglong>::max(), {.id = Q, .operation = id(1), .scene = T}));
    full.refused({}, "unavailable", "B08: no number is left");
}

// Leaves a deferred orphan, so only the COMMIT of a publication fails.
inline const QString orphan =
    "CREATE TRIGGER fault AFTER INSERT ON subathon_scene_publications BEGIN INSERT INTO "
    "subathon_scene_revisions VALUES(X'49',NEW.scene_id,X'58',X'58',NULL,X'01'); END";
inline void rollback() {
    Env e;
    e.db->sql(orphan);
    e.refused({}, "unavailable", "B09: unavailable after a known rollback");
    e.db->sql("DROP TRIGGER fault");
    e.fresh({}, "B09: X commits once on the same writer");
}

inline void lost() {
    using namespace subathon::server::testing;
    for (const bool landed : {true, false}) {
        const std::string what = landed ? "B10, lost commit: " : "B10, lost rollback: ";
        Env e;
        if (!landed)
            e.db->sql(orphan);
        require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    e.db->writer, landed ? WorkControlFault::lose_next_commit_ack
                                         : WorkControlFault::lose_next_rollback_ack) ==
                    StorageError::none,
                "Arm the real control loss");
        e.refused({}, "unknown", what + "the outcome is unknown");
        require(Store().writer.open(e.rig.db) == StorageError::restart_required,
                what + "the path is latched");
        e.db->path = e.rig.db = restart_store::copy(e.rig.db);
        if (landed)
            e.published.append(row(1, {}));
        else
            e.db->sql("DROP TRIGGER fault");
        e.reopen();
        kept(*e.db, e.rows, e.published);
        if (landed)
            e.replayed({}, what + "X replays after the restart");
        else
            e.fresh({}, what + "X commits once after the restart");
    }
}
} // namespace scene_publication
