// SPDX-License-Identifier: GPL-3.0-or-later
// #433 SCENE-001 S1, implementation stage: tests for the tests-stage obligations that no
// frozen test pins ("A test that has to be added", docs/AGENT_WORKFLOW.md). Each row is
// named by its obligation ID on #433 or PR #1285. Contracts as in scene_document_tests.cpp:
// scene-document-v1.md ("doc"), scene-schema-validation-v1.md ("val"), wire-primitives-v1.md
// ("wp") and schemas/scene/v1 ("schema", "assets"). Expected results come from the
// contracts, never from the implementation. A refused input has one fault, or faults in
// different phases where the earlier phase decides (val:194-200). All data is synthetic.
#include "../fixtures/fake_scene_draft_repository.hpp"
#include "../fixtures/scene_document_fixtures.hpp"
#include <algorithm>
#include <array>
#include <gtest/gtest.h>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

// Readable failure output: defined in scene_document_tests.cpp, linked into the same program.
namespace subathon::server {
void PrintTo(const SceneContentRefusal &refusal, std::ostream *os);
void PrintTo(const SceneDraftRefusal &refusal, std::ostream *os);
void PrintTo(const SceneDraftAccepted &accepted, std::ostream *os);
} // namespace subathon::server
namespace subathon::tests::scene {
void PrintTo(const SceneDraftStore &store, std::ostream *os);
} // namespace subathon::tests::scene

namespace {
using namespace subathon::tests::scene;
using F = SceneContentFault;

template <class Edit> SceneContent with(SceneContent c, Edit edit) {
    edit(c);
    return c;
}
struct Case {
    std::string row;
    SceneContent content;
};
void admissible(const std::vector<Case> &cases) {
    for (const auto &item : cases) {
        SCOPED_TRACE(item.row);
        EXPECT_EQ(validate_scene_content(item.content), std::nullopt);
    }
}
void refused(const std::vector<Case> &cases, F fault) {
    for (const auto &item : cases) {
        SCOPED_TRACE(item.row);
        EXPECT_EQ(validate_scene_content(item.content), std::optional{SceneContentRefusal{fault}});
    }
}
SceneNode &node0(SceneContent &c) { return c.nodes[0]; }
template <class Body> Body &body0(SceneContent &c) { return std::get<Body>(c.styles[0].body); }
// Changes one reference at its slot and at its equal index entries (schema:690).
template <class Edit> void change_ref(SceneContent &c, SceneReference &slot, Edit edit) {
    auto now = slot;
    edit(now);
    for (auto &entry : c.external_references) {
        if (entry == slot) {
            entry = now;
        }
    }
    slot = now;
}
SceneReference indexed(SceneContent &c, SceneReference value) {
    c.external_references.push_back(value);
    return value;
}
std::string &literal(SceneContent &c) {
    return std::get<LiteralText>(std::get<TextContent>(node0(c).content).content).text;
}
std::string repeat(const std::string &unit, std::size_t count) {
    std::string out;
    for (std::size_t i = 0; i < count; ++i) {
        out += unit;
    }
    return out;
}
SceneContent many_shapes(std::size_t count) { // shape roots n0.. on style "paint"
    auto c = s();
    c.roots.clear();
    c.nodes.clear();
    for (std::size_t i = 0; i < count; ++i) {
        c.nodes.push_back(shape_node(numbered("n", i)));
        c.roots.push_back(c.nodes.back().id);
    }
    return c;
}
SceneContent chain(std::size_t depth) { // nested groups g0 (root, depth 1) .. g{depth-1}
    auto c = s();
    c.nodes.clear();
    c.styles = {style("grp", GroupStyle{})};
    c.roots = {NodeId{"g0"}};
    for (std::size_t i = 0; i < depth; ++i) {
        std::vector<NodeId> children;
        if (i + 1 < depth) {
            children.push_back(NodeId{numbered("g", i + 1)});
        }
        c.nodes.push_back(group_node(numbered("g", i), children));
    }
    return c;
}
SceneContent animated_shapes() { // T1's L10: 4096 nodes x (1 style + 7 animations) = 32768
    auto c = many_shapes(4096);
    std::vector<SceneReference> animations;
    for (std::size_t k = 0; k < 7; ++k) {
        animations.push_back(ref(Kind::animation, numbered("fade", k), "a-r1"));
    }
    for (auto &node : c.nodes) {
        node.animations = animations;
    }
    c.external_references = animations;
    return c;
}
SceneContent l10_with(Fam family, std::size_t kept) { // T1's l10_with
    auto c = animated_shapes();
    const auto f = fam(family);
    auto node = f.nodes[0];
    node.animations = node0(c).animations;
    node.animations.resize(kept);
    node0(c) = node;
    c.roots[0] = node.id;
    c.styles.push_back(f.styles[0]);
    for (const auto &r : f.external_references) {
        c.external_references.push_back(r);
    }
    return c;
}
std::vector<Case> lettered(const std::string &row, const std::vector<SceneContent> &contents) {
    std::vector<Case> cases;
    for (std::size_t i = 0; i < contents.size(); ++i) {
        cases.push_back({row + static_cast<char>('a' + i), contents[i]});
    }
    return cases;
}

// --- Field leaves (T433T1R-1, V433T1-6, V433T1R-2) ---

using Leaf = SceneDecimal &(*)(SceneContent &);
using Base = SceneContent (*)();
SceneContent s_stroke() {
    return with(s(), [](auto &c) { body0<RectangleStyle>(c).stroke = black_stroke(); });
}
SceneContent ellipse_stroke() {
    return with(fam(Fam::ellipse), [](auto &c) { body0<EllipseStyle>(c).stroke = black_stroke(); });
}
SceneContent text() { return fam(Fam::text_literal); }
SceneContent image() { return fam(Fam::image); }
SceneContent line() { return fam(Fam::line); }
// Every FiniteDecimal leaf of the model (doc:105-117, doc:140-152, schema geometry refs).
const std::vector<std::pair<Base, Leaf>> geometry_leaves = {
    {s, [](SceneContent &c) -> SceneDecimal & { return c.canvas.width; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return c.canvas.height; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return c.canvas.align_x; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return c.canvas.align_y; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return node0(c).frame.x; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return node0(c).frame.y; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return node0(c).frame.width; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return node0(c).frame.height; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return node0(c).frame.pivot_x; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return node0(c).frame.pivot_y; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return node0(c).frame.scale_x; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return node0(c).frame.scale_y; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return node0(c).frame.rotation; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return c.styles[0].opacity; }},
    {s, [](SceneContent &c) -> SceneDecimal & { return body0<RectangleStyle>(c).corner_radius; }},
    {s_stroke,
     [](SceneContent &c) -> SceneDecimal & { return body0<RectangleStyle>(c).stroke->width; }},
    {text, [](SceneContent &c) -> SceneDecimal & { return body0<TextStyle>(c).size; }},
    {image, [](SceneContent &c) -> SceneDecimal & { return body0<VisualStyle>(c).align_x; }},
    {image, [](SceneContent &c) -> SceneDecimal & { return body0<VisualStyle>(c).align_y; }},
    {line, [](SceneContent &c) -> SceneDecimal & { return body0<LineStyle>(c).from_x; }},
    {line, [](SceneContent &c) -> SceneDecimal & { return body0<LineStyle>(c).from_y; }},
    {line, [](SceneContent &c) -> SceneDecimal & { return body0<LineStyle>(c).to_x; }},
    {line, [](SceneContent &c) -> SceneDecimal & { return body0<LineStyle>(c).to_y; }},
    {ellipse_stroke,
     [](SceneContent &c) -> SceneDecimal & { return body0<EllipseStyle>(c).stroke->width; }},
    {line, [](SceneContent &c) -> SceneDecimal & { return body0<LineStyle>(c).stroke.width; }},
};
std::vector<Case> every_leaf(const std::string &row, const std::string &spelling) {
    std::vector<Case> cases;
    for (std::size_t i = 0; i < geometry_leaves.size(); ++i) {
        const auto &[base, leaf] = geometry_leaves[i];
        cases.push_back(
            {row + std::to_string(i), with(base(), [&](auto &c) { leaf(c) = dec(spelling); })});
    }
    return cases;
}

// V433T1R-2: the exponent spelling "1e0" is refused at every leaf, not only frame.x
// (doc:111-112, wp:76-79).
TEST(SceneDocumentObligations, V433T1R2_ExponentAtEveryLeaf) {
    refused(every_leaf("V433T1R-2.leaf", "1e0"), F::invalid_geometry);
}

// V433T1-6: a canonical 257-byte spelling (value 10^-255, inside every field's range) is
// refused as too long at every leaf, not only frame.x (doc:327).
TEST(SceneDocumentObligations, V433T1_6_GeometryBytesAtEveryLeaf) {
    refused(every_leaf("V433T1-6.bytes", "0." + std::string(254, '0') + "1"), F::geometry_too_long);
}

// V433T1R-2: geometry is checked on every authored entry: a second shape root and an
// unused rectangle style (doc:105, doc:111-112).
TEST(SceneDocumentObligations, V433T1R2_LaterEntries) {
    refused(lettered("V433T1R-2.entry",
                     {with(s(),
                           [](auto &c) {
                               c.nodes.push_back(shape_node("A2"));
                               c.roots.push_back(NodeId{"A2"});
                               c.nodes.back().frame.x = dec("1e0");
                           }),
                      with(s(),
                           [](auto &c) {
                               c.styles.push_back(paint_style("unused"));
                               std::get<RectangleStyle>(c.styles.back().body).corner_radius =
                                   dec("1.0");
                           })}),
            F::invalid_geometry);
}

// T433T1R-1 and V433T1-6: each RGBA position of each paint is checked on both sides of
// 0..255 (doc:142-144). Includes Q1 (ellipse stroke green 256) and Q3 (line stroke alpha 256).
TEST(SceneDocumentObligations, T433T1R1_V433T1_6_EveryPaintChannel) {
    using Paint = Rgba &(*)(SceneContent &);
    const std::vector<std::pair<Base, Paint>> paints = {
        {s,
         [](SceneContent &c) -> Rgba & { return std::get<Rgba>(body0<RectangleStyle>(c).fill); }},
        {s_stroke,
         [](SceneContent &c) -> Rgba & { return body0<RectangleStyle>(c).stroke->color; }},
        {[] { return fam(Fam::ellipse); },
         [](SceneContent &c) -> Rgba & { return std::get<Rgba>(body0<EllipseStyle>(c).fill); }},
        {ellipse_stroke,
         [](SceneContent &c) -> Rgba & { return body0<EllipseStyle>(c).stroke->color; }},
        {line, [](SceneContent &c) -> Rgba & { return body0<LineStyle>(c).stroke.color; }},
        {text, [](SceneContent &c) -> Rgba & { return body0<TextStyle>(c).foreground; }},
    };
    std::vector<Case> cases;
    for (std::size_t p = 0; p < paints.size(); ++p) {
        for (std::size_t k = 0; k < 4; ++k) {
            const auto channel = std::array{&Rgba::red, &Rgba::green, &Rgba::blue, &Rgba::alpha}[k];
            for (const int value : {-1, 256}) {
                const auto &[base, paint] = paints[p];
                cases.push_back(
                    {"paint" + std::to_string(p) + "." + "rgba"[k] + "=" + std::to_string(value),
                     with(base(), [&](auto &c) { paint(c).*channel = value; })});
            }
        }
    }
    refused(cases, F::invalid_color);
}

// T433T1R-1: Q2 ellipse stroke width "-1", Q4 visual align_y "-0.5", canvas align_x below
// 0 and canvas align_y above 1 (doc:106-107, doc:144).
TEST(SceneDocumentObligations, T433T1R1_RangeSides) {
    refused({{"Q2", with(fam(Fam::ellipse),
                         [](auto &c) {
                             body0<EllipseStyle>(c).stroke =
                                 SceneStroke{Rgba{0, 0, 0, 255}, dec("-1")};
                         })},
             {"Q4", with(image(), [](auto &c) { body0<VisualStyle>(c).align_y = dec("-0.5"); })},
             {"canvas.align_x", with(s(), [](auto &c) { c.canvas.align_x = dec("-0.5"); })},
             {"canvas.align_y", with(s(), [](auto &c) { c.canvas.align_y = dec("1.5"); })}},
            F::geometry_out_of_range);
}

// T433T1R2-1/-2: ranges compare exactly, also beyond a wider binary float (doc:107,
// doc:111, val:196-198). `over` is canonical, 256 bytes, value 1 + 10^-254, beyond long
// double too, at every [0,1] upper side (R433OB-3). `short_over` (1 + 10^-18, 20 bytes) is
// the short spelling at the same sides; R01r has it at opacity (V433OB-1).
TEST(SceneDocumentObligations, T433T1R2_ExactRanges) {
    const std::string over = "1." + std::string(253, '0') + "1";
    const std::string short_over = "1.000000000000000001";
    refused(
        {{"P1", with(s(), [&](auto &c) { c.styles[0].opacity = dec(over); })},
         {"P2", with(s(), [&](auto &c) { c.canvas.align_x = dec(over); })},
         {"P3", with(image(), [&](auto &c) { body0<VisualStyle>(c).align_y = dec(over); })},
         {"canvas.align_y", with(s(), [&](auto &c) { c.canvas.align_y = dec(over); })},
         {"visual.align_x",
          with(image(), [&](auto &c) { body0<VisualStyle>(c).align_x = dec(over); })},
         {"P2.short", with(s(), [&](auto &c) { c.canvas.align_x = dec(short_over); })},
         {"P3.short",
          with(image(), [&](auto &c) { body0<VisualStyle>(c).align_y = dec(short_over); })},
         {"canvas.align_y.short", with(s(), [&](auto &c) { c.canvas.align_y = dec(short_over); })},
         {"visual.align_x.short",
          with(image(), [&](auto &c) { body0<VisualStyle>(c).align_x = dec(short_over); })}},
        F::geometry_out_of_range);
}

// V433T1-6: fallback face sign and weight sides (assets:1883-1895).
TEST(SceneDocumentObligations, V433T1_6_FallbackFont) {
    const auto fallback = [](auto edit) {
        return with(text(), [&](auto &c) {
            auto &t = body0<TextStyle>(c);
            t.fallback_font = body_font();
            edit(*t.fallback_font);
        });
    };
    admissible({{"weight1", fallback([](SceneFontSelection &f) { f.weight = 1; })}});
    refused({{"face-1", fallback([](SceneFontSelection &f) { f.face = -1; })},
             {"weight1001", fallback([](SceneFontSelection &f) { f.weight = 1001; })}},
            F::invalid_font_selection);
}

// V433T1-6 controls: visual alignment endpoints, ellipse NoFill with a stroke, native-only
// output, canvas stretch, visual crop, oblique primary with italic fallback (doc:101,
// doc:107, doc:144-145, schema:651-658, assets:1889).
TEST(SceneDocumentObligations, V433T1_6_AdmissibleControls) {
    admissible(
        lettered("V433T1-6.control",
                 {with(image(),
                       [](auto &c) {
                           body0<VisualStyle>(c).align_x = dec("0");
                           body0<VisualStyle>(c).align_y = dec("1");
                       }),
                  with(image(),
                       [](auto &c) {
                           body0<VisualStyle>(c).align_x = dec("1");
                           body0<VisualStyle>(c).align_y = dec("0");
                       }),
                  with(ellipse_stroke(), [](auto &c) { body0<EllipseStyle>(c).fill = NoFill{}; }),
                  with(s(), [](auto &c) { c.intended_outputs = {SceneOutput::native}; }),
                  with(s(), [](auto &c) { c.canvas.fit = SceneFit::stretch; }),
                  with(image(), [](auto &c) { body0<VisualStyle>(c).fit = SceneFit::crop; }),
                  with(text(), [](auto &c) {
                      auto &t = body0<TextStyle>(c);
                      t.primary_font.slant = FontSlant::oblique;
                      t.fallback_font = body_font();
                      t.fallback_font->slant = FontSlant::italic;
                  })}));
}

// T433T1R2-3: a non-NFC combining sequence is admitted in literal text (P4) and a node
// label (P5) (doc:434 SD14, wp:134-136).
TEST(SceneDocumentObligations, T433T1R2_3_CombiningSequences) {
    admissible({{"P4", with(text(), [](auto &c) { literal(c) = "e\xcc\x81"; })},
                {"P5", with(s(), [](auto &c) { node0(c).label = "e\xcc\x81"; })}});
}

// V433T1R-3: Text admits "A", NUL and U+1F642 and refuses F4 90 80 80 (above U+10FFFF) in
// every Text field; limits count bytes, not scalars (wp:134-136, doc:325-326).
TEST(SceneDocumentObligations, V433T1R3_Utf8) {
    const auto fields = [](const std::string &value) {
        return std::vector<SceneContent>{with(s(), [&](auto &c) { c.label = value; }),
                                         with(s(), [&](auto &c) { node0(c).label = value; }),
                                         with(text(), [&](auto &c) { literal(c) = value; })};
    };
    const std::string smile = "\xf0\x9f\x99\x82";
    admissible(lettered("V433T1R-3.scalars", fields(std::string("A\0", 2) + smile)));
    refused(lettered("V433T1R-3.invalid", fields("\xf4\x90\x80\x80")), F::invalid_text);
    refused({{"V433T1R-3.label", with(s(), [&](auto &c) { c.label = repeat(smile, 16385); })}},
            F::label_too_long);
    refused(
        {{"V433T1R-3.literal", with(text(), [&](auto &c) { literal(c) = repeat(smile, 262145); })}},
        F::literal_text_too_long);
}

// V433T1R-4: capability identifiers use [a-z][a-z0-9_.-]{0,63} over whole bytes
// (wp:192, wp:208).
TEST(SceneDocumentObligations, V433T1R4_CapabilityTokens) {
    admissible({{"a_b-c", with(s(), [](auto &c) { c.required_features.push_back("a_b-c"); })}});
    refused({{"ab\\0c",
              with(s(), [](auto &c) { c.required_features.push_back(std::string("ab\0c", 4)); })}},
            F::invalid_capability_identifier);
}

// --- Reference form per slot (V433T1-5) ---

// V433T1-5: identity and version at the attachment slot, the version at X09's layout
// siblings, and a malformed direct use whose index entry is unchanged (phase 2 before the
// phase-3 index) (doc:20, val:51-55, val:194-199).
TEST(SceneDocumentObligations, V433T1_5_SlotForm) {
    refused({{"attachment.resource", with(s(),
                                          [](auto &c) {
                                              node0(c).attachment = indexed(
                                                  c, ref(Kind::element_bindings, "", "binding-r1"));
                                          })},
             {"direct-use",
              with(fam(Fam::timer),
                   [](auto &c) {
                       std::get<TimerContent>(node0(c).content).binding.resource_id.clear();
                   })}},
            F::empty_identity);
    const auto assets_version = [](auto &r) { r.version = scene_assets_version; };
    refused({{"attachment.version", with(s(),
                                         [&](auto &c) {
                                             auto value = ref(Kind::element_bindings, "appearance",
                                                              "binding-r1");
                                             assets_version(value);
                                             node0(c).attachment = indexed(c, value);
                                         })},
             {"recent-support.layout", with(fam(Fam::recent_support),
                                            [&](auto &c) {
                                                change_ref(c, body0<RecentSupportStyle>(c).layout,
                                                           assets_version);
                                            })},
             {"announcement.layout", with(fam(Fam::announcement_v1),
                                          [&](auto &c) {
                                              change_ref(c, body0<AnnouncementStyle>(c).layout,
                                                         assets_version);
                                          })}},
            F::unknown_reference_version);
}

// V433T1-5: an overlong group child id is refused in phase 2 before the phase-3 missing
// child (doc:324, val:167-168, val:194-199).
TEST(SceneDocumentObligations, V433T1_5_OverlongChildId) {
    refused({{"child", with(f3(),
                            [](auto &c) {
                                std::get<GroupContent>(c.nodes[3].content).children = {
                                    NodeId{std::string(65537, 'c')}};
                            })}},
            F::identity_too_long);
}

// --- Depth (V433T1-6, R433T1CL-2) ---

// 65 empty group roots fit (depth is per root, not a group count); a 65-deep chain is
// too deep behind a shallow first root and through a non-only child (doc:320, doc:444).
TEST(SceneDocumentObligations, V433T1_6_R433T1CL2_Depth) {
    admissible({{"V433T1-6.roots", with(chain(65), [](auto &c) {
                     c.roots.clear();
                     for (auto &node : c.nodes) {
                         node.content = GroupContent{};
                         c.roots.push_back(node.id);
                     }
                 })}});
    const auto with_shape = [](SceneContent c) {
        c.nodes.push_back(shape_node("s0"));
        c.styles.push_back(paint_style());
        return c;
    };
    refused({{"V433T1-6.second-root",
              with(with_shape(chain(65)),
                   [](auto &c) { c.roots.insert(c.roots.begin(), NodeId{"s0"}); })},
             {"P-CL4", with(with_shape(chain(65)),
                            [](auto &c) {
                                std::get<GroupContent>(node0(c).content).children = {NodeId{"s0"},
                                                                                     NodeId{"g1"}};
                            })},
             {"P-CL4.last", with(with_shape(chain(65)),
                                 [](auto &c) {
                                     std::get<GroupContent>(node0(c).content).children = {
                                         NodeId{"g1"}, NodeId{"s0"}};
                                 })}},
            F::too_deep);
}

// --- Reference occurrences (V433T1R-1, R433T1CL-1) ---

// V433T1R-1: a group root (style 1) with a shape child (style 1) and one animation on the
// child, plus 32765 media uses: 32768 fits; a repeated child animation makes 32769. The
// child placement counts nothing (doc:322, doc:343-344, header l.33-35).
TEST(SceneDocumentObligations, V433T1R1_ChildUses) {
    const auto base = [](std::size_t animations) {
        auto c = s();
        c.required_features.clear();
        c.styles.push_back(style("grp", GroupStyle{}));
        c.nodes = {group_node("G", {NodeId{"A"}}), shape_node("A")};
        c.roots = {NodeId{"G"}};
        const auto fade = indexed(c, ref(Kind::animation, "fade", "a-r1"));
        c.nodes[1].animations.assign(animations, fade);
        for (std::size_t i = 0; i < 32765; ++i) {
            c.media_attachments.push_back(
                indexed(c, ref(Kind::media_attachment, numbered("m", i), "r1")));
        }
        return c;
    };
    admissible({{"V433T1R-1.32768", base(1)}});
    refused({{"V433T1R-1.32769", base(2)}}, F::too_many_references);
}

// V433T1R-1: L24i with its binding converted to v2 event still counts (doc:234-237).
// R433T1CL-1: repeated uses count at visibility (P-CL1), image content (P-CL2) and the
// fallback FontRef (P-CL3), each 32769 (doc:322, doc:343-344, schema:690).
TEST(SceneDocumentObligations, V433T1R1_R433T1CL1_RepeatedUses) {
    const auto v2 = with(l10_with(Fam::announcement_v1, 6), [](auto &c) {
        change_ref(c, std::get<AnnouncementContent>(node0(c).content).binding, [](auto &r) {
            r.version = scene_announcement_binding_v2_version;
            r.content_kind = AnnouncementContentKind::event;
        });
    });
    const auto pcl1 = with(animated_shapes(), [](auto &c) {
        c.nodes[1].animations.pop_back();
        node0(c).visibility = c.nodes[1].visibility =
            indexed(c, ref(Kind::condition, "live", "cond-r1"));
    });
    const auto pcl2 = with(animated_shapes(), [](auto &c) {
        const auto image_fam = fam(Fam::image);
        for (std::size_t i = 0; i < 2; ++i) {
            auto node = image_fam.nodes[0];
            node.id = c.roots[i] = NodeId{numbered("I", i)};
            node.animations = c.nodes[i].animations;
            node.animations.resize(7 - i);
            c.nodes[i] = node;
        }
        c.styles.push_back(image_fam.styles[0]);
        c.external_references.push_back(image_fam.external_references[0]);
    });
    const auto pcl3 = with(l10_with(Fam::text_literal, 6), [](auto &c) {
        std::get<TextStyle>(c.styles.back().body).fallback_font = body_font();
    });
    refused({{"V433T1R-1.L24i-v2", v2}, {"P-CL1", pcl1}, {"P-CL2", pcl2}, {"P-CL3", pcl3}},
            F::too_many_references);
}

// R433T1CL-1 sweep (R433OB-5): L10 with n0..n9 replaced by two nodes f0..f9 of each bound
// family (timer, text binding, progress, recent support, announcement), each on its own copy
// of the family style, so every style-body reference has one user (433.15 stays open). The two
// nodes of a family repeat its binding, the four text styles repeat the primary FontRef and
// each family's two styles repeat its PresentationLayoutRef. 10 x (style + binding + style-body
// reference) and 51 animations replace 80 uses: 32769; with f0's sixth animation dropped,
// 32768 (doc:322, doc:343-344, schema:690).
SceneContent every_slot(std::size_t f0_animations) {
    auto c = animated_shapes();
    const auto animations = node0(c).animations;
    std::size_t slot = 0;
    for (const auto family : {Fam::timer, Fam::text_binding, Fam::progress, Fam::recent_support,
                              Fam::announcement_v1}) {
        const auto f = fam(family);
        for (const auto &r : f.external_references) {
            if (std::find(c.external_references.begin(), c.external_references.end(), r) ==
                c.external_references.end()) {
                c.external_references.push_back(r);
            }
        }
        for (std::size_t k = 0; k < 2; ++k, ++slot) {
            auto own_style = f.styles[0];
            own_style.id = StyleId{numbered("style-f", slot)};
            c.styles.push_back(own_style);
            auto node = f.nodes[0];
            node.id = c.roots[slot] = NodeId{numbered("f", slot)};
            node.style = own_style.id;
            node.animations = animations;
            node.animations.resize(slot == 0 ? f0_animations : 5);
            c.nodes[slot] = node;
        }
    }
    return c;
}
TEST(SceneDocumentObligations, R433T1CL1_RepeatedUseAtEverySlot) {
    admissible({{"R433OB-5.32768", every_slot(5)}});
    refused({{"R433OB-5.32769", every_slot(6)}}, F::too_many_references);
}

// --- Cross-field radius (V433T2-6) ---

// Rectangle user B at `depth` (2..64) under groups g0..g{depth-2} on "grp", frame (w, h) on
// "paint" with radius r. With `later`, root A at (100, 100) on "paint" is the first user.
SceneContent deep_user(std::size_t depth, bool later, const std::string &w, const std::string &h,
                       const std::string &r) {
    auto c = chain(depth - 1);
    c.styles.push_back(paint_style());
    std::get<RectangleStyle>(c.styles.back().body).corner_radius = dec(r);
    std::get<GroupContent>(c.nodes.back().content).children = {NodeId{"B"}};
    c.nodes.push_back(shape_node("B"));
    c.nodes.back().frame.width = dec(w);
    c.nodes.back().frame.height = dec(h);
    if (later) {
        c.nodes.insert(c.nodes.begin(), shape_node("A"));
        c.nodes.front().frame.height = dec("100");
        c.roots.insert(c.roots.begin(), NodeId{"A"});
    }
    return c;
}

// V433T2-6: the radius bound holds on both axes, exactly, at zero and for every user of a
// shared style (doc:149-150, val:103). `over` (20 + 10^-253) and `forty` (2 x over), each 256
// bytes, are beyond long double for the radius and the extent operand (R433OB-1, R433OB-2).
// `short_over` (20 + 10^-18) and `short_forty` (2 x short_over) are the short spellings
// (V433OB-1). `later` adds B as a later user of "paint" after A at (100, 100), so B alone
// decides (V433OB-3).
TEST(SceneDocumentObligations, V433T2_6_ExactRadius) {
    const auto frame = [](const char *width, const char *height, const char *radius) {
        return with(s(), [&](auto &c) {
            node0(c).frame.width = dec(width);
            node0(c).frame.height = dec(height);
            body0<RectangleStyle>(c).corner_radius = dec(radius);
        });
    };
    const std::string over = "20." + std::string(252, '0') + "1";
    const std::string forty = "40." + std::string(252, '0') + "2";
    const std::string short_over = "20.000000000000000001";
    const std::string short_forty = "40.000000000000000002";
    const auto later = [&](const std::string &width, const std::string &height,
                           const std::string &radius) {
        return with(frame("100", "100", radius.c_str()), [&](auto &c) {
            c.nodes.push_back(shape_node("B"));
            c.nodes.back().frame.width = dec(width);
            c.nodes.back().frame.height = dec(height);
            c.roots.push_back(NodeId{"B"});
        });
    };
    admissible(
        {{"width-axis.equal", frame("40", "100", "20")},
         {"height-axis.extent-exact", frame("100", forty.c_str(), over.c_str())},
         {"width-axis.extent-exact", frame(forty.c_str(), "100", over.c_str())},
         {"height-axis.extent-exact.short", frame("100", short_forty.c_str(), short_over.c_str())},
         {"width-axis.extent-exact.short", frame(short_forty.c_str(), "100", short_over.c_str())},
         {"later.height-axis.extent-exact", later("100", forty, over)},
         {"later.width-axis.extent-exact", later(forty, "100", over)},
         {"later.height-axis.extent-exact.short", later("100", short_forty, short_over)},
         {"later.width-axis.extent-exact.short", later(short_forty, "100", short_over)}});
    refused({{"width30", frame("30", "40", "20")},
             {"height-axis.exact", frame("100", "40", over.c_str())},
             {"width-axis.exact", frame("40", "100", over.c_str())},
             {"zero-width", frame("0", "40", "0.1")},
             {"second-user.width", with(frame("100", "40", "20"),
                                        [](auto &c) {
                                            c.nodes.push_back(shape_node("B"));
                                            c.nodes.back().frame.width = dec("30");
                                            c.roots.push_back(NodeId{"B"});
                                        })},
             {"height-axis.exact.short", frame("100", "40", short_over.c_str())},
             {"width-axis.exact.short", frame("40", "100", short_over.c_str())},
             {"later.height-axis.exact", later("100", "40", over)},
             {"later.width-axis.exact", later("40", "100", over)},
             {"later.height-axis.exact.short", later("100", "40", short_over)},
             {"later.width-axis.exact.short", later("40", "100", short_over)}},
            F::corner_radius_too_large);
    // V433OBR-2 (obligations-v6 b): a child (depth 2) or deep (depth 64) user decides, as the
    // only user or after A, with the inputs of the root rows.
    for (const auto &[place, depth] : {std::pair{"child.", 2U}, std::pair{"deep.", 64U}}) {
        for (const bool later_user : {false, true}) {
            const auto row = [&](const char *rest) {
                return place + std::string(later_user ? "later." : "") + rest;
            };
            const auto user = [&](const std::string &w, const std::string &h,
                                  const std::string &r) {
                return deep_user(depth, later_user, w, h, r);
            };
            admissible(
                {{row("height-axis.extent-exact"), user("100", forty, over)},
                 {row("width-axis.extent-exact"), user(forty, "100", over)},
                 {row("height-axis.extent-exact.short"), user("100", short_forty, short_over)},
                 {row("width-axis.extent-exact.short"), user(short_forty, "100", short_over)}});
            refused({{row("height-axis.exact"), user("100", "40", over)},
                     {row("width-axis.exact"), user("40", "100", over)},
                     {row("height-axis.exact.short"), user("100", "40", short_over)},
                     {row("width-axis.exact.short"), user("40", "100", short_over)}},
                    F::corner_radius_too_large);
        }
    }
    // V433OBR-3 (obligations-v6 c): the extents are equal in binary64 and 2r equals the larger
    // one, so only the exact smaller extent refuses, in both orders.
    for (const bool later_user : {false, true}) {
        for (const auto &[r, e] : {std::pair{over, forty}, std::pair{short_over, short_forty}}) {
            const auto row = [&](const char *limits) {
                return "axis." + std::string(later_user ? "later." : "") + limits +
                       (r == short_over ? ".short" : "");
            };
            const auto user = [&](const std::string &w, const std::string &h) {
                return later_user ? later(w, h, r) : frame(w.c_str(), h.c_str(), r.c_str());
            };
            refused({{row("width-limits"), user("40", e)}, {row("height-limits"), user(e, "40")}},
                    F::corner_radius_too_large);
        }
    }
    // R433OBR5-1, R433OBR5-2 (obligations-v7): the deciding user at `depth` (1 = root) is the
    // only user (order 0), the first of two (1: root Z at (100, 100) on "paint" follows it in
    // nodes and roots and never decides) or the later user after A (2).
    const auto placed = [&](std::size_t depth, int order, const std::string &w,
                            const std::string &h, const std::string &r) {
        if (depth == 1 && order == 2) {
            return later(w, h, r);
        }
        auto c = depth == 1 ? frame(w.c_str(), h.c_str(), r.c_str())
                            : deep_user(depth, order == 2, w, h, r);
        if (order == 1) {
            c.nodes.push_back(shape_node("Z"));
            c.nodes.back().frame.height = dec("100");
            c.roots.push_back(NodeId{"Z"});
        }
        return c;
    };
    // R433OBR5-2 (obligations-v7 b): the first of several users decides, as a root, child
    // (depth 2) or deep (depth 64) user, with the inputs of the rows above.
    for (const auto &[place, depth] :
         {std::pair{"first.", 1U}, std::pair{"child.first.", 2U}, std::pair{"deep.first.", 64U}}) {
        const auto row = [&](const char *rest) { return std::string(place) + rest; };
        const auto user = [&](const std::string &w, const std::string &h, const std::string &r) {
            return placed(depth, 1, w, h, r);
        };
        admissible({{row("height-axis.extent-exact"), user("100", forty, over)},
                    {row("width-axis.extent-exact"), user(forty, "100", over)},
                    {row("height-axis.extent-exact.short"), user("100", short_forty, short_over)},
                    {row("width-axis.extent-exact.short"), user(short_forty, "100", short_over)}});
        refused({{row("height-axis.exact"), user("100", "40", over)},
                 {row("width-axis.exact"), user("40", "100", over)},
                 {row("height-axis.exact.short"), user("100", "40", short_over)},
                 {row("width-axis.exact.short"), user("40", "100", short_over)}},
                F::corner_radius_too_large);
    }
    // R433OBR5-1 (obligations-v7 c1): the close-axis rows at every list position and forest
    // position that the axis rows above leave open (root only and root later are above).
    for (const auto &[place, depth] :
         {std::pair{"", 1U}, std::pair{"child.", 2U}, std::pair{"deep.", 64U}}) {
        for (const auto &[order, position] :
             {std::pair{0, ""}, std::pair{1, "first."}, std::pair{2, "later."}}) {
            if (depth == 1 && order != 1) {
                continue;
            }
            for (const auto &[r, e] :
                 {std::pair{over, forty}, std::pair{short_over, short_forty}}) {
                const auto row = [&](const char *limits) {
                    return std::string(place) + "axis." + position + limits +
                           (r == short_over ? ".short" : "");
                };
                refused({{row("width-limits"), placed(depth, order, "40", e, r)},
                         {row("height-limits"), placed(depth, order, e, "40", r)}},
                        F::corner_radius_too_large);
            }
        }
    }
}

// --- Drafts (V433T2-6, N-2, N-10 are pinned elsewhere) ---

using DF = SceneDraftFault;
// `base` at another revision and label; S unless a row names another base.
SceneContent at(const char *revision, const char *label = "", SceneContent base = s()) {
    return with(std::move(base), [&](auto &c) {
        c.revision = SceneRevisionId{revision};
        c.label = label;
    });
}
SceneDraftRecord draft_record(const char *head) {
    return {SceneId{"S"}, DraftId{"D"}, SceneRevisionId{head}, KnownNoLive{}};
}
SceneRevisionRecord revision_record(SceneContent content, const char *parent = nullptr) {
    return {std::move(content), DraftId{"D"},
            parent ? std::optional{SceneRevisionId{parent}} : std::nullopt};
}
SceneDraftStore d01(const SceneContent &base = s()) { // T2's D01: S/D at r1, no parent
    SceneDraftStore store;
    store.put(revision_record(at("r1", "", base)));
    store.put(draft_record("r1"));
    return store;
}
SceneDraftStore d_at_r3(const SceneContent &base = s()) { // D01, then r1 -> r2 -> r3
    auto store = d01(base);
    store.put(revision_record(at("r2", "two", base), "r1"));
    store.put(revision_record(at("r3", "three", base), "r2"));
    store.put(draft_record("r3"));
    return store;
}
template <class Call>
void expect_store(const SceneDraftStore &before, Call call, const SceneDraftResult &result,
                  const SceneDraftStore &after, bool writes) {
    FakeSceneDraftRepository repo;
    repo.committed = before;
    SceneDrafts drafts(repo);
    EXPECT_EQ(call(drafts), result);
    EXPECT_EQ(repo.committed, after);
    if (!writes) {
        EXPECT_EQ(repo.writes, 0U);
    }
}

using Changes = std::vector<std::pair<std::string, void (*)(SceneContent &)>>;
// S with a second root B, an unused rectangle style "paint2", on A an indexed animation and
// an indexed ElementBindings attachment, and one indexed media attachment unless `media` is
// false (R433OB-4, R433OBR1-1, V433OB-2).
SceneContent s_ab(bool media = true) {
    return with(s(), [&](auto &c) {
        c.nodes.push_back(shape_node("B"));
        c.roots.push_back(NodeId{"B"});
        c.styles.push_back(paint_style("paint2"));
        node0(c).animations = {indexed(c, ref(Kind::animation, "fade", "a-r1"))};
        node0(c).attachment = indexed(c, ref(Kind::element_bindings, "appearance", "binding-r1"));
        if (media) {
            c.media_attachments = {indexed(c, ref(Kind::media_attachment, "m", "r1"))};
        }
    });
}
SceneContent empty() { // SD02 (doc:422): no roots, nodes, styles or features
    return with(s(), [](auto &c) {
        c.roots.clear();
        c.nodes.clear();
        c.styles.clear();
        c.required_features.clear();
    });
}
SceneContent no_forest() { // S without roots and nodes (doc:59)
    return with(s(), [](auto &c) {
        c.roots.clear();
        c.nodes.clear();
    });
}
// S plus style "grp" with the given forest (V433OBR-1, obligations-v6 a2).
SceneContent forest(std::vector<NodeId> roots, std::vector<SceneNode> nodes) {
    return with(s(), [&](auto &c) {
        c.styles.push_back(style("grp", GroupStyle{}));
        c.roots = std::move(roots);
        c.nodes = std::move(nodes);
    });
}
std::vector<NodeId> &kids(SceneContent &c, std::size_t node) {
    return std::get<GroupContent>(c.nodes[node].content).children;
}
SceneContent empty_group() { // S with one empty group G on style "grp" (doc:59)
    return with(s(), [](auto &c) {
        c.styles.push_back(style("grp", GroupStyle{}));
        c.nodes = {group_node("G", {})};
        c.roots = {NodeId{"G"}};
    });
}

// V433T2-6: a replay needs the whole content byte-equal (scene_drafts.hpp l.127-131).
// Each change of another part makes the replayed create draft_exists and the replayed
// r1 -> r2 edit on D at r3 stale_head; nothing is written. Each row varies exactly one part
// of the V433T2-6 audit list, except the joined none -> one witnesses media.first,
// forest.first, children.first and index.first, which add a use or node together with the
// part that must list it (V433OB-2, R433OBR3-1, R433OBR3-2), and the V433OBR-1 placements
// children.first.nested and group.first.nested (a child list and the nodes), group.first (the
// roots and the nodes), children.from-root (the roots and a child list) and
// children.from-root.nested (the parent's child list and the group's) (R433OBR5-3). Moving or
// repeating a use keeps
// the index equal, and reversing the index changes only its order, so no other row is decided
// by another part (R433OB-4, R433OBR1-1). Every row also runs in reverse (the store holds the
// changed content), so each none -> one row also checks one -> none (V433OB-2, table b).
TEST(SceneDocumentObligations, V433T2_6_ReplayComparesWholeContent) {
    const Changes changes = {
        {"frame.x", [](SceneContent &c) { node0(c).frame.x = dec("1"); }},
        {"canvas.align_x", [](SceneContent &c) { c.canvas.align_x = dec("0.25"); }},
        {"outputs", [](SceneContent &c) { c.intended_outputs = {SceneOutput::native}; }},
        {"features", [](SceneContent &c) { c.required_features.push_back("example.more.v1"); }},
        {"locked", [](SceneContent &c) { node0(c).locked = true; }},
        {"node.label", [](SceneContent &c) { node0(c).label = "other"; }},
        {"visibility", [](SceneContent &c) { node0(c).visibility = StaticHidden{}; }},
        {"opacity", [](SceneContent &c) { c.styles[0].opacity = dec("0.5"); }},
        {"index.first",
         [](SceneContent &c) {
             c.media_attachments = {indexed(c, ref(Kind::media_attachment, "m", "r1"))};
         }},
    };
    const Changes ab_changes = {
        {"roots", [](SceneContent &c) { c.roots = {NodeId{"B"}, NodeId{"A"}}; }},
        {"media", [](SceneContent &c) { c.media_attachments.push_back(c.media_attachments[0]); }},
        {"index",
         [](SceneContent &c) {
             std::reverse(c.external_references.begin(), c.external_references.end());
         }},
        {"animations",
         [](SceneContent &c) { std::swap(node0(c).animations, c.nodes[1].animations); }},
        {"attachment",
         [](SceneContent &c) { std::swap(node0(c).attachment, c.nodes[1].attachment); }},
        {"node.style", [](SceneContent &c) { node0(c).style = StyleId{"paint2"}; }},
        {"animations.first", [](SceneContent &c) { c.nodes[1].animations = node0(c).animations; }},
        {"animations.repeat",
         [](SceneContent &c) { node0(c).animations.push_back(node0(c).animations[0]); }},
        {"style.body",
         [](SceneContent &c) {
             std::get<RectangleStyle>(c.styles[0].body).fill = Rgba{1, 0, 0, 255};
         }},
    };
    const Changes content_changes = {
        {"node.content", [](SceneContent &c) { literal(c) = "other"; }},
    };
    const Changes first_media = {
        {"media.first",
         [](SceneContent &c) {
             c.media_attachments = {indexed(c, ref(Kind::media_attachment, "m", "r1"))};
         }},
    };
    const Changes forest_changes = {
        {"forest.first",
         [](SceneContent &c) {
             c.nodes = {shape_node("A")};
             c.roots = {NodeId{"A"}};
         }},
    };
    const Changes children_changes = {
        {"children.first",
         [](SceneContent &c) {
             std::get<GroupContent>(node0(c).content).children = {NodeId{"A"}};
             c.nodes.push_back(shape_node("A"));
         }},
    };
    const Changes empty_changes = {
        {"features.first", [](SceneContent &c) { c.required_features = {"example.more.v1"}; }},
        {"styles.first", [](SceneContent &c) { c.styles = {paint_style()}; }},
    };
    // V433OBR-1 (obligations-v6 a2): an empty <-> non-empty child list at a root or nested
    // group, for a new child, a child from another group, a child from the parent's list and
    // an added empty group; roster and index stay equal except for the new definition.
    const NodeId P{"P"}, G{"G"}, H{"H"}, A{"A"};
    const std::vector<std::pair<SceneContent, Changes>> placements = {
        {forest({P}, {group_node("P", {G}), group_node("G", {})}),
         {{"children.first.nested",
           [](SceneContent &c) {
               kids(c, 1) = {NodeId{"A"}};
               c.nodes.push_back(shape_node("A"));
           }}}},
        {forest({G, H}, {group_node("G", {A}), group_node("H", {}), shape_node("A")}),
         {{"children.move", [](SceneContent &c) { std::swap(kids(c, 0), kids(c, 1)); }}}},
        {forest({P}, {group_node("P", {G, H}), group_node("G", {A}), group_node("H", {}),
                      shape_node("A")}),
         {{"children.move.nested", [](SceneContent &c) { std::swap(kids(c, 1), kids(c, 2)); }}}},
        {forest({G, A}, {group_node("G", {}), shape_node("A")}),
         {{"children.from-root",
           [](SceneContent &c) {
               c.roots = {NodeId{"G"}};
               kids(c, 0) = {NodeId{"A"}};
           }}}},
        {forest({P}, {group_node("P", {G, A}), group_node("G", {}), shape_node("A")}),
         {{"children.from-root.nested",
           [](SceneContent &c) {
               kids(c, 0) = {NodeId{"G"}};
               kids(c, 1) = {NodeId{"A"}};
           }}}},
        {forest({A}, {shape_node("A")}),
         {{"group.first",
           [](SceneContent &c) {
               c.roots.push_back(NodeId{"G"});
               c.nodes.push_back(group_node("G", {}));
           }}}},
        {forest({P}, {group_node("P", {})}),
         {{"group.first.nested",
           [](SceneContent &c) {
               kids(c, 0) = {NodeId{"G"}};
               c.nodes.push_back(group_node("G", {}));
           }}}},
    };
    for (const auto &[base, table] :
         {std::pair{s(), changes}, std::pair{s_ab(), ab_changes},
          std::pair{text(), content_changes}, std::pair{s_ab(false), first_media},
          std::pair{empty(), empty_changes}, std::pair{no_forest(), forest_changes},
          std::pair{empty_group(), children_changes}, placements[0], placements[1], placements[2],
          placements[3], placements[4], placements[5], placements[6]}) {
        for (const auto &[name, change] : table) {
            SCOPED_TRACE(name);
            const auto created = with(at("r1", "", base), change);
            expect_store(
                d01(base),
                [&](SceneDrafts &d) {
                    return d.create({SceneId{"S"}, DraftId{"D"}, KnownNoLive{}, created});
                },
                SceneDraftRefusal{DF::draft_exists}, d01(base), false);
            const auto edited = with(at("r2", "two", base), change);
            expect_store(
                d_at_r3(base),
                [&](SceneDrafts &d) {
                    return d.edit({SceneId{"S"}, DraftId{"D"}, SceneRevisionId{"r1"}, edited});
                },
                SceneDraftRefusal{DF::stale_head}, d_at_r3(base), false);
            SCOPED_TRACE("reverse");
            const auto changed = with(base, change);
            const auto created_back = at("r1", "", base);
            expect_store(
                d01(changed),
                [&](SceneDrafts &d) {
                    return d.create({SceneId{"S"}, DraftId{"D"}, KnownNoLive{}, created_back});
                },
                SceneDraftRefusal{DF::draft_exists}, d01(changed), false);
            const auto edited_back = at("r2", "two", base);
            expect_store(
                d_at_r3(changed),
                [&](SceneDrafts &d) {
                    return d.edit({SceneId{"S"}, DraftId{"D"}, SceneRevisionId{"r1"}, edited_back});
                },
                SceneDraftRefusal{DF::stale_head}, d_at_r3(changed), false);
        }
    }
}

// V433T2-6: an edit stores D22's ordered forest (G's children [H, A]) with D21's byte and
// Text witnesses unchanged as the fresh r2 with parent r1; r1 stays (doc:20-25,
// doc:61-65, doc:432 SD12, doc:434 SD14, doc:257-259).
TEST(SceneDocumentObligations, V433T2_6_EditPreservesContent) {
    const auto content = with(f3(), [](auto &c) {
        c.revision = SceneRevisionId{"r2"};
        std::get<GroupContent>(node0(c).content).children = {NodeId{"H"}, NodeId{"A"}};
        c.label = "\xc3\xa9";
        node0(c).label = "e\xcc\x81";
        for (auto id : {std::string("\x00\x80\xff", 3), std::string(1, '\0')}) {
            c.nodes.push_back(shape_node(id));
            c.roots.push_back(NodeId{id});
        }
        auto x = fam(Fam::text_literal);
        literal(x) = "<b>&";
        c.nodes.push_back(x.nodes[0]);
        c.roots.push_back(x.nodes[0].id);
        c.styles.push_back(x.styles[0]);
        c.external_references = x.external_references;
    });
    auto after = d01();
    after.put(revision_record(content, "r1"));
    after.put(draft_record("r2"));
    expect_store(
        d01(),
        [&](SceneDrafts &d) {
            return d.edit({SceneId{"S"}, DraftId{"D"}, SceneRevisionId{"r1"}, content});
        },
        SceneDraftAccepted{draft_record("r2"), false}, after, true);
}
} // namespace
