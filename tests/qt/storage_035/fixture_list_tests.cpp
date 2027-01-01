// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-035 (#943) tests PR B1, contract r5: server_storage_035_fixture, built with
// SUBATHON_SUCCESSOR_FIXTURE_CATALOG on the populated list of three steps (#738). B1 holds the
// fixture data and the pure list rows: E02-E05, E32, E36, E37, 943.8's swapped pair and 943.6's
// built-projection check. The writer lifecycle rows are B2 (943.4). This executable's link is B3's
// member-selection check (943.5). The rows run against the real compiler and the real leaf,
// compiled into this executable with the macro. Seals come from the author's script (derive.py
// (#1523)) over shipped literals, never a run. Four of the five E05 variants extend the three small
// steps of format2_literals.hpp, the fifth the two entries of format 1. Their digests and seals
// come from a script of the same kind.
#include "format2/domain_advance.hpp"
#include "format2/format2_literals.hpp"
#include "populated/list.hpp"
#include "successor_fixture_digests.hpp"
#include "successor_support.hpp"

#include <deque>
#include <functional>
#include <memory>
#include <span>

namespace {
using namespace storage_035_fixture;
namespace populated = storage_035_populated;

// What the script derives for the populated list (docs K24), written here apart from the constants
// that build it.
constexpr sd::SealedSuccessorLimits fixture_seal{{3, 32, 411, 821'829}, {17, 196, 834, 944'192}};
constexpr sd::SuccessorAllowance fixture_fresh{214, 8'804, 419, 472'119};

// The two entries of format 1 after v23, only for the E05 variant `statements`.
EntrySpec spec_a() {
    return {24,
            fixture_a_id,
            {fixture_a_table},
            {fixture_a_object},
            fixture_a_digest,
            fixture_a_prefix};
}
EntrySpec spec_b() {
    return {25,
            fixture_b_id,
            {fixture_b_table, fixture_b_index},
            {fixture_b_objects[0], fixture_b_objects[1]},
            fixture_b_digest,
            fixture_b_prefix};
}

// The populated list with its last entry changed by `edit`; every other literal is kept.
std::unique_ptr<VariantList>
variant(const std::function<void(EntrySpec &)> &edit, sd::SealedSuccessorLimits seal = fixture_seal,
        std::function<void(std::vector<sd::V23SchemaObject> &)> reorder = {},
        sd::SuccessorAllowance fresh = fixture_fresh) {
    auto specs = populated::specs();
    edit(specs.back());
    return std::make_unique<VariantList>(std::move(specs), seal, std::move(reorder), 2, fresh);
}

// L4: the list refuses invalid_manifest; the literal check gives `literals`.
void expect_refused(const sd::SuccessorCatalog &list, bool literals, const QString &what) {
    const auto outcome = sd::compile_successor_catalog(list);
    const auto *reason = std::get_if<MigrationReason>(&outcome);
    require(reason && *reason == MigrationReason::invalid_manifest,
            what + ": compile_successor_catalog gives invalid_manifest" +
                (reason ? stub_note(*reason) : QString()));
    require(sd::check_successor_literals(list) == literals,
            what + QString(": check_successor_literals is %1").arg(literals));
}

// Generated statements and objects of the E05 cap variants, in stable storage. The texts
// equal those of the scripts.
struct Generated {
    std::deque<std::string> text;
    std::string_view keep(std::string s) { return text.emplace_back(std::move(s)); }
    void none(EntrySpec &e, int count) {
        e.statements.insert(e.statements.end(), count, keep(std::string(none_sql)));
    }
    void wide(EntrySpec &e, std::size_t bytes) {
        auto sql = std::string(none_sql) + " --";
        sql.resize(bytes, 'x');
        e.statements.push_back(keep(std::move(sql)));
    }
    void indexes(EntrySpec &e, int count) {
        const auto table = std::string(e.added.front().table_name);
        for (int i = 1; i <= count; ++i)
            e.added.push_back({"index", keep("sqlite_autoindex_" + table + "_" + std::to_string(i)),
                               e.added.front().table_name, std::nullopt});
    }
    // Eight views: the first seven of length lengths[0], the last of lengths.back().
    void views(EntrySpec &e, std::initializer_list<std::size_t> lengths) {
        for (int i = 1; i <= 8; ++i) {
            const auto name = keep("fixture_successor_pad_" + std::to_string(i));
            const auto padding = i < 8 ? *lengths.begin() : *(lengths.end() - 1);
            e.added.push_back({"view", name, name,
                               keep("CREATE VIEW " + std::string(name) + " AS SELECT '" +
                                    std::string(padding, 'x') + "'")});
        }
    }
    static constexpr std::string_view none_sql = "DROP TABLE IF EXISTS fixture_successor_none";
};

// The three steps of format2_literals.hpp as separate entries. The last one names its table first,
// for Generated::indexes.
std::vector<EntrySpec> format_2_specs() {
    using namespace storage_035_format2;
    const auto spec = [](const sd::V23StepData &step, std::vector<sd::V23SchemaObject> added) {
        return EntrySpec{step.version,
                         step.id,
                         {step.statements.begin(), step.statements.end()},
                         std::move(added),
                         step.step_sha256_hex,
                         step.prefix_sha256_hex};
    };
    return {spec(steps[0], {std::begin(objects_1), std::end(objects_1)}), spec(steps[1], {a_table}),
            spec(steps[2], {b_table, b_index})};
}

// One re-sealed cap variant: only the last step changes. With `fresh` it extends the three steps of
// format 2, which always carry a fresh allowance, otherwise the two entries of the fixture list.
struct CapVariant {
    const char *name;
    sd::SealedSuccessorLimits seal;
    std::optional<sd::SuccessorAllowance> fresh;
    std::string_view digest, prefix;
    void (*edit)(Generated &, EntrySpec &last);
};

// Builds each variant and checks its derived digests and prefixes before any compilation.
std::vector<std::unique_ptr<VariantList>> build(Generated &g, std::span<const CapVariant> caps) {
    std::vector<std::unique_ptr<VariantList>> lists;
    for (const auto &cap : caps) {
        auto specs = cap.fresh ? format_2_specs() : std::vector{spec_a(), spec_b()};
        cap.edit(g, specs.back());
        specs.back().digest = cap.digest;
        specs.back().prefix = cap.prefix;
        lists.push_back(std::make_unique<VariantList>(std::move(specs), cap.seal, nullptr,
                                                      cap.fresh ? 2 : 1, cap.fresh));
        const auto &catalog = lists.back()->catalog;
        require_literal_digests(catalog);
        QCryptographicHash prefix(QCryptographicHash::Sha256);
        if (!cap.fresh) {
            for (const auto *digest : s3::step_digests)
                prefix.addData(QByteArray::fromHex(digest));
            prefix.addData(QByteArray::fromHex(s3::v23_digest));
        }
        for (const auto &entry : catalog.entries) {
            prefix.addData(QByteArray::fromHex(literal(entry.step_sha256_hex)));
            require(prefix.result().toHex() == literal(entry.prefix_sha256_hex),
                    QString("%1: the prefix of step %2").arg(cap.name).arg(entry.version));
        }
    }
    return lists;
}
} // namespace

class Storage035FixtureListTests final : public QObject {
    Q_OBJECT

  private slots:
    void e32_fixture_list_selected() {
        row([] {
            const auto &list = sd::sqlite_successor_catalog();
            require_not_stub(list);
            require(list.catalog_format == 2 && list.releases.empty() && list.entries.size() == 3,
                    "A list of catalog format 2 with three entries and no release");
            const std::array ids{populated::id_1, fixture_a_id, fixture_b_id};
            for (std::size_t i = 0; i < 3; ++i)
                require(list.entries[i].version == int(i) + 1 && list.entries[i].id == ids[i],
                        QString("Entry %1 has its version and fixture- ID").arg(i + 1));
            require(sd::check_successor_literals(list),
                    "check_successor_literals accepts the fixture list");
        });
    }

    // 943.6, passing on main: each built projection is canonical and hashes to its literal,
    // the prefixes chain from version 1, and both seals are the derived ones.
    void fixture_projections_hash_to_literals() {
        row([] {
            const auto &list = sd::sqlite_successor_catalog();
            require_not_stub(list);
            require_literal_digests(list);
            const std::array digests{populated::digest_1, populated::digest_2, populated::digest_3};
            const std::array prefixes{populated::prefix_1, populated::prefix_2,
                                      populated::prefix_3};
            constexpr std::array<std::size_t, 3> sizes{408, 409, 411};
            QCryptographicHash prefix(QCryptographicHash::Sha256);
            require(list.entries.size() == sizes.size(), "Three entries");
            for (std::size_t i = 0; i < sizes.size(); ++i) {
                const auto &entry = list.entries[i];
                prefix.addData(QByteArray::fromHex(digests[i]));
                require(entry.version == int(i) + 1 && entry.step_sha256_hex == digests[i] &&
                            entry.prefix_sha256_hex == prefixes[i] &&
                            prefix.result().toHex() == prefixes[i] &&
                            std::ranges::is_sorted(entry.projection, canonical_less) &&
                            entry.projection.size() == sizes[i],
                        QString("v%1: chained prefix, canonical %2-object projection")
                            .arg(entry.version)
                            .arg(entry.projection.size()));
            }
            require(same(list.sealed.migration, fixture_seal.migration) &&
                        same(list.sealed.allowance, fixture_seal.allowance) && list.fresh &&
                        same(*list.fresh, fixture_fresh),
                    "The seals are the derived {3, 32, 411, 821,829} / {17, 196, 834, 944,192} and "
                    "{214, 8,804, 419, 472,119}");
        });
    }

    // L7 on the fixture list as built, and on E03's changed-statement variant.
    void e37_gate_on_fixture_list() {
        row([] {
            storage_035_domain::require_seals(fixture_seal, fixture_fresh);
            const auto changed = variant([](EntrySpec &b) {
                b.statements[1] = "CREATE INDEX fixture_successor_b_a ON fixture_successor_b(A_id)";
            });
            bool gate_refused = false;
            try {
                shipped_list_gate(changed->catalog, fixture_seal);
            } catch (const std::runtime_error &) {
                gate_refused = true;
            }
            require(gate_refused, "The gate refuses the changed-statement variant");
            expect_refused(changed->catalog, true, "E37 changed statement");
        });
    }

    void e02_digest_bit() {
        row([] {
            const auto list = variant([](EntrySpec &b) {
                b.digest = "72c23534f389ebd9dcb065c57e30831a3ed74437ebc0dcf0253b2ca83778368a";
            });
            expect_refused(list->catalog, false, "E02 digest with one bit changed");
        });
    }

    void e03_prefix_versions_statement() {
        row([] {
            expect_refused(variant([](EntrySpec &b) {
                               b.prefix = "310da1c05800efaf62b2413c88798f55c6926563f46b96d02cb"
                                          "72e4ca95e0811";
                           })->catalog,
                           false, "E03 wrong prefix literal");
            expect_refused(variant([](EntrySpec &b) { b.version = 4; })->catalog, false,
                           "E03 versions 2 and 4");
            // Same byte count: limits and allowance are unchanged; only the digest differs.
            expect_refused(
                variant([](EntrySpec &b) {
                    b.statements[1] =
                        "CREATE INDEX fixture_successor_b_a ON fixture_successor_b(A_id)";
                })->catalog,
                true, "E03 changed statement");
        });
    }

    // C943-2: one variant per sealed field, each one above its computed value. A raised seal
    // passes every preflight and cap check, so only the seal comparison can refuse it.
    void e04_each_sealed_field_plus_one() {
        row([] {
            using L = MigrationLimits;
            using A = sd::SuccessorAllowance;
            const std::pair<qsizetype L::*, const char *> limits[]{
                {&L::versions, "versions"},
                {&L::id_bytes, "id_bytes"},
                {&L::schema_objects, "schema_objects"},
                {&L::manifest_utf8_bytes, "manifest_utf8_bytes"}};
            const std::pair<qsizetype A::*, const char *> allowance[]{
                {&A::statements, "statements"},
                {&A::statement_utf8_bytes, "statement_utf8_bytes"},
                {&A::result_rows, "result_rows"},
                {&A::result_value_bytes, "result_value_bytes"}};
            for (const auto &[field, name] : limits) {
                auto seal = fixture_seal;
                ++(seal.migration.*field);
                expect_refused(variant([](EntrySpec &) {}, seal)->catalog, true,
                               QString("E04 limit %1 + 1").arg(name));
            }
            for (const auto &[field, name] : allowance) {
                auto seal = fixture_seal;
                ++(seal.allowance.*field);
                expect_refused(variant([](EntrySpec &) {}, seal)->catalog, true,
                               QString("E04 allowance %1 + 1").arg(name));
                auto fresh = fixture_fresh;
                ++(fresh.*field);
                expect_refused(variant([](EntrySpec &) {}, fixture_seal, {}, fresh)->catalog, true,
                               QString("E04 fresh allowance %1 + 1").arg(name));
            }
        });
    }

    // C943-2: one re-sealed variant per cap (943.1). Its digest and seal equal the derived values,
    // so the refusal comes from the cap. In format 2 a fresh store needs four statements more
    // than the advance, so only `statements` on format 1 reaches the limit of the advance (#738).
    // The width binds both allowances.
    void e05_each_cap_exceeded() {
        row([] {
            Generated g;
            const CapVariant caps[]{
                {"statements",
                 {{25, 55, 297, 2'398'234}, {257, 197, 650, 703'152}},
                 std::nullopt,
                 "e7ab62f23245ccdcf857a0c42ed32b78ebaf0bca72f80869289fa65d7e6e8392",
                 "7deb296b59f03b2ff0386396efa94a712d85c0dd9731079742622aec3d75c8f5",
                 [](Generated &gen, EntrySpec &b) { gen.none(b, 240); }},
                {"fresh statements",
                 {{3, 32, 8, 13'093}, {253, 196, 28, 7'188}},
                 sd::SuccessorAllowance{257, 196, 16, 3'617},
                 "ed6ca2bd565c0cc4781a0ff258e52db68355f4818f1f09870130b1cc5b5950da",
                 "3afd955f6d906c70ff05ac7917b32bc0c2bb3e5fa955577e9bb6bd1a07e199cb",
                 [](Generated &gen, EntrySpec &b) { gen.none(b, 236); }},
                {"width",
                 {{3, 32, 8, 68'482}, {18, 65'537, 28, 7'188}},
                 sd::SuccessorAllowance{22, 65'537, 16, 3'617},
                 "cdee358602c503e7fb1f2f24171fe73542aee73afda5e7ecd1b757cadea0601a",
                 "12f70cd0ad5e19567b090ffc52b6af630ac8c7e4f4d7e26ff1828cab9701ef03",
                 [](Generated &gen, EntrySpec &b) { gen.wide(b, 65'537); }},
                {"rows",
                 {{3, 32, 2'043, 134'113}, {17, 196, 4'098, 987'700}},
                 sd::SuccessorAllowance{21, 196, 2'051, 493'873},
                 "6ad1e7c7efbf03f7da1b95c13c39254a2f2c54a60c29dc7aa260017cee612783",
                 "90017832d3d0bbcb0479750918aaa678cf139bf784e8bc276aa07e107fda04af",
                 [](Generated &gen, EntrySpec &b) { gen.indexes(b, 2035); }},
                {"value bytes",
                 {{3, 32, 16, 1'049'277}, {17, 196, 44, 4'194'308}},
                 sd::SuccessorAllowance{21, 196, 24, 2'097'177},
                 "8acc1d00a0e1b1a626a92c436a2b94f30cb36d516cc73b674d442112cb621665",
                 "71484729efdc03677a69b234af4d3e8981bbbc88a5f765fe52cbae2461b02869",
                 [](Generated &gen, EntrySpec &b) { gen.views(b, {130'693, 130'697}); }},
            };
            const auto lists = build(g, caps); // every digest checked before any refusal
            for (std::size_t i = 0; i < lists.size(); ++i)
                expect_refused(lists[i]->catalog, true, QString("E05 %1 cap").arg(caps[i].name));
        });
    }

    // T943B-1: each field exactly at its cap is accepted, so a `>=` cap check fails. At N
    // each extra object adds two rows and each extra payload byte costs four bytes.
    void e05_each_cap_reached_is_accepted() {
        row([] {
            Generated g;
            const CapVariant caps[]{
                {"statements",
                 {{25, 55, 297, 2'398'191}, {256, 197, 650, 703'152}},
                 std::nullopt,
                 "4cc7e83f3b8883ca5c16c9baaa2a05e928cca2e4564b69237121e2d1fe28fa2b",
                 "29958de7eafe0c38cd3dfeac0571231ef692e2cfe90959a0e2477c27fc986c39",
                 [](Generated &gen, EntrySpec &b) { gen.none(b, 239); }},
                {"fresh statements",
                 {{3, 32, 8, 13'050}, {252, 196, 28, 7'188}},
                 sd::SuccessorAllowance{256, 196, 16, 3'617},
                 "3f8f67da30d9333af0a998050146221b68dd1a178df5f6a1b8562fe3ccad2afb",
                 "368267ff5d4342729d109daa4d3f0c8b2a1bb7428e07c6aff850d9ad0a1b5f2d",
                 [](Generated &gen, EntrySpec &b) { gen.none(b, 235); }},
                {"width",
                 {{3, 32, 8, 68'481}, {18, 65'536, 28, 7'188}},
                 sd::SuccessorAllowance{22, 65'536, 16, 3'617},
                 "74655dbe2844c51c9567a2c857add67a247a669679d1438f418b06bdf249ae24",
                 "b4e77ddbea9e9738140fe3b7ea37e893f312de105a99729e03572ec0ffa0fdb3",
                 [](Generated &gen, EntrySpec &b) { gen.wide(b, 65'536); }},
                {"rows",
                 {{3, 32, 2'042, 134'048}, {17, 196, 4'096, 987'216}},
                 sd::SuccessorAllowance{21, 196, 2'050, 493'631},
                 "8c11ba9f16f0a6f105ba1e96ddc5737378953883e9a0df2d15877a180c8f7225",
                 "27931068b402b42d6eedf65852fde79060a1dba1b8a6320a7ca4f14ad5718f5f",
                 [](Generated &gen, EntrySpec &b) { gen.indexes(b, 2034); }},
                {"value bytes",
                 {{3, 32, 16, 1'049'276}, {17, 196, 44, 4'194'304}},
                 sd::SuccessorAllowance{21, 196, 24, 2'097'175},
                 "1efd078bb12f18253e23044b2841115ac962bb109b1cb22281e7e6d5e8a54c0e",
                 "9bfc2b41422168ab5cd76a0758ab2542fea2aa8f3fb5b41b406b77cb509e4299",
                 [](Generated &gen, EntrySpec &b) { gen.views(b, {130'693, 130'696}); }},
            };
            const auto lists = build(g, caps); // every digest checked before any compilation
            QStringList refused;
            for (std::size_t i = 0; i < lists.size(); ++i) {
                const auto &list = lists[i]->catalog;
                const auto result = sd::compile_successor_catalog(list);
                const auto *compiled = std::get_if<sd::CompiledSuccessorCatalog>(&result);
                if (!compiled) {
                    refused.append(caps[i].name);
                    continue;
                }
                shipped_list_gate(list, caps[i].seal, &result);
                const auto &fresh = compiled->fresh, &expected = caps[i].fresh;
                require(expected ? fresh && same(*fresh, *expected) : !fresh,
                        QString("%1: the exact fresh allowance, or none").arg(caps[i].name));
            }
            require(refused.isEmpty(), "Refused at exact cap: " + refused.join(", "));
        });
    }

    void e36_fixture_build_requires_reserved_prefix() {
        row([] {
            const auto list = variant(
                [](EntrySpec &b) {
                    b.id = "successor-control-b-v1";
                    b.digest = "560e6d158ec4654f7ea4f803340be4bc8f08b748cc3d3db4a8d22fbffb73dcb1";
                    b.prefix = "d899208122140bd65682b1a7a8ce008ea573baa87f3667daadcf8af4dfeeffaa";
                },
                {{3, 22, 411, 821'829}, {17, 187, 834, 944'152}}, {},
                sd::SuccessorAllowance{214, 8'804, 419, 472'099});
            require_literal_digests(list->catalog);
            expect_refused(list->catalog, false, "E36 non-reserved ID in the fixture build");
        });
    }

    // 943.8 (C943-1): L4 requires canonical entry order. The payload sorts, so the swapped
    // pair keeps every digest; only the order rule can refuse it.
    void c943_1_swapped_projection_pair() {
        row([] {
            const auto list =
                variant([](EntrySpec &) {}, fixture_seal,
                        [](auto &projection) { std::swap(projection[0], projection[1]); });
            require_literal_digests(list->catalog);
            expect_refused(list->catalog, false, "943.8 swapped projection pair");
        });
    }
};

// fixture_main.cpp runs this class, then the writer-lifecycle class (tests PR B2).
int run_fixture_list_tests(int argc, char **argv) {
    Storage035FixtureListTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "fixture_list_tests.moc"
