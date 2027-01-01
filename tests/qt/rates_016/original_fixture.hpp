// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// RATES-016 (#872 codec stage, #1017) tests stage: the §6 X-row bytes, inputs and stores of
// docs/contracts/rate-sync-codecs-v1.md, reusable by #402's writer tests (G872-3, 872.38). Every
// literal is copied from §6, re-derived by hand in the PR. Sources follow §8 (872.29-872.32):
// manual rows by the shipped save, RSV1/ROB1 by the shipped encoders, literal INSERTs (constraints
// on) only for the sync closure and refusal inputs.
#include "../rates_015/v24_entry.hpp"
#include "../support/sqlite_rate_override_writer_fixture.hpp"
#include "fake_ops02_update_hold.hpp"
#include "sqlite_rate_override_codec.hpp"
#include "sqlite_rate_sync_codec.hpp"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>

namespace rates_016 {
namespace s3 = storage_003_fixture;
namespace core = subathon::core;
namespace finance = financial_refund_fixture;
using namespace subathon::server;
using qt_test_support::require;
using rate_fixture::blob;

inline QByteArray hex(const char *text) { return QByteArray::fromHex(text); }

// §2 format IDs.
inline const QByteArray rsi_id = "subathon.internal.rate-sync-intent.v1";
inline const QByteArray rsd_id = "subathon.internal.rate-sync-decision.v1";
inline const QByteArray rso_id = "subathon.internal.rate-sync-occurrence.v1";

// §6 example bytes.
inline const QByteArray x1 = hex("52534b31 00000002 5731");
inline const QByteArray x2 = hex("52534f31 00000002 4431 00000002 5331 00000002 4f31");
inline const QByteArray x3 =
    hex("52534931 00000001 49 0000000a 52534b3100000002 5731 00000002 4431 00000001 45 "
        "00000002 5331 00000002 4f31 00000001 50 00000001 00000002 4f31 00000001 00000000 "
        "0000000000000001");
inline const QByteArray x4 =
    hex("52534431 00000001 49 0000000a 52534b3100000002 5731 00000002 4431 00000001 45 "
        "00000002 5331 00000002 4f31 00000002 4131 00000000 00");
inline const QByteArray x5k = hex("52534b31 00000002 5732");
inline const QByteArray x5i =
    hex("52534931 00000001 49 0000000a 52534b3100000002 5732 00000002 4432 00000002 4232 "
        "00000002 5332 00000002 4f32 00000001 50 00000001 00000002 4f32 00000001 00000000 "
        "0000000000000001");
inline const QByteArray x5 =
    hex("52534431 00000001 49 0000000a 52534b3100000002 5732 00000002 4432 00000002 4232 "
        "00000002 5332 00000002 4f32 00000002 4132 00000001 00000000 01 0000019ad7358400");
inline const QByteArray x5o = hex("52534f31 00000002 4432 00000002 5332 00000002 4f32");
// X24 and X28 added occurrence bodies, and X28's contradictory decision D3.
inline const QByteArray x24_body = hex("52534f31 00000002 4d32 00000002 4232 00000002 4f32");
inline const QByteArray x28_body = hex("52534f31 00000002 4d32 00000002 5332 00000002 4f32");
inline const QByteArray x28_root_body = hex("52534f31 00000002 4d32 00000001 45 00000002 4f32");
inline const QByteArray d3_key = hex("52534b31 00000002 5733");
inline const QByteArray d3_intent =
    hex("52534931 00000001 49 0000000a 52534b3100000002 5733 00000002 4433 00000002 4232 "
        "00000001 45 00000002 4f32 00000001 50 00000001 00000002 4f32 00000001 00000000 "
        "0000000000000001");
inline const QByteArray d3_decision =
    hex("52534431 00000001 49 0000000a 52534b3100000002 5733 00000002 4433 00000002 4232 "
        "00000001 45 00000002 4f32 00000002 4132 00000001 00000000 01 0000019ad7358400");

// 2025-12-01T00:00:00Z: 20,423 days x 86,400,000 ms.
inline constexpr std::int64_t receipt_utc = 1'764'547'200'000;
inline std::string text(const QByteArray &bytes) { return bytes.toStdString(); }

// The §6 X-row inputs.
inline const RateSyncOccurrence x2_in{"D1", "S1", "O1"};
inline const RateSyncIntent x3_in{"I", text(x1), "D1", "E", "S1", "O1", "P", {"O1"}, {{0, 1}}};
inline const RateSyncDecision x4_in{"I", text(x1), "D1", "E", "S1", "O1", "A1", {}, {}};
inline const RateSyncIntent x5i_in{"I", text(x5k), "D2", "B2", "S2", "O2", "P", {"O2"}, {{0, 1}}};
inline const RateSyncDecision x5_in{"I", text(x5k), "D2", "B2", "S2", "O2", "A2", {0}, receipt_utc};
inline const RateSyncOccurrence x5o_in{"D2", "S2", "O2"};

// ROB1 sources (quote EUR/USD 1.30) and RSV1 successors, from hand-written inputs whose
// component potentials are canonical (rate-snapshots-api-v1.md:221-224): EUR 1, USD 13/10.
inline core::FetchedRateObservationInput observation(std::string ref, std::string rate = "1.30") {
    return {{std::move(ref), "p", "c", "q", "e", {}, {}, {}, {}},
            {{"EUR", "USD", std::move(rate)}}};
}
inline QByteArray rob(std::string ref, std::string rate = "1.30") {
    return rate_sql::encode("ROB1", rate_sql::document_bytes,
                            observation(std::move(ref), std::move(rate)),
                            rate_sql::observation_fields, RateStoreRefusal::invalid_proposal);
}
inline core::EffectiveRateSnapshotInput successor(std::string ref, std::string parent,
                                                  std::optional<std::int64_t> time,
                                                  std::string source) {
    return {std::move(ref),
            std::move(parent),
            time,
            {observation(source)},
            {},
            {core::FetchedRateConstraint{source, 1}},
            {{{{"EUR", "1", "1"}, {"USD", "13", "10"}}}}};
}
inline const auto s1 = successor("S1", "E", {}, "O1");
inline const auto s2 = successor("S2", "B2", receipt_utc, "O2");

// Store B's manual base: one save from E (source 1). X12p saves V2 pinned instead.
inline RateOverrideEdit manual(std::string key, std::string base, std::string next,
                               std::string occurrence, std::string decision, bool pinned) {
    auto input = rate_fixture::edit(std::move(key), std::move(base), std::move(next),
                                    std::move(occurrence), std::move(decision));
    input.override_input.kind =
        pinned ? core::RateOverrideKind::pinned : core::RateOverrideKind::temporary;
    input.override_input.original_decimal = "1.25";
    return input;
}
inline const RateSourceBasis manual_basis{"P", {}, {}};
// S2' (ref S2) after a pinned V2: the pin keeps EUR/USD at 5/4 and the O2 edge is unused.
inline core::EffectiveRateSnapshotInput pinned_successor() {
    return {"S2",
            "B2",
            receipt_utc,
            {},
            {manual("K2", "E", "B2", "V2", "M2", true).override_input},
            {core::ManualRateConstraint{"V2"}},
            {{{{"EUR", "1", "1"}, {"USD", "5", "4"}}}}};
}

// One store on its own disposable file; the writer is open only around shipped calls.
struct Store {
    s3::DisposableFile file;
    std::unique_ptr<SqliteWriter> writer;
    void open() {
        writer = std::make_unique<SqliteWriter>();
        require(writer->open(file.path(), s3::setup_profile) == StorageError::none,
                "Open the store's ordinary writer");
    }
    void close() {
        s3::shutdown_writer(*writer);
        writer.reset();
    }
    // One statement on a detached connection with foreign keys enforced (§8); returns the
    // first column of its first row, if any.
    QByteArray sql(const QString &statement, const QVariantList &values = {},
                   bool write = true) const {
        const auto name = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QByteArray value;
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(file.path());
            QSqlQuery q(db);
            require(db.open() && q.exec("PRAGMA foreign_keys=ON") && q.prepare(statement),
                    "Prepare: " + statement);
            for (const auto &v : values)
                q.addBindValue(v);
            require(q.exec() && (write ? q.numRowsAffected() == 1 : q.next()),
                    "Exactly one fixture row: " + statement);
            value = write ? QByteArray() : q.value(0).toByteArray();
        }
        QSqlDatabase::removeDatabase(name);
        return value;
    }
    void insert(const QString &statement, const QVariantList &values) const {
        (void)sql(statement, values);
    }
};

// The sync closure of one store (§8 source 3a), defaulting to store A; the refusal rows edit
// single fields, and with_* false omits a row from that variant.
struct Closure {
    QByteArray decision = "D1", key = x1, base = "E", successor = "S1", observation = "O1";
    QByteArray revision_document = rate_fixture::snapshot_bytes(s1),
               observation_document = rob("O1");
    QByteArray intent_format = rsi_id, intent = x3, decision_format = rsd_id, decision_body = x4;
    QByteArray occurrence_revision = "S1", occurrence_observation = "O1";
    QByteArray occurrence_format = rso_id, body = x2;
    bool with_decision = true, with_occurrence = true;
    QByteArray parent{}; // the successor row's parent column; empty means base
};
inline Closure closure_b() {
    return {"D2",      x5k,    "B2", "S2",   "O2", rate_fixture::snapshot_bytes(s2),
            rob("O2"), rsi_id, x5i,  rsd_id, x5,   "S2",
            "O2",      rso_id, x5o};
}

inline void insert_closure(const Store &store, const Closure &c) {
    store.insert("INSERT INTO subathon_rate_revisions VALUES(?,?,?,?)",
                 {c.successor, c.parent.isEmpty() ? c.base : c.parent, rate_fixture::rsv_format,
                  c.revision_document});
    store.insert("INSERT INTO subathon_rate_observations VALUES(?,?,?)",
                 {c.observation, rate_fixture::rob_format, c.observation_document});
    if (c.with_decision)
        store.insert("INSERT INTO subathon_rate_decisions VALUES(?,?,?,?,?,?,?,?,?)",
                     {c.decision, blob("I"), c.key, c.base, c.successor, c.intent_format, c.intent,
                      c.decision_format, c.decision_body});
    if (c.with_occurrence)
        store.insert("INSERT INTO subathon_rate_sync_publication_occurrences VALUES(?,?,?,?,?)",
                     {c.decision, c.occurrence_revision, c.occurrence_observation,
                      c.occurrence_format, c.body});
    // The head move: row slot = H, column revision_ref from the parent to the successor.
    store.insert("UPDATE subathon_rate_head SET revision_ref=? WHERE slot=X'48' AND revision_ref=?",
                 {c.successor, c.parent.isEmpty() ? c.base : c.parent});
}

// One committed unit over the open writer; returns the body's value. A 872.36 stub is
// rethrown after the unit, so its red is the stub and not a writer failure.
template <class T, class Body> T call(Store &store, Body body) {
    std::optional<T> result;
    bool stub = false;
    storage_035_fixture::in_session(*store.writer, [&](const auto &s) {
        try {
            result.emplace(body(s));
        } catch (const RateSyncCodecNotImplemented &) {
            stub = true;
        }
    });
    if (stub)
        throw RateSyncCodecNotImplemented();
    return std::move(*result);
}

// Store B's manual base M2 / B2 / V2 through the shipped preview and save (source 1).
inline void save(Store &store, const RateOverrideEdit &edit, const RateSourceBasis &basis) {
    const auto preview = call<RatePreviewResult>(store, [&](const auto &s) {
        rate_fixture::Authority source;
        return SqliteRateOverrideUnit(s).preview(source, rate_fixture::literal_rate_trust(), edit,
                                                 basis);
    });
    const auto *p = std::get_if<RateEditPreview>(&preview);
    require(p != nullptr, "The shipped manual preview succeeds");
    const auto capture =
        rate_fixture::enqueue_save(*store.writer, edit, *p, basis, rate_fixture::authorized());
    rate_fixture::wait_for_save(capture);
    require(capture->staged && std::holds_alternative<RateReceiptSelection>(*capture->staged),
            "The shipped manual save stages a receipt");
    finance::normal(*capture->completion);
}

using Extra = std::function<void(const Store &)>;
// An added RSO1 row of store B with accepted observation O2 (X24, X28).
inline Extra occurrence(QByteArray decision, QByteArray revision, QByteArray body) {
    return [=](const Store &s) {
        s.insert("INSERT INTO subathon_rate_sync_publication_occurrences VALUES(?,?,?,?,?)",
                 {decision, revision, blob("O2"), rso_id, body});
    };
}

// The v23 and v24 bases: the STORAGE-021 v22 donor (STORAGE_035_DONOR) through the real v23
// rebuild, then the sealed v24 head built with rates_015::build_v24 (776.100, K17: since
// RULES-007's v25 the production advance no longer stops at 24) and verified at head 24 through the
// shipped writer. Every row runs on a fresh copy of its base (§8).
struct Bases {
    s3::DisposableFile v23, v24;
    void build() {
        namespace sd = subathon::server::detail;
        require(QFile::copy(qEnvironmentVariable("STORAGE_035_DONOR"), v23.path()),
                "Copy the stopped STORAGE-021 v22 donor");
        auto inspected = sd::inspect_v22_pre_open(v23.path(), s3::setup_profile);
        require(std::holds_alternative<sd::V22PreOpenWitness>(inspected), "Authentic v22 donor");
        {
            SqliteWriter writer;
            require(writer.open(v23.path(), s3::setup_profile) == StorageError::none, "Open donor");
            s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                                   return sd::enqueue_v23_rebuild(
                                       std::get<sd::V22PreOpenWitness>(inspected),
                                       sd::testing::FakeOps02UpdateHoldIssuer::issue(),
                                       sd::V23RebuildAccess::acquire(writer), {}, {},
                                       std::move(done));
                               }),
                               23, 1);
            s3::shutdown_writer(writer);
        }
        v23.copy_to(v24);
        rates_015::build_v24(v24);
        SqliteWriter writer;
        require(writer.open(v24.path(), s3::setup_profile) == StorageError::none, "Open v24 base");
        require(storage_035_fixture::head(writer) == 24, "The built v24 base is at head 24");
        s3::shutdown_writer(writer);
    }
    std::unique_ptr<Store> fresh(bool on_v23 = false) const {
        auto store = std::make_unique<Store>();
        (on_v23 ? v23 : v24).copy_to(store->file);
        return store;
    }
    // Store A, or A23 on the v23 base: the closure, then the writer (§6, I872C-14).
    std::unique_ptr<Store> store_a(Closure c = {}, Extra pre = {}, Extra post = {},
                                   bool on_v23 = false) const {
        auto s = fresh(on_v23);
        if (pre)
            pre(*s);
        insert_closure(*s, c);
        if (post)
            post(*s);
        s->open();
        return s;
    }
    // Store B (B' when pinned): the shipped manual base M2 / B2 / V2, then its closure (§6).
    std::unique_ptr<Store> store_b(Closure c = closure_b(), Extra post = {},
                                   bool pinned = false) const {
        auto s = fresh();
        s->open();
        save(*s, manual("K2", "E", "B2", "V2", "M2", pinned), manual_basis);
        s->close();
        insert_closure(*s, c);
        if (post)
            post(*s);
        s->open();
        return s;
    }
};
} // namespace rates_016
