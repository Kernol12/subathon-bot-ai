// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-035 (#943) tests PR B1, contract r5: server_storage_035_fixture, built with
// SUBATHON_SUCCESSOR_FIXTURE_CATALOG (N = 25). B1 holds the fixture data and the pure list rows:
// E02-E05, E32, E36, E37, 943.8's swapped pair and 943.6's built-projection check. The writer
// lifecycle rows are B2 (943.4). This executable's link is B3's member-selection check (943.5).
// The rows run against the real compiler and the real leaf, compiled into this executable
// with the macro. Seals come from the author's script (derive_b.py) over shipped literals,
// never a run.
#include "successor_fixture_digests.hpp"
#include "successor_support.hpp"

#include <deque>
#include <functional>
#include <memory>
#include <span>

namespace {
using namespace storage_035_fixture;

constexpr sd::SealedSuccessorLimits fixture_seal{{25, 55, 297, 2'387'914},
                                                 {19, 197, 1'237, 1'396'174}};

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
// equal derive_b.py's.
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
    void indexes(EntrySpec &e, const std::string &entry, int count) {
        const auto table = "fixture_successor_" + entry;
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

// One re-sealed cap variant. Empty v24 literals keep entry 24 as it is.
struct CapVariant {
    const char *name;
    sd::SealedSuccessorLimits seal;
    std::string_view a_digest, a_prefix, b_digest, b_prefix;
    void (*edit)(Generated &, EntrySpec &a, EntrySpec &b);
};

// Builds each variant and checks its derived digests (on main too) before any compilation.
std::vector<std::unique_ptr<VariantList>> build(Generated &g, std::span<const CapVariant> caps) {
    std::vector<std::unique_ptr<VariantList>> lists;
    for (const auto &cap : caps) {
        auto a = spec_a(), b = spec_b();
        cap.edit(g, a, b);
        if (!cap.a_digest.empty())
            a.digest = cap.a_digest;
        if (!cap.a_prefix.empty())
            a.prefix = cap.a_prefix;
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
                    "The fixture seal is the derived {25, 55, 297, 2,387,914} / {19, 197, 1,237, "
                    "1,396,174}");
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
                 {{25, 55, 297, 2'398'277}, {260, 197, 1'237, 1'396'174}},
                 {},
                 {},
                 "6114d0232a2e4005c224d35fed4868f56980f8ce3e2b25c38c3bc476d6af4948",
                 "ef78dc8cdbc55dac96fbc91228311c9f835c4837316b53a0f06f965903e192a0",
                 [](Generated &gen, EntrySpec &, EntrySpec &b) { gen.none(b, 241); }},
                {"width",
                 {{25, 55, 297, 2'453'451}, {20, 65'537, 1'237, 1'396'174}},
                 {},
                 {},
                 "2e4972317ec1f2b24c53bd279600809043226f8fdbb1b2857b0b2a427f684d3d",
                 "cf8960c035f17214929341fa3778a594b6d84c8a4fdc2c36f1e4c73679162385",
                 [](Generated &gen, EntrySpec &, EntrySpec &b) { gen.wide(b, 65'537); }},
                {"rows",
                 {{25, 55, 1'727, 2'479'757}, {19, 197, 4'097, 2'083'866}},
                 {},
                 {},
                 "5b440f16af9a32c2461e0ef61f0540bc31848f506a1bf77427b976be8ed8b70f",
                 "f45dc84d387934f1c9cc110c7a5b395b9b52cc3cfe729a33b4f63593a37bd246",
                 [](Generated &gen, EntrySpec &, EntrySpec &b) { gen.indexes(b, "b", 1430); }},
                {"value bytes",
                 {{25, 55, 305, 3'108'698}, {19, 197, 1'253, 4'281'102}},
                 {},
                 {},
                 "da0886d59edf43881e5d9f0963a9abc678bfb731bc044a921cde016216249386",
                 "28dd607ef3d9c307b07e8e4923a26adf16ba69aebe4d15e57a8b161c42789ffb",
                 [](Generated &gen, EntrySpec &, EntrySpec &b) { gen.views(b, {90000}); }},
            };
            const auto lists = build(g, caps); // every digest checked before any refusal
            for (std::size_t i = 0; i < lists.size(); ++i)
                expect_refused(lists[i]->catalog, true, QString("E05 %1 cap").arg(caps[i].name));
        });
    }

    // T943B-1: each field exactly at its cap is accepted, so a `>=` cap check fails. The rows
    // and value-bytes controls also extend v24: a v25 object adds 2 rows to an odd base and a
    // multiple of 4 bytes to a gap that is 2 mod 4 (derive_b.py).
    void e05_each_cap_reached_is_accepted() {
        row([] {
            Generated g;
            const CapVariant caps[]{
                {"statements",
                 {{25, 55, 297, 2'398'105}, {256, 197, 1'237, 1'396'174}},
                 {},
                 {},
                 "ef0ec357c963799263f6f89872d8b109aff38deec8bd872de150e7df5c8fec3c",
                 "5159e865863c59541e863125f637ef70cc522ab5d7a67cec9f2cbe606751cc61",
                 [](Generated &gen, EntrySpec &, EntrySpec &b) { gen.none(b, 237); }},
                {"width",
                 {{25, 55, 297, 2'453'450}, {20, 65'536, 1'237, 1'396'174}},
                 {},
                 {},
                 "7df5c6847bfa1411905835ee251400ff4b592f3229c4b1aa8256d97613b85d46",
                 "ca8958526e0cbb3f4cc03f11e1503712abc4e575bb6c7efab0201c2875a21563",
                 [](Generated &gen, EntrySpec &, EntrySpec &b) { gen.wide(b, 65'536); }},
                {"rows",
                 {{25, 55, 1'726, 2'479'751}, {19, 197, 4'096, 2'083'606}},
                 "da57b9af1127ba0304128439dd5342c81216083def975ad47ec9fd318994f3cb",
                 "a979cc29bb0c008b6e6bf6a0d5c17979635cd206054a6a15f1a1f78133f598b3",
                 "53feba821bb6350f94d90b45cdf87de47f9cfa55790eabd2e4a563a955f1ce73",
                 "c813ded2640f01834a35dcd6e6f14f48f7e49ea7bb36a60abb6ab2339d59708e",
                 [](Generated &gen, EntrySpec &a, EntrySpec &b) {
                     gen.indexes(a, "a", 1);
                     gen.indexes(b, "b", 1428);
                 }},
                {"value bytes",
                 {{25, 55, 305, 3'319'728}, {19, 197, 1'261, 4'194'304}},
                 "8958ec65a86cada359fa3c2ecee5106267c91748eae832d5a492296c8902e576",
                 "2040eaa832157c92ab35b937f972c57148ccd7b50fbcd4ffb3709ee11efd2c02",
                 "e3bbd0e6d5e97e773c03503af1e170dda2fa269d3bfb9a9ce81d11c8324909fc",
                 "44dca41a8f1d0f00e8c044af3310188b553fc7fd903cdb785be7ff39dbecde0a",
                 [](Generated &gen, EntrySpec &a, EntrySpec &) { gen.views(a, {58140, 58143}); }},
            };
            const auto lists = build(g, caps); // every digest checked before any compilation
            for (std::size_t i = 0; i < lists.size(); ++i)
                shipped_list_gate(lists[i]->catalog, caps[i].seal);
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
                {{25, 55, 297, 2'387'914}, {19, 187, 1'237, 1'396'154}});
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
