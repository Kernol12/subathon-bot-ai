// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Typed scene content revision and its structural validator (SCENE-001 S1, #433).
// Contracts: docs/contracts/scene-document-v1.md (cited "doc"),
// docs/contracts/scene-schema-validation-v1.md ("val") and
// schemas/scene/v1/document.schema.json ("schema"). Values are built directly by
// trusted server code; this header decodes no JSON (fail closed until Q3, val:257).
// Std-only: no Qt, SQL or network types.
namespace subathon::server {

// Exact model identity of this content layout (doc:8, schema:642). Any other
// spelling is refused before the rest is read (val:50, val:194).
inline constexpr std::string_view scene_document_model_version = "subathon.scene-document.v1";
// Owner versions of typed external references (val:51-53, bindings/assets schemas).
inline constexpr std::string_view scene_bindings_version =
    "subathon.scene-bindings-conditions-timeline.v1";
inline constexpr std::string_view scene_announcement_binding_v2_version =
    "subathon.scene-announcement-binding.v2";
inline constexpr std::string_view scene_assets_version = "subathon.scene-assets-packages.v1";

// Inclusive scene-structure.v1 maxima (doc:317-328, val:165). Counts are checked
// before any copy; a crossing is an explicit refusal, never truncation (doc:354-356).
// Reference occurrences count each node's style reference and each direct external
// reference use, repeats included; placements and index entries are not counted
// (doc:343-351, val:167, schema:690). The aggregate charge counts only the
// unambiguous owned variable bytes: identities, reference bytes, Text, geometry
// spellings, the model version and feature labels (doc:328, doc:343-345).
// Representation, tag and framing costs are 012's to budget (doc:352); the exact
// 16777216 boundary is an S3 obligation (advisor 433.11, N-6 = C).
struct SceneStructureLimits {
    static constexpr std::size_t nodes = 4096;
    static constexpr std::size_t styles = 4096;
    static constexpr std::size_t depth = 64; // root depth 1 (doc:320)
    static constexpr std::size_t placements = 4096;
    static constexpr std::size_t reference_occurrences = 32768;
    static constexpr std::size_t required_features = 256;
    static constexpr std::size_t identity_bytes = 65536; // also 010/011 ids (val:167-168)
    static constexpr std::size_t label_bytes = 65536;
    static constexpr std::size_t literal_text_bytes = 1048576;
    static constexpr std::size_t geometry_bytes = 256;
    static constexpr std::size_t aggregate_bytes = 16777216;
};

// Opaque nonempty byte identity (doc:20-22). Equality is exact bytes; ordering is
// unsigned-byte (std::char_traits<char>::lt). Each Tag is its own namespace, so equal
// bytes in different namespaces never substitute for one another (doc:37-38).
template <class Tag> struct SceneIdentity {
    std::string bytes;
    auto operator<=>(const SceneIdentity &) const = default;
};
using SceneId = SceneIdentity<struct SceneIdTag>;
using SceneRevisionId = SceneIdentity<struct SceneRevisionIdTag>;
using NodeId = SceneIdentity<struct NodeIdTag>;
using StyleId = SceneIdentity<struct StyleIdTag>;
using DraftId = SceneIdentity<struct DraftIdTag>;
using PublicationId = SceneIdentity<struct PublicationIdTag>;

// Canonical FiniteDecimal spelling under the scene geometry profile: at most 256
// ASCII bytes, no exponent, "-0", trailing fractional zero or NaN (doc:105-112,
// wire-primitives-v1.md:76-79). Kept as its exact spelling; never a binary float.
struct SceneDecimal {
    std::string spelling;
    bool operator==(const SceneDecimal &) const = default;
};

// sRGB-encoded colour channels and linear alpha, each integer 0..255 (doc:142-144).
// int keeps out-of-range values representable so the validator can refuse them.
struct Rgba {
    int red;
    int green;
    int blue;
    int alpha;
    bool operator==(const Rgba &) const = default;
};

enum class SceneFit : std::uint8_t { aspect_fit, crop, stretch };
enum class SceneOutput : std::uint8_t { native, browser };

// Explicit stored canvas (doc:99-102): positive extents, alignment in [0,1].
struct SceneCanvas {
    SceneDecimal width;
    SceneDecimal height;
    SceneFit fit;
    SceneDecimal align_x;
    SceneDecimal align_y;
    bool clip;
    bool operator==(const SceneCanvas &) const = default;
};

// Node frame and transform (doc:114-117). width/height are nonnegative; position,
// pivot, scale and rotation may be signed; zero size or scale is valid (doc:108-110).
struct SceneFrame {
    SceneDecimal x;
    SceneDecimal y;
    SceneDecimal width;
    SceneDecimal height;
    SceneDecimal pivot_x;
    SceneDecimal pivot_y;
    SceneDecimal scale_x;
    SceneDecimal scale_y;
    SceneDecimal rotation;
    bool operator==(const SceneFrame &) const = default;
};

// Kinds of typed external reference (doc:193-197, schema:611-637).
enum class SceneReferenceKind : std::uint8_t {
    timer_binding,
    text_binding,
    progress_binding,
    recent_support_binding,
    announcement_binding,
    element_bindings,
    condition,
    animation,
    formatting,
    presentation_layout,
    visual_asset,
    font,
    media_attachment,
    package,
};

enum class AnnouncementContentKind : std::uint8_t { event, milestone };

// One typed external reference: owner version, kind, resource and immutable
// definition/revision identity (doc:35, doc:193-201). Reference form only: no path,
// URL, script or credential member exists (doc:198-200). Declaring a reference does
// not resolve it; a draft may keep it unresolved (doc:209-211). content_kind is
// present exactly for the announcement v2 version (doc:234-250, bindings schema:79-101).
struct SceneReference {
    SceneReferenceKind kind;
    std::string version;
    std::string resource_id;   // nonempty, at most 65536 bytes (val:167-168)
    std::string definition_id; // 010 definitionId or 011 revisionId
    std::optional<AnnouncementContentKind> content_kind;
    bool operator==(const SceneReference &) const = default;
};

// Common binding-attachment slot (doc:69-74): explicit none or an ElementBindings
// reference. None adds no reference occurrence (doc:351).
struct NoBindingAttachment {
    bool operator==(const NoBindingAttachment &) const = default;
};
using SceneBindingAttachment = std::variant<NoBindingAttachment, SceneReference>;

// Visibility is static-visible, static-hidden or a Condition reference (doc:85-87).
struct StaticVisible {
    bool operator==(const StaticVisible &) const = default;
};
struct StaticHidden {
    bool operator==(const StaticHidden &) const = default;
};
using SceneVisibility = std::variant<StaticVisible, StaticHidden, SceneReference>;

// Family content, one alternative per family/variant (doc:169-177, schema:132-451).
// Only the group owns a child list (doc:55-58); the other alternatives have none.
struct TimerContent {
    SceneReference binding; // TimerBinding
    bool operator==(const TimerContent &) const = default;
};
struct LiteralText {
    std::string text; // UTF-8 scalar values, at most 1 MiB, literal (doc:50, doc:326)
    bool operator==(const LiteralText &) const = default;
};
struct TextContent {
    std::variant<LiteralText, SceneReference> content; // reference: TextBinding
    bool operator==(const TextContent &) const = default;
};
struct ProgressContent {
    SceneReference binding; // ProgressBinding
    bool operator==(const ProgressContent &) const = default;
};
struct ImageContent {
    SceneReference asset; // VisualAsset
    bool operator==(const ImageContent &) const = default;
};
struct ShapeContent {
    bool operator==(const ShapeContent &) const = default;
};
struct GroupContent {
    std::vector<NodeId> children; // back to front (doc:61-65); may be empty
    bool operator==(const GroupContent &) const = default;
};
struct RecentSupportContent {
    SceneReference binding; // RecentSupportBinding
    bool operator==(const RecentSupportContent &) const = default;
};
struct AnnouncementContent {
    SceneReference binding; // AnnouncementBinding, v1 legacy or v2 typed
    bool operator==(const AnnouncementContent &) const = default;
};
using SceneNodeContent =
    std::variant<TimerContent, TextContent, ProgressContent, ImageContent, ShapeContent,
                 GroupContent, RecentSupportContent, AnnouncementContent>;

// One node definition with the common members of doc:67-74.
struct SceneNode {
    NodeId id;
    std::string label; // UTF-8 Text, may repeat or be empty (doc:48)
    SceneFrame frame;
    bool locked;
    StyleId style;
    SceneBindingAttachment attachment;
    SceneVisibility visibility;
    std::vector<SceneReference> animations; // Animation, ordered; empty = none
    SceneNodeContent content;
    bool operator==(const SceneNode &) const = default;
};

struct SceneStroke {
    Rgba color;
    SceneDecimal width; // nonnegative
    bool operator==(const SceneStroke &) const = default;
};
struct NoFill {
    bool operator==(const NoFill &) const = default;
};
using SceneFill = std::variant<NoFill, Rgba>;

enum class TextHorizontalAlignment : std::uint8_t { start, center, end };
enum class TextVerticalAlignment : std::uint8_t { top, center, bottom };
enum class TextWrapping : std::uint8_t { none, word };
enum class TextOverflow : std::uint8_t { clip, visible };
enum class FontSlant : std::uint8_t { upright, italic, oblique };

// One font choice (assets schema:1883-1895): face is 0, weight 1..1000.
struct SceneFontSelection {
    SceneReference font; // Font
    int face;
    FontSlant slant;
    int weight;
    bool operator==(const SceneFontSelection &) const = default;
};

// Style bodies, one per role/primitive (doc:140-160, schema:453-610).
struct TextStyle {
    Rgba foreground;
    SceneDecimal size; // positive
    TextHorizontalAlignment horizontal;
    TextVerticalAlignment vertical;
    TextWrapping wrapping;
    TextOverflow overflow;
    SceneFontSelection primary_font;
    std::optional<SceneFontSelection> fallback_font; // nullopt = explicit "none"
    bool operator==(const TextStyle &) const = default;
};
struct VisualStyle {
    SceneFit fit;
    SceneDecimal align_x;
    SceneDecimal align_y;
    bool operator==(const VisualStyle &) const = default;
};
// Radius is nonnegative and at most half the smaller frame extent of every node
// using the style; never clamped (doc:149-150, val:103).
struct RectangleStyle {
    SceneFill fill;
    std::optional<SceneStroke> stroke; // nullopt = no stroke (doc:144-145)
    SceneDecimal corner_radius;
    bool operator==(const RectangleStyle &) const = default;
};
struct EllipseStyle {
    SceneFill fill;
    std::optional<SceneStroke> stroke;
    bool operator==(const EllipseStyle &) const = default;
};
struct LineStyle {
    SceneDecimal from_x;
    SceneDecimal from_y;
    SceneDecimal to_x;
    SceneDecimal to_y;
    SceneStroke stroke; // required for a line (schema:542)
    bool operator==(const LineStyle &) const = default;
};
struct GroupStyle {
    bool operator==(const GroupStyle &) const = default;
};
struct ProgressStyle {
    SceneReference layout; // PresentationLayout
    bool operator==(const ProgressStyle &) const = default;
};
struct RecentSupportStyle {
    SceneReference layout; // PresentationLayout
    bool operator==(const RecentSupportStyle &) const = default;
};
struct AnnouncementStyle {
    SceneReference layout; // PresentationLayout
    bool operator==(const AnnouncementStyle &) const = default;
};
using SceneStyleBody =
    std::variant<TextStyle, VisualStyle, RectangleStyle, EllipseStyle, LineStyle, GroupStyle,
                 ProgressStyle, RecentSupportStyle, AnnouncementStyle>;

// A style with the two common properties (doc:141-142). Compatible use per family:
// timer/text -> TextStyle, progress -> ProgressStyle, image -> VisualStyle, shape ->
// rectangle/ellipse/line, group -> GroupStyle, recent support -> RecentSupportStyle,
// announcement -> AnnouncementStyle (doc:91-92, doc:404-412).
struct SceneStyle {
    StyleId id;
    SceneDecimal opacity; // [0,1]
    bool clip_to_frame;
    SceneStyleBody body;
    bool operator==(const SceneStyle &) const = default;
};

// One immutable content revision (doc:45-47, schema:639-715).
struct SceneContent {
    std::string model_version;
    SceneId scene;
    SceneRevisionId revision;
    std::string label;
    std::vector<SceneOutput> intended_outputs;  // one or both, no repeats
    std::vector<std::string> required_features; // CapabilityIdentifier, unique
    SceneCanvas canvas;
    std::vector<NodeId> roots; // back to front
    std::vector<SceneNode> nodes;
    std::vector<SceneStyle> styles;
    // Exact distinct index of every direct external reference use elsewhere in the
    // content, media attachments included; no extra or missing entry (schema:685-691).
    std::vector<SceneReference> external_references;
    std::vector<SceneReference> media_attachments; // MediaAttachment (doc:184-186)
    bool operator==(const SceneContent &) const = default;
};

// Structural refusals in check order (val:187-207). Phase 2: model version first,
// then shapes, grammar, ranges and budgets. Phase 3: unique identities and local
// forest, then external typed index, then cross-field relations. A fault in an
// earlier phase is reported before any later-phase fault. Apart from the model version first,
// no order in phase 2 or in one phase 3 group is frozen in S1 (val:209-211; 433.11 N-8; 433.29).
enum class SceneContentFault : std::uint8_t {
    // Phase 2.
    unknown_model_version,
    empty_identity,
    invalid_text,           // not well-formed UTF-8 scalar values
    invalid_geometry,       // not a canonical FiniteDecimal spelling
    geometry_out_of_range,  // sign, positivity or [0,1] range of its field
    invalid_color,          // channel outside 0..255
    invalid_font_selection, // face other than 0 or weight outside 1..1000
    invalid_capability_identifier,
    duplicate_required_feature,
    invalid_intended_outputs,  // empty or repeated output
    wrong_reference_kind,      // a slot holds another kind (val:270)
    unknown_reference_version, // version or content_kind does not fit the kind
    too_many_nodes,
    too_many_styles,
    too_many_placements,
    too_many_references,
    too_many_required_features,
    identity_too_long,
    label_too_long,
    literal_text_too_long,
    geometry_too_long,
    aggregate_too_large,
    // Phase 3: identities and local forest (doc:54-59, doc:91-92).
    duplicate_node_id,
    duplicate_style_id,
    missing_node,        // root or child names no definition
    duplicate_placement, // placed twice or under a second parent
    containment_cycle,
    orphan_node,
    too_deep, // depth above 64 (doc:444)
    missing_style,
    incompatible_style,
    // Phase 3: external typed index (schema:690).
    reference_index_mismatch, // missing, extra or repeated index entry
    // Phase 3: cross-field relations.
    corner_radius_too_large,
};

struct SceneContentRefusal {
    SceneContentFault fault;
    bool operator==(const SceneContentRefusal &) const = default;
};

// Checks structure, identity bounds and reference form of one typed revision. It
// resolves no external reference and checks no output profile or feature registry:
// an unresolved reference or an unsupported well-formed feature stays a draft issue
// (doc:209-211, doc:227-228). Returns nullopt when the content is admissible.
[[nodiscard]] std::optional<SceneContentRefusal>
validate_scene_content(const SceneContent &content);

class SceneDocumentNotImplemented final : public std::logic_error {
  public:
    SceneDocumentNotImplemented()
        : std::logic_error("Scene documents are intentionally unimplemented; review tests first") {}
};
} // namespace subathon::server
