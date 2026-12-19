// SPDX-License-Identifier: GPL-3.0-or-later
// API-010 (#560): the reference.v1 negotiate processor, reference-http-v1 (RH) §4 phases 3-4
// for POST /api/reference/v1/negotiate. Phase order: conditionals 400; representation
// 415/415/406; correlation 400; whole body 413; JSON scan 413/400; closed schema 400; Origin
// and marker 403; version 409; capability 422; then 200. Phases 1-2 (field, head and complete
// semantic bounds) are the transport's. Every failure before the correlation check carries a
// null correlation (RH §1). The api.v1 processor (api_negotiation.cpp) follows the same order
// for its own package; it stays separate (#280).
#include <subathon/server/reference_http.hpp>

#include "public_reply.hpp"
#include "server_file_json.hpp"

#include <algorithm>

namespace subathon::server::reference_http {
namespace {
namespace an = api_negotiation;
namespace pr = public_reply;
namespace sj = server_file_json;

// RH §4 "JSON request scan": body 4096; depth 4, 128 values, 16 array items, 10 members, raw
// token 1024, decoded string 512, member name 64.
constexpr std::size_t body_bytes = 4096, list_entries = 16;
const sj::Bounds scan{4, 128, list_entries, 10, 1024, 512, 64};

// ProtocolIdentifier / CapabilityIdentifier: [a-z][a-z0-9_.-]{0,63} (RH §2).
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
Occurrence occurrence(const an::Request &r, std::string_view name) {
    Occurrence out;
    for (const auto &f : r.fields)
        if (pr::same_ascii(f.name, name) && out.count++ == 0)
            out.value = trim(f.value);
    return out;
}
// RH §1: no If-* or Range field.
bool conditional(std::string_view name) {
    return pr::same_ascii(name, "range") ||
           (name.size() >= 3 && pr::same_ascii(name.substr(0, 3), "if-"));
}
// CorrelationReference: even lowercase hex, 2..512 characters (RH §1).
bool correlation_reference(std::string_view v) {
    return v.size() >= 2 && v.size() <= 512 && v.size() % 2 == 0 &&
           std::all_of(v.begin(), v.end(),
                       [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// Phase 3: conditionals, then Content-Type, Content-Encoding and Accept (RH §1).
std::optional<an::Reply> representation(const an::Request &r) {
    if (std::any_of(r.fields.begin(), r.fields.end(),
                    [](const an::Field &f) { return conditional(f.name); }))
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

an::Reply negotiate_checked(const Profile &profile, const an::Request &r) {
    if (auto refused = representation(r))
        return *refused;
    const auto supplied = occurrence(r, pr::correlation_header);
    if (supplied.count > 1 || (supplied.count == 1 && !correlation_reference(supplied.value)))
        return pr::failure(400, "invalid_primitive");
    const std::string_view correlation = supplied.count ? supplied.value : std::string_view{};

    // Phase 4: the whole body, the bounded scan of the shared strict reader, the closed schema.
    if (r.body.size() > body_bytes)
        return pr::failure(413, "resource_limit", correlation);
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

    // Public POST Origin and optional marker (RH §3).
    const auto origin = occurrence(r, "origin");
    if (origin.count > 1 || (origin.count == 1 && origin.value != profile.origin))
        return pr::failure(403, "not_authorized", correlation);
    const auto marker = occurrence(r, "x-subathon-csrf");
    if (marker.count > 1 || (marker.count == 1 && marker.value != "1"))
        return pr::failure(403, "not_authorized", correlation);

    // Selection (RH §2): the preference list is [reference.v1] or empty; then every required
    // capability against the enabled set, which is the timer capability or nothing.
    if (!profile.serving || std::find(offered->begin(), offered->end(), version) == offered->end())
        return pr::failure(409, "incompatible_version", correlation, true);
    for (const auto &capability : *needed)
        if (!profile.timer_enabled || capability != timer_capability)
            return pr::failure(422, "unsupported_capability", correlation, true);

    an::Reply reply{
        200,
        {pr::no_store, pr::json, pr::nosniff},
        R"({"selected_version":")" + std::string(version) + R"(","capabilities":[)" +
            (profile.timer_enabled ? '"' + std::string(timer_capability) + '"' : std::string()) +
            "]}"};
    if (!correlation.empty())
        reply.headers.push_back({std::string(pr::correlation_header), std::string(correlation)});
    return reply;
}

} // namespace

an::Reply negotiate(const Profile &profile, const an::Request &request) {
    try {
        return negotiate_checked(profile, request);
    } catch (...) {
        // Only allocation can throw here. No envelope is fabricated (RH §1): status 0 makes the
        // host close the peer without output.
        return {};
    }
}

} // namespace subathon::server::reference_http
