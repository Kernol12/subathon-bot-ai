// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-035 (#943) tests PR B1, contract r5: server_storage_035_fixture, built with
// SUBATHON_SUCCESSOR_FIXTURE_CATALOG (N = 25). B1 holds the fixture data and the pure list rows:
// E02-E05, E32, E36, E37, 943.8's swapped pair and 943.6's built-projection check. The writer
// lifecycle rows are B2 (943.4). This executable's link is B3's member-selection check (943.5).
// The rows run against the real compiler and the real leaf, compiled into this executable
// with the macro. Seals come from the author's script (derive.py (#1523)) over shipped literals,
// never a run.
#include "successor_fixture_digests.hpp"
#include "successor_support.hpp"

#include <deque>
#include <functional>
#include <memory>
#include <span>

namespace {
using namespace storage_035_fixture;

constexpr sd::SealedSuccessorLimits fixture_seal{{25, 55, 297, 2'387'914}, {17, 197, 650, 703'152}};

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

// The fixture list with entry 25 changed by `edit`; every other literal is kept.
std::unique_ptr<VariantList>
variant(const std::function<void(EntrySpec &)> &edit, sd::SealedSuccessorLimits seal = fixture_seal,
        std::function<void(std::vector<sd::V23SchemaObject> &)> reorder = {}) {
    auto b = spec_b();
    edit(b);
    return std::make_unique<VariantList>(std::vector{spec_a(), b}, seal, std::move(reorder));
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
// equal derive.py (#1523)'s.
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

// One re-sealed cap variant. K21 needs changes only at v25.
struct CapVariant {
    const char *name;
    sd::SealedSuccessorLimits seal;
    std::string_view b_digest, b_prefix;
    void (*edit)(Generated &, EntrySpec &b);
};

// Builds each variant and checks its derived digests (on main too) before any compilation.
std::vector<std::unique_ptr<VariantList>> build(Generated &g, std::span<const CapVariant> caps) {
    std::vector<std::unique_ptr<VariantList>> lists;
    for (const auto &cap : caps) {
        auto a = spec_a(), b = spec_b();
        cap.edit(g, b);
        b.digest = cap.b_digest;
        b.prefix = cap.b_prefix;
        lists.push_back(std::make_unique<VariantList>(std::vector{a, b}, cap.seal));
        require_literal_digests(lists.back()->catalog);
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
            require(list.entries.size() == 2 && list.entries[0].version == 24 &&
                        list.entries[1].version == 25 && list.entries[0].id == fixture_a_id &&
                        list.entries[1].id == fixture_b_id,
                    "Exactly the two fixture- entries, v24 and v25");
            require(sd::check_successor_literals(list),
                    "check_successor_literals accepts the fixture list");
        });
    }

    // 943.6, passing on main: each built projection is canonical and hashes to its literal,
    // the prefixes chain from the sealed v1-v23 digests, and the seal is the derived one.
    void fixture_projections_hash_to_literals() {
        row([] {
            const auto &list = sd::sqlite_successor_catalog();
            require_not_stub(list);
            require_literal_digests(list);
            QCryptographicHash prefix(QCryptographicHash::Sha256);
            for (const auto *digest : s3::step_digests)
                prefix.addData(QByteArray::fromHex(digest));
            prefix.addData(QByteArray::fromHex(s3::v23_digest));
            for (const auto &entry : list.entries) {
                prefix.addData(QByteArray::fromHex(literal(entry.step_sha256_hex)));
                require(prefix.result().toHex() == literal(entry.prefix_sha256_hex) &&
                            std::ranges::is_sorted(entry.projection, canonical_less) &&
                            entry.projection.size() == (entry.version == 24 ? 295u : 297u),
                        QString("v%1: chained prefix, canonical %2-object projection")
                            .arg(entry.version)
                            .arg(entry.projection.size()));
            }
            require(same(list.sealed.migration, fixture_seal.migration) &&
                        same(list.sealed.allowance, fixture_seal.allowance),
                    "The fixture seal is the derived {25, 55, 297, 2,387,914} / {17, 197, 650, "
                    "703,152}");
        });
    }

    // L7 on the fixture list as built, and on E03's changed-statement variant.
    void e37_gate_on_fixture_list() {
        row([] {
            shipped_list_gate(sd::sqlite_successor_catalog(), fixture_seal);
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
                b.digest = "19708887f1abaf4ba5fec34241da4ba95c952cf0f86238e1e597bcba9b861bb4";
            });
            expect_refused(list->catalog, false, "E02 digest with one bit changed");
        });
    }

    void e03_prefix_versions_statement() {
        row([] {
            expect_refused(variant([](EntrySpec &b) {
                               b.prefix = "cfba2164da5a1c2ea68d2d25dbfeea814981fcee7b70829b5d1"
                                          "04fd18db86051";
                           })->catalog,
                           false, "E03 wrong prefix literal");
            expect_refused(variant([](EntrySpec &b) { b.version = 26; })->catalog, false,
                           "E03 versions 24 and 26");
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
            }
        });
    }

    // C943-2: one re-sealed variant per cap (943.1). Each exceeds exactly that cap; its digest
    // and seal equal the derived values, so the refusal comes from the cap.
    void e05_each_cap_exceeded() {
        row([] {
            Generated g;
            const CapVariant caps[]{
                {"statements",
                 {{25, 55, 297, 2'398'234}, {257, 197, 650, 703'152}},
                 "e7ab62f23245ccdcf857a0c42ed32b78ebaf0bca72f80869289fa65d7e6e8392",
                 "7deb296b59f03b2ff0386396efa94a712d85c0dd9731079742622aec3d75c8f5",
                 [](Generated &gen, EntrySpec &b) { gen.none(b, 240); }},
                {"width",
                 {{25, 55, 297, 2'453'451}, {18, 65'537, 650, 703'152}},
                 "2e4972317ec1f2b24c53bd279600809043226f8fdbb1b2857b0b2a427f684d3d",
                 "cf8960c035f17214929341fa3778a594b6d84c8a4fdc2c36f1e4c73679162385",
                 [](Generated &gen, EntrySpec &b) { gen.wide(b, 65'537); }},
                {"rows",
                 {{25, 55, 2'021, 2'498'867}, {17, 197, 4'098, 1'533'140}},
                 "85227589e4930fdad628e6f8da506e758824014c1cc28e27ef8bed09e7693fbd",
                 "0e2c3cae264deb9086a7353b9f1444f0cd9fc3bcdd75a82061d1569c64d07144",
                 [](Generated &gen, EntrySpec &b) { gen.indexes(b, 1724); }},
                {"value bytes",
                 {{25, 55, 305, 3'260'255}, {17, 197, 666, 4'194'308}},
                 "7b81e5a84fa2eeb59e8e05eeeb9e0fdb058245d9701650e8b40bff17a215aa21",
                 "2602f7bf9ab00896b2f1befd11914f2a7ce6084c6b660b2ece11d5a63456f218",
                 [](Generated &gen, EntrySpec &b) { gen.views(b, {108944, 108949}); }},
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
                 "4cc7e83f3b8883ca5c16c9baaa2a05e928cca2e4564b69237121e2d1fe28fa2b",
                 "29958de7eafe0c38cd3dfeac0571231ef692e2cfe90959a0e2477c27fc986c39",
                 [](Generated &gen, EntrySpec &b) { gen.none(b, 239); }},
                {"width",
                 {{25, 55, 297, 2'453'450}, {18, 65'536, 650, 703'152}},
                 "7df5c6847bfa1411905835ee251400ff4b592f3229c4b1aa8256d97613b85d46",
                 "ca8958526e0cbb3f4cc03f11e1503712abc4e575bb6c7efab0201c2875a21563",
                 [](Generated &gen, EntrySpec &b) { gen.wide(b, 65'536); }},
                {"rows",
                 {{25, 55, 2'020, 2'498'802}, {17, 197, 4'096, 1'532'656}},
                 "16d10f3197759fc2168c9ee45f0cea12bdd3f0f145c022a5d11ad984c23db1b4",
                 "feb7091a0f34f2637a2a269625b4930f35311c830f756fdbd007e41344b56154",
                 [](Generated &gen, EntrySpec &b) { gen.indexes(b, 1723); }},
                {"value bytes",
                 {{25, 55, 305, 3'260'254}, {17, 197, 666, 4'194'304}},
                 "bf5c47f99a1b556ace4963a6dab39f23f94b34ddb1a2f78ea0c5d23806d23727",
                 "23d441c77dc7c45af764c3dc7c2f2b43676084e4136a483adbeac393f4c0d027",
                 [](Generated &gen, EntrySpec &b) { gen.views(b, {108944, 108948}); }},
            };
            const auto lists = build(g, caps); // every digest checked before any compilation
            QStringList refused;
            for (std::size_t i = 0; i < lists.size(); ++i) {
                const auto &list = lists[i]->catalog;
                const auto result = sd::compile_successor_catalog(list);
                if (std::holds_alternative<MigrationReason>(result))
                    refused.append(caps[i].name);
                else
                    shipped_list_gate(list, caps[i].seal, &result);
            }
            require(refused.isEmpty(), "Refused at exact cap: " + refused.join(", "));
        });
    }

    void e36_fixture_build_requires_reserved_prefix() {
        row([] {
            const auto list = variant(
                [](EntrySpec &b) {
                    b.id = "successor-control-b-v1";
                    b.digest = "b37acb9768afc0ad33582a558b15eb0dbcc2baf8f0786a2cd081d75cc50f2b7f";
                    b.prefix = "384420244904563f022a3260a7cce8c03630525e2cb207f70babeb55c33a55f8";
                },
                {{25, 55, 297, 2'387'914}, {17, 187, 650, 703'112}});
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
