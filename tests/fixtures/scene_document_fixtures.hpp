// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Synthetic typed scene contents for the #433 S1 tests. Each builder returns a fresh
// admissible value; tests change one field. Names follow scene-document-v1.md §9
// ("doc"): S is doc:382-392, Fam(x) the SD15 family rows (doc:394-412) and F3 is
// SD03 (doc:423). Fixture choices the contract leaves open are marked.
#include <cstddef>
#include <string>
#include <subathon/server/scene_document.hpp>
#include <utility>
#include <vector>

namespace subathon::tests::scene {
using namespace subathon::server;
using Kind = SceneReferenceKind;

inline SceneDecimal dec(std::string spelling) { return {std::move(spelling)}; }

// A typed reference with its kind's owner version (val:51-53): 011 kinds use the
// assets version, every other kind the 010 bindings version.
inline SceneReference ref(Kind kind, std::string resource, std::string definition) {
    const bool assets = kind == Kind::visual_asset || kind == Kind::font ||
                        kind == Kind::media_attachment || kind == Kind::package;
    return {kind, std::string(assets ? scene_assets_version : scene_bindings_version),
            std::move(resource), std::move(definition), std::nullopt};
}

// S's rectangle node A (doc:385-387) under another id and style.
inline SceneNode shape_node(std::string id, std::string style = "paint") {
    return {NodeId{std::move(id)},
            "panel",
            {dec("0"), dec("0"), dec("100"), dec("40"), dec("0"), dec("0"), dec("1"), dec("1"),
             dec("0")},
            false,
            StyleId{std::move(style)},
            NoBindingAttachment{},
            StaticVisible{},
            {},
            ShapeContent{}};
}

inline SceneNode group_node(std::string id, std::vector<NodeId> children,
                            std::string style = "grp") {
    auto node = shape_node(std::move(id), std::move(style));
    node.content = GroupContent{std::move(children)};
    return node;
}

// Every local style in doc:396-397 has opacity "1" and clip-to-frame false.
inline SceneStyle style(std::string id, SceneStyleBody body) {
    return {StyleId{std::move(id)}, dec("1"), false, std::move(body)};
}
inline SceneStyle paint_style(std::string id = "paint") {
    return style(std::move(id), RectangleStyle{Rgba{0, 0, 0, 255}, std::nullopt, dec("0")});
}
inline SceneStroke black_stroke() { return {Rgba{0, 0, 0, 255}, dec("1")}; } // fixture choice

// S (doc:382-392).
inline SceneContent s() {
    return {std::string(scene_document_model_version),
            SceneId{"S"},
            SceneRevisionId{"r1"},
            "",
            {SceneOutput::native, SceneOutput::browser},
            {"example.rectangle.v1"},
            {dec("200"), dec("100"), SceneFit::aspect_fit, dec("0.5"), dec("0.5"), true},
            {NodeId{"A"}},
            {shape_node("A")},
            {paint_style()},
            {},
            {}};
}

// F3 = SD03: roots [G,B]; G children [A,H]; H children [C] (doc:423).
inline SceneContent f3() {
    auto c = s();
    c.roots = {NodeId{"G"}, NodeId{"B"}};
    c.nodes = {group_node("G", {NodeId{"A"}, NodeId{"H"}}), shape_node("B"), shape_node("A"),
               group_node("H", {NodeId{"C"}}), shape_node("C")};
    c.styles = {paint_style(), style("grp", GroupStyle{})};
    return c;
}

// SD15 TextBase (doc:397-399); face 0, upright and weight 400 are fixture choices.
inline SceneFontSelection body_font() {
    return {ref(Kind::font, "body", "font-r1"), 0, FontSlant::upright, 400};
}
inline TextStyle text_base() {
    return {Rgba{0, 0, 0, 255},
            dec("24"),
            TextHorizontalAlignment::start,
            TextVerticalAlignment::top,
            TextWrapping::word,
            TextOverflow::clip,
            body_font(),
            std::nullopt};
}

enum class Fam {
    timer,
    text_binding,
    text_literal,
    progress,
    image,
    rectangle,
    ellipse,
    line,
    group,
    recent_support,
    announcement_v1,
};
inline constexpr Fam all_families[] = {Fam::timer,          Fam::text_binding,   Fam::text_literal,
                                       Fam::progress,       Fam::image,          Fam::rectangle,
                                       Fam::ellipse,        Fam::line,           Fam::group,
                                       Fam::recent_support, Fam::announcement_v1};

// Fam(x): S whose single root node is the SD15 row x with its local style and the
// exact distinct external index (schema:690). Node is nodes[0], style is styles[0].
inline SceneContent fam(Fam family) {
    auto c = s();
    auto node = shape_node("A");
    std::vector<SceneReference> used;
    auto use = [&](Kind kind, std::string resource, std::string definition) {
        used.push_back(ref(kind, std::move(resource), std::move(definition)));
        return used.back();
    };
    auto put = [&](std::string id, SceneNodeContent content) {
        node.id = NodeId{std::move(id)};
        node.content = std::move(content);
    };
    switch (family) {
    case Fam::timer:
        put("T", TimerContent{use(Kind::timer_binding, "main", "binding-r1")});
        break;
    case Fam::text_binding:
        put("X", TextContent{use(Kind::text_binding, "headline", "binding-r1")});
        break;
    case Fam::text_literal: // the literal is a fixture choice
        put("X", TextContent{LiteralText{"headline"}});
        break;
    case Fam::progress:
        put("P", ProgressContent{use(Kind::progress_binding, "progress", "binding-r1")});
        c.styles = {
            style("BarBase", ProgressStyle{use(Kind::presentation_layout, "bar", "layout-r1")})};
        break;
    case Fam::image:
        put("I", ImageContent{use(Kind::visual_asset, "visual", "asset-r1")});
        c.styles = {style("MediaBase", VisualStyle{SceneFit::aspect_fit, dec("0.5"), dec("0.5")})};
        break;
    case Fam::rectangle:
        break;
    case Fam::ellipse:
        c.styles = {style("paint", EllipseStyle{Rgba{0, 0, 0, 255}, std::nullopt})};
        break;
    case Fam::line: // endpoints are a fixture choice
        c.styles = {
            style("paint", LineStyle{dec("0"), dec("0"), dec("100"), dec("40"), black_stroke()})};
        break;
    case Fam::group:
        put("G", GroupContent{});
        c.styles = {style("GroupBase", GroupStyle{})};
        break;
    case Fam::recent_support:
        put("R", RecentSupportContent{use(Kind::recent_support_binding, "support", "binding-r1")});
        c.styles = {style("ListBase",
                          RecentSupportStyle{use(Kind::presentation_layout, "rows", "layout-r1")})};
        break;
    case Fam::announcement_v1:
        put("N",
            AnnouncementContent{use(Kind::announcement_binding, "announcements", "binding-r1")});
        c.styles = {style("BannerBase", AnnouncementStyle{use(Kind::presentation_layout, "banner",
                                                              "layout-r1")})};
        break;
    }
    if (family == Fam::timer || family == Fam::text_binding || family == Fam::text_literal) {
        c.styles = {style("TextBase", text_base())};
        used.push_back(body_font().font);
    }
    node.style = c.styles[0].id;
    c.roots = {node.id};
    c.nodes = {std::move(node)};
    c.external_references = std::move(used);
    return c;
}

// A fresh distinct NodeId per index, for the large rows.
inline std::string numbered(const char *prefix, std::size_t index) {
    return prefix + std::to_string(index);
}
} // namespace subathon::tests::scene
