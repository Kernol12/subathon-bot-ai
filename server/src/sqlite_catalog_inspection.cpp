// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_catalog_inspection.hpp"

#include <QSet>
#include <algorithm>
#include <limits>
#include <map>
#include <utility>

namespace subathon::server::detail {
const QString header_ddl = "CREATE TABLE subathon_catalog(singleton INTEGER PRIMARY KEY, "
                           "catalog_format INTEGER NOT NULL, store_identity TEXT NOT NULL)";
const QString history_ddl = "CREATE TABLE subathon_migration_history(version INTEGER PRIMARY KEY, "
                            "migration_id TEXT NOT NULL UNIQUE, content_sha256 BLOB NOT NULL)";
const QString store_identity = "subathon.sqlite-store";

[[noreturn]] void invalid_manifest() { throw MigrationFailure(MigrationReason::invalid_manifest); }

void add_size(qsizetype &total, qsizetype amount) {
    if (amount < 0 || total > std::numeric_limits<qsizetype>::max() - amount)
        invalid_manifest();
    total += amount;
}

// Measure without allocating an encoded buffer. Reject repair by QString's UTF-8
// encoder, embedded NUL and unpaired UTF-16 surrogates. Genuine U+FFFD is valid.
qsizetype utf8_size(const QString &text) {
    qsizetype size = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto unit = text[i].unicode();
        if (unit == 0)
            invalid_manifest();
        if (QChar::isHighSurrogate(unit)) {
            if (++i == text.size() || !text[i].isLowSurrogate())
                invalid_manifest();
            add_size(size, 4);
        } else if (QChar::isLowSurrogate(unit)) {
            invalid_manifest();
        } else {
            add_size(size, unit < 0x80 ? 1 : unit < 0x800 ? 2 : 3);
        }
    }
    return size;
}

QByteArray strict_utf8(const QString &text) {
    const auto size = utf8_size(text);
    const auto bytes = text.toUtf8();
    // utf8_size already establishes valid Unicode scalars. A decoder round trip
    // would consume an initial BOM, which is content in these framed fields.
    if (bytes.size() != size)
        invalid_manifest();
    return bytes;
}

static bool byte_less(const QByteArray &left, const QByteArray &right) {
    return std::lexicographical_compare(
        left.begin(), left.end(), right.begin(), right.end(), [](char a, char b) {
            return static_cast<unsigned char>(a) < static_cast<unsigned char>(b);
        });
}

QList<EncodedObject> encoded_objects(const QList<CatalogObject> &objects) {
    QList<EncodedObject> result;
    result.reserve(objects.size());
    for (const auto &object : objects)
        result.append(
            {object,
             {strict_utf8(object.type), strict_utf8(object.name), strict_utf8(object.table_name),
              object.sql ? "1" : "0", object.sql ? strict_utf8(*object.sql) : QByteArray{}}});
    std::sort(result.begin(), result.end(), [](const auto &left, const auto &right) {
        for (size_t i = 0; i < left.fields.size(); ++i) {
            if (left.fields[i] != right.fields[i])
                return byte_less(left.fields[i], right.fields[i]);
        }
        return false;
    });
    return result;
}

static QList<CatalogObject> sorted_objects(const QList<CatalogObject> &objects) {
    QList<CatalogObject> result;
    for (const auto &entry : encoded_objects(objects))
        result.append(entry.object);
    return result;
}

QList<CatalogObject> reserved_objects() {
    return {{"table", "subathon_catalog", "subathon_catalog", header_ddl},
            {"table", "subathon_migration_history", "subathon_migration_history", history_ddl},
            {"index", "sqlite_autoindex_subathon_migration_history_1", "subathon_migration_history",
             std::nullopt}};
}

bool valid_id(const QString &id, qsizetype limit) {
    if (id.isEmpty() || id.size() > std::min<qsizetype>(128, limit))
        return false;
    for (const auto character : id)
        if (character.unicode() < 0x21 || character.unicode() > 0x7e)
            return false;
    return true;
}

static bool text_value(const QVariant &value) {
    return value.metaType().id() == QMetaType::QString && !value.isNull();
}
bool integer_value(const QVariant &value) {
    return value.metaType().id() == QMetaType::Int || value.metaType().id() == QMetaType::LongLong;
}

void verify_catalog_schema(const QList<CatalogObject> &actual,
                           const QList<CatalogObject> &expected) {
    if (actual != expected)
        throw MigrationFailure(MigrationReason::schema_mismatch);
}

namespace {
QString stored_text(const QVariant &value, const QVariant &type, const QVariant &raw,
                    MigrationReason reason) {
    if (!text_value(type) || type.toString() != "text" || !text_value(value) ||
        raw.metaType().id() != QMetaType::QByteArray)
        throw MigrationFailure(reason);
    try {
        if (strict_utf8(value.toString()) == raw.toByteArray())
            return value.toString();
    } catch (const MigrationFailure &) {
        // Invalid encoded database text is a catalog/schema refusal, not a
        // change to the already admitted manifest's validity.
    }
    throw MigrationFailure(reason);
}
class CatalogInspection final {
    using Query = detail::ClockProbeQuery;

  public:
    CatalogInspection(const MigrationManifest &manifest, const QList<QByteArray> &hashes,
                      CatalogQuery execute)
        : manifest_(manifest), hashes_(hashes), execute_(execute) {}

    qint32 inspect_store() {
        const auto head = inspect_history();
        if (head > 0)
            verify_catalog_schema(schema_, manifest_.steps[head - 1].expected_schema);
        verify_catalog_integrity(execute_);
        return head;
    }

    // Everything before the schema of the head. Head 0 is an empty store.
    qint32 inspect_history() {
        // The encoding gate must precede every raw-text/schema/catalog observation.
        verify_encoding();
        const auto &schema = schema_ = read_catalog_schema(execute_);
        if (schema.isEmpty())
            return 0;
        bool header = false, history = false;
        for (const auto &object : schema) {
            header = header || object.name == "subathon_catalog";
            history = history || object.name == "subathon_migration_history";
        }
        if (!header && !history)
            throw MigrationFailure(MigrationReason::foreign_store);
        if (!header || !history)
            throw MigrationFailure(MigrationReason::catalog_mismatch);
        for (const auto &required : reserved_objects())
            if (!schema.contains(required))
                throw MigrationFailure(MigrationReason::schema_mismatch);
        const auto headers =
            execute_(Query::header,
                     "SELECT singleton,catalog_format,store_identity,typeof(singleton),"
                     "typeof(catalog_format),typeof(store_identity),CAST(store_identity AS BLOB) "
                     "FROM main.subathon_catalog");
        if (headers.size() != 1 || headers[0].size() != 7)
            throw MigrationFailure(MigrationReason::catalog_mismatch);
        const auto &row = headers[0];
        if (stored_integer(row[0], row[3]) != 1)
            throw MigrationFailure(MigrationReason::catalog_mismatch);
        // Before any history or version decision: another format has other versions.
        if (stored_integer(row[1], row[4]) != manifest_.catalog_format)
            throw MigrationFailure(MigrationReason::unsupported_catalog_format);
        if (stored_text(row[2], row[5], row[6], MigrationReason::catalog_mismatch) !=
            store_identity)
            throw MigrationFailure(MigrationReason::foreign_store);
        const auto histories = execute_(
            Query::history,
            "SELECT version,migration_id,content_sha256,typeof(version),typeof(migration_id),"
            "typeof(content_sha256),CAST(migration_id AS BLOB) "
            "FROM main.subathon_migration_history ORDER BY version");
        if (histories.isEmpty())
            throw MigrationFailure(MigrationReason::catalog_mismatch);
        QSet<QString> ids;
        qint32 head = 0;
        for (const auto &entry : histories) {
            if (entry.size() != 7)
                throw MigrationFailure(MigrationReason::catalog_mismatch);
            const auto version = stored_integer(entry[0], entry[3]);
            const auto id =
                stored_text(entry[1], entry[4], entry[6], MigrationReason::catalog_mismatch);
            if (version < 1 || version > std::numeric_limits<qint32>::max() ||
                version != static_cast<qint64>(head) + 1 || !valid_id(id, 128) ||
                ids.contains(id) || !text_value(entry[5]) || entry[5].toString() != "blob" ||
                entry[2].metaType().id() != QMetaType::QByteArray ||
                entry[2].toByteArray().size() != 32)
                throw MigrationFailure(MigrationReason::catalog_mismatch);
            if (version > manifest_.steps.size())
                throw MigrationFailure(MigrationReason::unsupported_version);
            const auto &step = manifest_.steps[version - 1];
            if (id != step.id || entry[2].toByteArray() != hashes_[version - 1])
                throw MigrationFailure(MigrationReason::catalog_mismatch);
            ids.insert(id);
            head = static_cast<qint32>(version);
        }
        if (!manifest_.supported_starting_versions.contains(head))
            throw MigrationFailure(MigrationReason::unsupported_version);
        return head;
    }

  private:
    const MigrationManifest &manifest_;
    const QList<QByteArray> &hashes_;
    CatalogQuery execute_;
    QList<CatalogObject> schema_;

    qint64 stored_integer(const QVariant &value, const QVariant &type) {
        if (!text_value(type) || type.toString() != "integer" || !integer_value(value))
            throw MigrationFailure(MigrationReason::catalog_mismatch);
        return value.toLongLong();
    }
    void verify_encoding() {
        const auto rows = execute_(Query::encoding, "SELECT * FROM pragma_encoding()");
        if (rows.size() != 1 || rows[0].size() != 1 || !text_value(rows[0][0]) ||
            rows[0][0].toString() != "UTF-8")
            throw MigrationFailure(MigrationReason::unsupported_encoding);
    }
};

// clang-format off
// The 38 versions of format 1: ID and step digest. Nothing else of them is needed, and no store of
// them is ever opened for writing.
constexpr std::pair<const char *, const char *> format_1_steps[]{
    {"retain-config-context-v1", "0906f121c3ba1193cdea41a70f1c91013724ea90416b0f1d04b6c23d8f091f5e"},
    {"identified-receipts-v1", "24614f68e9c41a29751ea9ef6ba08fcf655b1cdb0e0c097cb1601bb1581553a2"},
    {"contribution-evidence-v1", "b72249ba22c4838af98b9ae29600e70969cf3295eea958a30074167221d2ad1d"},
    {"captured-application-plans-v1", "bbb8140119b29f54f419479851d4fdf42b6a928f5451e4de756389d2bc359c50"},
    {"atomic-application-bundles-v1", "c9ba98fa4fe2a42cc6ed9776baa011fc2b93cf879e7374b53e9a6128f7d7afbb"},
    {"durable-application-holds-v1", "9f5b61d41dc644c417808d781cea73144a8d019ad95646373c30751e71596d0a"},
    {"reference-initial-captures-v1", "efe4d5927002c1849ee51b9c3a988ea5b8bcab9eb8547ad5f12387b27c33b218"},
    {"account-sessions-v1", "ec41d4b3bf7d04a3e846b401060cc3ed9430020db3dfce0e2650ed76f6a46d5b"},
    {"permission-graph-v1", "a818324e2ff37a638fa00dcb89e3c4b89140fe7e09e1c6eb06d20bcc38be7f68"},
    {"reference-authority-v1", "d0c8f1348abbc3521293ee2d3af3fa75fbeb65c40e5a5589c3c1e9953e172315"},
    {"delivery-jobs-v1", "342ab385bd4b70d75ec5bbf16ef0b34d6173d5a4f41da539a85d1c6412cdfbc7"},
    {"milestone-groups-v1", "590881656952aa89350784c4de3ea50a7d002c3d1b00baf21f1e04aede36f18e"},
    {"milestone-group-decisions-v1", "06479f8418119285626522c9f4fa84096b28a594c617a017c8b842ddbd37f7de"},
    {"modifier-activations-v1", "a6ca951e91632dd7a2f5bb0f4028a95eb6b0397545cf942a8e34d690e65ea1c8"},
    {"financial-refunds-v1", "93a31cfe433644a09ce603bc211390950e481b1e0bdef8d36e579160e7d2c7b6"},
    {"provider-credentials-v1", "7246930c294455e1d6542dccaaa0d7f3727fd6c2444cf29f8a4f8b32d2ca6b3d"},
    {"rate-overrides-v1", "b14cfdd3a3f69b84d884c4a274d9f4d14389b958726ad5b500e648fddac6783f"},
    {"milestone-target-edits-v1", "1cc2095026cf3d296c11ceb05a74b56e5228951161acc64834c9a00cc17646f4"},
    {"contribution-review-v1", "407229e831e3f1368f2b5cba415c56fe0cc1b45a30ddfb496c39ec72504e8e87"},
    {"connector-intake-storage-v1", "eb1758529cd052df4f8ed80ab693a6219afa519ae9db5f1b00f2f6bae05bf7e1"},
    {"milestone-slot-interruption-storage-v1", "52b68a611a96311f137c033cf5b0a376a585e555a56b555e20de3938d4db463e"},
    {"clock-checkpoints-v1", "2c8b634d2ed28a81f949e8a31e7d9de991bf513f4f5000194b1eaafb725d27bf"},
    {"exact-valuation-plan-revisions-rebuild-and-snapshots-v1", "236e900671482ea7b73162b45c78b9bd576f46cdf20191414748bc7e4632de28"},
    {"rate-sync-publications-v1", "add365e2e34bca62754db656035a1f0599365809f292bb8fea4a8ea9a5bb8f3a"},
    {"rule-chain-state-v1", "4a39e8ae24b81f7615ba91e151fb6f28d152a2e24bec192491de92ded6e2edf2"},
    {"contribution-settlement-admission-v1", "2a7009e5e3c586d44c409550d6c756455dae75d8eedd8501d6e0edb5dcbe3d9a"},
    {"identity-enrollment-storage-v1", "1dc0fef2b6428899c71bfa37d56135b22858591fb18581cb300bde62e851e61e"},
    {"connector-intake-holds-v1", "37393d14150f9891ec0418a2af4301499e0b6be9139cabe2a63dfa36191976f4"},
    {"twitch-management-audit-v1", "4e1a959ba1c7e9f2105d4e6a2c0ece79e862fa89729f7675e1ff572af497ec4d"},
    {"rule-intake-custody-v1", "1a3336d1d6dbf373319fb95d323f3837a3a0fa89ccdeee5db07549f40cf9dcad"},
    {"overlay-grants-v1", "28f12036a1a5f6050007aa2f71423205e7323407365eb6a0b69730b7fee45a4a"},
    {"scene-drafts-v1", "1c6938eb118e9a451555e276850ae52c6b8b818ce467054fb1245ac5956273c9"},
    {"historical-display-v1", "14089ebb1f6769fae537bee5b739c39b1042eb7029066e5cd2954667a9836fe3"},
    {"rate-sync-state-v1", "60fb4fa4e5f8e10c9ccb16eb6f360c5ee83b442deacad4c0d422e96c2e72782a"},
    {"setup-sections-v1", "9a2649f51477c164dae0c4feb879608e10a21e8edeb38b9ab97dd9e23edb8ffd"},
    {"restore-review-v1", "4ad6add516325518ea47012a59927e4cdcfefda342d4ab7655cb8ce1fe29be7b"},
    {"timer-adjustments-v1", "8ee1a8bfe2abbf95074d6a2167ff299c70dd6973320cd3381df63ca7cab2cf9c"},
    {"scene-publications-v1", "54a78ca9ee5c48689e60e3e14f45882b4d46a7b5d9264da213daa781fdd24c7b"},
};
// clang-format on
} // namespace

bool proved_format_1(CatalogQuery execute) {
    static const auto known = [] {
        std::pair<MigrationManifest, QList<QByteArray>> all;
        for (const auto &[id, digest] : format_1_steps) {
            const auto version = static_cast<qint32>(all.first.steps.size() + 1);
            all.first.steps.append({version, QString::fromLatin1(id), {}, {}});
            all.first.supported_starting_versions.append(version);
            all.second.append(QByteArray::fromHex(digest));
        }
        return all;
    }();
    try {
        return CatalogInspection(known.first, known.second, execute).inspect_history() > 0;
    } catch (const MigrationFailure &) {
        return false;
    }
}

ProvedVersion proved_version(const MigrationManifest &manifest, const QList<QByteArray> &hashes,
                             CatalogQuery execute) {
    // Both proofs read the same rows, so they are fetched once.
    std::map<ClockProbeQuery, SqlRows> seen;
    const auto once = [&](ClockProbeQuery kind, const QString &sql) {
        const auto [at, first] = seen.try_emplace(kind);
        if (first)
            at->second = execute(kind, sql);
        return at->second;
    };
    try {
        const auto head = CatalogInspection(manifest, hashes, once).inspect_history();
        return head > 0 && head < manifest.steps.size() && inspect_store(manifest, hashes, once) > 0
                   ? ProvedVersion::older
                   : ProvedVersion::none;
    } catch (const MigrationFailure &failure) {
        if (failure.reason() == MigrationReason::unsupported_version)
            return ProvedVersion::newer;
        return failure.reason() == MigrationReason::unsupported_catalog_format &&
                       manifest.catalog_format == 2 && proved_format_1(once)
                   ? ProvedVersion::older
                   : ProvedVersion::none;
    }
}

void verify_catalog_integrity(CatalogQuery execute) {
    const auto rows =
        execute(ClockProbeQuery::integrity, "SELECT * FROM pragma_integrity_check() LIMIT 2");
    if (rows.size() != 1 || rows[0].size() != 1 || !text_value(rows[0][0]) ||
        rows[0][0].toString() != "ok")
        throw MigrationFailure(MigrationReason::integrity_failed);
    if (!execute(ClockProbeQuery::foreign_keys, "SELECT * FROM pragma_foreign_key_check() LIMIT 1")
             .isEmpty())
        throw MigrationFailure(MigrationReason::integrity_failed);
}

QList<CatalogObject> read_catalog_schema(CatalogQuery execute) {
    const auto rows = execute(
        ClockProbeQuery::schema,
        "SELECT type,name,tbl_name,sql,typeof(type),typeof(name),typeof(tbl_name),typeof(sql),"
        "CAST(type AS BLOB),CAST(name AS BLOB),CAST(tbl_name AS BLOB),CAST(sql AS BLOB) "
        "FROM main.sqlite_schema");
    QList<CatalogObject> objects;
    for (const auto &row : rows) {
        if (row.size() != 12)
            throw MigrationFailure(MigrationReason::schema_mismatch);
        CatalogObject object;
        object.type = stored_text(row[0], row[4], row[8], MigrationReason::schema_mismatch);
        object.name = stored_text(row[1], row[5], row[9], MigrationReason::schema_mismatch);
        object.table_name =
            stored_text(row[2], row[6], row[10], MigrationReason::schema_mismatch);
        if (text_value(row[7]) && row[7].toString() == "null" && row[3].isNull() &&
            row[11].isNull())
            object.sql = std::nullopt;
        else
            object.sql = stored_text(row[3], row[7], row[11], MigrationReason::schema_mismatch);
        objects.append(std::move(object));
    }
    return sorted_objects(objects);
}

qint32 inspect_store(const MigrationManifest &manifest, const QList<QByteArray> &hashes,
                     CatalogQuery execute) {
    return CatalogInspection(manifest, hashes, execute).inspect_store();
}

} // namespace subathon::server::detail
