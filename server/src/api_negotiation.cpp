// SPDX-License-Identifier: GPL-3.0-or-later
// API-004 (#284): the api.v1 negotiation processor. Phase order (reference-http-v1 §4, with
// the http-api-v1 §3 substitutions): semantic header preflight 431, body 413, aggregate 431;
// conditionals 400; representation 415/415/406; correlation 400; JSON scan 413/400; closed
// schema 400; Origin and marker 403; version 409; capabilities 422; then 200. Every failure
// before the correlation check carries a null correlation.
#include <subathon/server/api_negotiation.hpp>

#include "public_reply.hpp"
#include "server_file_json.hpp"

#include <algorithm>
#include <optional>

namespace subathon::server::api_negotiation {
namespace {
namespace pr = public_reply;
namespace sj = server_file_json;

// reference-http-v1 §4 "Imported transport limits", the complete application semantic
// request and "JSON request scan".
constexpr std::size_t field_count = 64, field_bytes = 4096, header_bytes = 4096;
constexpr std::size_t semantic_bytes = 4096, body_bytes = 4096, origin_bytes = 1024;
constexpr std::size_t list_entries = 16;
const sj::Bounds scan{4, 128, list_entries, 10, 1024, 512, 64};
constexpr std::string_view api_v1 = "api.v1";

// ProtocolIdentifier / CapabilityIdentifier: [a-z][a-z0-9_.-]{0,63} (reference-http-v1 §2).
bool identifier(std::string_view s) {
    if (s.empty() || s.size() > 64 || s[0] < 'a' || s[0] > 'z')
        return false;
    return std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
    });
}
std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
        s.remove_suffix(1);
    return s;
}
// How often `name` occurs (case-insensitive) and its first value, trimmed.
struct Occurrence {
    std::size_t count = 0;
    std::string_view value;
};
Occurrence occurrence(const Request &r, std::string_view name) {
    Occurrence out;
    for (const auto &f : r.fields)
        if (pr::same_ascii(f.name, name) && out.count++ == 0)
            out.value = trim(f.value);
    return out;
}
bool conditional(std::string_view name) {
    return pr::same_ascii(name, "range") ||
           (name.size() >= 3 && pr::same_ascii(name.substr(0, 3), "if-"));
}
// CorrelationReference: even lowercase hex, 2..512 characters (reference-http-v1 §1).
bool correlation_reference(std::string_view v) {
    return v.size() >= 2 && v.size() <= 512 && v.size() % 2 == 0 &&
           std::all_of(v.begin(), v.end(),
                       [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// Phase 1 at the application boundary: header bounds 431, then body 413, then the complete
// semantic projection 431. A header overage wins over a simultaneous body overage.
std::optional<Reply> preflight(const Request &r) {
    std::size_t h = 2;
    if (r.fields.size() > field_count)
        return pr::failure(431, "resource_limit");
    for (const auto &f : r.fields) {
        if (f.name.size() + f.value.size() > field_bytes)
            return pr::failure(431, "resource_limit");
        h += f.name.size() + f.value.size() + 4;
    }
    const auto head = r.method.size() + r.target.size() + 12 + h;
    if (h > header_bytes || head > semantic_bytes)
        return pr::failure(431, "resource_limit");
    if (r.body.size() > body_bytes)
        return pr::failure(413, "resource_limit");
    if (head + r.body.size() > semantic_bytes)
        return pr::failure(431, "resource_limit");
    return std::nullopt;
}

// Phase 3: conditionals, then Content-Type, Content-Encoding and Accept (reference §1).
std::optional<Reply> representation(const Request &r) {
    if (std::any_of(r.fields.begin(), r.fields.end(),
                    [](const Field &f) { return conditional(f.name); }))
        return pr::failure(400, "invalid_primitive");
    const auto type = occurrence(r, "content-type");
    if (type.count != 1 || !pr::same_ascii(type.value, "application/json"))
        return pr::failure(415, "invalid_primitive");
    const auto encoding = occurrence(r, "content-encoding");
    if (encoding.count > 1 || (encoding.count == 1 && !pr::same_ascii(encoding.value, "identity")))
        return pr::failure(415, "invalid_primitive");
    const auto accept = occurrence(r, "accept");
    if (accept.count > 1 || (accept.count == 1 && accept.value != "*/*" &&
                             !pr::same_ascii(accept.value, "application/json")))
        return pr::failure(406, "invalid_primitive");
    return std::nullopt;
}

// A closed-schema identifier list: an array of `minimum`..16 unique identifiers.
std::optional<std::vector<std::string>> identifiers(const sj::Value &v, std::size_t minimum) {
    if (v.kind != sj::Value::Kind::array || v.items.size() < minimum ||
        v.items.size() > list_entries)
        return std::nullopt;
    std::vector<std::string> out;
    for (const auto &item : v.items) {
        if (item.kind != sj::Value::Kind::string || !identifier(item.text) ||
            std::find(out.begin(), out.end(), item.text) != out.end())
            return std::nullopt;
        out.push_back(item.text);
    }
    return out;
}

std::string success_body(const std::vector<std::string> &capabilities) {
    std::string body = R"({"selected_version":"api.v1","capabilities":[)";
    for (std::size_t i = 0; i < capabilities.size(); ++i)
        body += (i ? R"(,")" : R"(")") + capabilities[i] + '"';
    return body + "]}";
}

Reply negotiate_checked(const Profile &profile, const Request &r) {
    if (auto refused = preflight(r))
        return *refused;
    if (auto refused = representation(r))
        return *refused;
    const auto supplied = occurrence(r, "x-subathon-correlation-id");
    if (supplied.count > 1 || (supplied.count == 1 && !correlation_reference(supplied.value)))
        return pr::failure(400, "invalid_primitive");
    const std::string_view correlation = supplied.count ? supplied.value : std::string_view{};

    // Phase 4: the bounded scan of the shared strict reader (D8), then the closed schema.
    const auto parsed = sj::parse(
        QByteArrayView(reinterpret_cast<const char *>(r.body.data()), qsizetype(r.body.size())),
        scan);
    if (const auto *fault = std::get_if<sj::Fault>(&parsed)) {
        switch (*fault) {
        case sj::Fault::depth:
        case sj::Fault::limit:
            return pr::failure(413, "resource_limit", correlation);
        case sj::Fault::encoding:
            return pr::failure(400, "invalid_encoding", correlation);
        case sj::Fault::syntax:
            break;
        }
        return pr::failure(400, "invalid_json", correlation);
    }
    const auto &top = std::get<sj::Value>(parsed);
    const sj::Value *versions = nullptr, *required = nullptr;
    if (top.kind == sj::Value::Kind::object && top.members.size() == 2)
        for (const auto &m : top.members) {
            if (m.key == "supported_versions")
                versions = &m.value;
            else if (m.key == "required_capabilities")
                required = &m.value;
        }
    const auto offered = versions ? identifiers(*versions, 1) : std::nullopt;
    const auto needed = required ? identifiers(*required, 0) : std::nullopt;
    if (!offered || !needed)
        return pr::failure(400, "invalid_primitive", correlation);

    // Public POST Origin and optional marker (reference-http-v1 §3).
    const auto origin = occurrence(r, "origin");
    if (origin.count > 1 || (origin.count == 1 && origin.value != profile.origin()))
        return pr::failure(403, "not_authorized", correlation);
    const auto marker = occurrence(r, "x-subathon-csrf");
    if (marker.count > 1 || (marker.count == 1 && marker.value != "1"))
        return pr::failure(403, "not_authorized", correlation);

    // Selection: the preference list is [api.v1] or empty, then every required capability.
    if (!profile.serving() || std::find(offered->begin(), offered->end(), api_v1) == offered->end())
        return pr::failure(409, "incompatible_version", correlation, true);
    const auto &advertised = profile.advertised();
    for (const auto &capability : *needed)
        if (std::find(advertised.begin(), advertised.end(), capability) == advertised.end())
            return pr::failure(422, "unsupported_capability", correlation, true);

    Reply reply{200, {pr::no_store, pr::json, pr::nosniff}, success_body(advertised)};
    if (!correlation.empty())
        reply.headers.push_back({std::string(pr::correlation_header), std::string(correlation)});
    return reply;
}

// An HTTPS origin: "https://" and a nonempty lowercase host[:port], at most 1024 bytes.
bool https_origin(std::string_view o) {
    constexpr std::string_view scheme = "https://";
    if (o.size() > origin_bytes || o.size() <= scheme.size() ||
        o.substr(0, scheme.size()) != scheme)
        return false;
    const auto authority = o.substr(scheme.size());
    return std::all_of(authority.begin(), authority.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ||
               c == ':' || c == '[' || c == ']';
    });
}

} // namespace

std::variant<Profile, ProfileFailure>
make_profile(bool serving, std::span<const std::string_view> enabled, std::string_view origin) {
    for (std::size_t i = 0; i < enabled.size(); ++i) {
        if (!identifier(enabled[i]))
            return ProfileFailure::invalid_identifier;
        if (std::find(registry.begin(), registry.end(), enabled[i]) == registry.end())
            return ProfileFailure::unregistered;
        if (std::find(enabled.begin(), enabled.begin() + std::ptrdiff_t(i), enabled[i]) !=
            enabled.begin() + std::ptrdiff_t(i))
            return ProfileFailure::duplicate;
    }
    if (!https_origin(origin))
        return ProfileFailure::invalid_origin;
    Profile profile;
    profile.serving_ = serving;
    profile.origin_ = std::string(origin);
    for (const auto entry : registry) // registry order (D6)
        if (std::find(enabled.begin(), enabled.end(), entry) != enabled.end())
            profile.advertised_.emplace_back(entry);
    return profile;
}

Reply negotiate(const Profile &profile, const Request &request) {
    try {
        return negotiate_checked(profile, request);
    } catch (...) {
        // Only allocation can throw here. No envelope is fabricated (reference-http-v1 §1):
        // status 0 makes the host close the peer without output.
        return {};
    }
}

} // namespace subathon::server::api_negotiation
