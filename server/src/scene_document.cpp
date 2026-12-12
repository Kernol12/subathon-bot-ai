// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/scene_document.hpp>

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

// Structural validator of one typed content revision (SCENE-001 S1, #433). Contract
// citations as in scene_document.hpp: "doc", "val", "schema" and wire-primitives-v1.md
// ("wp"). Phase 2 checks the model version first, then counts, then every field; phase 3
// runs only on content that passes phase 2, in its three ordered groups (val:194-200).
namespace subathon::server {
namespace {
using Fault = SceneContentFault;
using Limits = SceneStructureLimits;

bool is_digit(char c) { return c >= '0' && c <= '9'; }

// Canonical FiniteDecimal: -?(0|[1-9][0-9]*)(\.[0-9]*[1-9])?, zero only as "0" (wp:76-79).
bool canonical_decimal(std::string_view s) {
    std::size_t i = s.starts_with('-') ? 1 : 0;
    if (i == s.size() || !is_digit(s[i])) {
        return false;
    }
    if (s[i++] != '0') {
        while (i < s.size() && is_digit(s[i])) {
            ++i;
        }
    }
    if (i < s.size()) {
        if (s[i++] != '.' || i == s.size() || s.back() == '0') {
            return false;
        }
        while (i < s.size() && is_digit(s[i])) {
            ++i;
        }
    }
    return i == s.size() && s != "-0";
}

// Well-formed UTF-8 scalar values: no overlong form, surrogate or value above U+10FFFF
// (wp:134-136). NUL is a scalar value.
bool well_formed_utf8(std::string_view s) {
    std::size_t i = 0;
    while (i < s.size()) {
        const auto lead = static_cast<unsigned char>(s[i]);
        if (lead < 0x80) {
            ++i;
            continue;
        }
        std::size_t length = 4;
        unsigned char low = 0x80;
        unsigned char high = 0xbf;
        if (lead >= 0xc2 && lead <= 0xdf) {
            length = 2;
        } else if (lead >= 0xe0 && lead <= 0xef) {
            length = 3;
            low = lead == 0xe0 ? 0xa0 : 0x80;
            high = lead == 0xed ? 0x9f : 0xbf;
        } else if (lead >= 0xf0 && lead <= 0xf4) {
            low = lead == 0xf0 ? 0x90 : 0x80;
            high = lead == 0xf4 ? 0x8f : 0xbf;
        } else {
            return false;
        }
        if (s.size() - i < length) {
            return false;
        }
        const auto second = static_cast<unsigned char>(s[i + 1]);
        if (second < low || second > high) {
            return false;
        }
        for (std::size_t k = 2; k < length; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xc0) != 0x80) {
                return false;
            }
        }
        i += length;
    }
    return true;
}

// CapabilityIdentifier grammar [a-z][a-z0-9_.-]{0,63} over whole bytes (wp:192, wp:208).
bool capability_identifier(std::string_view s) {
    const auto lower = [](char c) { return c >= 'a' && c <= 'z'; };
    if (s.empty() || s.size() > 64 || !lower(s[0])) {
        return false;
    }
    return std::all_of(s.begin() + 1, s.end(), [&](char c) {
        return lower(c) || is_digit(c) || c == '_' || c == '.' || c == '-';
    });
}

bool assets_kind(SceneReferenceKind kind) {
    using enum SceneReferenceKind;
    return kind == visual_asset || kind == font || kind == media_attachment || kind == package;
}

// The version and content kind fit the reference kind (val:51-58, doc:234-250,
// bindings schema:79-101): 011 kinds use the assets version, 010 kinds the bindings
// version; an announcement binding is legacy v1 or v2 with its content kind.
bool version_fits(const SceneReference &r) {
    if (r.kind == SceneReferenceKind::announcement_binding &&
        r.version == scene_announcement_binding_v2_version) {
        return r.content_kind == AnnouncementContentKind::event ||
               r.content_kind == AnnouncementContentKind::milestone;
    }
    if (r.content_kind || r.kind > SceneReferenceKind::package) {
        return false;
    }
    return r.version == (assets_kind(r.kind) ? scene_assets_version : scene_bindings_version);
}

// Every external reference held by a node's slots (attachment, visibility, animations,
// family content), with the kind each slot requires (doc:67-74, doc:169-177).
template <class Visit> void node_references(const SceneNode &node, Visit visit) {
    using enum SceneReferenceKind;
    if (const auto *r = std::get_if<SceneReference>(&node.attachment)) {
        visit(*r, element_bindings);
    }
    if (const auto *r = std::get_if<SceneReference>(&node.visibility)) {
        visit(*r, condition);
    }
    for (const auto &r : node.animations) {
        visit(r, animation);
    }
    if (const auto *timer = std::get_if<TimerContent>(&node.content)) {
        visit(timer->binding, timer_binding);
    } else if (const auto *text = std::get_if<TextContent>(&node.content)) {
        if (const auto *r = std::get_if<SceneReference>(&text->content)) {
            visit(*r, text_binding);
        }
    } else if (const auto *progress = std::get_if<ProgressContent>(&node.content)) {
        visit(progress->binding, progress_binding);
    } else if (const auto *image = std::get_if<ImageContent>(&node.content)) {
        visit(image->asset, visual_asset);
    } else if (const auto *support = std::get_if<RecentSupportContent>(&node.content)) {
        visit(support->binding, recent_support_binding);
    } else if (const auto *banner = std::get_if<AnnouncementContent>(&node.content)) {
        visit(banner->binding, announcement_binding);
    }
}

// Every external reference held by a style body: FontRefs and PresentationLayoutRefs.
template <class Visit> void style_references(const SceneStyle &style, Visit visit) {
    using enum SceneReferenceKind;
    if (const auto *t = std::get_if<TextStyle>(&style.body)) {
        visit(t->primary_font.font, font);
        if (t->fallback_font) {
            visit(t->fallback_font->font, font);
        }
    } else if (const auto *p = std::get_if<ProgressStyle>(&style.body)) {
        visit(p->layout, presentation_layout);
    } else if (const auto *r = std::get_if<RecentSupportStyle>(&style.body)) {
        visit(r->layout, presentation_layout);
    } else if (const auto *a = std::get_if<AnnouncementStyle>(&style.body)) {
        visit(a->layout, presentation_layout);
    }
}

// Every direct external reference use of the content, media attachments included.
template <class Visit> void every_use(const SceneContent &content, Visit visit) {
    for (const auto &node : content.nodes) {
        node_references(node, visit);
    }
    for (const auto &style : content.styles) {
        style_references(style, visit);
    }
    for (const auto &r : content.media_attachments) {
        visit(r, SceneReferenceKind::media_attachment);
    }
}

const std::vector<NodeId> *children_of(const SceneNode &node) {
    const auto *group = std::get_if<GroupContent>(&node.content);
    return group ? &group->children : nullptr;
}

enum class Range { any, nonnegative, positive, unit };

// Phase 2 field checks. Records the first fault found; no order inside phase 2 is frozen
// except the model version, which validate_scene_content checks before this runs.
class FieldCheck {
  public:
    std::optional<Fault> fault;

    void fail(Fault f) {
        if (!fault) {
            fault = f;
        }
    }
    template <class Tag> void identity(const SceneIdentity<Tag> &id) { identity(id.bytes); }
    void identity(const std::string &bytes) { // doc:20-22, doc:324, val:167-168
        if (bytes.empty()) {
            fail(Fault::empty_identity);
        } else if (bytes.size() > Limits::identity_bytes) {
            fail(Fault::identity_too_long);
        }
    }
    void text(const std::string &value, std::size_t limit, Fault too_long) {
        if (value.size() > limit) {
            fail(too_long);
        } else if (!well_formed_utf8(value)) {
            fail(Fault::invalid_text);
        }
    }
    // Exact range checks on the canonical spelling; no binary float (doc:105-112).
    void decimal(const SceneDecimal &d, Range range) {
        const std::string_view s = d.spelling;
        if (s.size() > Limits::geometry_bytes) {
            fail(Fault::geometry_too_long);
        } else if (!canonical_decimal(s)) {
            fail(Fault::invalid_geometry);
        } else if ((range != Range::any && s.starts_with('-')) ||
                   (range == Range::positive && s == "0") ||
                   (range == Range::unit && s != "1" && !s.starts_with('0'))) {
            fail(Fault::geometry_out_of_range);
        }
    }
    void color(const Rgba &c) { // doc:142-144
        for (const int channel : {c.red, c.green, c.blue, c.alpha}) {
            if (channel < 0 || channel > 255) {
                fail(Fault::invalid_color);
            }
        }
    }
    void stroke(const SceneStroke &s) {
        color(s.color);
        decimal(s.width, Range::nonnegative);
    }
    void fill(const SceneFill &f) {
        if (const auto *c = std::get_if<Rgba>(&f)) {
            color(*c);
        }
    }
    void font(const SceneFontSelection &f) { // assets schema:1883-1895
        if (f.face != 0 || f.weight < 1 || f.weight > 1000) {
            fail(Fault::invalid_font_selection);
        }
    }
    void reference(const SceneReference &r) { // doc:193-201, val:51-58
        identity(r.resource_id);
        identity(r.definition_id);
        if (!version_fits(r)) {
            fail(Fault::unknown_reference_version);
        }
    }
    void slot(const SceneReference &r, SceneReferenceKind kind) { // val:270
        if (r.kind != kind) {
            fail(Fault::wrong_reference_kind);
        }
        reference(r);
    }
    void frame(const SceneFrame &f) { // doc:106-117
        for (const auto *d :
             {&f.x, &f.y, &f.pivot_x, &f.pivot_y, &f.scale_x, &f.scale_y, &f.rotation}) {
            decimal(*d, Range::any);
        }
        decimal(f.width, Range::nonnegative);
        decimal(f.height, Range::nonnegative);
    }
    void node(const SceneNode &n) {
        identity(n.id);
        text(n.label, Limits::label_bytes, Fault::label_too_long);
        frame(n.frame);
        identity(n.style);
        node_references(n,
                        [&](const SceneReference &r, SceneReferenceKind kind) { slot(r, kind); });
        if (const auto *t = std::get_if<TextContent>(&n.content)) {
            if (const auto *literal = std::get_if<LiteralText>(&t->content)) {
                text(literal->text, Limits::literal_text_bytes, Fault::literal_text_too_long);
            }
        } else if (const auto *children = children_of(n)) {
            for (const auto &child : *children) {
                identity(child);
            }
        }
    }
    void style(const SceneStyle &s) { // doc:140-160
        identity(s.id);
        decimal(s.opacity, Range::unit);
        style_references(s,
                         [&](const SceneReference &r, SceneReferenceKind kind) { slot(r, kind); });
        if (const auto *t = std::get_if<TextStyle>(&s.body)) {
            color(t->foreground);
            decimal(t->size, Range::positive);
            font(t->primary_font);
            if (t->fallback_font) {
                font(*t->fallback_font);
            }
        } else if (const auto *v = std::get_if<VisualStyle>(&s.body)) {
            decimal(v->align_x, Range::unit);
            decimal(v->align_y, Range::unit);
        } else if (const auto *r = std::get_if<RectangleStyle>(&s.body)) {
            fill(r->fill);
            if (r->stroke) {
                stroke(*r->stroke);
            }
            decimal(r->corner_radius, Range::nonnegative);
        } else if (const auto *e = std::get_if<EllipseStyle>(&s.body)) {
            fill(e->fill);
            if (e->stroke) {
                stroke(*e->stroke);
            }
        } else if (const auto *l = std::get_if<LineStyle>(&s.body)) {
            for (const auto *d : {&l->from_x, &l->from_y, &l->to_x, &l->to_y}) {
                decimal(*d, Range::any);
            }
            stroke(l->stroke);
        }
    }
};

// Collection counts, checked before any field is read (doc:317-323, doc:354-356).
std::optional<Fault> check_counts(const SceneContent &content) {
    std::size_t placements = content.roots.size();
    for (const auto &node : content.nodes) {
        if (const auto *children = children_of(node)) {
            placements += children->size();
        }
    }
    // Each node's style reference and each direct external use, repeats included;
    // placements are not counted (doc:322, doc:343-351). Index entries are not reference
    // occurrences but have their own item limit (schema:688-690).
    std::size_t references = content.nodes.size();
    every_use(content, [&](const SceneReference &, SceneReferenceKind) { ++references; });
    if (content.nodes.size() > Limits::nodes) {
        return Fault::too_many_nodes;
    }
    if (content.styles.size() > Limits::styles) {
        return Fault::too_many_styles;
    }
    if (placements > Limits::placements) {
        return Fault::too_many_placements;
    }
    if (content.required_features.size() > Limits::required_features) {
        return Fault::too_many_required_features;
    }
    if (references > Limits::reference_occurrences) {
        return Fault::too_many_references;
    }
    if (content.external_references.size() > Limits::index_entries) {
        return Fault::too_many_index_entries;
    }
    return std::nullopt;
}

// Aggregate owned variable bytes: every occurrence of an identity, reference (version,
// resource and definition), Text, geometry spelling, the model version and each feature
// label; equal bytes earn no discount (doc:328, doc:343-345). Fields are already bounded.
std::size_t aggregate_bytes(const SceneContent &content) {
    std::size_t total = content.model_version.size() + content.scene.bytes.size() +
                        content.revision.bytes.size() + content.label.size();
    const auto add = [&](std::size_t bytes) { total += bytes; };
    const auto add_ref = [&](const SceneReference &r) {
        add(r.version.size() + r.resource_id.size() + r.definition_id.size());
    };
    const auto add_decimals = [&](std::initializer_list<const SceneDecimal *> decimals) {
        for (const auto *d : decimals) {
            add(d->spelling.size());
        }
    };
    for (const auto &feature : content.required_features) {
        add(feature.size());
    }
    const auto &canvas = content.canvas;
    add_decimals({&canvas.width, &canvas.height, &canvas.align_x, &canvas.align_y});
    for (const auto &root : content.roots) {
        add(root.bytes.size());
    }
    for (const auto &node : content.nodes) {
        const auto &f = node.frame;
        add(node.id.bytes.size() + node.label.size() + node.style.bytes.size());
        add_decimals({&f.x, &f.y, &f.width, &f.height, &f.pivot_x, &f.pivot_y, &f.scale_x,
                      &f.scale_y, &f.rotation});
        if (const auto *t = std::get_if<TextContent>(&node.content)) {
            if (const auto *literal = std::get_if<LiteralText>(&t->content)) {
                add(literal->text.size());
            }
        } else if (const auto *children = children_of(node)) {
            for (const auto &child : *children) {
                add(child.bytes.size());
            }
        }
    }
    for (const auto &style : content.styles) {
        add(style.id.bytes.size() + style.opacity.spelling.size());
        if (const auto *t = std::get_if<TextStyle>(&style.body)) {
            add(t->size.spelling.size());
        } else if (const auto *v = std::get_if<VisualStyle>(&style.body)) {
            add_decimals({&v->align_x, &v->align_y});
        } else if (const auto *r = std::get_if<RectangleStyle>(&style.body)) {
            add(r->corner_radius.spelling.size() +
                (r->stroke ? r->stroke->width.spelling.size() : 0));
        } else if (const auto *e = std::get_if<EllipseStyle>(&style.body)) {
            add(e->stroke ? e->stroke->width.spelling.size() : 0);
        } else if (const auto *l = std::get_if<LineStyle>(&style.body)) {
            add_decimals({&l->from_x, &l->from_y, &l->to_x, &l->to_y, &l->stroke.width});
        }
    }
    every_use(content, [&](const SceneReference &r, SceneReferenceKind) { add_ref(r); });
    for (const auto &r : content.external_references) {
        add_ref(r);
    }
    return total;
}

std::optional<Fault> phase_2(const SceneContent &content) {
    if (const auto fault = check_counts(content)) {
        return fault;
    }
    FieldCheck check;
    check.identity(content.scene);
    check.identity(content.revision);
    check.text(content.label, Limits::label_bytes, Fault::label_too_long);
    // One or both outputs, no repeat (doc:214, schema:651-658).
    const auto &outputs = content.intended_outputs;
    const auto native = std::count(outputs.begin(), outputs.end(), SceneOutput::native);
    const auto browser = std::count(outputs.begin(), outputs.end(), SceneOutput::browser);
    if (outputs.empty() || native > 1 || browser > 1 ||
        static_cast<std::size_t>(native + browser) != outputs.size()) {
        check.fail(Fault::invalid_intended_outputs);
    }
    std::set<std::string_view> features;
    for (const auto &feature : content.required_features) {
        if (!capability_identifier(feature)) {
            check.fail(Fault::invalid_capability_identifier);
        } else if (!features.insert(feature).second) {
            check.fail(Fault::duplicate_required_feature);
        }
    }
    check.decimal(content.canvas.width, Range::positive); // doc:99-102
    check.decimal(content.canvas.height, Range::positive);
    check.decimal(content.canvas.align_x, Range::unit);
    check.decimal(content.canvas.align_y, Range::unit);
    for (const auto &root : content.roots) {
        check.identity(root);
    }
    for (const auto &node : content.nodes) {
        check.node(node);
    }
    for (const auto &style : content.styles) {
        check.style(style);
    }
    for (const auto &r : content.media_attachments) {
        check.slot(r, SceneReferenceKind::media_attachment);
    }
    for (const auto &r : content.external_references) { // index entries: form only
        check.reference(r);
    }
    if (!check.fault && aggregate_bytes(content) > Limits::aggregate_bytes) {
        check.fail(Fault::aggregate_too_large);
    }
    return check.fault;
}

bool compatible(const SceneNodeContent &content, const SceneStyleBody &body) { // doc:91-92
    if (std::holds_alternative<TimerContent>(content) ||
        std::holds_alternative<TextContent>(content)) {
        return std::holds_alternative<TextStyle>(body);
    }
    if (std::holds_alternative<ShapeContent>(content)) {
        return std::holds_alternative<RectangleStyle>(body) ||
               std::holds_alternative<EllipseStyle>(body) ||
               std::holds_alternative<LineStyle>(body);
    }
    if (std::holds_alternative<ProgressContent>(content)) {
        return std::holds_alternative<ProgressStyle>(body);
    }
    if (std::holds_alternative<ImageContent>(content)) {
        return std::holds_alternative<VisualStyle>(body);
    }
    if (std::holds_alternative<GroupContent>(content)) {
        return std::holds_alternative<GroupStyle>(body);
    }
    if (std::holds_alternative<RecentSupportContent>(content)) {
        return std::holds_alternative<RecentSupportStyle>(body);
    }
    return std::holds_alternative<AnnouncementContent>(content) &&
           std::holds_alternative<AnnouncementStyle>(body);
}

// Phase 3, first group: unique identities, one ordered forest and local styles
// (doc:54-59, doc:91-92, doc:320). Placements are resolved before reachability, so each
// node then has at most one parent and the walk from the roots ends.
std::optional<Fault> forest_and_styles(const SceneContent &content) {
    const auto &nodes = content.nodes;
    std::map<std::string_view, std::size_t> node_at;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (!node_at.emplace(nodes[i].id.bytes, i).second) {
            return Fault::duplicate_node_id;
        }
    }
    std::map<std::string_view, const SceneStyle *> style_of;
    for (const auto &style : content.styles) {
        if (!style_of.emplace(style.id.bytes, &style).second) {
            return Fault::duplicate_style_id;
        }
    }
    std::vector<std::size_t> placed(nodes.size(), 0);
    std::optional<Fault> placement_fault;
    const auto place = [&](const NodeId &id) {
        const auto found = node_at.find(id.bytes);
        if (found == node_at.end()) {
            placement_fault = placement_fault.value_or(Fault::missing_node);
        } else if (++placed[found->second] > 1) {
            placement_fault = placement_fault.value_or(Fault::duplicate_placement);
        }
    };
    for (const auto &root : content.roots) {
        place(root);
    }
    for (const auto &node : nodes) {
        if (const auto *children = children_of(node)) {
            std::for_each(children->begin(), children->end(), place);
        }
    }
    if (placement_fault) {
        return placement_fault;
    }
    // Depth from the roots (root depth 1); nodes not reached are orphans, their
    // descendants, or members of a containment cycle.
    std::vector<bool> reached(nodes.size(), false);
    std::vector<std::pair<std::size_t, std::size_t>> pending; // node, depth
    for (const auto &root : content.roots) {
        pending.emplace_back(node_at.at(root.bytes), 1);
    }
    bool too_deep = false;
    while (!pending.empty()) {
        const auto [index, depth] = pending.back();
        pending.pop_back();
        reached[index] = true;
        too_deep = too_deep || depth > Limits::depth;
        if (const auto *children = children_of(nodes[index])) {
            for (const auto &child : *children) {
                pending.emplace_back(node_at.at(child.bytes), depth + 1);
            }
        }
    }
    // Mark everything below an unplaced node; what stays unreached is a cycle, which an
    // empty root list cannot conceal (doc:426 SD06).
    std::vector<bool> below_orphan(nodes.size(), false);
    bool orphan = false;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (placed[i] == 0) {
            orphan = true;
            pending.emplace_back(i, 0);
        }
    }
    while (!pending.empty()) {
        const auto index = pending.back().first;
        pending.pop_back();
        below_orphan[index] = true;
        if (const auto *children = children_of(nodes[index])) {
            for (const auto &child : *children) {
                pending.emplace_back(node_at.at(child.bytes), 0);
            }
        }
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (!reached[i] && !below_orphan[i]) {
            return Fault::containment_cycle;
        }
    }
    if (orphan) {
        return Fault::orphan_node;
    }
    if (too_deep) {
        return Fault::too_deep;
    }
    for (const auto &node : nodes) {
        const auto found = style_of.find(node.style.bytes);
        if (found == style_of.end()) {
            return Fault::missing_style;
        }
        if (!compatible(node.content, found->second->body)) {
            return Fault::incompatible_style;
        }
    }
    return std::nullopt;
}

// Phase 3, second group: the index lists every direct use exactly once, with no extra
// entry; kind, version, identities and content kind all belong to the reference
// (schema:685-691, doc:235-237).
bool index_exact(const SceneContent &content) {
    using Key = std::tuple<SceneReferenceKind, std::string_view, std::string_view, std::string_view,
                           std::optional<AnnouncementContentKind>>;
    const auto key = [](const SceneReference &r) {
        return Key{r.kind, r.version, r.resource_id, r.definition_id, r.content_kind};
    };
    std::set<Key> uses;
    every_use(content, [&](const SceneReference &r, SceneReferenceKind) { uses.insert(key(r)); });
    std::set<Key> index;
    for (const auto &entry : content.external_references) {
        if (!index.insert(key(entry)).second) {
            return false;
        }
    }
    return index == uses;
}

// A nonnegative canonical decimal as integer and fraction digits.
struct Digits {
    std::string integer;
    std::string fraction;
};
Digits digits(std::string_view s) {
    const auto dot = s.find('.');
    if (dot == std::string_view::npos) {
        return {std::string(s), {}};
    }
    return {std::string(s.substr(0, dot)), std::string(s.substr(dot + 1))};
}
Digits twice(Digits d) { // exact doubling, digit by digit
    int carry = 0;
    for (auto *part : {&d.fraction, &d.integer}) {
        for (auto it = part->rbegin(); it != part->rend(); ++it) {
            const int value = (*it - '0') * 2 + carry;
            *it = static_cast<char>('0' + value % 10);
            carry = value / 10;
        }
    }
    if (carry != 0) {
        d.integer.insert(d.integer.begin(), '1');
    }
    return d;
}
// Exact order of two nonnegative values whose integer parts have no leading zero.
bool greater(const Digits &a, const Digits &b) {
    if (a.integer.size() != b.integer.size()) {
        return a.integer.size() > b.integer.size();
    }
    if (a.integer != b.integer) {
        return a.integer > b.integer;
    }
    const auto width = std::max(a.fraction.size(), b.fraction.size());
    auto fa = a.fraction;
    auto fb = b.fraction;
    fa.resize(width, '0');
    fb.resize(width, '0');
    return fa > fb;
}

// Phase 3, third group: a rectangle radius is at most half the smaller frame extent of
// every node using its style, compared exactly and never clamped (doc:149-150, val:103).
bool radius_fits(const SceneContent &content) {
    std::map<std::string_view, const RectangleStyle *> rectangles;
    for (const auto &style : content.styles) {
        if (const auto *r = std::get_if<RectangleStyle>(&style.body)) {
            rectangles.emplace(style.id.bytes, r);
        }
    }
    for (const auto &node : content.nodes) {
        const auto found = rectangles.find(node.style.bytes);
        if (found == rectangles.end()) {
            continue;
        }
        const auto diameter = twice(digits(found->second->corner_radius.spelling));
        if (greater(diameter, digits(node.frame.width.spelling)) ||
            greater(diameter, digits(node.frame.height.spelling))) {
            return false;
        }
    }
    return true;
}
} // namespace

std::optional<SceneContentRefusal> validate_scene_content(const SceneContent &content) {
    if (content.model_version != scene_document_model_version) { // val:50, val:194
        return SceneContentRefusal{Fault::unknown_model_version};
    }
    if (const auto fault = phase_2(content)) {
        return SceneContentRefusal{*fault};
    }
    if (const auto fault = forest_and_styles(content)) {
        return SceneContentRefusal{*fault};
    }
    if (!index_exact(content)) {
        return SceneContentRefusal{Fault::reference_index_mismatch};
    }
    if (!radius_fits(content)) {
        return SceneContentRefusal{Fault::corner_radius_too_large};
    }
    return std::nullopt;
}
} // namespace subathon::server
