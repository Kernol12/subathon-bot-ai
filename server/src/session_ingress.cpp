// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-010 S3 (#893) ingress binding. Order per request (contract r2 l.57-60):
// start fence pins the current snapshot -> capture checks the registry, exact
// registration and trust facts -> reference media/primitive checks -> one S1
// preparation -> (route 1-A, #1129: the AUTH hook on an AUTH route; #1266: or on a guarded
// route, with the guarded decoder) -> release retires raw
// and hands off only on a clean disposition.
#include "session_ingress.hpp"

#include "bounded_http_auth_credits.hpp"
#include "session_ingress_fence.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <string_view>

namespace subathon::server::session_ingress {
namespace {
using namespace std::literals;
using session_policy::Facts;

bool ascii_equal(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        auto x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z')
            x = static_cast<char>(x + 32);
        if (y >= 'A' && y <= 'Z')
            y = static_cast<char>(y + 32);
        if (x != y)
            return false;
    }
    return true;
}

// The admitted single-hop edge vector (#888 stock profile): one occurrence each of Host
// and the X-Forwarded-* fields, no `Forwarded`. Via (I23, ruling 593.2 Q3): the edge
// appends `Via: 1.1 Caddy` after every incoming Via it keeps (ST l.172), so the LAST
// occurrence must be exactly that value; earlier ones are counted with no value rule,
// no uniqueness and no trust. Any other count or value is not proven.
struct Vector {
    unsigned host = 0, via = 0, proto = 0, forwarded_host = 0, forwarded_for = 0, forwarded = 0;
    std::string_view last_via;
    bool values = true;
};

// Field occurrences resolved into the arena; empty on any out-of-bounds record.
struct Fields {
    std::array<AccountHeaderView, 64> views{};
    std::size_t count = 0;
    bh::U64 projection = 0;
    bool valid = false;
};
Fields resolve(const bh::RequestView &r) noexcept {
    Fields out;
    out.projection = r.method.size() + r.escaped_target.size() + 12 + 2;
    if (r.fields.size() > out.views.size())
        return out;
    const auto *arena = reinterpret_cast<const char *>(r.arena.data());
    for (const auto &f : r.fields) {
        if (bh::U64(f.name) + f.name_size > r.arena.size() ||
            bh::U64(f.value) + f.value_size > r.arena.size())
            return out;
        out.views[out.count++] = {{arena + f.name, f.name_size}, {arena + f.value, f.value_size}};
        out.projection += f.name_size + f.value_size + 4;
    }
    out.valid = true;
    return out;
}

bool numeric_address(std::string_view value) noexcept {
    std::array<char, 46> text{};
    std::array<unsigned char, 16> bytes{};
    if (value.empty() || value.size() >= text.size())
        return false;
    std::copy(value.begin(), value.end(), text.begin());
    return ::inet_pton(AF_INET, text.data(), bytes.data()) == 1 ||
           ::inet_pton(AF_INET6, text.data(), bytes.data()) == 1;
}

// Exact registration and trust facts of the pinned snapshot (r2 l.45-47). The method is GET,
// or POST on an AUTH route or a protected POST route (`post_method`, route 1-A §R4 and #1463
// "Methods and bodies").
bool bound(const Facts &f, std::span<const std::pair<std::string, std::string>> routes,
           const ac::CaptureView &view, const Fields &fields, bool post_method) noexcept {
    const auto &r = view.request;
    const auto &n = view.native;
    if (f.listener != n.listener || f.routes.size() != routes.size() ||
        r.route_index >= routes.size() || routes[r.route_index].first != r.method ||
        routes[r.route_index].second != r.escaped_target ||
        r.method != (post_method ? "POST"sv : "GET"sv))
        return false;
    for (std::size_t i = 0; i < routes.size(); ++i)
        if (f.routes[i].method != routes[i].first || f.routes[i].target != routes[i].second)
            return false;
    const std::string_view peer(n.peer_address.data());
    bool listed = false;
    for (const auto &p : f.peers)
        listed |= p == peer;
    if (!listed || f.address != peer || f.mode != Facts::Mode::proxied || !f.forwarded_metadata ||
        !f.origin.starts_with("https://"sv))
        return false;
    const auto authority = std::string_view(f.origin).substr(8);
    Vector v;
    for (std::size_t i = 0; i < fields.count; ++i) {
        const auto [name, value] = fields.views[i];
        if (ascii_equal(name, "host"))
            ++v.host, v.values &= ascii_equal(value, authority);
        else if (ascii_equal(name, "via"))
            ++v.via, v.last_via = value;
        else if (ascii_equal(name, "x-forwarded-proto"))
            ++v.proto, v.values &= value == "https"sv;
        else if (ascii_equal(name, "x-forwarded-host"))
            ++v.forwarded_host, v.values &= ascii_equal(value, authority);
        else if (ascii_equal(name, "x-forwarded-for"))
            ++v.forwarded_for, v.values &= numeric_address(value);
        else if (ascii_equal(name, "forwarded"))
            ++v.forwarded;
    }
    return v.values && v.host == 1 && v.via >= 1 && v.last_via == "1.1 Caddy"sv && v.proto == 1 &&
           v.forwarded_host == 1 && v.forwarded_for == 1 && v.forwarded == 0;
}

// Reference GET media then primitive checks (r2 l.111, R2 order 415 before 400). An AUTH
// route carries a body; the AUTH hook bounds it (route 1-A §R4 "Methods and bodies"). A
// protected POST route (`post`, #1463) carries a body that the foundation bounds and the
// transport reads, with exactly one Content-Type `application/json` (reference-http-v1 l.82-85).
std::optional<ReferenceRefusal> reference(const bh::RequestView &r, const Fields &fields, bool auth,
                                          bool post) noexcept {
    // #560 (advisor 560.4, reference-http-v1 section 4 phase 3), GET only: no If-* or Range field.
    for (std::size_t i = 0; !auth && i < fields.count; ++i) {
        const auto name = fields.views[i].name;
        if (ascii_equal(name, "range") ||
            (name.size() >= 3 && ascii_equal(name.substr(0, 3), "if-")))
            return ReferenceRefusal::invalid_primitive;
    }
    unsigned encodings = 0;
    bool identity = true;
    for (std::size_t i = 0; i < fields.count; ++i)
        if (ascii_equal(fields.views[i].name, "content-encoding"))
            ++encodings, identity &= ascii_equal(fields.views[i].value, "identity");
    if (encodings > 1 || !identity)
        return ReferenceRefusal::unsupported_media;
    // #560 (560.4): no Content-Type on the GET. #1463: exactly one OWS-trimmed, case-insensitive
    // `application/json` without parameters on a protected POST.
    unsigned types = 0;
    bool json = true;
    for (std::size_t i = 0; !auth && i < fields.count; ++i) {
        if (!ascii_equal(fields.views[i].name, "content-type"))
            continue;
        if (!post)
            return ReferenceRefusal::invalid_primitive;
        auto value = fields.views[i].value;
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
            value.remove_prefix(1);
        while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
            value.remove_suffix(1);
        ++types, json &= ascii_equal(value, "application/json");
    }
    if (post && (types != 1 || !json))
        return ReferenceRefusal::unsupported_media;
    if (!auth && !post && !r.body.empty())
        return ReferenceRefusal::invalid_primitive;
    // #560 (560.4, reference-http-v1 section 1): at most one correlation field on the GET, its
    // OWS-trimmed value even lowercase hex of 2..512 characters.
    unsigned correlations = 0;
    for (std::size_t i = 0; !auth && i < fields.count; ++i) {
        if (!ascii_equal(fields.views[i].name, "x-subathon-correlation-id"))
            continue;
        auto value = fields.views[i].value;
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
            value.remove_prefix(1);
        while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
            value.remove_suffix(1);
        if (++correlations > 1 || value.size() < 2 || value.size() > 512 || value.size() % 2 ||
            !std::all_of(value.begin(), value.end(),
                         [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
            return ReferenceRefusal::invalid_primitive;
    }
    return std::nullopt;
}

// One synchronous source read over the scoped views; any later read is unavailable.
class Source final : public AccountIngressSource {
  public:
    Source(const Facts &facts, std::string_view reference, std::string_view method,
           const Fields &fields) noexcept
        : facts_(facts),
          view_{method, facts.origin, reference, {fields.views.data(), fields.count}} {}
    AccountIngressRead read_current(const AccountTransportLimits &limits) override {
        if (std::exchange(read_, true) || !(limits == facts_.limits))
            return AccountIngressUnavailable{};
        return view_;
    }

  private:
    const Facts &facts_;
    AccountIngressView view_;
    bool read_ = false;
};

// Exactly one registry entry for `id`, carrying the running hash (893.3).
bool admitted(std::span<const std::pair<session_policy::Identity, Sha256>> entries,
              session_policy::Identity id, const Sha256 &running) noexcept {
    unsigned matches = 0;
    bool equal = false;
    for (const auto &[entry, hash] : entries)
        if (entry == id)
            ++matches, equal = hash == running;
    return matches == 1 && equal;
}
} // namespace

std::unique_ptr<Binding> Binding::install(bh::Foundation &foundation,
                                          std::span<const bh::Route> routes,
                                          AdmittedRegistry registry) {
    std::unique_ptr<Binding> binding;
    try {
        if (routes.empty())
            return {};
        binding.reset(new Binding);
        for (const auto &r : routes)
            binding->routes_.emplace_back(r.method, r.target);
        binding->registry_ = std::move(registry);
        binding->scopes_.resize(bh::ingress::slots(foundation));
    } catch (...) {
        return {};
    }
    // #1127 (C:84): the AUTH capture credits count this binding's AUTH and guarded routes,
    // which install_auth fills before listener registration (none until then).
    const auto auth_route = [](const void *owner, std::uint32_t route) noexcept {
        const auto &b = *static_cast<const Binding *>(owner);
        const auto listed = [&](const std::vector<std::uint32_t> &list) {
            return std::ranges::find(list, route) != list.end();
        };
        return b.auth_.has_value() && (listed(b.auth_routes_) || listed(b.guarded_routes_));
    };
    if (!std::holds_alternative<bh::Done>(
            bh::ingress::install_fence(foundation, {binding.get(), start, retired})))
        return {};
    if (!std::holds_alternative<bh::Done>(
            bh::auth_credits::install(foundation, {binding.get(), auth_route}))) {
        (void)bh::ingress::install_fence(foundation, {}); // cold unwind, nothing dangles
        return {};
    }
    if (!std::holds_alternative<bh::Done>(ac::install(foundation, {binding.get(), capture}))) {
        (void)bh::auth_credits::install(foundation, {}); // cold unwind, nothing dangles
        (void)bh::ingress::install_fence(foundation, {});
        return {};
    }
    return binding;
}

void Binding::publish(session_policy::Pin pin) noexcept { current_.store(std::move(pin)); }
void Binding::suspend() noexcept { current_.store(nullptr); }

void Binding::start(void *owner, bh::U64 slot, bh::U64 connection, bh::U64 sequence) noexcept {
    auto &b = *static_cast<Binding *>(owner);
    if (slot >= b.scopes_.size())
        return;
    auto &s = b.scopes_[slot];
    s.live = true;
    s.connection = connection;
    s.sequence = sequence;
    s.pin = b.current_.load(); // null while unpublished or suspended
    s.handoff.reset();
}
void Binding::retired(void *owner, bh::U64 slot) noexcept {
    auto &b = *static_cast<Binding *>(owner);
    if (slot >= b.scopes_.size())
        return;
    auto &s = b.scopes_[slot];
    s.live = false;
    s.pin.reset();
    s.handoff.reset();
}
Binding::Scope *Binding::find(bh::U64 connection, bh::U64 sequence) noexcept {
    for (auto &s : scopes_)
        if (s.live && s.connection == connection && s.sequence == sequence)
            return &s;
    return nullptr;
}

void Binding::capture(void *owner, ac::CaptureLease lease) {
    // A refused visit leaves no handoff; the lease is revoked when capture returns.
    (void)lease.with_capture(owner, visit);
}
void Binding::visit(void *owner, ac::CaptureView view) {
    auto &b = *static_cast<Binding *>(owner);
    const auto &n = view.native;
    auto *scope = b.find(n.connection, n.request_sequence);
    if (!scope) // no request-start scope: absent association, nothing to hand off
        return;
    const auto fields = resolve(view.request);
    Handoff h{AccountTransportResult{AccountTransportFailure::ingress_unavailable},
              {scope->pin, n.listener, n.connection, n.request_sequence, n.peer_address,
               n.peer_port, view.request.fields.size(), fields.projection}};
    if (const auto &pin = scope->pin) {
        const auto &f = pin->facts;
        if (!admitted(b.registry_.artifacts, f.native_artifact, n.artifact_sha256) ||
            !admitted(b.registry_.profiles, f.profile, n.profile_sha256))
            return; // unadmitted running artifact/profile: no handoff (893.3)
        // Route 1-A: an AUTH route of either list (#1266: the guarded routes are AUTH routes).
        const auto listed = [&](const std::vector<std::uint32_t> &list) {
            return std::ranges::find(list, view.request.route_index) != list.end();
        };
        const bool guarded = b.auth_ && listed(b.guarded_routes_);
        const bool auth = b.auth_ && (guarded || listed(b.auth_routes_));
        // #1463: a protected POST route (never an AUTH route); no AUTH hook runs for it.
        const bool post = !auth && listed(b.post_routes_);
        if (fields.valid && bound(f, b.routes_, view, fields, auth || post)) {
            if (const auto refusal = reference(view.request, fields, auth, post)) {
                h.outcome = *refusal;
            } else {
                Source source(f, pin->reference, view.request.method, fields);
                h.outcome = prepare_account_transport(
                    source, f.routes[view.request.route_index].purpose, f.limits);
                // Route 1-A (§R4): the AUTH hook after the registry, `bound` and guard checks,
                // inside the live scope; it reads the body once and records only the handle.
                const auto *result = std::get_if<AccountTransportResult>(&h.outcome);
                if (auth && result && !std::holds_alternative<AccountTransportFailure>(*result))
                    h.job = b.auth_->run(pin, b.current_.load(),
                                         std::as_bytes(std::span(view.request.body)), guarded);
            }
        }
    }
    scope->handoff = std::move(h);
}

bool Binding::install_auth(std::vector<std::uint32_t> routes, AuthHook hook,
                           std::vector<std::uint32_t> guarded_routes) {
    const auto outside = [&](auto r) { return r >= routes_.size(); };
    const auto both = [&](auto r) { return std::ranges::find(routes, r) != routes.end(); };
    if (auth_ || !hook.decoder || !hook.port || (!guarded_routes.empty() && !hook.guarded) ||
        std::ranges::any_of(routes, outside) || std::ranges::any_of(guarded_routes, outside) ||
        std::ranges::any_of(guarded_routes, both))
        return false;
    auth_routes_ = std::move(routes);
    guarded_routes_ = std::move(guarded_routes);
    auth_ = std::move(hook);
    return true;
}

bool Binding::install_protected_post(std::vector<std::uint32_t> routes) {
    const auto refused = [&](std::uint32_t r) {
        return r >= routes_.size() || std::ranges::find(auth_routes_, r) != auth_routes_.end() ||
               std::ranges::find(guarded_routes_, r) != guarded_routes_.end();
    };
    if (!post_routes_.empty() || routes.empty() || std::ranges::any_of(routes, refused))
        return false;
    post_routes_ = std::move(routes);
    return true;
}

std::optional<Handoff> Binding::release(bh::Request &request) noexcept {
    const auto disposition = bh::ingress::retire(request);
    auto *scope = find(disposition.connection, disposition.sequence);
    if (!scope)
        return std::nullopt;
    auto handoff = std::exchange(scope->handoff, std::nullopt);
    scope->live = false; // revoke before any publication of the result
    scope->pin.reset();
    if (!disposition.clean)
        return std::nullopt;
    return handoff;
}
} // namespace subathon::server::session_ingress
