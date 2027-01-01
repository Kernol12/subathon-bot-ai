// SPDX-License-Identifier: GPL-3.0-or-later
// #433 SCENE-001 S1, tests stage T1 (advisor 433.10): validate_scene_content.
// Contracts: scene-document-v1.md ("doc"), scene-schema-validation-v1.md ("val"),
// wire-primitives-v1.md ("wp") and schemas/scene/v1 ("schema", "assets", "bindings").
// Row ids are those of the T1 case table (evidence folder t1-e40fcc69). Expected
// results come from the contracts, never from the implementation. Each refusal case
// makes one call on one changed control. S1 freezes no fault order inside a phase
// (advisor 433.11, N-8), so every refused input has exactly one fault: a phase-2 fault,
// except L07's too_deep, which the header declares in phase 3 (l.363, l.370). All
// data is synthetic.
// Case-table correction 1 (evidence folder t1-fix1-a298902a) adds the rows of advisor
// 433.15.
// Case-table correction 2 (evidence folder t1-fix2-377e43fc) adds those of advisor 433.17.
// Tests stage T2 (advisor 433.10) adds phase 3, the check order and SceneDrafts over a
// fake repository: see the T2 section at the end of this file.
#include "../fixtures/fake_scene_draft_repository.hpp"
#include "../fixtures/scene_document_fixtures.hpp"
#include <gtest/gtest.h>
#include <optional>
#include <ostream>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

namespace subathon::server {
// Readable failure output: the fault as its declared number.
void PrintTo(const SceneContentRefusal &refusal, std::ostream *os) {
    *os << "fault " << static_cast<int>(refusal.fault);
}
} // namespace subathon::server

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
SceneContent s_stroke() {
    return with(s(), [](auto &c) { body0<RectangleStyle>(c).stroke = black_stroke(); });
}
SceneContent empty_scene() { // SD02 (doc:422)
    return with(s(), [](auto &c) {
        c.roots.clear();
        c.nodes.clear();
        c.styles.clear();
        c.required_features.clear();
    });
}
// Changes one reference value at its slot and at its index entry, so the index
// stays exact (schema:690).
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
auto to_kind(Kind kind) {
    return [kind](SceneReference &r) { r = ref(kind, r.resource_id, r.definition_id); };
}
// Adds a new reference use to the index and returns it for its slot.
SceneReference indexed(SceneContent &c, SceneReference value) {
    c.external_references.push_back(value);
    return value;
}
SceneReference &timer_binding(SceneContent &c) {
    return std::get<TimerContent>(node0(c).content).binding;
}
SceneReference &announcement_binding(SceneContent &c) {
    return std::get<AnnouncementContent>(node0(c).content).binding;
}
std::string &literal(SceneContent &c) {
    return std::get<LiteralText>(std::get<TextContent>(node0(c).content).content).text;
}

// Shape roots n0..n{count-1} sharing style "paint".
SceneContent many_shapes(std::size_t count) {
    auto c = s();
    c.roots.clear();
    c.nodes.clear();
    for (std::size_t i = 0; i < count; ++i) {
        c.nodes.push_back(shape_node(numbered("n", i)));
        c.roots.push_back(c.nodes.back().id);
    }
    return c;
}
SceneContent extra_styles(std::size_t count) { // S plus count unused rectangle styles
    auto c = s();
    for (std::size_t i = 0; i < count; ++i) {
        c.styles.push_back(paint_style(numbered("st", i)));
    }
    return c;
}
SceneContent chain(std::size_t depth) { // nested groups g0 (root, depth 1) ... g{depth-1}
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
SceneContent media(std::size_t distinct) { // SD02 plus distinct indexed media attachments
    auto c = empty_scene();
    for (std::size_t i = 0; i < distinct; ++i) {
        c.media_attachments.push_back(ref(Kind::media_attachment, numbered("m", i), "r1"));
    }
    c.external_references = c.media_attachments;
    return c;
}
SceneContent animated_shapes() { // 4096 nodes x (1 style ref + 7 animations) = 32768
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
SceneContent features(std::size_t count) {
    return with(s(), [count](auto &c) {
        c.required_features.clear();
        for (std::size_t i = 0; i < count; ++i) {
            c.required_features.push_back(numbered("example.f", i));
        }
    });
}
SceneContent mib_texts(std::size_t count) { // count literal texts of 1 MiB each
    auto c = fam(Fam::text_literal);
    literal(c) = std::string(SceneStructureLimits::literal_text_bytes, 'a');
    const auto text_node = node0(c);
    c.nodes.clear();
    c.roots.clear();
    for (std::size_t i = 0; i < count; ++i) {
        c.nodes.push_back(text_node);
        c.nodes.back().id = NodeId{numbered("x", i)};
        c.roots.push_back(c.nodes.back().id);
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

// --- 1. Valid controls ---

// C01: S as specified is admissible (doc:421 SD01).
TEST(SceneDocumentT1, C01_S) { admissible({{"C01", s()}}); }

// C02: empty roots, nodes, styles, features, index and media (doc:422 SD02, val:277-289).
TEST(SceneDocumentT1, C02_EmptyScene) { admissible({{"C02", empty_scene()}}); }

// C03: nested forest SD03 (doc:423).
TEST(SceneDocumentT1, C03_NestedForest) { admissible({{"C03", f3()}}); }

// C04a-k: every family/variant with its style role (doc:169-177, doc:404-412, SD15).
// C10 (unresolved VisualAsset) is C04e and C13 (legacy announcement v1) is C04k.
TEST(SceneDocumentT1, C04_EveryFamily) {
    std::vector<SceneContent> contents;
    for (const auto family : all_families) {
        contents.push_back(fam(family));
    }
    admissible(lettered("C04", contents));
}

// C05: NUL and high bytes are opaque identity (doc:432 SD12, doc:20-24).
TEST(SceneDocumentT1, C05_OpaqueNodeIds) {
    admissible({{"C05", with(s(), [](auto &c) {
                     for (auto id : {std::string("\x00\x80\xff", 3), std::string(1, '\0')}) {
                         c.nodes.push_back(shape_node(id));
                         c.roots.push_back(NodeId{id});
                     }
                 })}});
}

// C06: a 4097-byte NodeId of 0x4c fits (doc:433 SD13).
TEST(SceneDocumentT1, C06_LongNodeId) {
    admissible({{"C06", with(s(), [](auto &c) {
                     node0(c).id = c.roots[0] = NodeId{std::string(4097, '\x4c')};
                 })}});
}

// C07a-b: Text is literal and not normalized (doc:434 SD14, wp:134-136, doc:50).
TEST(SceneDocumentT1, C07_LiteralText) {
    admissible(
        lettered("C07", {with(s(), [](auto &c) { c.label = "\xc3\xa9"; }),
                         with(fam(Fam::text_literal), [](auto &c) { literal(c) = "<b>&"; })}));
}

// C07c: S's label "e" + U+0301 (65 CC 81) is admitted as it is: a combining sequence,
// not NFC, and never normalized (doc:434 SD14, wp:134-136).
TEST(SceneDocumentT1, C07c_CombiningSequence) {
    admissible({{"C07c", with(s(), [](auto &c) { c.label = "e\xcc\x81"; })}});
}

// C08a-b: zero width with zero scale, and negative scale, are valid (doc:430 SD10).
TEST(SceneDocumentT1, C08_DegenerateGeometry) {
    admissible(lettered("C08", {with(s(),
                                     [](auto &c) {
                                         node0(c).frame.width = dec("0");
                                         node0(c).frame.scale_x = dec("0");
                                     }),
                                with(s(), [](auto &c) { node0(c).frame.scale_x = dec("-1"); })}));
}

// C09: canonical signed values "0.5" and "-0.25" (doc:431 SD11).
TEST(SceneDocumentT1, C09_SignedDecimals) {
    admissible({{"C09", with(s(), [](auto &c) {
                     node0(c).frame.x = dec("0.5");
                     node0(c).frame.y = dec("-0.25");
                 })}});
}

// C11: an unknown well-formed feature stays a draft issue (doc:227-228 SD18).
TEST(SceneDocumentT1, C11_UnknownFeature) {
    admissible(
        {{"C11", with(s(), [](auto &c) { c.required_features.push_back("example.spark.v1"); })}});
}

// C12: SD27, G and A share one ElementBindings reference, indexed once (doc:447).
TEST(SceneDocumentT1, C12_SharedAttachment) {
    admissible({{"C12", with(s(), [](auto &c) {
                     const auto bindings = ref(Kind::element_bindings, "appearance", "binding-r1");
                     c.nodes.push_back(group_node("G", {NodeId{"A"}}, "GroupBase"));
                     c.styles.push_back(style("GroupBase", GroupStyle{}));
                     c.roots = {NodeId{"G"}};
                     node0(c).attachment = c.nodes[1].attachment = bindings;
                     c.external_references = {bindings};
                 })}});
}

// C14: an announcement v2 binding without its feature refuses only publication
// (doc:234-239).
TEST(SceneDocumentT1, C14_AnnouncementV2WithoutFeature) {
    admissible({{"C14", with(fam(Fam::announcement_v1), [](auto &c) {
                     change_ref(c, announcement_binding(c), [](auto &r) {
                         r.version = scene_announcement_binding_v2_version;
                         r.content_kind = AnnouncementContentKind::event;
                     });
                 })}});
}

// C14b: the v2 content kind milestone is as well formed as event (bindings:96).
TEST(SceneDocumentT1, C14b_AnnouncementV2Milestone) {
    admissible({{"C14b", with(fam(Fam::announcement_v1), [](auto &c) {
                     change_ref(c, announcement_binding(c), [](auto &r) {
                         r.version = scene_announcement_binding_v2_version;
                         r.content_kind = AnnouncementContentKind::milestone;
                     });
                 })}});
}

// C15: StyleId and NodeId are separate namespaces (doc:439 SD19, doc:32, doc:37).
TEST(SceneDocumentT1, C15_StyleIdEqualsNodeId) {
    admissible(
        {{"C15", with(s(), [](auto &c) { c.styles[0].id = node0(c).style = StyleId{"A"}; })}});
}

// C16: radius "20" is exactly half of the 40 height and fits (doc:149-150, val:103).
TEST(SceneDocumentT1, C16_RadiusAtHalfExtent) {
    admissible(
        {{"C16", with(s(), [](auto &c) { body0<RectangleStyle>(c).corner_radius = dec("20"); })}});
}

// C17: [0,1] is inclusive for opacity and alignment (doc:107).
TEST(SceneDocumentT1, C17_UnitIntervalEndpoints) {
    admissible({{"C17", with(s(), [](auto &c) {
                     c.styles[0].opacity = dec("0");
                     c.canvas.align_x = dec("0");
                     c.canvas.align_y = dec("1");
                 })}});
}

// C18a-c: colour and font weight range endpoints (doc:142-144, assets:1883-1895).
TEST(SceneDocumentT1, C18_RangeEndpoints) {
    admissible(lettered(
        "C18",
        {with(s(), [](auto &c) { body0<RectangleStyle>(c).fill = Rgba{0, 255, 0, 255}; }),
         with(fam(Fam::text_literal), [](auto &c) { body0<TextStyle>(c).primary_font.weight = 1; }),
         with(fam(Fam::text_literal),
              [](auto &c) { body0<TextStyle>(c).primary_font.weight = 1000; })}));
}

// C19: a 64-byte feature identifier is the grammar maximum (wp:192, wp:208).
TEST(SceneDocumentT1, C19_LongestFeature) {
    admissible({{"C19", with(s(), [](auto &c) {
                     c.required_features.push_back("a" + std::string(63, 'b'));
                 })}});
}

// C20: one intended output suffices (schema:651-658).
TEST(SceneDocumentT1, C20_BrowserOnly) {
    admissible({{"C20", with(s(), [](auto &c) { c.intended_outputs = {SceneOutput::browser}; })}});
}

// C21: node labels may repeat (doc:48-49).
TEST(SceneDocumentT1, C21_RepeatedLabels) {
    admissible({{"C21", with(s(), [](auto &c) {
                     c.nodes.push_back(shape_node("A2"));
                     c.roots.push_back(NodeId{"A2"});
                 })}});
}

// C22: zero frame with radius "0" fits, since half of 0 is 0 (doc:108-110, doc:149-150).
TEST(SceneDocumentT1, C22_ZeroFrameZeroRadius) {
    admissible({{"C22", with(s(), [](auto &c) {
                     node0(c).frame.width = node0(c).frame.height = dec("0");
                 })}});
}

// C23: a rectangle fill may be explicitly none (schema:72-74, doc:148-149).
TEST(SceneDocumentT1, C23_NoFill) {
    admissible({{"C23", with(s(), [](auto &c) { body0<RectangleStyle>(c).fill = NoFill{}; })}});
}

// C24: every declared enum value without a rule of its own, spread over three nodes:
// canvas fit crop; X italic primary, oblique fallback, center/center, no wrapping,
// visible overflow; Y end/bottom; I visual fit stretch (doc:101, schema:31,
// assets:1889, bindings:1000-1011).
TEST(SceneDocumentT1, C24_UnruledEnumValues) {
    admissible({{"C24", with(fam(Fam::text_literal), [](auto &c) {
                     c.canvas.fit = SceneFit::crop;
                     auto &x = body0<TextStyle>(c);
                     x.horizontal = TextHorizontalAlignment::center;
                     x.vertical = TextVerticalAlignment::center;
                     x.wrapping = TextWrapping::none;
                     x.overflow = TextOverflow::visible;
                     x.primary_font.slant = FontSlant::italic;
                     x.fallback_font = body_font();
                     x.fallback_font->slant = FontSlant::oblique;
                     auto y_style = text_base();
                     y_style.horizontal = TextHorizontalAlignment::end;
                     y_style.vertical = TextVerticalAlignment::bottom;
                     c.styles.push_back(style("TextEnd", y_style));
                     auto y = node0(c);
                     y.id = NodeId{"Y"};
                     y.style = StyleId{"TextEnd"};
                     c.nodes.push_back(y);
                     auto image = fam(Fam::image);
                     body0<VisualStyle>(image).fit = SceneFit::stretch;
                     c.nodes.push_back(image.nodes[0]);
                     c.styles.push_back(image.styles[0]);
                     c.external_references.push_back(image.external_references[0]);
                     c.roots = {NodeId{"X"}, NodeId{"Y"}, NodeId{"I"}};
                 })}});
}

// A01-A03: static-hidden, Condition visibility, and ordered animations with a lock
// (doc:67-68, doc:85-89, schema:90-110, schema:148-152).
TEST(SceneDocumentT1, A01_StaticHidden) {
    admissible({{"A01", with(s(), [](auto &c) { node0(c).visibility = StaticHidden{}; })}});
}
TEST(SceneDocumentT1, A02_ConditionVisibility) {
    admissible({{"A02", with(s(), [](auto &c) {
                     node0(c).visibility = indexed(c, ref(Kind::condition, "live", "cond-r1"));
                 })}});
}
TEST(SceneDocumentT1, A03_AnimationsAndLock) {
    admissible({{"A03", with(s(), [](auto &c) {
                     node0(c).animations = {ref(Kind::animation, "fade", "a-r1"),
                                            ref(Kind::animation, "move", "a-r1")};
                     c.external_references = node0(c).animations;
                     node0(c).locked = true;
                 })}});
}

// --- 2. Phase 2: model version, primitives and ranges ---

// M01-M02: only the exact model version is read (val:50, val:194, schema:642).
TEST(SceneDocumentT1, M01_M02_UnknownModelVersion) {
    refused({{"M01", with(s(), [](auto &c) { c.model_version = "subathon.scene-document.v2"; })},
             {"M02", with(s(), [](auto &c) { c.model_version.clear(); })}},
            F::unknown_model_version);
}

// I01a-i: every identity is nonempty (doc:20, wp:118). One member per case; any
// forest fault it causes is phase 3 and comes later (val:194-200).
TEST(SceneDocumentT1, I01_EmptyIdentity) {
    const auto clear_resource = [](auto &c) {
        change_ref(c, timer_binding(c), [](auto &r) { r.resource_id.clear(); });
    };
    const auto clear_definition = [](auto &c) {
        change_ref(c, timer_binding(c), [](auto &r) { r.definition_id.clear(); });
    };
    refused(
        lettered("I01",
                 {with(s(), [](auto &c) { c.scene.bytes.clear(); }),
                  with(s(), [](auto &c) { c.revision.bytes.clear(); }),
                  with(s(), [](auto &c) { node0(c).id.bytes.clear(); }),
                  with(s(), [](auto &c) { c.styles[0].id.bytes.clear(); }),
                  with(s(), [](auto &c) { node0(c).style.bytes.clear(); }),
                  with(s(), [](auto &c) { c.roots[0].bytes.clear(); }),
                  with(f3(), [](auto &c) { c.nodes[3].content = GroupContent{{NodeId{}}}; }),
                  with(fam(Fam::timer), clear_resource), with(fam(Fam::timer), clear_definition)}),
        F::empty_identity);
}

// I01j-k: the same rule at a style-body slot and a common slot: an empty FontRef
// resource and an empty animation definition (doc:20, val:54-55).
TEST(SceneDocumentT1, I01j_I01k_EmptyIdentityInOtherSlots) {
    refused({{"I01j", with(fam(Fam::text_literal),
                           [](auto &c) {
                               change_ref(c, body0<TextStyle>(c).primary_font.font,
                                          [](auto &r) { r.resource_id.clear(); });
                           })},
             {"I01k", with(s(),
                           [](auto &c) {
                               node0(c).animations = {indexed(c, ref(Kind::animation, "fade", ""))};
                           })}},
            F::empty_identity);
}

// T01a-c and T02a-b: Text must be well-formed UTF-8 scalar values (wp:134-136).
TEST(SceneDocumentT1, T01_T02_InvalidText) {
    const std::string surrogate = "\xed\xa0\x80";
    auto cases =
        lettered("T01", {with(s(), [&](auto &c) { c.label = surrogate; }),
                         with(s(), [&](auto &c) { node0(c).label = surrogate; }),
                         with(fam(Fam::text_literal), [&](auto &c) { literal(c) = surrogate; })});
    for (auto &item : lettered("T02", {with(s(), [](auto &c) { c.label = "\xc0\x80"; }),
                                       with(s(), [](auto &c) { c.label = "\xe2\x82"; })})) {
        cases.push_back(item);
    }
    refused(cases, F::invalid_text);
}

// G01a-l: only canonical FiniteDecimal spellings (doc:111-112 SD11, wp:76-79).
TEST(SceneDocumentT1, G01_NonCanonicalSpelling) {
    std::vector<SceneContent> contents;
    for (const char *spelling :
         {"-0", "1.00", "1e3", "NaN", "inf", "+1", "01", ".5", "1.", "", " 1", "0.10"}) {
        contents.push_back(with(s(), [&](auto &c) { node0(c).frame.x = dec(spelling); }));
    }
    refused(lettered("G01", contents), F::invalid_geometry);
}

// G02a-w: each geometry field is checked: "1.0" has a trailing fractional zero
// (doc:105, schema geometry refs).
TEST(SceneDocumentT1, G02_EveryGeometryField) {
    using Field = SceneDecimal &(*)(SceneContent &);
    const std::vector<std::pair<SceneContent (*)(), Field>> fields = {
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
        {s,
         [](SceneContent &c) -> SceneDecimal & { return body0<RectangleStyle>(c).corner_radius; }},
        {s_stroke,
         [](SceneContent &c) -> SceneDecimal & { return body0<RectangleStyle>(c).stroke->width; }},
        {[] { return fam(Fam::text_literal); },
         [](SceneContent &c) -> SceneDecimal & { return body0<TextStyle>(c).size; }},
        {[] { return fam(Fam::image); },
         [](SceneContent &c) -> SceneDecimal & { return body0<VisualStyle>(c).align_x; }},
        {[] { return fam(Fam::image); },
         [](SceneContent &c) -> SceneDecimal & { return body0<VisualStyle>(c).align_y; }},
        {[] { return fam(Fam::line); },
         [](SceneContent &c) -> SceneDecimal & { return body0<LineStyle>(c).from_x; }},
        {[] { return fam(Fam::line); },
         [](SceneContent &c) -> SceneDecimal & { return body0<LineStyle>(c).from_y; }},
        {[] { return fam(Fam::line); },
         [](SceneContent &c) -> SceneDecimal & { return body0<LineStyle>(c).to_x; }},
        {[] { return fam(Fam::line); },
         [](SceneContent &c) -> SceneDecimal & { return body0<LineStyle>(c).to_y; }},
    };
    std::vector<SceneContent> contents;
    for (const auto &[base, field] : fields) {
        contents.push_back(with(base(), [&](auto &c) { field(c) = dec("1.0"); }));
    }
    refused(lettered("G02", contents), F::invalid_geometry);
}

// G02x-y: the same "1.0" in the ellipse stroke width (the ellipse gains S+stroke's stroke
// with that width) and in the line stroke width (doc:105, doc:144, wp:76-79).
TEST(SceneDocumentT1, G02x_G02y_StrokeWidthSpelling) {
    refused({{"G02x", with(fam(Fam::ellipse),
                           [](auto &c) {
                               body0<EllipseStyle>(c).stroke =
                                   SceneStroke{Rgba{0, 0, 0, 255}, dec("1.0")};
                           })},
             {"G02y", with(fam(Fam::line),
                           [](auto &c) { body0<LineStyle>(c).stroke.width = dec("1.0"); })}},
            F::invalid_geometry);
}

// R01a-o: positive, nonnegative and [0,1] fields, each on its refusing side, opacity on
// both (doc:99, doc:106-108, doc:430 SD10, val:92). R01p-q add two more fields.
TEST(SceneDocumentT1, R01_GeometryOutOfRange) {
    const auto text = [] { return fam(Fam::text_literal); };
    const auto image = [] { return fam(Fam::image); };
    refused(
        lettered(
            "R01",
            {with(s(), [](auto &c) { c.canvas.width = dec("0"); }),
             with(s(), [](auto &c) { c.canvas.height = dec("0"); }),
             with(s(), [](auto &c) { c.canvas.width = dec("-1"); }),
             with(s(), [](auto &c) { node0(c).frame.width = dec("-1"); }),
             with(s(), [](auto &c) { node0(c).frame.height = dec("-1"); }),
             with(s_stroke(), [](auto &c) { body0<RectangleStyle>(c).stroke->width = dec("-1"); }),
             with(s(), [](auto &c) { body0<RectangleStyle>(c).corner_radius = dec("-1"); }),
             with(text(), [](auto &c) { body0<TextStyle>(c).size = dec("0"); }),
             with(text(), [](auto &c) { body0<TextStyle>(c).size = dec("-1"); }),
             with(s(), [](auto &c) { c.styles[0].opacity = dec("1.1"); }),
             with(s(), [](auto &c) { c.styles[0].opacity = dec("-0.5"); }),
             with(s(), [](auto &c) { c.canvas.align_x = dec("1.5"); }),
             with(s(), [](auto &c) { c.canvas.align_y = dec("-0.1"); }),
             with(image(), [](auto &c) { body0<VisualStyle>(c).align_x = dec("1.1"); }),
             with(image(), [](auto &c) { body0<VisualStyle>(c).align_y = dec("2"); })}),
        F::geometry_out_of_range);
}

// R01p-q: visual align_x below 0, and a negative line stroke width (doc:106-107).
TEST(SceneDocumentT1, R01p_R01q_GeometryOutOfRange) {
    refused({{"R01p",
              with(fam(Fam::image), [](auto &c) { body0<VisualStyle>(c).align_x = dec("-0.5"); })},
             {"R01q",
              with(fam(Fam::line), [](auto &c) { body0<LineStyle>(c).stroke.width = dec("-1"); })}},
            F::geometry_out_of_range);
}

// R01r: opacity "1.000000000000000001" is canonical and 20 bytes, and exceeds 1 by
// 10^-18. Ranges compare exactly; a binary float would round it to 1 (doc:107, doc:111,
// val:92, val:196-198).
TEST(SceneDocumentT1, R01r_OpacityJustAboveOne) {
    refused(
        {{"R01r", with(s(), [](auto &c) { c.styles[0].opacity = dec("1.000000000000000001"); })}},
        F::geometry_out_of_range);
}

// K01a-d: colour channels are 0..255 in the rectangle fill and stroke and the text
// foreground (doc:142-144). K01e adds the ellipse fill.
TEST(SceneDocumentT1, K01_InvalidColor) {
    refused(
        lettered(
            "K01",
            {with(s(), [](auto &c) { body0<RectangleStyle>(c).fill = Rgba{256, 0, 0, 255}; }),
             with(s(), [](auto &c) { body0<RectangleStyle>(c).fill = Rgba{0, 0, 0, -1}; }),
             with(s_stroke(), [](auto &c) { body0<RectangleStyle>(c).stroke->color.green = 256; }),
             with(fam(Fam::text_literal),
                  [](auto &c) { body0<TextStyle>(c).foreground.blue = -1; })}),
        F::invalid_color);
}

// K01e: the same channel range in an ellipse fill (doc:142-144).
TEST(SceneDocumentT1, K01e_EllipseFillColor) {
    refused({{"K01e", with(fam(Fam::ellipse),
                           [](auto &c) { body0<EllipseStyle>(c).fill = Rgba{256, 0, 0, 255}; })}},
            F::invalid_color);
}

// K02a-d: face is 0 and weight 1..1000, primary and fallback (assets:1883-1895).
TEST(SceneDocumentT1, K02_InvalidFontSelection) {
    const auto text = [](auto edit) {
        return with(fam(Fam::text_literal), [&](auto &c) { edit(body0<TextStyle>(c)); });
    };
    refused(lettered("K02", {text([](TextStyle &t) { t.primary_font.face = 1; }),
                             text([](TextStyle &t) { t.primary_font.weight = 0; }),
                             text([](TextStyle &t) { t.primary_font.weight = 1001; }),
                             text([](TextStyle &t) {
                                 t.fallback_font = body_font();
                                 t.fallback_font->weight = 0;
                             })}),
            F::invalid_font_selection);
}

// F01a-e: required features use the identifier grammar (wp:192, wp:208, doc:214-215).
TEST(SceneDocumentT1, F01_InvalidCapabilityIdentifier) {
    std::vector<SceneContent> contents;
    for (const auto &feature : {std::string("Example.x"), std::string("1abc"),
                                "a" + std::string(64, 'b'), std::string(), std::string("a b")}) {
        contents.push_back(with(s(), [&](auto &c) { c.required_features.push_back(feature); }));
    }
    refused(lettered("F01", contents), F::invalid_capability_identifier);
}

// F02: required features are unique (doc:213-214, schema:666).
TEST(SceneDocumentT1, F02_DuplicateFeature) {
    refused({{"F02",
              with(s(), [](auto &c) { c.required_features.push_back("example.rectangle.v1"); })}},
            F::duplicate_required_feature);
}

// F03a-b: one or two distinct intended outputs (doc:214, schema:651-658).
TEST(SceneDocumentT1, F03_InvalidIntendedOutputs) {
    refused(lettered("F03", {with(s(), [](auto &c) { c.intended_outputs.clear(); }),
                             with(s(),
                                  [](auto &c) {
                                      c.intended_outputs = {SceneOutput::native,
                                                            SceneOutput::native};
                                  })}),
            F::invalid_intended_outputs);
}

// --- 3. Phase 2: reference form ---

// X01a-o: each slot holds one typed kind; the index follows the change
// (doc:198, doc:437 SD17, val:270).
TEST(SceneDocumentT1, X01_WrongReferenceKind) {
    const auto slot_kind = [](Fam family, auto slot, Kind kind) {
        return with(fam(family), [&](auto &c) { change_ref(c, slot(c), to_kind(kind)); });
    };
    const auto added = [](SceneContent base, auto slot, Kind kind) {
        return with(std::move(base),
                    [&](auto &c) { slot(c) = indexed(c, ref(kind, "x", "x-r1")); });
    };
    const auto text_slot = [](SceneContent &c) -> SceneReference & {
        return std::get<SceneReference>(std::get<TextContent>(node0(c).content).content);
    };
    refused(lettered("X01",
                     {slot_kind(Fam::timer, timer_binding, Kind::text_binding),
                      slot_kind(Fam::text_binding, text_slot, Kind::timer_binding),
                      slot_kind(
                          Fam::progress,
                          [](SceneContent &c) -> SceneReference & {
                              return std::get<ProgressContent>(node0(c).content).binding;
                          },
                          Kind::recent_support_binding),
                      slot_kind(
                          Fam::image,
                          [](SceneContent &c) -> SceneReference & {
                              return std::get<ImageContent>(node0(c).content).asset;
                          },
                          Kind::font),
                      slot_kind(
                          Fam::recent_support,
                          [](SceneContent &c) -> SceneReference & {
                              return std::get<RecentSupportContent>(node0(c).content).binding;
                          },
                          Kind::progress_binding),
                      slot_kind(Fam::announcement_v1, announcement_binding, Kind::timer_binding),
                      with(s(),
                           [](auto &c) {
                               node0(c).attachment = indexed(c, ref(Kind::condition, "x", "x-r1"));
                           }),
                      with(s(),
                           [](auto &c) {
                               node0(c).visibility = indexed(c, ref(Kind::animation, "x", "x-r1"));
                           }),
                      added(
                          s(),
                          [](SceneContent &c) -> SceneReference & {
                              return node0(c).animations.emplace_back();
                          },
                          Kind::condition),
                      slot_kind(
                          Fam::text_literal,
                          [](SceneContent &c) -> SceneReference & {
                              return body0<TextStyle>(c).primary_font.font;
                          },
                          Kind::visual_asset),
                      added(
                          fam(Fam::text_literal),
                          [](SceneContent &c) -> SceneReference & {
                              auto &t = body0<TextStyle>(c);
                              t.fallback_font = body_font();
                              return t.fallback_font->font;
                          },
                          Kind::visual_asset),
                      slot_kind(
                          Fam::progress,
                          [](SceneContent &c) -> SceneReference & {
                              return body0<ProgressStyle>(c).layout;
                          },
                          Kind::formatting),
                      slot_kind(
                          Fam::recent_support,
                          [](SceneContent &c) -> SceneReference & {
                              return body0<RecentSupportStyle>(c).layout;
                          },
                          Kind::formatting),
                      slot_kind(
                          Fam::announcement_v1,
                          [](SceneContent &c) -> SceneReference & {
                              return body0<AnnouncementStyle>(c).layout;
                          },
                          Kind::formatting),
                      added(
                          s(),
                          [](SceneContent &c) -> SceneReference & {
                              return c.media_attachments.emplace_back();
                          },
                          Kind::visual_asset)}),
            F::wrong_reference_kind);
}

// X02-X08: the version and content kind must fit the reference kind
// (val:51-58, val:79-80, doc:249-250, bindings:79-101).
TEST(SceneDocumentT1, X02_X08_UnknownReferenceVersion) {
    const auto version = [](Fam family, auto slot, std::string_view value,
                            std::optional<AnnouncementContentKind> content) {
        return with(fam(family), [&](auto &c) {
            change_ref(c, slot(c), [&](auto &r) {
                r.version = value;
                r.content_kind = content;
            });
        });
    };
    const auto progress = [](SceneContent &c) -> SceneReference & {
        return std::get<ProgressContent>(node0(c).content).binding;
    };
    const auto image = [](SceneContent &c) -> SceneReference & {
        return std::get<ImageContent>(node0(c).content).asset;
    };
    const auto event = AnnouncementContentKind::event;
    refused(
        {{"X02", version(Fam::progress, progress, scene_assets_version, {})},
         {"X03", version(Fam::image, image, scene_bindings_version, {})},
         {"X04", with(s(),
                      [](auto &c) {
                          auto value = ref(Kind::condition, "live", "cond-r1");
                          value.version = "subathon.scene-bindings-conditions-timeline.v2";
                          node0(c).visibility = indexed(c, value);
                      })},
         {"X05", version(Fam::announcement_v1, announcement_binding,
                         scene_announcement_binding_v2_version, {})},
         {"X06",
          version(Fam::announcement_v1, announcement_binding, scene_bindings_version, event)},
         {"X07", version(Fam::timer, timer_binding, scene_bindings_version, event)},
         {"X08", version(Fam::timer, timer_binding, scene_announcement_binding_v2_version, {})}},
        F::unknown_reference_version);
}

// X09: a PresentationLayoutRef with the assets version, at a style-body slot
// (val:51-54, bindings:154).
TEST(SceneDocumentT1, X09_LayoutWithAssetsVersion) {
    refused({{"X09", with(fam(Fam::progress),
                          [](auto &c) {
                              change_ref(c, body0<ProgressStyle>(c).layout,
                                         [](auto &r) { r.version = scene_assets_version; });
                          })}},
            F::unknown_reference_version);
}

// --- 4. scene-structure.v1 limits (doc:317-328, val:165, SD24, SD25): phase 2, except
// depth (L06-L07), which the header checks in phase 3 (l.363, l.370) ---

// L01-L02: 4096 nodes fit; 4097 refuse. L02 places only 4096 so the placement budget
// is not crossed too (its unplaced node is a later phase-3 orphan).
TEST(SceneDocumentT1, L01_L02_Nodes) {
    admissible({{"L01", many_shapes(4096)}});
    refused({{"L02", with(many_shapes(4097), [](auto &c) { c.roots.pop_back(); })}},
            F::too_many_nodes);
}

// L03-L04: 4096 style definitions fit; 4097 refuse. Unused styles carry no rule.
TEST(SceneDocumentT1, L03_L04_Styles) {
    admissible({{"L03", extra_styles(4095)}});
    refused({{"L04", extra_styles(4096)}}, F::too_many_styles);
}

// L05: 4097 placements refuse as a budget (phase 2), before the duplicate placement
// that any 4097th placement of at most 4096 nodes implies (val:194-199).
TEST(SceneDocumentT1, L05_Placements) {
    refused({{"L05", with(many_shapes(4095),
                          [](auto &c) {
                              c.nodes.push_back(group_node("G", {NodeId{"n0"}}));
                              c.styles.push_back(style("grp", GroupStyle{}));
                              c.roots.insert(c.roots.begin(), NodeId{"G"});
                          })}},
            F::too_many_placements);
}

// L06-L07: depth 64 fits; 65 refuses without truncation (doc:320, doc:444 SD24).
// too_deep is a phase-3 fault (header l.370) and L07's only fault.
TEST(SceneDocumentT1, L06_L07_Depth) {
    admissible({{"L06", chain(64)}});
    refused({{"L07", chain(65)}}, F::too_deep);
}

// L08-L09: media uses are reference occurrences; the 32769th is a repeat, so the
// index (still 32768 distinct) cannot be the cause (doc:322, doc:343-345, val:165).
TEST(SceneDocumentT1, L08_L09_MediaReferences) {
    admissible({{"L08", media(32768)}});
    refused({{"L09", with(media(32768),
                          [](auto &c) { c.media_attachments.push_back(c.media_attachments[0]); })}},
            F::too_many_references);
}

// L10-L11: style refs and animation refs count, placements and index entries do not
// (val:167, doc:322).
TEST(SceneDocumentT1, L10_L11_StyleAndAnimationReferences) {
    admissible({{"L10", animated_shapes()}});
    refused({{"L11", with(animated_shapes(),
                          [](auto &c) { node0(c).animations.push_back(node0(c).animations[0]); })}},
            F::too_many_references);
}

// L24a-c: one over L10's 32768 by a use kind L10 does not carry: n0's ElementBindings
// attachment (doc:349-350); n0's Condition visibility (schema:690); n0 replaced by the
// timer T with 6 animations, its binding and its own TextBase FontRef, 4095 x 8 +
// (1 + 6 + 1) + 1 (schema:690). TextBase is used by T alone.
TEST(SceneDocumentT1, L24_OtherReferenceUses) {
    const auto timer = [](auto &c) {
        auto t = fam(Fam::timer);
        auto node = node0(t);
        node.animations = node0(c).animations;
        node.animations.pop_back();
        node0(c) = node;
        c.roots[0] = node.id;
        c.styles.push_back(t.styles[0]);
        for (const auto &r : t.external_references) {
            c.external_references.push_back(r);
        }
    };
    refused(lettered("L24", {with(animated_shapes(),
                                  [](auto &c) {
                                      node0(c).attachment =
                                          indexed(c, ref(Kind::element_bindings, "appearance",
                                                         "binding-r1"));
                                  }),
                             with(animated_shapes(),
                                  [](auto &c) {
                                      node0(c).visibility =
                                          indexed(c, ref(Kind::condition, "live", "cond-r1"));
                                  }),
                             with(animated_shapes(), timer)}),
            F::too_many_references);
}

// L24d: on L10, n1 drops fade6, and n0 and n1 attach one shared ElementBindings
// reference, indexed once: 32768 - 1 + 2 = 32769. Each use counts, not each distinct
// reference (doc:349-350, doc:447 SD27).
TEST(SceneDocumentT1, L24d_SharedAttachmentUses) {
    refused({{"L24d", with(animated_shapes(),
                           [](auto &c) {
                               c.nodes[1].animations.pop_back();
                               node0(c).attachment = c.nodes[1].attachment = indexed(
                                   c, ref(Kind::element_bindings, "appearance", "binding-r1"));
                           })}},
            F::too_many_references);
}

// L10 with n0 (and its root entry) replaced by Fam(family)'s node, which keeps the first
// `kept` of n0's animations, plus Fam(family)'s style, used by that node alone, and
// Fam(family)'s index entries. fade{kept..6} stay in use by the other 4095 nodes.
SceneContent l10_with(Fam family, std::size_t kept) {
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

// L24e-j: one over L10 by a slot that L10-L11 and L24a-d do not count, each 4095 x 8 + 9:
// text binding X (1 style + 6 animations + binding + primary FontRef); progress P and
// recent support R and announcement N (1 + 6 + binding + PresentationLayoutRef); image I
// (1 + 7 + VisualAsset); literal X with a fallback FontRef (1 + 6 + primary + fallback).
// Each Fam style has one user, so no row depends on whether a shared style's reference
// counts per definition or per use (doc:322, schema:690; advisor 433.15, 433.17).
TEST(SceneDocumentT1, L24e_L24j_ContentAndStyleBodyUses) {
    refused({{"L24e", l10_with(Fam::text_binding, 6)},
             {"L24f", l10_with(Fam::progress, 6)},
             {"L24g", l10_with(Fam::image, 7)},
             {"L24h", l10_with(Fam::recent_support, 6)},
             {"L24i", l10_with(Fam::announcement_v1, 6)},
             {"L24j", with(l10_with(Fam::text_literal, 6),
                           [](auto &c) {
                               std::get<TextStyle>(c.styles.back().body).fallback_font =
                                   SceneFontSelection{
                                       indexed(c, ref(Kind::font, "accent", "font-r1")), 0,
                                       FontSlant::upright, 400};
                           })}},
            F::too_many_references);
}

// L12-L13: 256 required features fit; 257 refuse (doc:323).
TEST(SceneDocumentT1, L12_L13_Features) {
    admissible({{"L12", features(256)}});
    refused({{"L13", features(257)}}, F::too_many_required_features);
}

// L14a-f and L15a-f: each identity field fits at 65536 bytes and refuses at 65537
// (doc:324, doc:445 SD25, val:165, val:167-168).
TEST(SceneDocumentT1, L14_L15_IdentityBytes) {
    const auto sized = [](std::size_t bytes) {
        const std::string big(bytes, 'i');
        const auto resource = [&](auto &c) {
            change_ref(c, std::get<ImageContent>(node0(c).content).asset,
                       [&](auto &r) { r.resource_id = big; });
        };
        const auto definition = [&](auto &c) {
            change_ref(c, std::get<ImageContent>(node0(c).content).asset,
                       [&](auto &r) { r.definition_id = big; });
        };
        return std::vector<SceneContent>{
            with(s(), [&](auto &c) { c.scene.bytes = big; }),
            with(s(), [&](auto &c) { c.revision.bytes = big; }),
            with(s(), [&](auto &c) { node0(c).id = c.roots[0] = NodeId{big}; }),
            with(s(), [&](auto &c) { c.styles[0].id = node0(c).style = StyleId{big}; }),
            with(fam(Fam::image), resource),
            with(fam(Fam::image), definition)};
    };
    admissible(lettered("L14", sized(65536)));
    refused(lettered("L15", sized(65537)), F::identity_too_long);
}

// L15g: the same bound on a media attachment resource (val:168).
TEST(SceneDocumentT1, L15g_MediaResourceBytes) {
    refused({{"L15g", with(s(),
                           [](auto &c) {
                               c.media_attachments = {
                                   ref(Kind::media_attachment, std::string(65537, 'm'), "r1")};
                               c.external_references = c.media_attachments;
                           })}},
            F::identity_too_long);
}

// L16a-b and L17a-c: labels fit at 65536 UTF-8 bytes; one byte more refuses, counted
// in bytes, not scalars (doc:325).
TEST(SceneDocumentT1, L16_L17_LabelBytes) {
    const std::string fits(65536, 'l');
    const std::string over(65537, 'l');
    std::string euros;
    for (int i = 0; i < 21846; ++i) {
        euros += "\xe2\x82\xac"; // 21846 scalars, 65538 bytes
    }
    admissible(lettered("L16", {with(s(), [&](auto &c) { c.label = fits; }),
                                with(s(), [&](auto &c) { node0(c).label = fits; })}));
    refused(lettered("L17", {with(s(), [&](auto &c) { c.label = over; }),
                             with(s(), [&](auto &c) { node0(c).label = over; }),
                             with(s(), [&](auto &c) { node0(c).label = euros; })}),
            F::label_too_long);
}

// L18-L19: one literal text fits at 1048576 bytes; 1048577 refuses (doc:326).
TEST(SceneDocumentT1, L18_L19_LiteralTextBytes) {
    const auto text = [](std::size_t bytes) {
        return with(fam(Fam::text_literal), [&](auto &c) { literal(c) = std::string(bytes, 't'); });
    };
    admissible({{"L18", text(1048576)}});
    refused({{"L19", text(1048577)}}, F::literal_text_too_long);
}

// L20-L21: a canonical spelling fits at 256 bytes; at 257 it refuses as too long, not
// as invalid grammar (doc:327).
TEST(SceneDocumentT1, L20_L21_GeometryBytes) {
    admissible(
        {{"L20", with(s(), [](auto &c) { node0(c).frame.x = dec("1" + std::string(255, '0')); })}});
    refused(
        {{"L21", with(s(), [](auto &c) { node0(c).frame.x = dec("1" + std::string(256, '0')); })}},
        F::geometry_too_long);
}

// L22-L23: the aggregate bound with one row well under and one clearly over it.
// 15 MiB of literal text leaves about 1 MiB for the few other owned bytes; 17 MiB of
// literal text alone exceeds 16777216 (doc:328, doc:343-345; advisor 433.11, N-6 = C).
TEST(SceneDocumentT1, L22_L23_AggregateBytes) {
    admissible({{"L22", mib_texts(15)}});
    refused({{"L23", mib_texts(17)}}, F::aggregate_too_large);
}
} // namespace

// ==== Tests stage T2 (advisor 433.10): phase 3, check order and SceneDrafts ====
// Row ids are those of sections 5-8 of the case table of record (t1-e40fcc69) and of
// case-table corrections 3, 4, 4b, 4c and 5 (folders t2-398032a8, t2-fix1-55bd995e,
// t2-fix2-60e08835, t2-fix3-550161bd). Validator rows reuse the T1 helpers. Each input has
// one fault, or a second reading in the same phase whose fault the contract's example names
// (P04, P08, P09: doc:425-426); E08 and the order rows of section 7 carry two faults in
// different phases or phase-3 groups and expect the earlier one (val:194-200). Draft rows
// make one call on a FakeSceneDraftRepository seeded with the state the row's setup leaves,
// and compare the whole result, the whole store and, for no-write rows, the write count.

namespace subathon::server {
void PrintTo(const SceneDraftRefusal &refusal, std::ostream *os) {
    *os << "draft fault " << static_cast<int>(refusal.fault);
}
void PrintTo(const SceneDraftAccepted &accepted, std::ostream *os) {
    const auto &d = accepted.draft;
    *os << "accepted " << d.scene.bytes << '/' << d.draft.bytes << " head " << d.head.bytes
        << (std::holds_alternative<KnownNoLive>(d.base) ? " known-no-live" : " base ")
        << (std::holds_alternative<PublicationId>(d.base) ? std::get<PublicationId>(d.base).bytes
                                                          : "")
        << (accepted.replayed ? " replayed" : "");
}
} // namespace subathon::server

namespace subathon::tests::scene {
void PrintTo(const SceneDraftStore &store, std::ostream *os) {
    for (const auto &[key, draft] : store.drafts) {
        *os << "draft " << key.first.bytes << '/' << key.second.bytes << " head "
            << draft.head.bytes << "; ";
    }
    for (const auto &[key, revision] : store.revisions) {
        *os << "revision " << key.first.bytes << '/' << key.second.bytes << " of "
            << revision.draft.bytes << " parent "
            << (revision.parent ? revision.parent->bytes : "none") << " label "
            << revision.content.label << "; ";
    }
}
} // namespace subathon::tests::scene

namespace {
std::vector<NodeId> &children(SceneContent &c, std::size_t node) {
    return std::get<GroupContent>(c.nodes[node].content).children;
}
// Adds node B, a shape on its own rectangle style, defined and never placed.
void add_orphan(SceneContent &c) {
    c.nodes.push_back(shape_node("B", "Bpaint"));
    c.styles.push_back(paint_style("Bpaint"));
}
void frame_x_100(SceneContent &c) { node0(c).frame.x = dec("1.00"); } // phase-2 grammar fault
void radius_20_1(SceneContent &c) { // half of S's 40 height is 20 (phase-3 relation)
    body0<RectangleStyle>(c).corner_radius = dec("20.1");
}
SceneContent c12() { // SD27 (doc:447), the C12 control
    return with(s(), [](auto &c) {
        const auto bindings = ref(Kind::element_bindings, "appearance", "binding-r1");
        c.nodes.push_back(group_node("G", {NodeId{"A"}}, "GroupBase"));
        c.styles.push_back(style("GroupBase", GroupStyle{}));
        c.roots = {NodeId{"G"}};
        node0(c).attachment = c.nodes[1].attachment = bindings;
        c.external_references = {bindings};
    });
}

// --- 5. Phase 3: identities, forest and local styles ---

// P01: F3 with A also listed in H's children, a second placement (doc:424 SD04, doc:56-58).
TEST(SceneDocumentT2, P01_ChildPlacedTwice) {
    refused({{"P01", with(f3(), [](auto &c) { children(c, 3).push_back(NodeId{"A"}); })}},
            F::duplicate_placement);
}

// P02: F3 with root B also a child of G, a second parent (doc:424, doc:56-58).
TEST(SceneDocumentT2, P02_RootAlsoChild) {
    refused({{"P02", with(f3(), [](auto &c) { children(c, 0).push_back(NodeId{"B"}); })}},
            F::duplicate_placement);
}

// P03: S with roots [A, A], the same node placed twice (val:269).
TEST(SceneDocumentT2, P03_RootPlacedTwice) {
    refused({{"P03", with(s(), [](auto &c) { c.roots.push_back(NodeId{"A"}); })}},
            F::duplicate_placement);
}

// P04: S with a second definition of A labelled "other"; neither replaces the other
// (doc:425 SD05, doc:48-49).
TEST(SceneDocumentT2, P04_DuplicateNodeId) {
    refused({{"P04", with(s(),
                          [](auto &c) {
                              c.nodes.push_back(shape_node("A"));
                              c.nodes.back().label = "other";
                          })}},
            F::duplicate_node_id);
}

// P05: F3 with H's children [C, Z] and no definition of Z (doc:425, doc:58).
TEST(SceneDocumentT2, P05_MissingChild) {
    refused({{"P05", with(f3(), [](auto &c) { children(c, 3).push_back(NodeId{"Z"}); })}},
            F::missing_node);
}

// P06: S with roots [A, Z], a dangling root (val:292).
TEST(SceneDocumentT2, P06_MissingRoot) {
    refused({{"P06", with(s(), [](auto &c) { c.roots.push_back(NodeId{"Z"}); })}}, F::missing_node);
}

// P07: S with node B defined and not placed; it is refused, not dropped (doc:425,
// doc:56-57).
TEST(SceneDocumentT2, P07_OrphanNode) { refused({{"P07", with(s(), add_orphan)}}, F::orphan_node); }

// P08: S whose only node is group G with children [G] and no roots: an empty root list
// cannot conceal the cycle (doc:426 SD06).
TEST(SceneDocumentT2, P08_SelfCycleWithoutRoots) {
    refused({{"P08", with(s(),
                          [](auto &c) {
                              c.roots.clear();
                              c.nodes = {group_node("G", {NodeId{"G"}})};
                              c.styles.push_back(style("grp", GroupStyle{}));
                          })}},
            F::containment_cycle);
}

// P09: S with roots [A] and groups G -> H -> G, neither a root: a cycle, not two
// orphans (doc:426).
TEST(SceneDocumentT2, P09_TwoNodeCycle) {
    refused({{"P09", with(s(),
                          [](auto &c) {
                              c.nodes.push_back(group_node("G", {NodeId{"H"}}));
                              c.nodes.push_back(group_node("H", {NodeId{"G"}}));
                              c.styles.push_back(style("grp", GroupStyle{}));
                          })}},
            F::containment_cycle);
}

// P10 (compile time): only the group content owns a child list, so a non-group with
// children is not representable (doc:58, doc:426, val:269).
template <class Content>
concept has_children = requires(Content content) { content.children; };
static_assert(has_children<GroupContent>);
static_assert(!has_children<ShapeContent> && !has_children<TimerContent> &&
              !has_children<TextContent> && !has_children<ProgressContent> &&
              !has_children<ImageContent> && !has_children<RecentSupportContent> &&
              !has_children<AnnouncementContent>);

// Y01: S with A's style reference b"missing" (doc:91-92).
TEST(SceneDocumentT2, Y01_MissingStyle) {
    refused({{"Y01", with(s(), [](auto &c) { node0(c).style = StyleId{"missing"}; })}},
            F::missing_style);
}

// Y02 (correction 4): S with a second RectangleStyle b"paint" of opacity "0.5", which A
// fits as well, so the duplicate identity is the only fault (doc:48-49; 433.21).
TEST(SceneDocumentT2, Y02_DuplicateStyleId) {
    refused({{"Y02", with(s(),
                          [](auto &c) {
                              c.styles.push_back(paint_style());
                              c.styles.back().opacity = dec("0.5");
                          })}},
            F::duplicate_style_id);
}

// Y03a-h: each family on a style of another role. The index keeps exactly the
// references still in use, so the role is the only fault (doc:91-92, doc:404-412, val:95).
TEST(SceneDocumentT2, Y03_IncompatibleStyle) {
    refused(lettered("Y03",
                     {with(fam(Fam::timer),
                           [](auto &c) {
                               c.styles[0].body =
                                   VisualStyle{SceneFit::aspect_fit, dec("0.5"), dec("0.5")};
                               c.external_references = {timer_binding(c)};
                           }),
                      with(fam(Fam::text_literal),
                           [](auto &c) {
                               c.styles[0].body = GroupStyle{};
                               c.external_references.clear();
                           }),
                      with(fam(Fam::progress),
                           [](auto &c) {
                               c.styles[0].body =
                                   RecentSupportStyle{body0<ProgressStyle>(c).layout};
                           }),
                      with(fam(Fam::image),
                           [](auto &c) {
                               c.styles[0].body = text_base();
                               c.external_references.push_back(body_font().font);
                           }),
                      with(fam(Fam::rectangle), [](auto &c) { c.styles[0].body = GroupStyle{}; }),
                      with(fam(Fam::group),
                           [](auto &c) {
                               c.styles[0].body =
                                   RectangleStyle{Rgba{0, 0, 0, 255}, std::nullopt, dec("0")};
                           }),
                      with(fam(Fam::recent_support),
                           [](auto &c) {
                               c.styles[0].body =
                                   ProgressStyle{body0<RecentSupportStyle>(c).layout};
                           }),
                      with(fam(Fam::announcement_v1),
                           [](auto &c) {
                               c.styles[0].body = ProgressStyle{body0<AnnouncementStyle>(c).layout};
                           })}),
            F::incompatible_style);
}

// --- 6. Phase 3: external typed index and cross-field relations ---

// E01: Fam(timer) whose index lacks the timer binding, a missing entry (schema:690).
TEST(SceneDocumentT2, E01_IndexMissingEntry) {
    refused({{"E01",
              with(fam(Fam::timer), [](auto &c) { c.external_references = {body_font().font}; })}},
            F::reference_index_mismatch);
}

// E02: S whose index lists an unused Package reference, an extra entry (schema:690).
TEST(SceneDocumentT2, E02_IndexExtraEntry) {
    refused({{"E02", with(s(),
                          [](auto &c) {
                              c.external_references.push_back(ref(Kind::package, "pkg", "pkg-r1"));
                          })}},
            F::reference_index_mismatch);
}

// E03: Fam(timer) whose index lists the timer binding twice; entries are distinct
// (schema:689-690).
TEST(SceneDocumentT2, E03_IndexRepeatedEntry) {
    refused({{"E03", with(fam(Fam::timer),
                          [](auto &c) { c.external_references.push_back(timer_binding(c)); })}},
            F::reference_index_mismatch);
}

// E04: Fam(announcement) with a v2 event binding whose index entry says milestone; the
// declaration carries the same exact reference, content kind included (doc:235-237).
TEST(SceneDocumentT2, E04_IndexContentKindDiffers) {
    refused({{"E04", with(fam(Fam::announcement_v1),
                          [](auto &c) {
                              change_ref(c, announcement_binding(c), [](auto &r) {
                                  r.version = scene_announcement_binding_v2_version;
                                  r.content_kind = AnnouncementContentKind::event;
                              });
                              c.external_references[0].content_kind =
                                  AnnouncementContentKind::milestone;
                          })}},
            F::reference_index_mismatch);
}

// E05: C12 whose index entry differs only in kind (Condition); the kind is part of the
// reference (doc:198, doc:37-38).
TEST(SceneDocumentT2, E05_IndexKindDiffers) {
    refused(
        {{"E05", with(c12(), [](auto &c) { c.external_references[0].kind = Kind::condition; })}},
        F::reference_index_mismatch);
}

// E06: Fam(text literal) whose index lacks the style's primary FontRef: style uses are
// indexed too (schema:690, "elsewhere in SceneContent").
TEST(SceneDocumentT2, E06_IndexMissingStyleFont) {
    refused({{"E06", with(fam(Fam::text_literal), [](auto &c) { c.external_references.clear(); })}},
            F::reference_index_mismatch);
}

// E07: S with one media attachment that the index lacks (schema:690, "including
// mediaAttachments").
TEST(SceneDocumentT2, E07_IndexMissingMediaAttachment) {
    refused({{"E07", with(s(),
                          [](auto &c) {
                              c.media_attachments = {ref(Kind::media_attachment, "m0", "r1")};
                          })}},
            F::reference_index_mismatch);
}

// E08a-b (correction 3, advisor 433.17 (d)(i)): a malformed entry present only in the
// index gets its phase-2 form fault before the extra entry's phase-3 index fault
// (header l.334-337, val:194-199): an empty resource, then a Package entry with the 010
// version.
TEST(SceneDocumentT2, E08_MalformedIndexOnlyEntry) {
    refused({{"E08a", with(s(),
                           [](auto &c) {
                               c.external_references.push_back(ref(Kind::package, "", "pkg-r1"));
                           })}},
            F::empty_identity);
    refused({{"E08b", with(s(),
                           [](auto &c) {
                               auto entry = ref(Kind::package, "pkg", "pkg-r1");
                               entry.version = scene_bindings_version;
                               c.external_references.push_back(entry);
                           })}},
            F::unknown_reference_version);
}

// E09a-b (correction 5, V433T2-2): Fam(timer) whose index entry for the timer binding differs
// from its use only in the resource, then only in the definition: an extra entry and a
// missing use (doc:193-198, schema:690).
TEST(SceneDocumentT2, E09_IndexIdentityDiffers) {
    refused(
        lettered(
            "E09",
            {with(fam(Fam::timer), [](auto &c) { c.external_references[0].resource_id = "other"; }),
             with(fam(Fam::timer),
                  [](auto &c) { c.external_references[0].definition_id = "binding-r2"; })}),
        F::reference_index_mismatch);
}

// Z01: S with radius "20.1" on a 100x40 frame, one step over half; never clamped
// (doc:149-150, val:103).
TEST(SceneDocumentT2, Z01_RadiusAboveHalfExtent) {
    refused({{"Z01", with(s(), radius_20_1)}}, F::corner_radius_too_large);
}

// Z02: radius "20" fits A (100x40) but not root B (100x30) on the same style: the bound
// holds for every node using it (doc:150).
TEST(SceneDocumentT2, Z02_RadiusCheckedForEveryUser) {
    refused({{"Z02", with(s(),
                          [](auto &c) {
                              body0<RectangleStyle>(c).corner_radius = dec("20");
                              c.nodes.push_back(shape_node("B"));
                              c.nodes.back().frame.height = dec("30");
                              c.roots.push_back(NodeId{"B"});
                          })}},
            F::corner_radius_too_large);
}

// --- 7. Check order (val:187-207); O03 is L05 (T1), O08 is a stated limit ---

// O01: the model version is selected before anything else is checked (val:194).
TEST(SceneDocumentT2, O01_VersionBeforeGrammar) {
    refused({{"O01", with(s(),
                          [](auto &c) {
                              c.model_version = "subathon.scene-document.v2";
                              frame_x_100(c);
                          })}},
            F::unknown_model_version);
}

// O02: phase-2 grammar before the phase-3 forest (val:194-200).
TEST(SceneDocumentT2, O02_GrammarBeforeForest) {
    refused({{"O02", with(s(),
                          [](auto &c) {
                              frame_x_100(c);
                              add_orphan(c);
                          })}},
            F::invalid_geometry);
}

// O04: phase-2 typed shape (a Font in the image slot, index following) before the
// forest (val:194-195, val:270).
TEST(SceneDocumentT2, O04_TypedShapeBeforeForest) {
    refused({{"O04", with(fam(Fam::image),
                          [](auto &c) {
                              change_ref(c, std::get<ImageContent>(node0(c).content).asset,
                                         to_kind(Kind::font));
                              add_orphan(c);
                          })}},
            F::wrong_reference_kind);
}

// O05: local forest before the external typed index (val:199).
TEST(SceneDocumentT2, O05_ForestBeforeIndex) {
    refused({{"O05", with(fam(Fam::timer),
                          [](auto &c) {
                              add_orphan(c);
                              c.external_references = {body_font().font};
                          })}},
            F::orphan_node);
}

// O06: Fam(timer) plus S's rectangle A as a second root: the index lacks the timer
// binding and A's radius is "20.1"; index before cross-field (val:199-200).
TEST(SceneDocumentT2, O06_IndexBeforeCrossField) {
    refused({{"O06", with(fam(Fam::timer),
                          [](auto &c) {
                              c.nodes.push_back(shape_node("A"));
                              c.roots.push_back(NodeId{"A"});
                              c.styles.push_back(paint_style());
                              c.styles.back().body =
                                  RectangleStyle{Rgba{0, 0, 0, 255}, std::nullopt, dec("20.1")};
                              c.external_references = {body_font().font};
                          })}},
            F::reference_index_mismatch);
}

// O07: local forest before cross-field relations (val:199-200).
TEST(SceneDocumentT2, O07_ForestBeforeCrossField) {
    refused({{"O07", with(s(),
                          [](auto &c) {
                              add_orphan(c);
                              radius_20_1(c);
                          })}},
            F::orphan_node);
}

// --- 8. Drafts: SceneDrafts over the fake repository (refusal order 433.11 N-5) ---

using DF = SceneDraftFault;

// S@revision in another scene if asked; the label tells revision contents apart.
SceneContent at(const char *scene, const char *revision, const char *label = "") {
    return with(s(), [&](auto &c) {
        c.scene = SceneId{scene};
        c.revision = SceneRevisionId{revision};
        c.label = label;
    });
}
SceneDraftRecord draft_record(const char *scene, const char *draft, const char *head,
                              SceneDraftBase base = KnownNoLive{}) {
    return {SceneId{scene}, DraftId{draft}, SceneRevisionId{head}, std::move(base)};
}
// A stored revision of `draft`; parent is the head its edit expected, none for a create.
SceneRevisionRecord revision_record(SceneContent content, const char *draft,
                                    const char *parent = nullptr) {
    return {std::move(content), DraftId{draft},
            parent ? std::optional{SceneRevisionId{parent}} : std::nullopt};
}
CreateSceneDraft create(const char *scene, const char *draft, SceneDraftBase base,
                        SceneContent content) {
    return {SceneId{scene}, DraftId{draft}, std::move(base), std::move(content)};
}
EditSceneDraft edit(const char *scene, const char *draft, const char *expected,
                    SceneContent content) {
    return {SceneId{scene}, DraftId{draft}, SceneRevisionId{expected}, std::move(content)};
}
SceneDraftResult accepted(SceneDraftRecord draft, bool replayed = false) {
    return SceneDraftAccepted{std::move(draft), replayed};
}
SceneDraftResult refusal(SceneDraftFault fault) { return SceneDraftRefusal{fault}; }

// The store a create of draft D with `content` leaves behind (row D01): the draft at
// head content.revision on `base`, and that revision with no parent.
SceneDraftStore created(const SceneContent &content, SceneDraftBase base = KnownNoLive{}) {
    SceneDraftStore store;
    store.put(revision_record(content, "D"));
    store.put(SceneDraftRecord{content.scene, DraftId{"D"}, content.revision, std::move(base)});
    return store;
}
SceneDraftStore d01(SceneDraftBase base = KnownNoLive{}) {
    return created(at("S", "r1"), std::move(base));
}
SceneDraftStore d_at_r2() { // D01, then the edit r1 -> r2 (row D10)
    auto store = d01();
    store.put(revision_record(at("S", "r2", "two"), "D", "r1"));
    store.put(draft_record("S", "D", "r2"));
    return store;
}
SceneDraftStore d_at_r3() { // D01, then edits r1 -> r2 -> r3; the three contents differ
    auto store = d_at_r2();
    store.put(revision_record(at("S", "r3", "three"), "D", "r2"));
    store.put(draft_record("S", "D", "r3"));
    return store;
}
SceneDraftStore plus(SceneDraftStore store, const SceneRevisionRecord &revision,
                     const SceneDraftRecord &draft) {
    store.put(revision);
    store.put(draft);
    return store;
}
SceneDraftStore d11_store() { // D01 on base p1, then the edit r1 -> r2 (row D11)
    const SceneDraftBase p1 = PublicationId{"p1"};
    return plus(d01(p1), revision_record(at("S", "r2", "two"), "D", "r1"),
                draft_record("S", "D", "r2", p1));
}

SceneDraftResult run(SceneDrafts &drafts, const CreateSceneDraft &request) {
    return drafts.create(request);
}
SceneDraftResult run(SceneDrafts &drafts, const EditSceneDraft &request) {
    return drafts.edit(request);
}
// One call on a repository holding `before`: the whole result, then the whole store.
// Returns the primitive writes the call made.
template <class Request>
std::size_t expect_call(const SceneDraftStore &before, const Request &request,
                        const SceneDraftResult &result, const SceneDraftStore &after,
                        const SceneDraftBase &live = KnownNoLive{}) {
    FakeSceneDraftRepository repo;
    repo.committed = before;
    repo.live = live;
    SceneDrafts drafts(repo);
    EXPECT_EQ(run(drafts, request), result);
    EXPECT_EQ(repo.committed, after);
    return repo.writes;
}
// A refusal writes nothing (l.116-117): the store is unchanged and no primitive write is
// made (correction 5, V433T2-4).
template <class Request>
void expect_refusal(const SceneDraftStore &before, const Request &request,
                    const SceneDraftResult &result) {
    EXPECT_EQ(expect_call(before, request, result, before), 0U);
}
// A replay makes no new write (l.93-94, l.127-128): observed exactly as for a refusal.
template <class Request>
void expect_replay(const SceneDraftStore &before, const Request &request,
                   const SceneDraftResult &result) {
    expect_refusal(before, request, result);
}

// D01: create on an empty store: draft D at head r1 on explicit known-no-live, r1 stored
// with no parent, replayed false (doc:254-256). D24: the store holds drafts and
// revisions only and equals exactly that, so no live or publication state changes
// (doc:256-257).
TEST(SceneDocumentT2, D01_CreateOnKnownNoLive) {
    expect_call({}, create("S", "D", KnownNoLive{}, at("S", "r1")),
                accepted(draft_record("S", "D", "r1")), d01());
}

// D02: a create on p1 while p1 is live records that base (doc:254-255; 433.11 N-10; #445).
TEST(SceneDocumentT2, D02_CreateRecordsLiveBase) {
    expect_call({}, create("S", "D", PublicationId{"p1"}, at("S", "r1")),
                accepted(draft_record("S", "D", "r1", PublicationId{"p1"})),
                d01(PublicationId{"p1"}), PublicationId{"p1"});
}

// D03 (compile time): the base is known-no-live or a PublicationId; no "unknown"
// alternative exists (doc:256).
static_assert(std::variant_size_v<SceneDraftBase> == 2);
static_assert(std::is_same_v<std::variant_alternative_t<0, SceneDraftBase>, KnownNoLive> &&
              std::is_same_v<std::variant_alternative_t<1, SceneDraftBase>, PublicationId>);

// D04: invalid typed content (S plus orphan B) is refused and not stored (val:79-82).
TEST(SceneDocumentT2, D04_InvalidContentNotStored) {
    expect_refusal({}, create("S", "D", KnownNoLive{}, with(at("S", "r1"), add_orphan)),
                   SceneContentRefusal{F::orphan_node});
}

// D05: a create for scene T with content of scene S (doc:30, doc:33).
TEST(SceneDocumentT2, D05_CreateSceneMismatch) {
    expect_refusal({}, create("T", "D", KnownNoLive{}, at("S", "r1")), refusal(DF::scene_mismatch));
}

// D06: a second create of D with the unused revision r2: D stays at r1 (doc:33, doc:20-21).
TEST(SceneDocumentT2, D06_CreateExistingDraft) {
    expect_refusal(d01(), create("S", "D", KnownNoLive{}, at("S", "r2")),
                   refusal(DF::draft_exists));
}

// D07: draft D of scene T is independent of draft D of scene S (doc:33, doc:37, doc:30).
TEST(SceneDocumentT2, D07_SameDraftIdInOtherScene) {
    expect_call(d01(), create("T", "D", KnownNoLive{}, at("T", "r1")),
                accepted(draft_record("T", "D", "r1")),
                plus(d01(), revision_record(at("T", "r1"), "D"), draft_record("T", "D", "r1")));
}

// D08: a new draft E with r1's id and other content (doc:38 SD19).
TEST(SceneDocumentT2, D08_CreateReusesRevisionIdOtherContent) {
    expect_refusal(d01(), create("S", "E", KnownNoLive{}, at("S", "r1", "other")),
                   refusal(DF::revision_id_reused));
}

// D09: the same with equal content: a first head is fresh (433.11 N-9), and draft E does
// not exist, so no committed create of E can replay (N-3; correction 4).
TEST(SceneDocumentT2, D09_CreateReusesRevisionIdEqualContent) {
    expect_refusal(d01(), create("S", "E", KnownNoLive{}, at("S", "r1")),
                   refusal(DF::revision_id_reused));
}

// D10: an edit moves D to the fresh r2, stored with parent r1; r1 and the base are
// unchanged (doc:257-259, doc:268, doc:440 SD20). D24 as in D01.
TEST(SceneDocumentT2, D10_EditMovesHead) {
    expect_call(d01(), edit("S", "D", "r1", at("S", "r2", "two")),
                accepted(draft_record("S", "D", "r2")), d_at_r2());
}

// D11: an edit keeps the live base p1; edits never rebase (doc:254-257, doc:271-272).
TEST(SceneDocumentT2, D11_EditKeepsBase) {
    const SceneDraftBase p1 = PublicationId{"p1"};
    expect_call(d01(p1), edit("S", "D", "r1", at("S", "r2", "two")),
                accepted(draft_record("S", "D", "r2", p1)),
                plus(d01(p1), revision_record(at("S", "r2", "two"), "D", "r1"),
                     draft_record("S", "D", "r2", p1)));
}

// D12: D at r3, an edit expecting r2 with the fresh r4: no overwrite of the newer head
// (doc:268-271, doc:441 SD21).
TEST(SceneDocumentT2, D12_StaleHead) {
    expect_refusal(d_at_r3(), edit("S", "D", "r2", at("S", "r4", "four")), refusal(DF::stale_head));
}

// D13: an edit of a draft that does not exist (doc:268).
TEST(SceneDocumentT2, D13_EditMissingDraft) {
    expect_refusal({}, edit("S", "D", "r1", at("S", "r2", "two")), refusal(DF::draft_not_found));
}

// D14: undo to r1's content is a fresh revision r4 with parent r3 (doc:257-259, doc:443
// SD23, val:151).
TEST(SceneDocumentT2, D14_UndoIsFreshRevision) {
    expect_call(
        d_at_r3(), edit("S", "D", "r3", at("S", "r4")), accepted(draft_record("S", "D", "r4")),
        plus(d_at_r3(), revision_record(at("S", "r4"), "D", "r3"), draft_record("S", "D", "r4")));
}

// D15 (also N5c): restoring r1's content under its own id r1; r1 has no parent, so no
// replay (doc:258-259).
TEST(SceneDocumentT2, D15_UndoReusesRevisionId) {
    expect_refusal(d_at_r3(), edit("S", "D", "r3", at("S", "r1")), refusal(DF::revision_id_reused));
}

// D16: changed content under the current head's id r1 (doc:38, doc:439 SD19).
TEST(SceneDocumentT2, D16_EditReusesHeadId) {
    expect_refusal(d01(), edit("S", "D", "r1", at("S", "r1", "changed")),
                   refusal(DF::revision_id_reused));
}

// D17: with S/D at r2 and draft T/D at T@r1, an edit of T/D to T@r2 is accepted, though
// T@r1 and T@r2 repeat the bytes of S's r1 and r2 (seed per correction 4, T433T2-5): the
// revision namespace is per scene (doc:30, doc:37).
TEST(SceneDocumentT2, D17_RevisionIdsPerScene) {
    const auto before =
        plus(d_at_r2(), revision_record(at("T", "r1"), "D"), draft_record("T", "D", "r1"));
    expect_call(before, edit("T", "D", "r1", at("T", "r2", "two")),
                accepted(draft_record("T", "D", "r2")),
                plus(before, revision_record(at("T", "r2", "two"), "D", "r1"),
                     draft_record("T", "D", "r2")));
}

// D18: drafts D (r1) and E (r2) in S; an edit of D leaves E as it is (doc:33).
TEST(SceneDocumentT2, D18_DraftsAreSeparate) {
    const auto before =
        plus(d01(), revision_record(at("S", "r2", "two"), "E"), draft_record("S", "E", "r2"));
    expect_call(before, edit("S", "D", "r1", at("S", "r3", "three")),
                accepted(draft_record("S", "D", "r3")),
                plus(before, revision_record(at("S", "r3", "three"), "D", "r1"),
                     draft_record("S", "D", "r3")));
}

// D19: an edit of S/D with content of scene T (doc:30).
TEST(SceneDocumentT2, D19_EditSceneMismatch) {
    expect_refusal(d01(), edit("S", "D", "r1", at("T", "r2", "two")), refusal(DF::scene_mismatch));
}

// D20a-b: content checks precede operation checks: a stale edit and a create of an
// existing draft, each with frame x "1.00" (val:194-207).
TEST(SceneDocumentT2, D20_ContentBeforeOperation) {
    const SceneDraftResult invalid = SceneContentRefusal{F::invalid_geometry};
    {
        SCOPED_TRACE("D20a");
        expect_refusal(d_at_r3(), edit("S", "D", "r2", with(at("S", "r4", "four"), frame_x_100)),
                       invalid);
    }
    {
        SCOPED_TRACE("D20b");
        expect_refusal(d01(), create("S", "D", KnownNoLive{}, with(at("S", "r2"), frame_x_100)),
                       invalid);
    }
}

// D21: C05's NUL and high-byte ids and C07's labels and literal are stored byte for byte:
// no normalization, no C-string cut (doc:432 SD12, doc:434 SD14, wp:134-136).
TEST(SceneDocumentT2, D21_StoredBytesExact) {
    const auto content = with(fam(Fam::text_literal), [](auto &c) {
        c.label = "\xc3\xa9";
        literal(c) = "<b>&";
        node0(c).label = "e\xcc\x81";
        c.styles.push_back(paint_style());
        for (auto id : {std::string("\x00\x80\xff", 3), std::string(1, '\0')}) {
            c.nodes.push_back(shape_node(id));
            c.roots.push_back(NodeId{id});
        }
    });
    expect_call({}, create("S", "D", KnownNoLive{}, content),
                accepted(draft_record("S", "D", "r1")), created(content));
}

// D22 (correction 5, V433T2-3): F3 with G's children [H, A] is stored in input order, roots
// [G, B] and children [H, A]; nothing is sorted by id (doc:61-65, doc:423).
TEST(SceneDocumentT2, D22_StoredOrderKept) {
    const auto content = with(f3(), [](auto &c) { children(c, 0) = {NodeId{"H"}, NodeId{"A"}}; });
    expect_call({}, create("S", "D", KnownNoLive{}, content),
                accepted(draft_record("S", "D", "r1")), created(content));
}

// D23: a draft keeps an unresolved VisualAsset (C10), an unknown feature (C11) and a
// legacy announcement v1 binding (C13) (doc:209-211, doc:227-228, doc:242-243).
TEST(SceneDocumentT2, D23_DraftKeepsUnresolvedItems) {
    const auto content = with(fam(Fam::image), [](auto &c) {
        const auto announcement = fam(Fam::announcement_v1);
        c.nodes.push_back(announcement.nodes[0]);
        c.styles.push_back(announcement.styles[0]);
        for (const auto &entry : announcement.external_references) {
            c.external_references.push_back(entry);
        }
        c.roots = {NodeId{"I"}, NodeId{"N"}};
        c.required_features.push_back("example.spark.v1");
    });
    expect_call({}, create("S", "D", KnownNoLive{}, content),
                accepted(draft_record("S", "D", "r1")), created(content));
}

// U (correction 5, sweep V433T2-3): roots [B, A, G], G's children [E, D, F] and A's
// animations [b, a, c] are out of order by NodeId, by label (m, z, a) and by reference, in
// both directions, so any sort changes them (doc:61-65, doc:68).
SceneContent unsorted(const char *revision) {
    return with(at("S", revision), [](auto &c) {
        c.nodes = {shape_node("B"),
                   shape_node("A"),
                   group_node("G", {NodeId{"E"}, NodeId{"D"}, NodeId{"F"}}),
                   shape_node("E"),
                   shape_node("D"),
                   shape_node("F")};
        c.styles.push_back(style("grp", GroupStyle{}));
        c.roots = {NodeId{"B"}, NodeId{"A"}, NodeId{"G"}};
        for (std::size_t i = 0; i < c.nodes.size(); ++i) {
            c.nodes[i].label = std::string(1, "mzamza"[i]);
        }
        for (const std::string name : {"b", "a", "c"}) {
            c.nodes[1].animations.push_back(indexed(c, ref(Kind::animation, name, name + "-r1")));
        }
    });
}

// D25a-b (correction 5, sweep V433T2-3): a create and an edit store U's lists as given.
TEST(SceneDocumentT2, D25_StoredOrderKeptByCreateAndEdit) {
    {
        SCOPED_TRACE("D25a");
        expect_call({}, create("S", "D", KnownNoLive{}, unsorted("r1")),
                    accepted(draft_record("S", "D", "r1")), created(unsorted("r1")));
    }
    {
        SCOPED_TRACE("D25b");
        expect_call(
            d01(), edit("S", "D", "r1", unsorted("r2")), accepted(draft_record("S", "D", "r2")),
            plus(d01(), revision_record(unsorted("r2"), "D", "r1"), draft_record("S", "D", "r2")));
    }
}

// D26a-h (correction 5, V433T2-5 and its sweep): one fault of each ordered validation unit
// (version, forest, index, cross-field) reaches a create of E and an edit of D on D01, each to
// an otherwise accepted S@r2 (l.124-125; scene_document.hpp l.334-338). D26d is V433T2-5's.
TEST(SceneDocumentT2, D26_EachValidationUnitOnBothOperations) {
    const std::pair<void (*)(SceneContent &), F> units[] = {
        {[](SceneContent &c) { c.model_version = "subathon.scene-document.v2"; },
         F::unknown_model_version},
        {add_orphan, F::orphan_node},
        {[](SceneContent &c) {
             c.external_references.push_back(ref(Kind::package, "pkg", "pkg-r1"));
         },
         F::reference_index_mismatch},
        {radius_20_1, F::corner_radius_too_large}};
    char label = 'a';
    for (const auto &[change, fault] : units) {
        const auto content = with(at("S", "r2", "two"), change);
        const SceneDraftResult invalid = SceneContentRefusal{fault};
        {
            SCOPED_TRACE(std::string("D26") + label++);
            expect_refusal(d01(), create("S", "E", KnownNoLive{}, content), invalid);
        }
        {
            SCOPED_TRACE(std::string("D26") + label++);
            expect_refusal(d01(), edit("S", "D", "r1", content), invalid);
        }
    }
}

// N3a: the same create again replays its outcome before draft_exists and writes nothing
// (doc:276-278; 433.11 N-3, N-5).
TEST(SceneDocumentT2, N3a_CreateReplay) {
    expect_replay(d01(), create("S", "D", KnownNoLive{}, at("S", "r1")),
                  accepted(draft_record("S", "D", "r1"), true));
}

// N3b: D at r3; the r1 -> r2 edit again replays its outcome (head r2) before stale_head;
// the head stays r3 (doc:277-278; 433.11 N-3, N-5).
TEST(SceneDocumentT2, N3b_EditReplay) {
    expect_replay(d_at_r3(), edit("S", "D", "r1", at("S", "r2", "two")),
                  accepted(draft_record("S", "D", "r2"), true));
}

// N3c: D at r2; the r1 -> r2 edit with different content is no replay, and stale_head
// comes before revision_id_reused (433.11 N-3, N-5).
TEST(SceneDocumentT2, N3c_ChangedContentIsNoReplay) {
    expect_refusal(d_at_r2(), edit("S", "D", "r1", at("S", "r2", "other")),
                   refusal(DF::stale_head));
}

// N3d: D01's create with base p1 differs from the original, so no replay (doc:33; N-3).
TEST(SceneDocumentT2, N3d_OtherBaseIsNoReplay) {
    expect_refusal(d01(), create("S", "D", PublicationId{"p1"}, at("S", "r1")),
                   refusal(DF::draft_exists));
}

// N4a-f: a known failure before commit (at either write or at the commit) throws
// SceneDraftStorageError and leaves the store unchanged; each request would otherwise be
// accepted (433.11 N-4; scene_drafts.hpp l.50-53).
TEST(SceneDocumentT2, N4_StorageFailureWritesNothing) {
    char label = 'a';
    for (const auto step : {FailAt::insert_revision, FailAt::put_draft, FailAt::commit}) {
        for (const bool is_create : {true, false}) {
            SCOPED_TRACE(std::string("N4") + label++);
            FakeSceneDraftRepository repo;
            repo.committed = d01();
            repo.fail = step;
            SceneDrafts drafts(repo);
            if (is_create) {
                EXPECT_THROW(static_cast<void>(drafts.create(
                                 create("S", "E", KnownNoLive{}, at("S", "r2", "two")))),
                             SceneDraftStorageError);
            } else {
                EXPECT_THROW(
                    static_cast<void>(drafts.edit(edit("S", "D", "r1", at("S", "r2", "two")))),
                    SceneDraftStorageError);
            }
            EXPECT_EQ(repo.committed, d01());
        }
    }
}

// N5a: D at r3; an edit expecting r2 with id r1 and r1's content: stale_head before
// revision_id_reused, and r1 has no parent, so no replay (433.11 N-5).
TEST(SceneDocumentT2, N5a_StaleBeforeReused) {
    expect_refusal(d_at_r3(), edit("S", "D", "r2", at("S", "r1")), refusal(DF::stale_head));
}

// N5b: a create of D with r1's id and other content: draft_exists before
// revision_id_reused (433.11 N-5).
TEST(SceneDocumentT2, N5b_DraftExistsBeforeReused) {
    expect_refusal(d01(), create("S", "D", KnownNoLive{}, at("S", "r1", "other")),
                   refusal(DF::draft_exists));
}

// N5d: an edit of S/D on an empty store with content of scene T: scene_mismatch before
// draft_not_found (433.11 N-5).
TEST(SceneDocumentT2, N5d_SceneMismatchBeforeNotFound) {
    expect_refusal({}, edit("S", "D", "r1", at("T", "r2", "two")), refusal(DF::scene_mismatch));
}

// Q1-Q7 (correction 4, advisor 433.21): replay legs and N-5 steps that no earlier row
// decides (scene_drafts.hpp l.126-134).

// Q1: D01 plus E at S@r2; D01's create made for E: r1 belongs to D, so no replay, and
// draft_exists (l.128-132).
TEST(SceneDocumentT2, Q1_ReplayNeedsSameDraftCreate) {
    expect_refusal(
        plus(d01(), revision_record(at("S", "r2", "two"), "E"), draft_record("S", "E", "r2")),
        create("S", "E", KnownNoLive{}, at("S", "r1")), refusal(DF::draft_exists));
}

// Q2: D at r2 plus E at S@r9; D's r1 -> r2 edit made for E: r2 belongs to D, so no
// replay, and E's head r9 is not r1 (l.128-133).
TEST(SceneDocumentT2, Q2_ReplayNeedsSameDraftEdit) {
    expect_refusal(
        plus(d_at_r2(), revision_record(at("S", "r9", "nine"), "E"), draft_record("S", "E", "r9")),
        edit("S", "E", "r1", at("S", "r2", "two")), refusal(DF::stale_head));
}

// Q3: D at r2; a create with r2's content: r2 has parent r1, so no create replay
// (l.129-130), and draft_exists.
TEST(SceneDocumentT2, Q3_CreateReplayNeedsNoParent) {
    expect_refusal(d_at_r2(), create("S", "D", KnownNoLive{}, at("S", "r2", "two")),
                   refusal(DF::draft_exists));
}

// Q4: D01's create sent for scene T: scene_mismatch before a replay in the content's
// scene (l.126-127).
TEST(SceneDocumentT2, Q4_SceneMismatchBeforeCreateReplay) {
    expect_refusal(d01(), create("T", "D", KnownNoLive{}, at("S", "r1")),
                   refusal(DF::scene_mismatch));
}

// Q5: D at r2; its r1 -> r2 edit sent for scene T: scene_mismatch before a replay in the
// content's scene (l.126-127).
TEST(SceneDocumentT2, Q5_SceneMismatchBeforeEditReplay) {
    expect_refusal(d_at_r2(), edit("T", "D", "r1", at("S", "r2", "two")),
                   refusal(DF::scene_mismatch));
}

// Q6: D01 plus T/D at T@r1; a create of T/D with content of S: scene_mismatch before
// draft_exists (l.126, l.132).
TEST(SceneDocumentT2, Q6_SceneMismatchBeforeDraftExists) {
    expect_refusal(plus(d01(), revision_record(at("T", "r1"), "D"), draft_record("T", "D", "r1")),
                   create("T", "D", KnownNoLive{}, at("S", "r2", "two")),
                   refusal(DF::scene_mismatch));
}

// Q7: D01; an edit of the missing E with D's id r1: draft_not_found before
// revision_id_reused (l.132, l.134).
TEST(SceneDocumentT2, Q7_NotFoundBeforeReused) {
    expect_refusal(d01(), edit("S", "E", "r1", at("S", "r1", "other")),
                   refusal(DF::draft_not_found));
}

// Q8-Q13 (correction 4b, advisor 433.22; sweep candidates c1, c2, c4-c7): validation
// precedes every operation refusal (l.101-102, l.124-125), and scene_mismatch precedes
// stale_head and revision_id_reused found under the request scene (l.126, l.133-134).

// Q8 (c1): a create for scene T with invalid content of S: validation before
// scene_mismatch.
TEST(SceneDocumentT2, Q8_ValidationBeforeCreateMismatch) {
    expect_refusal({}, create("T", "D", KnownNoLive{}, with(at("S", "r1"), frame_x_100)),
                   SceneContentRefusal{F::invalid_geometry});
}

// Q9 (c2): an edit of the missing T/D with invalid content of S: validation before
// scene_mismatch and draft_not_found.
TEST(SceneDocumentT2, Q9_ValidationBeforeEditMismatchAndNotFound) {
    expect_refusal({}, edit("T", "D", "r1", with(at("S", "r2", "two"), frame_x_100)),
                   SceneContentRefusal{F::invalid_geometry});
}

// Q10 (c4): D01; a create of E with D's id r1 and invalid content: validation before
// revision_id_reused.
TEST(SceneDocumentT2, Q10_ValidationBeforeCreateReused) {
    expect_refusal(d01(),
                   create("S", "E", KnownNoLive{}, with(at("S", "r1", "other"), frame_x_100)),
                   SceneContentRefusal{F::invalid_geometry});
}

// Q11 (c5): D01; an edit of D with its own head id r1 and invalid content: validation
// before revision_id_reused.
TEST(SceneDocumentT2, Q11_ValidationBeforeEditReused) {
    expect_refusal(d01(), edit("S", "D", "r1", with(at("S", "r1", "changed"), frame_x_100)),
                   SceneContentRefusal{F::invalid_geometry});
}

// Q12 (c6): D at r3; an edit expecting r2 with T@r1: scene_mismatch before stale_head and
// before revision_id_reused of S's r1.
TEST(SceneDocumentT2, Q12_SceneMismatchBeforeStaleAndReused) {
    expect_refusal(d_at_r3(), edit("S", "D", "r2", at("T", "r1", "four")),
                   refusal(DF::scene_mismatch));
}

// Q13 (c7): D01; a create of E with T@r1: scene_mismatch before revision_id_reused of S's
// r1.
TEST(SceneDocumentT2, Q13_SceneMismatchBeforeCreateReused) {
    expect_refusal(d01(), create("S", "E", KnownNoLive{}, at("T", "r1")),
                   refusal(DF::scene_mismatch));
}

// Q14-Q16 (correction 4c, advisor 433.24): the edit's parent leg with a parent present,
// and the original outcome a replay returns (scene_drafts.hpp l.25-26, l.93-94, l.127-131).

// Q14: D at r3; an edit expecting r1 with r3's content: r3 is D's, but its parent r2 is
// not r1, so no replay, and stale_head (l.35-36, l.130-131, l.133).
TEST(SceneDocumentT2, Q14_EditReplayNeedsExpectedParent) {
    expect_refusal(d_at_r3(), edit("S", "D", "r1", at("S", "r3", "three")),
                   refusal(DF::stale_head));
}

// Q15: D11's store; D's create again replays its original outcome, head r1 on p1, not
// the current head r2 (l.93-94, l.129-130; doc:276-278).
TEST(SceneDocumentT2, Q15_CreateReplayReturnsOriginalOutcome) {
    expect_replay(d11_store(), create("S", "D", PublicationId{"p1"}, at("S", "r1")),
                  accepted(draft_record("S", "D", "r1", PublicationId{"p1"}), true));
}

// Q16: D11's store; D11's edit again replays head r2 on the base p1 fixed at creation
// (l.25-26, l.93-94, l.130-131).
TEST(SceneDocumentT2, Q16_EditReplayKeepsLiveBase) {
    expect_replay(d11_store(), edit("S", "D", "r1", at("S", "r2", "two")),
                  accepted(draft_record("S", "D", "r2", PublicationId{"p1"}), true));
}

// Q17-Q19 (correction 5, advisor 433.29): the create replay's base leg (V433T2-1 and its
// sweep) and validation before draft_not_found when the scenes match (sweep V433T2-5, c3).

// Q17: D02's store; D's create again on base p2: the draft's base p1 is not p2, so no
// replay, and draft_exists (l.129-130, l.132).
TEST(SceneDocumentT2, Q17_CreateReplayNeedsEqualBaseBytes) {
    expect_refusal(d01(PublicationId{"p1"}), create("S", "D", PublicationId{"p2"}, at("S", "r1")),
                   refusal(DF::draft_exists));
}

// Q18: D02's store; D's create again on known-no-live: p1 is not known-no-live, so no
// replay, and draft_exists (l.129-130, l.132).
TEST(SceneDocumentT2, Q18_CreateReplayNeedsEqualBaseAlternative) {
    expect_refusal(d01(PublicationId{"p1"}), create("S", "D", KnownNoLive{}, at("S", "r1")),
                   refusal(DF::draft_exists));
}

// Q19 (c3): an edit of the missing S/D with S@r2 and frame x "1.00": validation before
// draft_not_found with the request and content scenes equal (l.124-125, l.132).
TEST(SceneDocumentT2, Q19_ValidationBeforeNotFoundSameScene) {
    expect_refusal({}, edit("S", "D", "r1", with(at("S", "r2", "two"), frame_x_100)),
                   SceneContentRefusal{F::invalid_geometry});
}
} // namespace
