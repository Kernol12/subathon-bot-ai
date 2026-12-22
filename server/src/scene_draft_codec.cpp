// SPDX-License-Identifier: GPL-3.0-or-later
#include "scene_draft_codec.hpp"
#include <algorithm>
#include <subathon/server/scene_drafts.hpp>
#include <type_traits>

namespace subathon::server::scene_storage {
namespace {
using Limits = SceneStructureLimits;
void check(bool ok) {
    if (!ok)
        throw SceneDraftStorageError("Invalid stored scene content");
}

// One field traversal for both directions. The v1 tags are frozen in the order
// of the alternatives in sqlite-scene-drafts-v1 §3, including empty bodies.
template <bool reading> struct Codec {
    std::string_view input;
    QByteArray output{"SCD\1", 4};
    std::size_t bytes = Limits::aggregate_bytes;
    std::size_t placements = Limits::placements;
    std::size_t uses = Limits::reference_occurrences;
    bool index = false;

    unsigned number(std::size_t value, unsigned width, std::size_t maximum) {
        if constexpr (reading) {
            check(input.size() >= width);
            value = 0;
            for (unsigned i = 0; i < width; ++i)
                value = (value << 8) | static_cast<unsigned char>(input[i]);
            input.remove_prefix(width);
        } else {
            check(value <= maximum);
            for (unsigned i = width; i; --i)
                output.append(static_cast<char>(value >> (8 * (i - 1))));
        }
        check(value <= maximum);
        return static_cast<unsigned>(value);
    }

    void scalar(auto &v, unsigned maximum, unsigned width = 1) {
        using T = std::remove_cvref_t<decltype(v)>;
        const auto n = number(static_cast<std::size_t>(v), width, maximum);
        if constexpr (reading)
            v = static_cast<T>(n);
    }

    void text(auto &v, std::size_t limit) {
        const auto size = number(v.size(), 4, std::min(limit, bytes));
        bytes -= size;
        if constexpr (reading) {
            check(size <= input.size());
            v.assign(input.data(), size);
            input.remove_prefix(size);
        } else
            output.append(v.data(), size);
    }

    void list(auto &items, std::size_t limit, auto visit) {
        const auto count = number(items.size(), 4, limit);
        if constexpr (reading) {
            // Every element has at least one byte. Grow only after a complete element.
            check(count <= input.size());
            for (unsigned i = 0; i < count; ++i) {
                typename std::remove_reference_t<decltype(items)>::value_type item{};
                visit(item);
                items.push_back(std::move(item));
            }
        } else
            for (auto &item : items)
                visit(item);
    }

    void optional(auto &v, auto visit) {
        bool present = v.has_value();
        scalar(present, 1);
        if (present) {
            if constexpr (reading)
                v.emplace();
            visit(*v);
        }
    }

    template <std::size_t I = 0, class V> void select(V &v, unsigned tag) {
        if (tag == I)
            v.template emplace<I>();
        else if constexpr (I + 1 < std::variant_size_v<V>)
            select<I + 1>(v, tag);
    }

    void choice(auto &v, auto visit) {
        constexpr auto count = std::variant_size_v<std::remove_cvref_t<decltype(v)>>;
        const auto tag = number(v.index(), 1, count - 1);
        if constexpr (reading)
            select(v, tag);
        std::visit(visit, v);
    }

    void id(auto &v) { text(v.bytes, Limits::identity_bytes); }
    void decimals(auto &...v) { (text(v.spelling, Limits::geometry_bytes), ...); }
    void color(auto &v) {
        scalar(v.red, 255);
        scalar(v.green, 255);
        scalar(v.blue, 255);
        scalar(v.alpha, 255);
    }
    void reference(auto &v) {
        if (!index) {
            check(uses > 0);
            --uses;
        }
        scalar(v.kind, 13);
        text(v.version, scene_bindings_version.size());
        check(v.version == scene_bindings_version || v.version == scene_assets_version ||
              v.version == scene_announcement_binding_v2_version);
        text(v.resource_id, Limits::identity_bytes);
        text(v.definition_id, Limits::identity_bytes);
        optional(v.content_kind, [&](auto &kind) { scalar(kind, 1); });
    }
    void references(auto &items) {
        list(items, index ? Limits::index_entries : uses, [&](auto &v) { reference(v); });
    }
    void children(auto &items) {
        list(items, placements, [&](auto &v) {
            --placements;
            id(v);
        });
    }
    void node(auto &v) {
        id(v.id);
        text(v.label, Limits::label_bytes);
        auto &f = v.frame;
        decimals(f.x, f.y, f.width, f.height, f.pivot_x, f.pivot_y, f.scale_x, f.scale_y,
                 f.rotation);
        scalar(v.locked, 1);
        check(uses > 0);
        --uses;
        id(v.style);
        auto slot = [&](auto &body) {
            if constexpr (std::is_same_v<std::remove_cvref_t<decltype(body)>, SceneReference>)
                reference(body);
        };
        choice(v.attachment, slot);
        choice(v.visibility, slot);
        references(v.animations);
        choice(v.content, [&](auto &body) {
            using T = std::remove_cvref_t<decltype(body)>;
            if constexpr (std::is_same_v<T, TextContent>)
                choice(body.content, [&](auto &part) {
                    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(part)>, LiteralText>)
                        text(part.text, Limits::literal_text_bytes);
                    else
                        reference(part);
                });
            else if constexpr (std::is_same_v<T, GroupContent>)
                children(body.children);
            else if constexpr (std::is_same_v<T, ImageContent>)
                reference(body.asset);
            else if constexpr (!std::is_same_v<T, ShapeContent>)
                reference(body.binding);
        });
    }

    void font(auto &v) {
        reference(v.font);
        scalar(v.face, 0);
        scalar(v.slant, 2);
        scalar(v.weight, 1000, 2);
        check(v.weight > 0);
    }
    void stroke(auto &v) {
        color(v.color);
        decimals(v.width);
    }
    void style(auto &v) {
        id(v.id);
        decimals(v.opacity);
        scalar(v.clip_to_frame, 1);
        choice(v.body, [&](auto &b) {
            using T = std::remove_cvref_t<decltype(b)>;
            if constexpr (std::is_same_v<T, TextStyle>) {
                color(b.foreground);
                decimals(b.size);
                scalar(b.horizontal, 2);
                scalar(b.vertical, 2);
                scalar(b.wrapping, 1);
                scalar(b.overflow, 1);
                font(b.primary_font);
                optional(b.fallback_font, [&](auto &item) { font(item); });
            } else if constexpr (std::is_same_v<T, VisualStyle>) {
                scalar(b.fit, 2);
                decimals(b.align_x, b.align_y);
            } else if constexpr (std::is_same_v<T, RectangleStyle> ||
                                 std::is_same_v<T, EllipseStyle>) {
                choice(b.fill, [&](auto &fill) {
                    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(fill)>, Rgba>)
                        color(fill);
                });
                optional(b.stroke, [&](auto &item) { stroke(item); });
                if constexpr (std::is_same_v<T, RectangleStyle>)
                    decimals(b.corner_radius);
            } else if constexpr (std::is_same_v<T, LineStyle>) {
                decimals(b.from_x, b.from_y, b.to_x, b.to_y);
                stroke(b.stroke);
            } else if constexpr (!std::is_same_v<T, GroupStyle>)
                reference(b.layout);
        });
    }

    void scene(auto &v) {
        text(v.model_version, scene_document_model_version.size());
        check(v.model_version == scene_document_model_version);
        id(v.scene);
        id(v.revision);
        text(v.label, Limits::label_bytes);
        list(v.intended_outputs, 2, [&](auto &item) { scalar(item, 1); });
        check(!v.intended_outputs.empty());
        list(v.required_features, Limits::required_features, [&](auto &item) { text(item, 64); });
        auto &c = v.canvas;
        decimals(c.width, c.height);
        scalar(c.fit, 2);
        decimals(c.align_x, c.align_y);
        scalar(c.clip, 1);
        children(v.roots);
        list(v.nodes, Limits::nodes, [&](auto &item) { node(item); });
        list(v.styles, Limits::styles, [&](auto &item) { style(item); });
        index = true;
        references(v.external_references);
        index = false;
        references(v.media_attachments);
    }
};
} // namespace

QByteArray encode(const SceneContent &content) {
    check(!validate_scene_content(content));
    Codec<false> encoder{};
    encoder.scene(content);
    return std::move(encoder.output);
}

SceneContent decode(const QByteArray &data) {
    check(data.startsWith("SCD\1"));
    Codec<true> decoder{
        std::string_view(data.constData() + 4, static_cast<std::size_t>(data.size() - 4))};
    SceneContent content{};
    decoder.scene(content);
    check(decoder.input.empty() && encode(content) == data);
    return content;
}
} // namespace subathon::server::scene_storage
