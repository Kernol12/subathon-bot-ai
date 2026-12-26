// SPDX-License-Identifier: GPL-3.0-or-later
#include "api_host_internal.hpp"
#include "auth_transport.hpp"
#include "overlay_transport.hpp"
#include "protected_commands.hpp"
#include "protected_post.hpp"
#include "public_reply.hpp"
#include "session_access.hpp"
#include "session_host.hpp"
#include "startup_custody.hpp"
#include <QMetaObject>
#include <QObject>
#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cstring>
#include <drogon/BoundedHttp.h>
#include <drogon/drogon.h>
#include <filesystem>
#include <mutex>
#include <subathon/server/api_host_drogon.hpp>
#include <subathon/server/bounded_http.hpp>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <trantor/net/EventLoop.h>
#include <unistd.h>

namespace subathon::server::api_host {
namespace {
namespace bh = bounded_http;
namespace fs = std::filesystem;
namespace sc = startup_custody;
namespace sa = session_access;
namespace si = session_ingress;
namespace pc = protected_commands;
namespace at = auth_transport;
namespace pp = protected_post;
namespace ot = overlay_transport;
// #264: the identity of the foundation's one HTTP listener registration, which the binding
// compares with the deployment facts.
constexpr session_policy::Identity http_listener = 1;
// #1463 (reference-http-v1 l.256-258): the body ceiling of a POST command route.
constexpr bh::U64 post_body_bytes = 4096;

struct ListenerSocket {
    int fd;
    const std::string &configured;

    sc::SocketEndpoint endpoint() const {
        sockaddr_storage storage{};
        socklen_t bytes = sizeof(storage);
        if (::getsockname(fd, reinterpret_cast<sockaddr *>(&storage), &bytes) ||
            (storage.ss_family != AF_INET && storage.ss_family != AF_INET6))
            return {};
        const auto actual = storage.ss_family == AF_INET6
            ? trantor::InetAddress(*reinterpret_cast<const sockaddr_in6 *>(&storage))
            : trantor::InetAddress(*reinterpret_cast<const sockaddr_in *>(&storage));
        const trantor::InetAddress expected(configured, 0, configured.find(':') != std::string::npos);
        if (actual.family() != expected.family() || actual.toIp() != expected.toIp())
            return {};
        return {configured, actual.toPort()};
    }

    bool verify_options() const {
        int zero = 0, reuse = 0, address = 0;
        socklen_t length = sizeof(int);
        return !::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &zero, sizeof(zero)) &&
               !::getsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &reuse, &length) && !reuse &&
               !::getsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &address, &length) && address == 1;
    }
};
template <class T> bool ok(const bh::Result<T> &r) { return std::holds_alternative<T>(r); }
struct ConnectionRecord {
    const void *identity = nullptr;
    std::optional<PeerLease> host;
    std::optional<bh::Peer> peer;
    std::optional<bh::Wake> wake;
    std::optional<bh::Request> request;
    native_ws::Connection native;
    std::vector<std::optional<ResponseLease>> mail;
    // #264: the one protected request awaiting its access reply from the Qt owner. The ticket
    // names that request; a reply for another ticket is dropped. Guarded by mutex_. #560: on a
    // command route the access step gives the Host command's input instead of a reply.
    std::uint64_t access_ticket = 0;
    std::optional<pc::Access> access_reply;
    // #560, #982: the command or overlay route whose in-flight place this request holds.
    // IO owner only.
    std::optional<std::size_t> gate;
    // #1463: the request is on a POST command route; its admitted correlation (empty when it
    // had none) is echoed on the reply. IO owner only; reset at each request.
    bool post = false;
    std::string post_correlation;
    // #1280: an AUTH request awaiting its reply. IO owner: `auth` and the admitted correlation
    // (empty when the request had none). Guarded by mutex_: its ticket, and the admission
    // refusal or the secret carrier from the Qt owner.
    bool auth = false;
    std::string auth_correlation;
    std::uint64_t auth_ticket = 0;
    bool auth_refused = false;
    std::unique_ptr<auth_reply::SecretReply> auth_secret;
    // 1467.9 (OS S01): IO owner. This request's secret 200 is committed; the OwnedReply that
    // ends its original writes nothing and does not close. Consumed by that reply, cleared at
    // the next request and when the peer is removed.
    bool auth_answered = false;
    bool live = false;
};
// #1280 (1280.7 Q5; reference-http-v1 l.94-100): the one X-Subathon-Correlation-Id field of a
// request, OWS-trimmed, into `out`. false: repeated, or not 2..512 even lowercase hex.
bool auth_correlation(const bounded_http::RequestView &v, std::string &out) {
    constexpr std::string_view key = "x-subathon-correlation-id";
    const auto *arena = reinterpret_cast<const char *>(v.arena.data());
    bool seen = false;
    for (const auto &f : v.fields) {
        const std::string_view name(arena + f.name, f.name_size);
        if (name.size() != key.size() || !std::equal(name.begin(), name.end(), key.begin(),
                                                     [](unsigned char a, unsigned char b) {
                                                         return (a >= 'A' && a <= 'Z' ? a + 32
                                                                                      : a) == b;
                                                     }))
            continue;
        if (seen)
            return false;
        seen = true;
        std::string_view value(arena + f.value, f.value_size);
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
            value.remove_prefix(1);
        while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
            value.remove_suffix(1);
        if (value.empty() || value.size() % 2 || value.size() > 512 ||
            !std::all_of(value.begin(), value.end(),
                         [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
            return false;
        out.assign(value);
    }
    return true;
}
class DrogonTransport final : public Transport, public detail::TransportComposition {
    QObject owner_;
    DrogonOptions options_;
    ListenersObserver observer_;
    Limits limits_;
    std::vector<PublicRoute> public_routes_; // #1338; set in configure, immutable after start
    // #264: the account-ingress composition (none from the plain factory) and the SESSION-010
    // binding installed over the whole route table. The binding outlives the foundation.
    std::optional<sa::Composition> composition_;
    // #560: the composed command routes, after composition_->routes, and one in-flight gate each.
    std::vector<pc::CommandRoute> commands_;
    std::optional<ot::Ports> overlays_; // #982: GETs between the public and account routes
    std::vector<std::unique_ptr<protected_route::InFlight>> gates_;
    std::uint64_t in_flight_ = 64; // #560: the in-flight bound of each command route
    // #1463: the last `post_count_` command routes are POST routes with a bounded body
    // (protected_post::detail::add_posts): their phase 4 body checks and the Host input form.
    std::size_t post_count_ = 0;
    std::vector<pp::BodyCheck> post_checks_;
    pp::detail::EncodeInput encode_post_ = nullptr;
    // #1463: what the request callback read from a POST command request while it was borrowed.
    struct PostRead {
        std::optional<api_negotiation::Reply> representation, body_refusal;
        std::vector<std::byte> body;
    };
    // #1280: the AUTH routes after the command routes, the extension that admits their
    // originals on the Qt owner (auth_transport.hpp) and the answers it gives back.
    std::shared_ptr<at::Extension> auth_;
    std::vector<at::Route> auth_routes_;
    std::shared_ptr<at::Replies> auth_replies_;
    std::uint64_t auth_tickets_ = 0; // guarded by mutex_
    std::unique_ptr<si::Binding> binding_;
    std::uint64_t access_tickets_ = 0; // guarded by mutex_
    std::shared_ptr<const native_ws::ElapsedSource> elapsed_;
    detail::FatalRelay fatal_relay_{};
    Ingress *ingress_ = nullptr;
    std::unique_ptr<native_ws::Profile> profile_;
    std::unique_ptr<bh::Foundation> foundation_;
    std::unique_ptr<ConnectionRecord[]> peers_;
    std::size_t peer_count_ = 0;
    std::vector<std::byte> wire_; // one separately bounded IO serialization scratch
    ConnectionRecord *connecting_ = nullptr;
    std::mutex mutex_;
    StartupObserver startup_;
    NetworkBarrierObserver barrier_;
    std::thread framework_;
    std::atomic<bool> stopping_{false}, drained_{false};
    std::atomic<unsigned> native_live_{0};
    std::atomic<trantor::EventLoop *> native_loop_{nullptr};
    trantor::TimerId native_close_timer_ = trantor::InvalidTimerId; // IO0 only
    StopDeadline native_drain_{};
    std::optional<std::uint64_t> native_close_time_;
    std::unique_ptr<sc::Custody> custody_;
    inline static std::atomic<sc::Startup> next_startup_{1};
    const sc::Startup startup_id_ = next_startup_.fetch_add(1);
    bool network_drained_ = false; // IO0 only
    bool native_first_ = false;
    struct Life {
        std::atomic<DrogonTransport *> target{nullptr};
    };
    std::shared_ptr<Life> life_ = std::make_shared<Life>();
    std::string scratch_;
    bool scratch_created_ = false, framework_launched_ = false;
    static DrogonTransport &self(void *p) { return *static_cast<DrogonTransport *>(p); }
    static ConnectionRecord &peer(void *p) { return *static_cast<ConnectionRecord *>(p); }
    void close(ConnectionRecord &p) {
        if (p.peer)
            (void)foundation_->close(*p.peer);
    }
    static void connected(void *owner, bh::Peer value) {
        auto &s = self(owner);
        ConnectionRecord *p = nullptr;
        {
            std::lock_guard lock(s.mutex_);
            for (std::size_t i = 0; i < s.peer_count_; ++i)
                if (!s.peers_[i].live) {
                    p = &s.peers_[i];
                    p->live = true;
                    break;
                }
        }
        if (!p)
            return; // Dropping the issued peer closes the unadmitted connection.
        p->peer.emplace(std::move(value));
        if (!ok(p->peer->context(p))) {
            s.close(*p);
            return;
        }
        auto wake = p->peer->wake();
        if (!std::holds_alternative<bh::Wake>(wake)) {
            s.close(*p);
            return;
        }
        {
            std::lock_guard lock(s.mutex_);
            p->wake.emplace(std::move(std::get<bh::Wake>(wake)));
        }
        s.connecting_ = p;
        auto host = s.ingress_->connected();
        s.connecting_ = nullptr;
        if (!std::holds_alternative<PeerLease>(host)) {
            s.close(*p);
            return;
        }
        p->host.emplace(std::move(std::get<PeerLease>(host)));
        if (!ok(s.foundation_->admission(*p->peer, bh::Pause::admitted)))
            s.close(*p);
    }
    static void request(void *owner, void *context, bh::Request request) {
        auto &s = self(owner);
        auto &p = peer(context);
        p.request.emplace(std::move(request));
        p.auth_answered = false;
        p.post = false;
        p.post_correlation.clear();
        struct Visit {
            DrogonTransport &s;
            ConnectionRecord &p;
            bool accepted = false, published = false, failed = false;
            std::optional<api_negotiation::Reply> reply{}; // a composed handler's (API-004)
            std::optional<std::size_t> protected_route{}; // #264: index into the composition
            std::uint64_t semantic = 0; // #560: method + target + 12 + H + body (RH section 4)
            std::optional<std::size_t> auth_route{}; // #1280: index into auth_routes_
            bool correlation = true;                 // #1280: the correlation field is valid
            std::optional<std::pair<std::size_t, ot::Input>> overlay{};
            std::optional<PostRead> post{};          // #1463: a POST command route's request
        } visit{s, p};
        p.auth_correlation.clear();
        const auto result = p.request->visit(&visit, [](void *data, bh::RequestView v) {
            auto &x = *static_cast<Visit *>(data);
            // #1338: routes after the four internal ones are public and never use ingress;
            // #264: the composed protected routes follow the public ones.
            if (v.route_index > 3) {
                const auto index = std::size_t(v.route_index - 4);
                if (index >= x.s.public_routes_.size()) {
                    auto composed = index - x.s.public_routes_.size();
                    if (x.s.overlays_) {
                        if (composed < ot::routes.size()) {
                            std::string correlation;
                            x.overlay.emplace(composed,
                                              ot::prepare(v, ot::routes[composed].projection,
                                                          x.s.overlays_->verifier,
                                                          auth_correlation(v, correlation)));
                            return;
                        }
                        composed -= ot::routes.size();
                    }
                    // #1280: the AUTH routes follow the command routes; the request's
                    // correlation is read here, while the request is borrowed.
                    if (const auto first = x.s.first_auth_route(); composed >= first) {
                        x.auth_route = composed - first;
                        x.correlation = auth_correlation(v, x.p.auth_correlation);
                        return;
                    }
                    x.protected_route = composed;
                    x.semantic = v.method.size() + v.escaped_target.size() + 12 + 2 + v.body.size();
                    for (const auto &f : v.fields)
                        x.semantic += std::uint64_t(f.name_size) + f.value_size + 4;
                    // #1463: a POST command route's checks read the borrowed request here.
                    const auto synchronous = x.s.composition_->routes.size();
                    if (composed >= synchronous && x.s.post_route(composed - synchronous))
                        x.post = x.s.post_read(x.p, composed - synchronous, v);
                    return;
                }
                x.published = true;
                if (!x.s.public_routes_[index].handler)
                    return; // no composed handler: the fixed 503
                // API-004 (#284): the handler reads the admitted request while it is borrowed.
                std::array<api_negotiation::Field, 64> fields{};
                if (v.fields.size() > fields.size()) {
                    x.failed = true;
                    return;
                }
                const auto *arena = reinterpret_cast<const char *>(v.arena.data());
                for (std::size_t i = 0; i < v.fields.size(); ++i)
                    fields[i] = {{arena + v.fields[i].name, v.fields[i].name_size},
                                 {arena + v.fields[i].value, v.fields[i].value_size}};
                try {
                    x.reply = x.s.public_routes_[index].handler(
                        {v.method, v.escaped_target, {fields.data(), v.fields.size()}, v.body});
                } catch (...) {
                    x.failed = true;
                }
                return;
            }
            std::array<std::byte, 256> correlation{};
            std::size_t count = 0;
            for (auto field : v.fields) {
                std::string_view name(reinterpret_cast<const char *>(v.arena.data()) + field.name,
                                      field.name_size);
                constexpr std::string_view key = "x-host-correlation";
                if (name.size() != key.size() ||
                    !std::equal(name.begin(), name.end(), key.begin(),
                                [](unsigned char a, unsigned char b) {
                                    return (a >= 'A' && a <= 'Z' ? a + 32 : a) == b;
                                }))
                    continue;
                if (field.value_size == 0 || field.value_size % 2 || field.value_size > 512)
                    return;
                auto hex = [](char c) {
                    return c >= '0' && c <= '9'   ? c - '0'
                           : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                                  : -1;
                };
                const char *value = reinterpret_cast<const char *>(v.arena.data()) + field.value;
                for (unsigned i = 0; i < field.value_size; i += 2) {
                    int a = hex(value[i]), b = hex(value[i + 1]);
                    if (a < 0 || b < 0)
                        return;
                    correlation[count++] = std::byte(a * 16 + b);
                }
            }
            if (!count || !x.p.host || v.route_index > 3)
                return;
            x.accepted = std::holds_alternative<Admitted>(
                x.s.ingress_->try_submit(*x.p.host, {correlation.data(), count},
                                         static_cast<RouteId>(v.route_index), v.body));
        });
        // #264: with a binding, its release retires the raw request (the S4 entry); only a
        // protected route's handoff goes on to the Qt owner.
        std::optional<si::Handoff> handoff;
        if (s.binding_)
            session_host::release(
                *p.request, [&s](bh::Request &r) { return s.binding_->release(r); },
                [&](si::Handoff h) {
                    if (visit.protected_route || visit.auth_route || visit.overlay)
                        handoff.emplace(std::move(h));
                });
        else
            p.request->release_raw();
        if (ok(result) && visit.overlay)
            s.queue_overlay(p, visit.overlay->first, std::move(visit.overlay->second), handoff);
        else if (ok(result) && visit.auth_route)
            s.auth_request(p, *visit.auth_route, visit.correlation, std::move(handoff));
        else if (ok(result) && visit.protected_route) {
            if (!handoff)
                s.close(p);
            else
                s.queue_protected(p, *visit.protected_route, visit.semantic, std::move(*handoff),
                                  std::move(visit.post));
        } else if (ok(result) && visit.published && visit.reply)
            s.respond(p, *visit.reply);
        else if (ok(result) && visit.published && !visit.failed)
            s.unavailable(p);
        else if (!ok(result) || !visit.accepted)
            s.close(p);
    }
    // API-004 (#284): one composed handler's Reply through the public profile (foundation §5,
    // correction 21), keep-alive unless the request asked to close. Its headers must be lines
    // of the closed table in the table's order; any other header, a status outside the set or
    // a failed reservation, fill or commit closes without output.
    void respond(ConnectionRecord &p, const api_negotiation::Reply &reply) {
        bh::PublicHeaders flags{};
        std::string_view correlation;
        int rank = -1;
        for (const auto &h : reply.headers) {
            const auto line = [&](int r, std::string_view name, std::string_view value) {
                return r > rank && h.name == name && h.value == value ? (rank = r, true) : false;
            };
            if (line(0, "Cache-Control", "no-store"))
                flags.no_store = true;
            else if (line(1, "Content-Type", "application/json"))
                flags.json = true;
            else if (line(1, "Content-Type", "text/html; charset=utf-8"))
                flags.html = true;
            else if (line(2, "X-Content-Type-Options", "nosniff"))
                flags.nosniff = true;
            else if (line(3, "X-Subathon-Upgrade", "compatible-client-or-server"))
                flags.upgrade = true;
            else if (rank < 4 && h.name == "X-Subathon-Correlation-Id" && !h.value.empty()) {
                rank = 4;
                correlation = h.value; // reserve_reply checks it (§5)
            } else if (line(5, "WWW-Authenticate", "Bearer realm=\"subathon\""))
                flags.challenge = true; // correction 23; reserve_reply checks the status
            else if (line(6, "X-Subathon-Reauthenticate", "1"))
                flags.reauthenticate = true;
            else {
                close(p);
                return;
            }
        }
        auto reserved =
            p.request->reserve_reply({reply.status, reply.body.size(), false, flags, correlation});
        auto *reserved_reply = std::get_if<bh::Reply>(&reserved);
        if (!reserved_reply) {
            close(p);
            return;
        }
        struct Bytes {
            std::string_view value;
        } data{reply.body};
        const auto filled =
            reserved_reply->fill(&data, [](void *d, std::span<std::byte> into) -> bh::U64 {
                const auto bytes = static_cast<Bytes *>(d)->value;
                if (into.size() != bytes.size())
                    return 0;
                std::memcpy(into.data(), bytes.data(), bytes.size());
                return bytes.size();
            });
        if (!ok(filled) || !ok(reserved_reply->commit()))
            close(p);
    }
    // Foundation correction 21 (§5 "Host public routes", #1338). An admitted public request
    // whose route has no composed handler gets the fixed 503: close, no_store, json and
    // nosniff, no correlation. If its reservation, fill or commit fails, the host closes
    // without output, as before.
    void unavailable(ConnectionRecord &p) {
        static constexpr std::string_view body = R"({"code":"unavailable","correlation_id":null})";
        auto reserved = p.request->reserve_reply(
            {503, body.size(), true, {true, true, false, true, false, false, false}});
        auto *reply = std::get_if<bh::Reply>(&reserved);
        if (!reply) {
            close(p);
            return;
        }
        const auto filled = reply->fill(nullptr, [](void *, std::span<std::byte> into) -> bh::U64 {
            if (into.size() != body.size())
                return 0;
            std::memcpy(into.data(), body.data(), body.size());
            return body.size();
        });
        if (!ok(filled) || !ok(reply->commit()))
            close(p);
    }
    bool public_route(std::string_view method, std::string_view target) const {
        return std::any_of(public_routes_.begin(), public_routes_.end(), [&](const PublicRoute &r) {
            return r.method == method && r.target == target;
        });
    }
    // #264: a composed protected route, GET only; #560: or a composed command route, GET;
    // #1463: or a POST command route, POST only.
    bool protected_route(std::string_view method, std::string_view target) const {
        if (!composition_)
            return false;
        const auto match = [&](const pc::CommandRoute &r) { return r.target == target; };
        const auto posts = commands_.end() - std::ptrdiff_t(post_count_);
        if (method == "POST")
            return std::any_of(posts, commands_.end(), match);
        return method == "GET" &&
               ((overlays_ && std::ranges::any_of(
                                  ot::routes, [&](const auto &r) { return r.target == target; })) ||
                std::any_of(composition_->routes.begin(), composition_->routes.end(),
                            [&](const sa::ProtectedRoute &r) { return r.target == target; }) ||
                std::any_of(commands_.begin(), posts, match));
    }
    // #1463: whether command route `command` is a POST command route.
    bool post_route(std::size_t command) const {
        return command < commands_.size() && command >= commands_.size() - post_count_;
    }
    // #1463, IO0, inside the request callback while the request is borrowed: reference-http-v1
    // section 4 phase 3 of a POST command request in its order (conditionals 400, Content-Type
    // 415, Content-Encoding 415, Accept 406, correlation 400; each with a null correlation),
    // then the route's phase 4 body check with the admitted correlation, then the body copy.
    PostRead post_read(ConnectionRecord &p, std::size_t command, const bh::RequestView &v) const {
        namespace pr = public_reply;
        PostRead out;
        p.post = true;
        const auto *arena = reinterpret_cast<const char *>(v.arena.data());
        struct Seen {
            std::size_t count = 0;
            std::string_view value;
        };
        // How often `key` occurs and its first value, OWS-trimmed.
        const auto seen = [&](std::string_view key) {
            Seen found;
            for (const auto &f : v.fields) {
                if (!pr::same_ascii({arena + f.name, f.name_size}, key) || found.count++)
                    continue;
                found.value = {arena + f.value, f.value_size};
                while (!found.value.empty() &&
                       (found.value.front() == ' ' || found.value.front() == '\t'))
                    found.value.remove_prefix(1);
                while (!found.value.empty() &&
                       (found.value.back() == ' ' || found.value.back() == '\t'))
                    found.value.remove_suffix(1);
            }
            return found;
        };
        const bool conditional = std::any_of(v.fields.begin(), v.fields.end(), [&](const auto &f) {
            const std::string_view name(arena + f.name, f.name_size);
            return pr::same_ascii(name, "range") ||
                   (name.size() >= 3 && pr::same_ascii(name.substr(0, 3), "if-"));
        });
        const auto type = seen("content-type"), encoding = seen("content-encoding"),
                   accept = seen("accept");
        if (conditional)
            out.representation = pr::failure(400, "invalid_primitive");
        else if (type.count != 1 || !pr::same_ascii(type.value, "application/json"))
            out.representation = pr::failure(415, "invalid_primitive");
        else if (encoding.count > 1 ||
                 (encoding.count == 1 && !pr::same_ascii(encoding.value, "identity")))
            out.representation = pr::failure(415, "invalid_primitive");
        else if (accept.count > 1 || (accept.count == 1 && accept.value != "*/*" &&
                                      !pr::same_ascii(accept.value, "application/json")))
            out.representation = pr::failure(406, "invalid_primitive");
        else if (!auth_correlation(v, p.post_correlation)) {
            p.post_correlation.clear();
            out.representation = pr::failure(400, "invalid_primitive");
        } else if (const auto check = post_checks_[command - (commands_.size() - post_count_)]) {
            if (const auto cause = check(v.body))
                out.body_refusal = body_failure(*cause, p.post_correlation);
        }
        if (!out.representation && !out.body_refusal)
            out.body.assign(v.body.begin(), v.body.end());
        return out;
    }
    // #1463 (http-api-login-v1 l.135-140, reference-http-v1 l.269-275): a phase 4 body refusal.
    static api_negotiation::Reply body_failure(auth_body::BodyCause cause,
                                               std::string_view correlation) {
        switch (cause) {
        case auth_body::BodyCause::invalid_encoding:
            return public_reply::failure(400, "invalid_encoding", correlation);
        case auth_body::BodyCause::invalid_json:
            return public_reply::failure(400, "invalid_json", correlation);
        case auth_body::BodyCause::resource_limit:
            return public_reply::failure(413, "resource_limit", correlation);
        default:
            return public_reply::failure(400, "invalid_primitive", correlation);
        }
    }
    // #1463 (http-api-login-v1 l.38-40, reference-http-v1 l.97-98): on a POST command route the
    // admitted correlation goes into a success reply's X-Subathon-Correlation-Id field, after
    // the table lines that precede it, and into a failure body's correlation_id. GET command
    // routes keep their #560 replies (1280.7 Q5). Status 0 when the reply cannot be formed.
    api_negotiation::Reply echo(const ConnectionRecord &p, api_negotiation::Reply reply) const {
        if (!p.post || p.post_correlation.empty() || !reply.status)
            return reply;
        try {
            if (reply.status >= 200 && reply.status < 300) {
                const auto at =
                    std::find_if(reply.headers.begin(), reply.headers.end(), [](const auto &h) {
                        return h.name == "WWW-Authenticate" ||
                               h.name == "X-Subathon-Reauthenticate";
                    });
                reply.headers.insert(
                    at, {std::string(public_reply::correlation_header), p.post_correlation});
            } else if (constexpr std::string_view none = R"("correlation_id":null})";
                       reply.body.ends_with(none)) {
                reply.body.resize(reply.body.size() - 5); // "null}"
                reply.body += '"' + p.post_correlation + "\"}";
            }
            return reply;
        } catch (...) {
            return {};
        }
    }
    // #1280: the first AUTH route's index among the composed routes (synchronous, command,
    // AUTH); past every route without AUTH routes.
    std::size_t first_auth_route() const {
        if (!composition_ || auth_routes_.empty())
            return std::size_t(-1);
        return composition_->routes.size() + commands_.size();
    }
    // #1280: an AUTH route, POST only.
    bool auth_route(std::string_view method, std::string_view target) const {
        return method == "POST" &&
               std::any_of(auth_routes_.begin(), auth_routes_.end(),
                           [&](const at::Route &r) { return r.target == target; });
    }
    // #1280, IO0, inside the request callback after the binding's release: one AUTH request.
    // A repeated or malformed correlation is the fixed 503 (1280.7 Q5; EH = B2). A guard
    // refusal is 403 not_authorized with the admitted correlation in the body (1280.7 Q2,
    // http-api-login-v1 l.141); every other typed outcome and a body the decoder refused are
    // the fixed 503 (EH = B2). Otherwise the extension admits the original on the Qt owner.
    void auth_request(ConnectionRecord &p, std::size_t route, bool correlation,
                      std::optional<si::Handoff> handoff) {
        if (!handoff || !p.host || !p.request) {
            close(p);
            return;
        }
        if (!correlation) {
            p.auth_correlation.clear();
            unavailable(p);
            return;
        }
        const auto *guard = std::get_if<AccountTransportResult>(&handoff->outcome);
        const auto *failure = guard ? std::get_if<AccountTransportFailure>(guard) : nullptr;
        if (failure && *failure == AccountTransportFailure::origin_or_csrf_rejected) {
            respond(p, public_reply::failure(403, "not_authorized", p.auth_correlation));
            p.auth_correlation.clear();
            return;
        }
        if (!guard || failure || !handoff->job.pending()) {
            p.auth_correlation.clear();
            unavailable(p);
            return;
        }
        std::uint64_t ticket = 0;
        {
            std::lock_guard lock(mutex_);
            ticket = p.auth_ticket = ++auth_tickets_;
            p.auth_refused = false;
            p.auth_secret.reset();
        }
        p.auth = true;
        if (!auth_->admit(*ingress_, *p.host, *p.request, std::move(*handoff), route, auth_replies_,
                          ticket)) {
            clear_auth(p);
            unavailable(p);
        }
    }
    // #1280, IO0: the request no longer awaits an AUTH reply; a carrier still held is wiped.
    void clear_auth(ConnectionRecord &p) {
        p.auth = false;
        p.auth_correlation.clear();
        std::lock_guard lock(mutex_);
        p.auth_ticket = 0;
        p.auth_refused = false;
        p.auth_secret.reset();
    }
    // #1280 (LG §3, OS §3; EG A1), IO0: the 200 from the carrier with the K1 lines and the
    // admitted correlation in the header. The carrier is wiped right after the fill, whether or
    // not the reply commits; any failure closes without output.
    void auth_secret_reply(ConnectionRecord &p, auth_reply::SecretReply &secret) {
        const std::string correlation = std::move(p.auth_correlation);
        clear_auth(p);
        if (!p.request) {
            secret.wipe();
            close(p);
            return;
        }
        auto reserved = p.request->reserve_reply({200,
                                                  secret.size(),
                                                  false,
                                                  {true, true, false, true, false, false, false},
                                                  correlation});
        auto *reply = std::get_if<bh::Reply>(&reserved);
        if (!reply) {
            secret.wipe();
            close(p);
            return;
        }
        struct Bytes {
            std::span<const std::byte> value;
        } data{secret.bytes()};
        const auto filled = reply->fill(&data, [](void *d, std::span<std::byte> into) -> bh::U64 {
            const auto bytes = static_cast<Bytes *>(d)->value;
            if (into.size() != bytes.size())
                return 0;
            std::copy(bytes.begin(), bytes.end(), into.begin());
            return bytes.size();
        });
        secret.wipe();
        if (!ok(filled) || !ok(reply->commit()))
            close(p);
        else
            p.auth_answered = true;
    }
    // #1280, Qt owner: the live request that still waits for the AUTH reply of `ticket`.
    // Caller holds mutex_.
    ConnectionRecord *auth_waiting(std::uint64_t ticket) {
        if (!foundation_ || !ticket)
            return nullptr;
        for (std::size_t i = 0; i < peer_count_; ++i) {
            auto &p = peers_[i];
            if (p.live && p.wake && p.auth_ticket == ticket && !p.auth_refused && !p.auth_secret)
                return &p;
        }
        return nullptr;
    }
    bool auth_refuse(std::uint64_t ticket) {
        std::lock_guard lock(mutex_);
        auto *p = auth_waiting(ticket);
        if (!p)
            return false;
        p->auth_refused = true;
        (void)foundation_->post(*p->wake, bh::Intent::owner_ready);
        return true;
    }
    bool auth_deliver(std::uint64_t ticket, std::unique_ptr<auth_reply::SecretReply> &reply) {
        std::lock_guard lock(mutex_);
        auto *p = auth_waiting(ticket);
        if (!p || !reply)
            return false;
        p->auth_secret = std::move(reply);
        (void)foundation_->post(*p->wake, bh::Intent::owner_ready);
        return true;
    }
    // #1280: the transport's Replies, valid while the transport lives (Qt owner only).
    struct AuthReplies final : at::Replies {
        std::shared_ptr<Life> life;
        explicit AuthReplies(std::shared_ptr<Life> l) : life(std::move(l)) {}
        bool refuse(std::uint64_t ticket) noexcept override {
            auto *s = life->target.load();
            try {
                return s && s->auth_refuse(ticket);
            } catch (...) {
                return false;
            }
        }
        bool deliver(std::uint64_t ticket,
                     std::unique_ptr<auth_reply::SecretReply> &reply) noexcept override {
            auto *s = life->target.load();
            try {
                return s && s->auth_deliver(ticket, reply);
            } catch (...) {
                return false;
            }
        }
    };
    // #560, IO0: one released protected request. On a command route, reference-http-v1
    // section 4 phase 1 comes first: a complete semantic request over 4096 bytes answers 431
    // resource_limit. #1463: on a POST command route phase 3 follows, then the binding's own
    // refusal (unsupported_media 415, else 400), then the route's phase 4 body refusal, all
    // before the access step and its guard (http-api-login-v1 l.32-34). Then the request takes
    // a place of its route's in-flight gate (l.221): the 65th concurrent request answers 503.
    void queue_protected(ConnectionRecord &p, std::size_t route, std::uint64_t semantic,
                         si::Handoff handoff, std::optional<PostRead> post = std::nullopt) {
        const auto synchronous = composition_->routes.size();
        if (route >= synchronous) {
            if (semantic > 4096) {
                respond(p, public_reply::failure(431, "resource_limit"));
                return;
            }
            if (post) {
                const auto *refusal = std::get_if<si::ReferenceRefusal>(&handoff.outcome);
                if (post->representation)
                    return respond(p, *post->representation);
                if (refusal)
                    return respond(
                        p, public_reply::failure(
                               *refusal == si::ReferenceRefusal::unsupported_media ? 415 : 400,
                               "invalid_primitive"));
                if (post->body_refusal)
                    return respond(p, *post->body_refusal);
            }
            const auto command = route - synchronous;
            if (!gates_[command]->try_acquire()) {
                respond(p, echo(p, public_reply::failure(503, "unavailable")));
                return;
            }
            p.gate = command;
        }
        std::optional<std::vector<std::byte>> body;
        if (post)
            body = std::move(post->body);
        if (!queue_access(p, route, std::move(handoff), std::move(body))) {
            release_gate(p);
            close(p);
        }
    }
    // #560, IO0: returns the request's in-flight place, once.
    void release_gate(ConnectionRecord &p) {
        if (p.gate)
            gates_[*p.gate]->release();
        p.gate.reset();
    }
    std::uint64_t reserve_ticket(ConnectionRecord &p) {
        std::lock_guard lock(mutex_);
        p.access_reply.reset();
        return p.access_ticket = ++access_tickets_;
    }

    // #982: release has retired the borrowed fields. Keep only a refusal or the
    // presentation admitted by this route's guard, and the captured policy pin.
    void queue_overlay(ConnectionRecord &p, std::size_t route, ot::Input input,
                       const std::optional<si::Handoff> &handoff) {
        using public_reply::failure;
        if (!handoff || !handoff->provenance.pin)
            return respond(p, failure(503, "unavailable"));
        const auto &pin = handoff->provenance.pin;
        if (const auto *guard = std::get_if<AccountTransportResult>(&handoff->outcome))
            input = ot::guarded(std::move(input), *guard, pin->reference);
        else if (const auto *refusal = std::get_if<si::ReferenceRefusal>(&handoff->outcome)) {
            const auto *limit = std::get_if<ot::Reply>(&input);
            if (!limit || (limit->status != 431 && limit->status != 413))
                input = failure(*refusal == si::ReferenceRefusal::unsupported_media ? 415 : 400,
                                "invalid_primitive");
        } else
            return respond(p, failure(503, "unavailable"));

        const auto gate = commands_.size() + route;
        if (!gates_[gate]->try_acquire())
            return respond(p, failure(503, "unavailable"));
        p.gate = gate;
        const auto ticket = reserve_ticket(p);
        auto dispatch = [life = life_, record = &p, ticket, pin, route,
                         input = std::move(input)]() mutable {
            auto *s = life->target.load();
            if (!s || s->stopping_)
                return;
            auto current = [life, record, ticket, pin] {
                auto *host = life->target.load();
                if (!host || host->stopping_ || !host->composition_->policy->is_current(pin))
                    return false;
                std::lock_guard lock(host->mutex_);
                return record->live && record->access_ticket == ticket;
            };
            auto done = [life, record, ticket, pin](ot::Reply reply) {
                auto *host = life->target.load();
                if (!host || host->stopping_)
                    return false;
                if (!host->composition_->policy->is_current(pin))
                    reply = failure(503, "unavailable");
                return host->answer(*record, ticket, std::move(reply));
            };
            if (auto *refusal = std::get_if<ot::Reply>(&input))
                done(std::move(*refusal));
            else
                s->overlays_->read(ot::routes[route], std::get<overlay::Presentation>(input),
                                   current, done);
        };
        if (!QMetaObject::invokeMethod(&owner_, std::move(dispatch), Qt::QueuedConnection)) {
            release_gate(p);
            respond(p, failure(503, "unavailable"));
        }
    }

    // #264, IO0: hands one protected request's handoff to the Qt policy owner, which runs the
    // access step and answers through `answer`. false: nothing was queued. #560: `route` past
    // the synchronous routes names a command route, whose access step gives a command. #1463:
    // with the `body` of a POST command route, whose command input then carries it.
    bool queue_access(ConnectionRecord &p, std::size_t route, si::Handoff handoff,
                      std::optional<std::vector<std::byte>> body = std::nullopt) {
        const auto ticket = reserve_ticket(p);
        return QMetaObject::invokeMethod(
            &owner_,
            [life = life_, record = &p, ticket, route, handoff = std::move(handoff),
             body = std::move(body)] {
                auto *s = life->target.load();
                if (!s || !s->composition_)
                    return;
                const auto synchronous = s->composition_->routes.size();
                if (route < synchronous) {
                    s->answer(*record, ticket, sa::execute(*s->composition_, route, handoff));
                    return;
                }
                const auto command = route - synchronous;
                auto access = pc::access(*s->composition_, std::uint32_t(command),
                                         s->commands_[command].require_fresh, handoff);
                if (body)
                    access = s->post_input(std::move(access), *body);
                s->answer(*record, ticket, std::move(access));
            },
            Qt::QueuedConnection);
    }
    // #1463, Qt owner: a POST command's Host input, the access step's command with the request
    // body (protected_post::encode_input). A refusal stays as it is; status 0 (close without
    // output) when the input cannot be formed.
    pc::Access post_input(pc::Access access, std::span<const std::byte> body) const {
        const auto *bytes = std::get_if<std::vector<std::byte>>(&access);
        if (!bytes)
            return access;
        try {
            const auto command = protected_route::decode_command(*bytes);
            if (command && encode_post_)
                return encode_post_(*command, body);
        } catch (...) {
        }
        return api_negotiation::Reply{};
    }
    // #264, Qt owner: stores the access reply for its request's IO owner and wakes it; dropped
    // when the peer is gone or now serves another request.
    bool answer(ConnectionRecord &p, std::uint64_t ticket, pc::Access reply) {
        std::lock_guard lock(mutex_);
        if (!foundation_ || !p.live || p.access_ticket != ticket || !p.wake)
            return false;
        p.access_reply.emplace(std::move(reply));
        (void)foundation_->post(*p.wake, bh::Intent::owner_ready);
        return true;
    }
    static void ready(void *owner, void *context) {
        auto &s = self(owner);
        auto &p = peer(context);
        // #264: the access reply of a protected request, written as a composed reply; status 0
        // closes without output. #560: a command route's command goes to the Host instead.
        std::optional<pc::Access> access;
        // #1280: an AUTH request's admission refusal or secret carrier from the Qt owner.
        bool auth_refused = false;
        std::unique_ptr<auth_reply::SecretReply> secret;
        {
            std::lock_guard lock(s.mutex_);
            access.swap(p.access_reply);
            auth_refused = std::exchange(p.auth_refused, false);
            secret = std::move(p.auth_secret);
        }
        if (secret)
            s.auth_secret_reply(p, *secret);
        else if (auth_refused) {
            s.clear_auth(p);
            if (p.request)
                s.unavailable(p); // BF correction 22: the fixed 503 and close
            else
                s.close(p);
        }
        if (access) {
            if (auto *command = std::get_if<std::vector<std::byte>>(&*access))
                s.submit_command(p, *command);
            else {
                const auto &reply = std::get<api_negotiation::Reply>(*access);
                if (p.request && reply.status)
                    s.respond(p, s.echo(p, reply)); // #1463: the POST correlation
                else
                    s.close(p);
                s.release_gate(p);
            }
        }
        // Each mailbox slot was reserved at startup. Moving a lease transfers its
        // host charge; the response borrow is used only on this IO owner.
        for (std::size_t i = 0; i < p.mail.size(); ++i) {
            std::optional<ResponseLease> response;
            {
                std::lock_guard lock(s.mutex_);
                if (p.mail[i]) {
                    response.emplace(std::move(*p.mail[i]));
                    p.mail[i].reset();
                }
            }
            if (!response)
                continue;
            auto result = response->take();
            if (auto *v = std::get_if<CommandView>(&result)) {
                if (p.native) {
                    if (v->correlation.size() != 1 || v->bytes.size() + 1 > s.wire_.size()) {
                        s.close(p);
                        continue;
                    }
                    s.wire_[0] = v->correlation[0];
                    std::copy(v->bytes.begin(), v->bytes.end(), s.wire_.begin() + 1);
                    auto sent = s.profile_->try_send(p.native, native_ws::MessageKind::binary,
                                                     {s.wire_.data(), v->bytes.size() + 1});
                    if (!std::holds_alternative<native_ws::Admitted>(sent))
                        s.close(p);
                } else if (std::exchange(p.auth_answered, false)) {
                    // 1467.9 (OS S01): finish_auth(success) after the delivered secret; the
                    // committed 200 stays the reply.
                } else if (p.request && p.auth) {
                    // #1280 (RC13, LG l.151-154): an AUTH original's OwnedReply is the refusal
                    // set's one member, written as 403 not_authorized with the admitted
                    // correlation in the body; any other bytes are the fixed 503.
                    const std::string correlation = std::move(p.auth_correlation);
                    s.clear_auth(p);
                    const std::string_view bytes(reinterpret_cast<const char *>(v->bytes.data()),
                                                 v->bytes.size());
                    if (bytes == "not_authorized")
                        s.respond(p, public_reply::failure(403, "not_authorized", correlation));
                    else
                        s.unavailable(p);
                } else if (p.request && v->route == RouteId::protected_route) {
                    // #560: a command route's reply, written as a composed reply. An
                    // undecodable reply or status 0 closes without output.
                    const auto reply = protected_route::decode_reply(v->bytes);
                    if (reply && reply->status)
                        s.respond(p, s.echo(p, *reply)); // #1463: the POST correlation
                    else
                        s.close(p);
                    s.release_gate(p);
                } else if (p.request) {
                    auto reserved = p.request->reserve_reply({200, v->bytes.size(), false});
                    if (!std::holds_alternative<bh::Reply>(reserved)) {
                        s.close(p);
                        continue;
                    }
                    auto reply = std::move(std::get<bh::Reply>(reserved));
                    struct Bytes {
                        std::span<const std::byte> value;
                    } data{v->bytes};
                    auto filled =
                        reply.fill(&data, [](void *d, std::span<std::byte> into) -> bh::U64 {
                            auto bytes = static_cast<Bytes *>(d)->value;
                            if (into.size() != bytes.size())
                                return 0;
                            std::copy(bytes.begin(), bytes.end(), into.begin());
                            return bytes.size();
                        });
                    if (!ok(filled) || !ok(reply.commit()))
                        s.close(p);
                } else
                    s.close(p);
            } else
                s.close(p);
        }
    }
    // #560, IO0: a command route's admitted command. A Host refusal answers 503 unavailable.
    void submit_command(ConnectionRecord &p, std::span<const std::byte> command) {
        if (!p.request || !p.host) {
            close(p);
            release_gate(p);
            return;
        }
        if (!std::holds_alternative<Admitted>(
                ingress_->try_submit(*p.host, {}, RouteId::protected_route, command))) {
            respond(p, echo(p, public_reply::failure(503, "unavailable")));
            release_gate(p);
        }
    }
    static void ended(void *owner, void *context, bh::End) {
        auto &p = peer(context);
        p.request.reset();
        if (p.gate && *p.gate >= self(owner).commands_.size()) {
            std::lock_guard lock(self(owner).mutex_);
            p.access_ticket = 0;
            p.access_reply.reset();
        }
        self(owner).release_gate(p); // #560: a request ended without its reply (560.7 O1)
        self(owner).clear_auth(p);   // #1280: no AUTH reply is written after the end
    }
    void retire_native(ConnectionRecord &p) {
        if (p.native) {
            p.native.reset();
            native_live_.fetch_sub(1, std::memory_order_release);
        }
    }
    static void removed(void *owner, void *context) {
        auto &s = self(owner);
        auto &p = peer(context);
        if (p.host)
            s.ingress_->disconnected(*p.host);
        p.host.reset();
        p.request.reset();
        p.auth_answered = false;
        s.release_gate(p);
        s.clear_auth(p);
        s.retire_native(p);
        p.peer.reset();
        {
            std::lock_guard lock(s.mutex_);
            p.wake.reset();
            for (auto &r : p.mail)
                r.reset();
            p.access_ticket = 0;
            p.access_reply.reset();
            p.identity = nullptr;
            p.live = false;
        }
    }
    static void drained(void *owner) {
        auto &s = self(owner);
        s.network_drained_ = true;
        s.try_finish_io();
    }
    void try_finish_io() {
        if (network_drained_ && custody_->acknowledge(startup_id_, sc::Party::io) &&
            !drained_.exchange(true))
            drogon::app().quit(); // Preserve the network drain → quit order.
    }
    void publish(sc::Startup identity, bool handoff) {
        const auto turn = custody_->publish(identity, handoff);
        if (turn == sc::Turn::terminal)
            std::_Exit(1);
        if (turn == sc::Turn::accepted) {
            auto life = life_;
            QMetaObject::invokeMethod(&owner_, [life, identity] {
                auto *s = life->target.load();
                if (!s)
                    return;
                auto record = s->custody_->admit_observer(identity);
                if (!record)
                    return;
                ListenerEndpoints endpoints{};
                const auto &app = record->application.binding;
                std::copy(app.address.begin(), app.address.end(), endpoints.address.begin());
                std::copy(record->scratch_root.begin(), record->scratch_root.end(),
                          endpoints.scratch_root.begin());
                endpoints.port = app.port;
                endpoints.http_port = record->overlay.binding.port;
                endpoints.native_socket_options = record->application.options_verified;
                endpoints.http_socket_options = record->overlay.options_verified;
                bool available = true;
                try {
                    if (s->observer_)
                        s->observer_(endpoints);
                } catch (...) {
                    available = false;
                }
                s->custody_->release_observer(identity);
                if (available)
                    s->startup_(StartAccepted{});
                else
                    s->startup_(Failure::unavailable);
            }, Qt::QueuedConnection);
        }
        try_finish_io();
    }
    static void opened(void *owner, void *context, const native_ws::Connection &c) {
        auto &s = self(owner);
        peer(context).native = c;
        s.native_loop_.store(drogon::app().getIOLoop(0), std::memory_order_release);
        s.native_live_.fetch_add(1, std::memory_order_release);
    }
    static void message(void *owner, void *context, const native_ws::Connection &c) {
        auto &s = self(owner);
        auto &p = peer(context);
        auto accepted = s.profile_->accept_callback(c);
        if (!std::holds_alternative<native_ws::MessageLease>(accepted.value)) {
            s.close(p);
            return;
        }
        auto lease = std::move(std::get<native_ws::MessageLease>(accepted.value));
        const auto view = lease.view();
        if (!view || view->kind != native_ws::MessageKind::binary || view->bytes.size() < 2 ||
            !p.host) {
            s.close(p);
            return;
        }
        const auto route = std::to_integer<unsigned>(view->bytes[1]);
        if (route > 3) {
            s.close(p);
            return;
        }
        const auto result = s.ingress_->try_submit(
            *p.host, view->bytes.first(1), static_cast<RouteId>(route), view->bytes.subspan(2));
        // Pressure refuses only this command. Closing the peer would revoke
        // replies belonging to commands already accepted on this connection.
        if (!std::holds_alternative<Admitted>(result) &&
            !(std::get_if<Failure>(&result) &&
              std::get<Failure>(result) == Failure::resource_limit))
            s.close(p);
    }
    static void closed(void *owner, void *context, const native_ws::Connection &) {
        self(owner).retire_native(peer(context));
    }
    // Established native peers keep their unchanged profile Close bound. The
    // foundation must not force-close them before that handshake can drain.
    // This IO-only hint checks the original host deadline; it never extends it.
    void poll_native_close() {
        const auto observation = elapsed_->sample();
        const auto *now = std::get_if<native_ws::ElapsedInstant>(&observation);
        const bool bad = !now || (native_close_time_ && now->nanoseconds < *native_close_time_);
        if (!bad)
            native_close_time_ = now->nanoseconds;
        if (native_live_.load(std::memory_order_acquire) && !bad &&
            now->nanoseconds < native_drain_.nanoseconds)
            return;
        if (native_close_timer_ != trantor::InvalidTimerId) {
            native_loop_.load()->invalidateTimer(native_close_timer_);
            native_close_timer_ = trantor::InvalidTimerId;
        }
        (void)foundation_->stop({native_drain_.nanoseconds});
    }
    void start_native_close(StopDeadline deadline) {
        native_drain_ = deadline;
        for (std::size_t i = 0; i < peer_count_; ++i) {
            auto &p = peers_[i];
            if (p.native && !std::holds_alternative<native_ws::CloseDisposition>(
                                profile_->start_close(p.native, native_ws::CloseWithoutStatus{})))
                close(p);
        }
        native_close_timer_ = native_loop_.load()->runEvery(0.005, [this] { poll_native_close(); });
        poll_native_close();
    }
    void configure_app() {
        auto &app = drogon::app();
        app.disableSigtermHandling()
            .setThreadNum(1)
            .setIdleConnectionTimeout(0)
            .setLogLevel(trantor::Logger::kFatal)
            .setFileTypes({})
            .setHomePage("")
            .setImplicitPageEnable(false)
            .enableGzip(false)
            .enableBrotli(false)
            .enableDateHeader(false)
            .enableServerHeader(false)
            .disableSession()
            .enableRequestStream(false)
            .enableCompressedRequest(false)
            .setDocumentRoot(scratch_ + "/empty")
            .setUploadPath(scratch_ + "/upload")
            .setClientMaxBodySize(limits_.envelope_bytes)
            .setClientMaxMemoryBodySize(limits_.envelope_bytes);
        app.enableReusePort(true);
        app.setDefaultHandler([](const drogon::HttpRequestPtr &,
                                 std::function<void(const drogon::HttpResponsePtr &)> &&done) {
            auto response = drogon::HttpResponse::newHttpResponse();
            response->setStatusCode(drogon::k400BadRequest);
            response->addHeader("Connection", "close");
            done(response);
        });
        auto life = life_;
        const auto refusal = drogon::HttpResponse::newHttpResponse();
        refusal->setStatusCode(drogon::k400BadRequest);
        refusal->addHeader("Connection", "close");
        app.registerSyncAdvice(
            [life, refusal, identity = startup_id_](const drogon::HttpRequestPtr &request) -> drogon::HttpResponsePtr {
                auto *transport = life->target.load();
                if (!transport || transport->stopping_.load())
                    return refusal;
                const auto &path = request->getOriginalPath();
                if (path != request->path() || !request->query().empty())
                    return refusal;
                const auto port = request->localAddr().toPort();
                const bool native = transport->custody_->route(identity, sc::Role::application, port) ==
                                    sc::Route::use_existing_predicates;
                if (native)
                    return request->method() == drogon::Get && path == "/api-host/ws" ? nullptr
                                                                                      : refusal;
                if (transport->custody_->route(identity, sc::Role::overlay, port) !=
                    sc::Route::use_existing_predicates)
                    return refusal;
                const bool internal =
                    request->method() == drogon::Post &&
                    (path == "/api-host/diagnostic" || path == "/api-host/installation" ||
                     path == "/api-host/credential" || path == "/api-host/account");
                // #1338: the composed public routes, by exact method and path; #264: and the
                // composed protected routes.
                if (!internal && !transport->public_route(request->methodString(), path) &&
                    !transport->protected_route(request->methodString(), path) &&
                    !transport->auth_route(request->methodString(), path))
                    return refusal;
                for (const auto *name : {"upgrade", "content-encoding", "transfer-encoding", "te",
                                         "trailer", "expect"})
                    if (request->headers().find(name) != request->headers().end())
                        return refusal;
                return nullptr;
            });
        namespace sdk = drogon::bounded_http_sdk;
        namespace io = trantor::bounded_io;
        native_first_ = options_.port && !options_.http_port;
        const sc::Binding native{sc::Role::application, options_.address, options_.port};
        const sc::Binding http{sc::Role::overlay, options_.address, options_.http_port};
        custody_ = std::make_unique<sc::Custody>(startup_id_,
            std::array<sc::Registration, 2>{{
                {sc::Acceptor::first, native_first_ ? native : http},
                {sc::Acceptor::second, native_first_ ? http : native},
            }}, scratch_);
        std::array<char, 46> address{};
        std::copy(options_.address.begin(), options_.address.end(), address.begin());
        if (!sdk::Runtime::before_listen(app, [life, identity = startup_id_](io::Role role, int fd) {
                auto *s = life->target.load(std::memory_order_acquire);
                if (!s || (role != io::Role::native && role != io::Role::http))
                    std::_Exit(1);
                const bool is_native = role == io::Role::native;
                const auto owner_role = is_native ? sc::Role::application : sc::Role::overlay;
                const auto acceptor = is_native == s->native_first_ ? sc::Acceptor::first : sc::Acceptor::second;
                const auto turn = s->custody_->socket_options(identity, acceptor, owner_role,
                                                               ListenerSocket{fd, s->options_.address});
                if (turn == sc::Turn::terminal)
                    std::_Exit(1);
                if (turn == sc::Turn::accepted)
                    trantor::EventLoop::getEventLoopOfCurrentThread()->queueInLoop(
                        [life, identity, owner_role] {
                            if (auto *owner = life->target.load()) {
                                owner->custody_->listen_return(identity, owner_role);
                                owner->publish(identity, false);
                            }
                        });
            }))
            throw std::runtime_error("Host bounded listener callback registration refused");
        // API-024 Correction 1: the foundation's helper seals the cold arm windows before the
        // first SDK call, registers in the native_first_ order and records the HTTP listener
        // registration that the SESSION-010 account capture requires (#264, advisor 264.10).
        if (!ok(bh::register_listeners(*foundation_, app,
                                       bh::Endpoints{address, options_.http_port, options_.port})))
            throw std::runtime_error("Host listener registration refused");
        app.registerBeginningAdvice([life, identity = startup_id_] {
            if (auto *s = life->target.load(); s && s->custody_->offer(identity))
                drogon::app().getIOLoop(0)->queueInLoop([life, identity] {
                    if (auto *owner = life->target.load())
                        owner->publish(identity, true);
                });
        });
    }
    // #264 (advisor 264.5 Q1 = A): through the S4 entry, installs the SESSION-010 binding over
    // the whole route table before the listeners register (configure_app), then the Qt owner
    // publishes the deployment facts with that table, every route marked protected access, and
    // the HTTP listener identity. false refuses the start.
    // #1280: the AUTH routes, last in the table, take their guard purpose, and the binding's
    // one install_auth call (with the extension's hook) comes before listener registration.
    bool install_ingress(std::span<const bh::Route> routes) {
        const auto first = routes.size() - auth_routes_.size();
        if (!session_host::install_then_register(*foundation_, routes, composition_->registry,
                                                 binding_, [&] {
                                                     if (auth_ && !install_auth(first))
                                                         return false;
                                                     if (post_count_ && !install_posts(routes))
                                                         return false;
                                                     configure_app();
                                                     return true;
                                                 }))
            return false;
        auto facts = composition_->facts;
        facts.routes.clear();
        for (std::size_t i = 0; i < routes.size(); ++i)
            facts.routes.push_back({std::string(routes[i].target), std::string(routes[i].method),
                                    i < first ? AccountTransportPurpose::protected_access
                                              : auth_routes_[i - first].purpose});
        if (overlays_)
            for (std::size_t i = 0; i < ot::routes.size(); ++i)
                facts.routes[4 + public_routes_.size() + i].purpose =
                    AccountTransportPurpose::overlay_read;
        facts.listener = http_listener;
        return composition_->publish(*binding_, facts) != nullptr;
    }

    // #1280, Qt owner, cold: the binding's single install_auth with the extension's hook. The
    // AUTH routes start at table index `first`; guarded ones go to the guarded list.
    bool install_auth(std::size_t first) {
        auto hook = auth_->hook();
        if (!hook)
            return false;
        std::vector<std::uint32_t> login, guarded;
        for (std::size_t i = 0; i < auth_routes_.size(); ++i)
            (auth_routes_[i].guarded ? guarded : login).push_back(std::uint32_t(first + i));
        return binding_->install_auth(std::move(login), std::move(*hook), std::move(guarded));
    }

    // #1463, Qt owner, cold, after install_auth: the binding's install_protected_post with the
    // table indices of the POST command routes, which end where the AUTH routes start.
    bool install_posts(std::span<const bh::Route> routes) {
        std::vector<std::uint32_t> posts;
        const auto end = routes.size() - auth_routes_.size();
        for (auto i = end - post_count_; i < end; ++i)
            posts.push_back(std::uint32_t(i));
        return binding_->install_protected_post(std::move(posts));
    }

  public:
    DrogonTransport(DrogonOptions o, ListenersObserver observer)
        : options_(std::move(o)), observer_(std::move(observer)) {
        life_->target.store(this);
    }
    DrogonTransport(DrogonOptions o, ListenersObserver observer, sa::Composition composition)
        : DrogonTransport(std::move(o), std::move(observer)) {
        composition_.emplace(std::move(composition));
    }
    // #560: with composed command routes, each with its own in-flight gate.
    DrogonTransport(DrogonOptions o, ListenersObserver observer, pc::Composition composition)
        : DrogonTransport(std::move(o), std::move(observer), std::move(composition.access)) {
        commands_ = std::move(composition.commands);
        in_flight_ = composition.in_flight;
        for (std::size_t i = 0; i < commands_.size(); ++i)
            gates_.push_back(std::make_unique<protected_route::InFlight>(in_flight_));
    }
    // #1280: with the AUTH routes of `auth` after the command routes.
    DrogonTransport(DrogonOptions o, ListenersObserver observer, pc::Composition composition,
                    std::shared_ptr<at::Extension> auth, std::vector<at::Route> routes)
        : DrogonTransport(std::move(o), std::move(observer), std::move(composition)) {
        auth_ = std::move(auth);
        auth_routes_ = std::move(routes);
        auth_replies_ = std::make_shared<AuthReplies>(life_);
    }
    // #1463 (protected_post::detail::add_posts): before start, the POST command routes after
    // the command routes, each with its own in-flight gate. false: no composition, already
    // started, POST or overlay routes already added or no input form; nothing changes.
    bool add_posts(std::vector<pp::PostRoute> posts, pp::detail::EncodeInput encode) {
        if (!composition_ || foundation_ || overlays_ || post_count_ || !encode)
            return false;
        commands_.reserve(commands_.size() + posts.size());
        gates_.reserve(gates_.size() + posts.size());
        post_checks_.reserve(posts.size());
        for (auto &r : posts) {
            commands_.push_back({std::move(r.target), r.require_fresh});
            gates_.push_back(std::make_unique<protected_route::InFlight>(in_flight_));
            post_checks_.push_back(r.check);
        }
        post_count_ = posts.size();
        encode_post_ = encode;
        return true;
    }
    // Installed last, before startup. Its gates follow all command gates.
    bool add_overlays(ot::Ports ports) {
        if (!composition_ || foundation_ || overlays_ || !ports.read)
            return false;
        overlays_.emplace(std::move(ports));
        for (std::size_t i = 0; i < ot::routes.size(); ++i)
            gates_.push_back(std::make_unique<protected_route::InFlight>(in_flight_));
        return true;
    }
    ~DrogonTransport() override {
        life_->target.store(nullptr);
        if (framework_.joinable())
            std::terminate(); // no fabricated shutdown for an unreturned owner
    }
    void configure(std::shared_ptr<const native_ws::ElapsedSource> source, const Limits &l,
                   const std::vector<PublicRoute> &public_routes) override {
        elapsed_ = std::move(source);
        limits_ = l;
        public_routes_ = public_routes;
    }
    // Kept for the IO0 Foundation relay, which lands with the producer slice.
    void bind_fatal(detail::FatalRelay relay) noexcept override { fatal_relay_ = relay; }
    void peer_connected(const void *id) override {
        std::lock_guard lock(mutex_);
        if (connecting_)
            connecting_->identity = id;
    }
    Result<StartAccepted> start(Ingress &ingress, std::unique_ptr<native_ws::Profile> profile,
                                StartupObserver startup) override {
        try {
            ingress_ = &ingress;
            profile_ = std::move(profile);
            startup_ = std::move(startup);
            auto *registration = drogon::bounded_http_sdk::Runtime::native_registration();
            if (!registration || !elapsed_)
                return Failure::unavailable;
            const auto &nl = registration->limits();
            peer_count_ = std::size_t(limits_.peers + nl.connections + nl.incomplete_upgrades);
            peers_ = std::make_unique<ConnectionRecord[]>(peer_count_);
            for (std::size_t i = 0; i < peer_count_; ++i)
                peers_[i].mail.resize(std::size_t(limits_.per_peer));
            wire_.resize(std::size_t(limits_.response_bytes + 1));
            bh::Limits limits{peer_count_,
                              limits_.peers,
                              nl.connections + nl.incomplete_upgrades,
                              std::min<std::uint64_t>(limits_.input_slots, peer_count_),
                              std::min<std::uint64_t>(limits_.response_slots, peer_count_),
                              limits_.envelope_bytes,
                              limits_.response_bytes,
                              5000,
                              5000,
                              5000,
                              5000,
                              10};
            // The four internal POST paths, then the composed public routes (#1338); the
            // foundation copies them and refuses more than its route cap or target pool.
            std::vector<bh::Route> routes{
                {"POST", "/api-host/diagnostic", limits_.envelope_bytes, 0, 0},
                {"POST", "/api-host/installation", limits_.envelope_bytes, 0, 0},
                {"POST", "/api-host/credential", limits_.envelope_bytes, 0, 0},
                {"POST", "/api-host/account", limits_.envelope_bytes, 0, 0}};
            for (const auto &r : public_routes_)
                routes.push_back({r.method, r.target, limits_.envelope_bytes, 0, 0});
            if (composition_) { // #264: the protected GET routes, after the public ones
                if (overlays_)
                    for (const auto &r : ot::routes)
                        routes.push_back({"GET", r.target, limits_.envelope_bytes, 0, 0});
                for (const auto &r : composition_->routes)
                    routes.push_back({"GET", r.target, limits_.envelope_bytes, 0, 0});
                // #560: then the command routes; #1463: the last post_count_ are POST routes
                for (std::size_t i = 0; i < commands_.size(); ++i)
                    routes.push_back(
                        post_route(i)
                            ? bh::Route{"POST", commands_[i].target, post_body_bytes, 0, 0}
                            : bh::Route{"GET", commands_[i].target, limits_.envelope_bytes, 0, 0});
                for (const auto &r : auth_routes_) // #1280: then the AUTH POST routes
                    routes.push_back({"POST", r.target, si::AuthHook::body_bytes, 0, 0});
            }
            auto foundation =
                bh::create(limits, routes, {"/api-host/ws", opened, message, closed}, elapsed_,
                           {this, connected, request, ready, ended, removed, drained, nullptr});
            if (!std::holds_alternative<std::unique_ptr<bh::Foundation>>(foundation))
                return Failure::unavailable;
            foundation_ = std::move(std::get<std::unique_ptr<bh::Foundation>>(foundation));
            scratch_ = options_.scratch_parent + "/subathon-host-XXXXXX";
            if (!::mkdtemp(scratch_.data()))
                return Failure::unavailable;
            scratch_created_ = true;
            fs::create_directory(scratch_ + "/empty");
            fs::create_directory(scratch_ + "/upload");
            if (!composition_)
                configure_app();
            else if (!install_ingress(routes))
                return Failure::unavailable;
            framework_ = std::thread([this] {
                bool returned_normally = true;
                try {
                    drogon::app().run();
                } catch (...) {
                    returned_normally = false;
                }
                if (returned_normally)
                    custody_->acknowledge(startup_id_, sc::Party::framework);
                else
                    custody_->framework_exception(startup_id_);
                QMetaObject::invokeMethod(
                    &owner_,
                    [this, returned_normally] {
                        framework_.join();
                        if (!returned_normally) {
                            // A native-framework exception is a failed startup, never
                            // evidence that its partially created owners joined/drained.
                            startup_(Failure::unavailable);
                            return;
                        }
                        if (!drained_.load() || !ok(foundation_->finish()))
                            return;
                        foundation_.reset();
                        profile_.reset();
                        elapsed_.reset();
                        std::error_code error;
                        fs::remove_all(scratch_, error);
                        if (error)
                            return;
                        auto done = std::move(barrier_);
                        if (done)
                            done({true, true, true, true});
                    },
                    Qt::QueuedConnection);
            });
            framework_launched_ = true;
            return StartAccepted{};
        } catch (...) {
            // The Host consumes failure and calls stop on this creating thread.
            return Failure::unavailable;
        }
    }
    void close_peer(const void *id) override {
        std::lock_guard lock(mutex_);
        for (std::size_t i = 0; i < peer_count_; ++i) {
            auto &p = peers_[i];
            if (p.live && p.identity == id && p.wake) {
                (void)foundation_->post(*p.wake, bh::Intent::close);
                return;
            }
        }
    }
    // The reply takes the way of `answer`: ready() adds the POST correlation and frees the
    // route's in-flight place. Closes if the reply cannot be built.
    void refuse_peer(const void *id) override {
        std::lock_guard lock(mutex_);
        for (std::size_t i = 0; i < peer_count_; ++i) {
            auto &p = peers_[i];
            if (!p.live || p.identity != id || !p.wake)
                continue;
            auto intent = bh::Intent::owner_ready;
            try {
                p.access_reply.emplace(public_reply::failure(503, "unavailable"));
            } catch (...) {
                intent = bh::Intent::close;
            }
            (void)foundation_->post(*p.wake, intent);
            return;
        }
    }
    // Gap 2 (api-host-lifecycle-v1-corrections-2.md §1.18): unreachable today, because the
    // mailbox has `per_peer` slots, every lease holds its record's association until it is
    // destroyed, and ordered replies go through the peer's FIFO, never here. Should it be
    // full, the peer is closed instead of losing a reply silently; `response`, never
    // stored, is destroyed after this call releases mutex_, and ResponseLease::Impl's
    // destructor releases its charges exactly once.
    void handoff_peer(const void *id, ResponseLease response) override {
        std::lock_guard lock(mutex_);
        for (std::size_t i = 0; i < peer_count_; ++i) {
            auto &p = peers_[i];
            if (!p.live || p.identity != id || !p.wake)
                continue;
            for (auto &slot : p.mail)
                if (!slot) {
                    slot.emplace(std::move(response));
                    (void)foundation_->post(*p.wake, bh::Intent::owner_ready);
                    return;
                }
            (void)foundation_->post(*p.wake, bh::Intent::close);
            return;
        }
    }
    void handoff(ResponseLease) override { /* Real host uses the private issued-peer binding. */ }
    void stop(StopDeadline deadline, NetworkBarrierObserver barrier) override {
        if (custody_)
            custody_->stop(startup_id_);
        if (stopping_.exchange(true))
            return;
        barrier_ = std::move(barrier);
        if (!framework_launched_) {
            if (custody_)
                custody_->cancel_cold(startup_id_);
            // No run() means no sockets, IO callbacks or joins were created.
            // The existing foundation destructor verifies creator ownership and
            // discards the unstarted SDK binding (including listener records).
            foundation_.reset();
            profile_.reset();
            elapsed_.reset();
            peers_.reset();
            peer_count_ = 0;
            if (scratch_created_) {
                std::error_code error;
                fs::remove_all(scratch_, error);
                if (error)
                    return; // An incomplete cleanup is not a barrier.
                scratch_created_ = false;
            }
            life_->target.store(nullptr, std::memory_order_release);
            auto done = std::move(barrier_);
            done({true, true, true, true});
            return;
        }
        if (foundation_) {
            if (native_live_.load(std::memory_order_acquire)) {
                auto *loop = native_loop_.load(std::memory_order_acquire);
                loop->queueInLoop([this, deadline] { start_native_close(deadline); });
            } else
                (void)foundation_->stop({deadline.nanoseconds});
        } else {
            auto done = std::move(barrier_);
            done({true, true, true, true});
        }
    }
};
bool valid_parent(const std::string &path) {
    if (path.empty() || path.size() > 512 || path.find('\0') != std::string::npos ||
        path.front() != '/')
        return false;
    fs::path parsed(path);
    if (parsed.lexically_normal().string() != path)
        return false;
    fs::path prefix;
    for (const auto &part : parsed) {
        if (part == "." || part == "..")
            return false;
        prefix /= part;
        struct stat status{};
        if (::lstat(prefix.c_str(), &status) || !S_ISDIR(status.st_mode) || S_ISLNK(status.st_mode))
            return false;
    }
    struct stat status{};
    if (::stat(path.c_str(), &status))
        return false;
    return path == "/tmp" ? status.st_uid == 0 && (status.st_mode & S_ISVTX)
                          : status.st_uid == ::geteuid() && (status.st_mode & 0077) == 0;
}
// Validates and canonicalizes the options both factories share.
std::optional<Failure> canonical_options(DrogonOptions &options) {
    if (options.address.empty() || options.address.size() > 45 ||
        options.address.find('\0') != std::string::npos ||
        (options.port && options.port == options.http_port) ||
        !valid_parent(options.scratch_parent))
        return Failure::invalid_options;
    std::array<unsigned char, 16> bytes{};
    std::array<char, 46> canonical{};
    int family = options.address.find(':') == std::string::npos ? AF_INET : AF_INET6;
    if (::inet_pton(family, options.address.c_str(), bytes.data()) != 1 ||
        !::inet_ntop(family, bytes.data(), canonical.data(), canonical.size()))
        return Failure::invalid_options;
    options.address = canonical.data();
    return std::nullopt;
}
} // namespace
Result<std::unique_ptr<Transport>> make_drogon_transport(DrogonOptions options,
                                                         ListenersObserver observer) {
    if (const auto failure = canonical_options(options))
        return *failure;
    return std::unique_ptr<Transport>(
        std::make_unique<DrogonTransport>(std::move(options), std::move(observer)));
}
} // namespace subathon::server::api_host

namespace subathon::server::session_access {
api_host::Result<std::unique_ptr<api_host::Transport>>
make_drogon_transport(api_host::DrogonOptions options, api_host::ListenersObserver observer,
                      Composition composition) {
    if (!composition.policy || !composition.publish ||
        std::any_of(composition.routes.begin(), composition.routes.end(),
                    [](const ProtectedRoute &r) { return !r.handler || r.target.empty(); }))
        return api_host::Failure::invalid_options;
    if (const auto failure = api_host::canonical_options(options))
        return *failure;
    return std::unique_ptr<api_host::Transport>(std::make_unique<api_host::DrogonTransport>(
        std::move(options), std::move(observer), std::move(composition)));
}
} // namespace subathon::server::session_access

namespace subathon::server::protected_commands {
namespace {
bool valid(const Composition &composition) {
    const auto &access = composition.access;
    return access.policy && access.publish && composition.in_flight != 0 &&
           std::none_of(access.routes.begin(), access.routes.end(),
                        [](const session_access::ProtectedRoute &r) {
                            return !r.handler || r.target.empty();
                        }) &&
           std::none_of(composition.commands.begin(), composition.commands.end(),
                        [](const CommandRoute &r) { return r.target.empty(); });
}
} // namespace
api_host::Result<std::unique_ptr<api_host::Transport>>
make_drogon_transport(api_host::DrogonOptions options, api_host::ListenersObserver observer,
                      Composition composition) {
    if (!valid(composition))
        return api_host::Failure::invalid_options;
    if (const auto failure = api_host::canonical_options(options))
        return *failure;
    return std::unique_ptr<api_host::Transport>(std::make_unique<api_host::DrogonTransport>(
        std::move(options), std::move(observer), std::move(composition)));
}
} // namespace subathon::server::protected_commands

namespace subathon::server::auth_transport {
api_host::Result<std::unique_ptr<api_host::Transport>>
make_drogon_transport(api_host::DrogonOptions options, api_host::ListenersObserver observer,
                      protected_commands::Composition composition,
                      std::shared_ptr<Extension> auth) {
    if (!auth || !protected_commands::valid(composition))
        return api_host::Failure::invalid_options;
    auto routes = auth->routes();
    for (auto r = routes.begin(); r != routes.end(); ++r)
        if (r->target.empty() || r->target.front() != '/' ||
            std::any_of(routes.begin(), r, [&](const Route &o) { return o.target == r->target; }))
            return api_host::Failure::invalid_options;
    if (const auto failure = api_host::canonical_options(options))
        return *failure;
    return std::unique_ptr<api_host::Transport>(std::make_unique<api_host::DrogonTransport>(
        std::move(options), std::move(observer), std::move(composition), std::move(auth),
        std::move(routes)));
}
} // namespace subathon::server::auth_transport

namespace subathon::server::protected_post::detail {
bool add_posts(api_host::Transport &transport, std::vector<PostRoute> posts, EncodeInput encode) {
    auto *drogon = dynamic_cast<api_host::DrogonTransport *>(&transport);
    return drogon && drogon->add_posts(std::move(posts), encode);
}
} // namespace subathon::server::protected_post::detail

namespace subathon::server::overlay_transport {
bool install(api_host::Transport &transport, Ports ports) {
    auto *drogon = dynamic_cast<api_host::DrogonTransport *>(&transport);
    return drogon && drogon->add_overlays(std::move(ports));
}
} // namespace subathon::server::overlay_transport
