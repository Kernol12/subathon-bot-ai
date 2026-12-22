// SPDX-License-Identifier: GPL-3.0-or-later
// #1463 rig: desktop logout as a protected POST command route. The api-010 N rig pattern (real
// Host over real SQL seeded at the Host's head, the shipping Drogon transport over loopback, the
// SESSION-003 policy owner, binding and facts) composed through protected_post: GET
// /api/reference/v1/timer is command route 0 (the production reference dispatcher, the
// characterisation control), POST /api/v1/logout route 1 (logout_route), and two probe POST
// routes 2 and 3 answered by a test probe that records the decoded input. Sessions S (token
// 64x'0') and U (token 64x'f') of account A; digests from session-resolution-v1's vector table.
// State is read through a side connection, never the product's writer. Expected bytes come from
// http-api-login-v1 (LG), reference-http-v1 (RH) and the foundation head (BF), never the code.
#pragma once
#include "../api_010/wire_fixture.hpp"
#include "logout_route.hpp"

#include <QFile>
#include <algorithm>
#include <cstring>

namespace api013logout {
using namespace api010;
using namespace api010::wire;
namespace pp = subathon::server::protected_post;
namespace lr = subathon::server::logout_route;
using subathon::server::AccountSessionDigest;
using subathon::server::SessionRecordState;

constexpr auto logout = lr::target;
constexpr auto probe_a = "/api/v1/probe-a"sv, probe_b = "/api/v1/probe-b"sv;
inline const std::string token_u = std::string(64, 'f');

// SR l.331, l.333: the published digest of a token of 64 times `digit`.
inline AccountSessionDigest vector_digest(char digit) {
    QFile file(QFINDTESTDATA("../../../docs/contracts/session-resolution-v1.md"));
    require(file.open(QIODevice::ReadOnly), "FIXTURE: SR vectors");
    while (!file.atEnd()) {
        const auto fields = file.readLine().split('`');
        if (fields.size() != 5 || fields[1] != QByteArray(64, digit))
            continue;
        const auto raw = QByteArray::fromHex(fields[3]);
        require(raw.size() == 32 && raw.toHex() == fields[3], "FIXTURE: canonical SR digest");
        AccountSessionDigest out{};
        std::memcpy(out.data(), raw.data(), 32);
        return out;
    }
    throw std::runtime_error("FIXTURE: missing SR vector");
}

// One session of the access step's source.
struct Entry {
    const char *ref;
    SessionRecordState state = SessionRecordState::active;
    std::int64_t expires = 86401000;
};
struct Sessions final : subathon::server::CurrentSessionSource {
    AccountSessionDigest z = vector_digest('0'), f = vector_digest('f');
    Entry s{"S"}, u{"U"};
    subathon::server::SessionLookup load_current(const SessionLookupRequest &request,
                                                 const subathon::server::SessionLimits &) override {
        const Entry *e = request.digest == z ? &s : request.digest == f ? &u : nullptr;
        if (!e)
            return subathon::server::SessionMissing{};
        subathon::server::CompleteSessionFacts out;
        out.session = {"I",      "A",  e->ref, "E",       "F", "R", request.digest,
                       e->state, 1000, 1000,   e->expires};
        out.account = {"I", "A", "F", true};
        out.installation = {"I", "E"};
        out.snapshot_ref = "p";
        return out;
    }
};

// The Host's dispatcher: logout (route 1), the probe (routes 2, 3), else the reference GET.
struct Parts {
    std::shared_ptr<rh::Dispatcher> production;
    std::unique_ptr<lr::Dispatcher> logout;
    std::vector<std::pair<std::uint32_t, std::string>> probed; // (route, body) per probe command
};
class Composite final : public host::CommandDispatcher {
  public:
    explicit Composite(std::shared_ptr<Parts> p) : p_(std::move(p)) {}
    host::OwnedReply diagnostic(host::CommandView v) override {
        return p_->production->diagnostic(v);
    }
    void execute(host::CommandHandle h, host::CommandView v) override {
        if (p_->logout && p_->logout->handles(v))
            return p_->logout->execute(std::move(h), v);
        const auto input =
            v.route == host::RouteId::protected_route ? pp::decode_input(v.bytes) : std::nullopt;
        if (input && (input->command.route == 2 || input->command.route == 3)) {
            std::string body(input->body.size(), '\0');
            std::memcpy(body.data(), input->body.data(), body.size());
            p_->probed.emplace_back(input->command.route, std::move(body));
            return (void)h.finish(host::OwnedReply{pr::encode_reply(s3::probe_reply())});
        }
        p_->production->execute(std::move(h), v);
    }

  private:
    std::shared_ptr<Parts> p_;
};

struct Setup {
    Entry s{"S"};             // S in the access step's source
    std::vector<QString> sql; // further literal statements after the seed
};
struct LogoutHost {
    Store store;
    QTemporaryDir scratch;
    std::shared_ptr<Log> log = std::make_shared<Log>();
    std::shared_ptr<Parts> parts = std::make_shared<Parts>();
    std::shared_ptr<SourceClock> clock = std::make_shared<SourceClock>();
    ReferenceConfigurationArchive configuration{rif::versions()};
    s3::PolicyOwner owner;
    Sessions sessions;
    std::unique_ptr<host::Host> instance;
    std::unique_ptr<session_clock::HostClock> host_clock;
    std::unique_ptr<rh::SnapshotRead> read;
    std::uint16_t http_port = 0;

    explicit LogoutHost(Setup setup = {}) {
        require(scratch.isValid(), "FIXTURE: scratch parent");
        require(sessions.z == s3::digest_z, "FIXTURE: SR vector of Z");
        sessions.s = setup.s;
        parts->production = std::make_shared<rh::Dispatcher>(true);
        Seed s;
        // U: a copy of S with its own reference and the digest of 64x'f'.
        s.sql = {
            digest_z_sql(),
            QString("INSERT INTO subathon_account_sessions SELECT installation_ref,"
                    "account_ref,X'55',installation_epoch_ref,account_epoch_ref,"
                    "record_revision_ref,digest_format,X'%1',state,retention,"
                    "lifetime_started_utc_ms,authenticated_utc_ms,expires_utc_ms FROM "
                    "subathon_account_sessions WHERE session_ref=X'53'")
                .arg(QString::fromLatin1(
                    QByteArray(reinterpret_cast<const char *>(sessions.f.data()), 32).toHex()))};
        s.sql.insert(s.sql.end(), setup.sql.begin(), setup.sql.end());
        seed(store.path, s);
        host::Options o;
        o.store_path = store.path.toStdString();
        o.writer_limits = account_sessions_fixture::limits();
        o.writer_limits.pending_batches = 128;
        host::DrogonOptions network;
        network.scratch_parent = QDir(scratch.path()).canonicalPath().toStdString();
        pp::Composition c;
        c.base.access.registry = s3::admitted();
        c.base.access.facts = s3::reference_facts();
        c.base.access.publish = [this](s3::si::Binding &b, const s3::sp::Facts &f) {
            return owner.publish(b, f);
        };
        c.base.access.policy = owner.policy.get();
        c.base.access.installation_ref = "I";
        c.base.access.resolve = [this](const SessionLookupRequest &r, bool fresh) {
            return subathon::server::resolve_current_account_session(r, fresh, sessions, *clock);
        };
        c.base.commands = {{std::string(timer), false}};
        c.posts = {lr::route(), {std::string(probe_a)}, {std::string(probe_b)}};
        auto transport = pp::make_drogon_transport(
            network, [this](const host::ListenerEndpoints &e) { http_port = e.http_port; },
            std::move(c));
        require(std::holds_alternative<std::unique_ptr<host::Transport>>(transport),
                "FIXTURE: composed Drogon transport");
        instance = hooks::HostAccess::create(
            std::move(o), std::move(std::get<std::unique_ptr<host::Transport>>(transport)),
            std::make_unique<Composite>(parts), {{}, [l = log](const auto &e) { l->add(e); }});
        host_clock = session_clock::testing::HostClockAccess::create(*instance, clock);
        read = std::make_unique<rh::SnapshotRead>(configuration, *host_clock, "T");
        parts->production->bind(*read);
        lr::Ports ports;
        ports.installation_ref = "I";
        ports.policy_revision_ref = "p";
        ports.clock = host_clock.get();
        ports.store = [](const SqliteWorkSession &w, AccountSessionReadScope scope) {
            return std::make_unique<SqliteAccountSessionUnit>(w, scope);
        };
        parts->logout = std::make_unique<lr::Dispatcher>(1, std::move(ports));
        success(instance->start([](auto) {}), "FIXTURE: Host::start");
        require(QTest::qWaitFor(
                    [&] {
                        const auto s = instance->inspect();
                        return s.state == host::State::serving && s.storage_active;
                    },
                    wait_ms),
                "FIXTURE: serving with active storage");
        require(http_port != 0, "FIXTURE: actual HTTP listener");
    }
    ~LogoutHost() {
        log->set_observer({});
        instance->request_stop();
        if (!QTest::qWaitFor(
                [&] {
                    const auto s = instance->inspect();
                    return (s.state == host::State::stopped || s.state == host::State::failed) &&
                           s.writer_barrier && s.network_barrier && s.owner_cleanup;
                },
                wait_ms))
            std::_Exit(90); // fixture: no fabricated shutdown
    }
    std::string send(std::string_view text) { return s3::round_trip(http_port, text).bytes; }
    std::string timer_get() { return send(s3::request("GET", timer, s3::bearer(s3::token_z()))); }
    std::size_t ended() { return log->count(K::command_ended) + log->count(K::command_cancelled); }

    // Side-connection reads. One session row as text, every column in order.
    std::string row(char ref) {
        const auto rows = account_sessions_fixture::Observer(store.path)
                              .rows(QString("SELECT * FROM subathon_account_sessions WHERE "
                                            "session_ref=X'%1'")
                                        .arg(QByteArray(1, ref).toHex()));
        return rows.size() == 1 ? text(rows[0]) : "rows: " + std::to_string(rows.size());
    }
    int state(char ref) {
        const auto rows = account_sessions_fixture::Observer(store.path)
                              .rows(QString("SELECT state FROM subathon_account_sessions WHERE "
                                            "session_ref=X'%1'")
                                        .arg(QByteArray(1, ref).toHex()));
        return rows.size() == 1 ? rows[0][0].toInt() : -1;
    }
    // Every table except the sessions table, rows sorted: "the running subathon unchanged".
    std::string others() {
        account_sessions_fixture::Observer o(store.path);
        std::string out;
        for (const auto &t : o.rows("SELECT name FROM sqlite_master WHERE type='table' AND "
                                    "name<>'subathon_account_sessions' ORDER BY name")) {
            std::vector<std::string> lines;
            for (const auto &r : o.rows("SELECT * FROM \"" + t[0].toString() + "\""))
                lines.push_back(text(r));
            std::sort(lines.begin(), lines.end());
            out += t[0].toString().toStdString() + '\n';
            for (const auto &l : lines)
                out += l + '\n';
        }
        return out;
    }
    template <class Row> static std::string text(const Row &r) {
        std::string out;
        for (const auto &v : r)
            out +=
                (v.isNull()                            ? std::string("NULL")
                 : v.typeId() == QMetaType::QByteArray ? "x" + v.toByteArray().toHex().toStdString()
                                                       : v.toString().toStdString()) +
                '|';
        return out;
    }
};

// One POST; a row changes exactly one member through its with_ setter.
struct Post {
    std::string_view target = logout;
    std::string auth = s3::bearer(s3::token_z());
    std::string type = "Content-Type: application/json\r\n";
    std::string extra; // further field lines
    std::string body = "{}";
    Post with_target(std::string_view v) const { return set(&Post::target, v); }
    Post with_auth(std::string v) const { return set(&Post::auth, std::move(v)); }
    Post with_type(std::string v) const { return set(&Post::type, std::move(v)); }
    Post with_extra(std::string v) const { return set(&Post::extra, std::move(v)); }
    Post with_body(std::string v) const { return set(&Post::body, std::move(v)); }
    template <class M, class V> Post set(M Post::*member, V v) const {
        Post out = *this;
        out.*member = std::move(v);
        return out;
    }
    std::string text() const {
        return s3::request("POST", target,
                           auth + type + extra + "Content-Length: " + std::to_string(body.size()) +
                               "\r\n") +
               body;
    }
};
// The closed failure reply (s3::failure) with an admitted correlation in the body (RH l.97–98).
inline std::string failure(std::string_view status_line, std::string_view code,
                           std::string_view correlation) {
    const std::string body = "{\"code\":\"" + std::string(code) + "\",\"correlation_id\":\"" +
                             std::string(correlation) + "\"}";
    return std::string(status_line) + "\r\nContent-Length: " + std::to_string(body.size()) +
           "\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: application/json\r\n"
           "X-Content-Type-Options: nosniff\r\n\r\n" +
           body;
}
// LG l.36–40, l.117: 200 LogoutResult `{}` with K1 and no correlation.
inline const std::string logout_ok = ok("{}");
inline QByteArray bytes_of(const std::string &s) { return QByteArray::fromStdString(s); }

// A refusal row: `p` changes one input and gets exactly `expected`; sessions S and U and every
// other table stay unchanged. Then the positive control in the same run: logout with `token` is
// 200 `{}` and revokes session `ref` (LG l.117–118).
inline void refusal(LogoutHost &live, const Post &p, const std::string &expected,
                    const std::string &token = s3::token_z(), char ref = 'S') {
    const auto s = live.row('S'), u = live.row('U'), o = live.others();
    QCOMPARE(bytes_of(live.send(p.text())), bytes_of(expected));
    QCOMPARE(bytes_of(live.row('S')), bytes_of(s));
    QCOMPARE(bytes_of(live.row('U')), bytes_of(u));
    QCOMPARE(bytes_of(live.others()), bytes_of(o));
    QCOMPARE(bytes_of(live.send(Post{}.with_auth(s3::bearer(token)).text())), bytes_of(logout_ok));
    QCOMPARE(live.state(ref), 1);
}
} // namespace api013logout
