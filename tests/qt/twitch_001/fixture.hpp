// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001 (#333) tests: fake ports, an independent TWA1 application builder and URL/form
// decoding.
// Contract r11 at a4a52eaa (PR #960). Synthetic values only; no network, no credentials.
#include <QUrlQuery>
#include <QtTest>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <subathon/server/sqlite_writer.hpp>
#include <subathon/server/twitch_authorization_records.hpp>
#include <vector>

namespace twitch_test {
using namespace subathon::server::twitch;
using Bytes = std::vector<unsigned char>;

inline Bytes bytes_of(std::string_view text) { return {text.begin(), text.end()}; }
inline Bytes bytes_of(std::span<const unsigned char> view) { return {view.begin(), view.end()}; }
inline std::string text_of(std::span<const unsigned char> view) {
    return {view.begin(), view.end()};
}
// Contract hex literals; spaces are layout separators (fromHex skips them).
inline Bytes from_hex(std::string_view hex) {
    return bytes_of(
        QByteArray::fromHex(QByteArray(hex.data(), qsizetype(hex.size()))).toStdString());
}

// Independent TWA1 builder written from the records contract's layout table: magic `TWA`,
// version 01, kind, then the fields as unsigned big-endian integers and s16 strings.
struct Twa1 {
    Bytes out{0x54, 0x57, 0x41, 0x01};
    Twa1 &u8(unsigned v) {
        out.push_back(static_cast<unsigned char>(v));
        return *this;
    }
    Twa1 &u16(unsigned v) { return u8(v >> 8).u8(v & 0xff); }
    Twa1 &u64(std::uint64_t v) {
        for (int shift = 56; shift >= 0; shift -= 8)
            u8(static_cast<unsigned>((v >> shift) & 0xff));
        return *this;
    }
    Twa1 &s16(std::string_view s) {
        u16(static_cast<unsigned>(s.size()));
        out.insert(out.end(), s.begin(), s.end());
        return *this;
    }
};
inline Bytes application_bytes(std::string_view client_id, std::string_view secret) {
    return Twa1{}.u8(0x01).u8(0x01).s16(client_id).s16(secret).out;
}
struct GrantFields {
    unsigned role = 1, state = 2, reason = 0;
    std::uint64_t generation = 1;
    std::string client_id, user_id, login, access, refresh;
    std::uint64_t expires = 0;
    std::vector<std::string> scopes;
};
inline Bytes grant_bytes(const GrantFields &g) {
    Twa1 b;
    b.u8(0x03).u8(g.role).u8(g.state).u8(g.reason).u64(g.generation);
    b.s16(g.client_id).s16(g.user_id).s16(g.login).s16(g.access).s16(g.refresh).u64(g.expires);
    b.u16(static_cast<unsigned>(g.scopes.size()));
    for (const auto &scope : g.scopes)
        b.s16(scope);
    return b.out;
}

// application/x-www-form-urlencoded decoding; accepts both `+` and `%20` for a space.
using Params = std::vector<std::pair<std::string, std::string>>;
inline Params decode_params(std::string_view query) {
    QString text = QString::fromStdString(std::string(query)).replace('+', QStringLiteral("%20"));
    Params out;
    for (const auto &[key, value] : QUrlQuery(text).queryItems(QUrl::FullyDecoded))
        out.emplace_back(key.toStdString(), value.toStdString());
    return out;
}
inline std::optional<std::string> param(const Params &params, std::string_view name) {
    for (const auto &[key, value] : params)
        if (key == name)
            return value;
    return std::nullopt;
}

// The credential in a request header value: after the scheme and one space, up to the end or a
// delimiter. The header's name and scheme stay open (tolerance); the token is compared whole.
inline std::string credential_token(std::string_view value) {
    const auto space = value.find(' ');
    if (space == std::string_view::npos)
        return {};
    value.remove_prefix(space + 1);
    const auto end = value.find_first_of(" ,;\t");
    return std::string(value.substr(0, end));
}
enum class Endpoint { token, validate, revoke, other };
// The complete parsed path must match (§0 names paths only; the host stays open).
inline Endpoint endpoint_of(std::string_view url) {
    const auto path = QUrl(QString::fromStdString(std::string(url))).path();
    if (path == QLatin1String("/oauth2/token"))
        return Endpoint::token;
    if (path == QLatin1String("/oauth2/validate"))
        return Endpoint::validate;
    if (path == QLatin1String("/oauth2/revoke"))
        return Endpoint::revoke;
    return Endpoint::other;
}

// Scripted HttpPort: one FIFO of replies per endpoint; an unscripted request is answered
// not_sent. Every request is recorded with its decoded form body.
struct FakeHttp final : HttpPort {
    struct Seen {
        Endpoint endpoint;
        HttpRequest request;
        Params form;
    };
    std::map<Endpoint, std::deque<std::variant<HttpResponse, TransportFailure>>> replies;
    // Validate replies keyed by the whole credential in a request header (credential_token);
    // checked before the FIFO, so grants validated at start() need no assumed order.
    std::map<std::string, HttpResponse> validate_by_token;
    std::vector<Seen> seen;
    std::vector<std::string> *log = nullptr;
    // Runs at the start of each exchange (ex. 21 posts queued acquisitions from it).
    std::function<void(const HttpRequest &)> on_exchange;
    void reply(Endpoint e, int status, std::string body) {
        replies[e].push_back(HttpResponse{status, {}, std::move(body)});
    }
    void fail(Endpoint e, TransportFailure f) { replies[e].push_back(f); }
    std::variant<HttpResponse, TransportFailure> exchange(const HttpRequest &request) override {
        auto e = endpoint_of(request.url);
        if (on_exchange)
            on_exchange(request);
        seen.push_back({e, request, decode_params(request.form_body)});
        if (log)
            log->push_back(e == Endpoint::token      ? "http:token"
                           : e == Endpoint::validate ? "http:validate"
                           : e == Endpoint::revoke   ? "http:revoke"
                                                     : "http:other");
        if (e == Endpoint::validate) // the whole credential (V1091-2), not a substring
            for (const auto &[name, value] : request.headers)
                if (auto it = validate_by_token.find(credential_token(value));
                    it != validate_by_token.end())
                    return it->second;
        auto &queue = replies[e];
        if (queue.empty())
            return TransportFailure::not_sent;
        auto next = queue.front();
        queue.pop_front();
        return next;
    }
    int count(Endpoint e) const {
        int n = 0;
        for (const auto &s : seen)
            n += s.endpoint == e;
        return n;
    }
};

struct FakeClock final : Clock {
    std::optional<std::uint64_t> utc{1795000000000}, elapsed{0};
    // Scripted utc_ms() results, consumed one per read before `utc` is used (V333I5-4).
    std::deque<std::optional<std::uint64_t>> utc_reads;
    std::optional<std::uint64_t> utc_ms() override {
        if (utc_reads.empty())
            return utc;
        const auto next = utc_reads.front();
        utc_reads.pop_front();
        return next;
    }
    std::optional<std::uint64_t> elapsed_ms() override { return elapsed; }
};

// The first attempt's bytes are 32 x 0xFE, whose standard Base64 and base64url forms differ
// (state_fe_url below); later attempts count down from 0xFD.
inline constexpr auto state_fe_url = "_v7-_v7-_v7-_v7-_v7-_v7-_v7-_v7-_v7-_v7-_v4";
struct FakeStateSource final : StateSource {
    unsigned char next_fill = 0xFE;
    std::vector<std::array<unsigned char, 32>> issued;
    std::array<unsigned char, 32> next() override {
        std::array<unsigned char, 32> out;
        out.fill(next_fill--);
        issued.push_back(out);
        return out;
    }
};

// Sessions are allowed per operation and role; current() refs are "pre-N", in_unit() refs
// "unit-N", so a row can tell which check a decision came from.
struct FakeAuthority final : AuthorityPort {
    struct Session {
        std::string account;
        bool active = true, fresh = true;
        std::set<std::pair<Operation, int>> rights;
    };
    std::map<std::string, Session> sessions;
    int current_calls = 0, unit_calls = 0;
    std::optional<ManagementDecision> decide(const SessionBinding &b, Operation op,
                                             std::optional<GrantRole> role, bool fresh,
                                             std::string ref) {
        auto it = sessions.find(b.session_ref);
        if (it == sessions.end() || !it->second.active || it->second.account != b.account_ref ||
            (fresh && !it->second.fresh) ||
            !it->second.rights.contains({op, role ? static_cast<int>(*role) : 0}))
            return std::nullopt;
        return ManagementDecision{op, role, b.account_ref, b.session_ref, std::move(ref)};
    }
    std::optional<ManagementDecision> current(const SessionBinding &b, Operation op,
                                              std::optional<GrantRole> role, bool fresh) override {
        return decide(b, op, role, fresh, "pre-" + std::to_string(++current_calls));
    }
    std::optional<ManagementDecision> in_unit(const subathon::server::SqliteWorkSession &,
                                              const SessionBinding &b, Operation op,
                                              std::optional<GrantRole> role, bool fresh) override {
        return decide(b, op, role, fresh, "unit-" + std::to_string(++unit_calls));
    }
};

// In-memory GrantStore that behaves as state §3 "Units": guards compared to the exact stored
// bytes (stale), then the in-unit authority (denied), then the writes. #963 C2: stage() and
// stage_management() run the same unit and both append to `staged`; each call is counted, and a
// management unit records its context (a ConsoleUnit resolves no authority).
struct FakeStore final : GrantStore {
    struct Staged {
        std::vector<std::pair<Slot, std::optional<Bytes>>> guards;
        std::vector<std::pair<Slot, Bytes>> writes;
        std::optional<UnitAuthority> authority;
        StageOutcome outcome;
        std::optional<ManagementContext> context; // set by stage_management only
    };
    explicit FakeStore(FakeAuthority &a) : authority(a) {}
    FakeAuthority &authority;
    std::map<Slot, Bytes> values;
    std::vector<Staged> staged;
    // A scripted result is returned as given, without the guard or authority check; `lands`
    // applies the writes anyway (a terminal unit whose COMMIT landed).
    struct Scripted {
        StageResult result;
        bool lands = false;
    };
    std::deque<Scripted> stage_script;
    // Runs when a unit is entered, before its guard and in-unit authority checks (ex. 4: the
    // freshness lapses after every pre-check, however many the service makes).
    std::function<void()> on_unit_entry;
    int loads = 0;
    std::vector<std::vector<Slot>> load_slots; // the slots of each load, in order
    std::set<Slot> unreadable;                 // #270 CredentialError for these slots (ex. 36)
    // Consulted on each load; a returned failure ends that load (ex. 43's cleanup load).
    std::function<std::optional<LoadFailure>()> load_hook;
    std::vector<std::string> *log = nullptr;
    // C333-STAGE row: a committed unit whose outcome carries no decision.
    bool drop_decision = false;
    // #963 C2 counts: calls of stage() and of stage_management(). With `default_management` the
    // store keeps GrantStore's default stage_management (no durable audit: not_started, no unit).
    int stage_calls = 0, management_calls = 0;
    bool default_management = false;
    StageOutcome stage(std::span<const SlotGuard> guards, std::span<const SlotWrite> writes,
                       const std::optional<UnitAuthority> &unit) override {
        ++stage_calls;
        return run_unit(guards, writes, unit, std::nullopt);
    }
    StageOutcome stage_management(std::span<const SlotGuard> guards,
                                  std::span<const SlotWrite> writes,
                                  const ManagementContext &context) override {
        ++management_calls;
        if (default_management)
            return GrantStore::stage_management(guards, writes, context);
        const auto *session = std::get_if<UnitAuthority>(&context.unit);
        return run_unit(guards, writes,
                        session ? std::optional<UnitAuthority>(*session) : std::nullopt, context);
    }
    StageOutcome run_unit(std::span<const SlotGuard> guards, std::span<const SlotWrite> writes,
                          const std::optional<UnitAuthority> &unit,
                          const std::optional<ManagementContext> &context) {
        if (on_unit_entry)
            on_unit_entry();
        Staged s;
        for (const auto &g : guards)
            s.guards.emplace_back(g.slot, g.bytes ? std::optional<Bytes>(bytes_of(*g.bytes))
                                                  : std::nullopt);
        for (const auto &w : writes)
            s.writes.emplace_back(w.slot, bytes_of(w.bytes));
        s.authority = unit;
        s.context = context;
        if (!stage_script.empty()) {
            auto next = stage_script.front();
            stage_script.pop_front();
            s.outcome.result = next.result;
            if (next.lands)
                for (const auto &[slot, bytes] : s.writes)
                    values[slot] = bytes;
            if (log)
                log->push_back("stage");
            staged.push_back(s);
            return {s.outcome.result, std::nullopt};
        }
        s.outcome.result = StageResult::committed;
        for (const auto &[slot, guard] : s.guards) {
            auto it = values.find(slot);
            if ((it == values.end()) != !guard || (guard && it->second != *guard))
                s.outcome.result = StageResult::stale;
        }
        if (s.outcome.result == StageResult::committed && unit) {
            s.outcome.decision = authority.in_unit({}, unit->binding, unit->operation, unit->role,
                                                   unit->require_fresh);
            if (!s.outcome.decision)
                s.outcome.result = StageResult::denied;
        }
        if (s.outcome.result == StageResult::committed)
            for (const auto &[slot, bytes] : s.writes)
                values[slot] = bytes;
        if (drop_decision)
            s.outcome.decision.reset();
        if (log)
            log->push_back("stage");
        staged.push_back(s);
        return {s.outcome.result, s.outcome.decision};
    }
    LoadResult load(std::span<const Slot> wanted) override {
        ++loads;
        load_slots.emplace_back(wanted.begin(), wanted.end());
        if (log)
            log->push_back("load");
        if (load_hook)
            if (auto failure = load_hook())
                return *failure;
        std::vector<LoadedSlot> out;
        for (auto slot : wanted) {
            if (unreadable.contains(slot))
                out.push_back({slot, SlotUnreadable{}});
            else if (auto it = values.find(slot); it != values.end())
                out.push_back({slot, SecretBytes::copy_of(it->second)});
            else
                out.push_back({slot, SlotMissing{}});
        }
        return out;
    }
};

struct RecordingObserver final : GrantObserver {
    std::vector<std::pair<GrantRole, std::uint64_t>> ended_calls;
    std::vector<std::string> *log = nullptr;
    void ended(GrantRole role, std::uint64_t g) override {
        ended_calls.emplace_back(role, g);
        if (log)
            log->push_back("ended");
    }
};
struct RecordingAudit final : AuditPort {
    std::vector<AuditFact> facts;
    void record(const AuditFact &fact) override { facts.push_back(fact); }
};

// Session S1 of account acct-1 with every right; S2 is a second session of that account.
inline SessionBinding binding(std::string_view session = "S1") {
    SessionBinding b;
    b.installation_ref = "inst-1";
    b.digest.fill(session == "S1" ? 0x11 : 0x22);
    b.session_ref = session;
    b.account_ref = "acct-1";
    return b;
}
inline constexpr auto callback_url = "https://h.example/twitch/cb";
inline subathon::server::ConnectorSetupContext context(bool with_callback = true) {
    subathon::server::ConnectorSetupContext c;
    if (with_callback)
        c.installation_callback_url = callback_url;
    return c;
}
// #963 C2 (management-audit §4 "Authorization builds the context"): staged unit `s` came from
// stage_management with a session context of exactly these fields and the binding of `session`.
inline bool session_unit(const FakeStore::Staged &s, Operation op, std::optional<GrantRole> role,
                         bool fresh, std::optional<AuthorizationIntent> intent,
                         std::string_view session = "S1") {
    if (!s.context || s.context->intent != intent)
        return false;
    const auto *u = std::get_if<UnitAuthority>(&s.context->unit);
    const auto b = binding(session);
    return u && u->operation == op && u->role == role && u->require_fresh == fresh &&
           u->binding.installation_ref == b.installation_ref && u->binding.digest == b.digest &&
           u->binding.session_ref == b.session_ref && u->binding.account_ref == b.account_ref;
}
// The same for a console unit (state §3 "Console authority").
inline bool console_unit(const FakeStore::Staged &s, Operation op, std::optional<GrantRole> role,
                         std::optional<AuthorizationIntent> intent) {
    if (!s.context || s.context->intent != intent)
        return false;
    const auto *c = std::get_if<ConsoleUnit>(&s.context->unit);
    return c && c->operation == op && c->role == role;
}

// Raw JSON body from ordered key/raw-value pairs ("null", "[]", "\"x\"", "5011271").
inline std::string
json(std::initializer_list<std::pair<std::string_view, std::string_view>> fields) {
    std::string out = "{";
    for (const auto &[key, raw] : fields)
        out += (out.size() > 1 ? "," : "") + std::string("\"") + std::string(key) +
               "\":" + std::string(raw);
    return out + "}";
}

// Owns every fake; `make()` builds a fresh Authorization over the same store (a restart).
struct Harness {
    std::vector<std::string> events; // one ordered log: http:*, stage, load, ended
    FakeHttp http;
    FakeClock clock;
    FakeStateSource states;
    FakeAuthority authority;
    FakeStore store{authority};
    RecordingObserver observer;
    RecordingAudit audit;
    std::unique_ptr<Authorization> auth;
    Harness() {
        http.log = store.log = observer.log = &events;
        FakeAuthority::Session all;
        all.account = "acct-1";
        for (auto op :
             {Operation::configure_application, Operation::link_grant, Operation::disconnect_grant})
            for (int role : {0, 1, 2})
                all.rights.insert({op, role});
        authority.sessions["S1"] = all;
        authority.sessions["S2"] = all;
        make();
    }
    Authorization &make() {
        auth.reset();
        auth =
            std::make_unique<Authorization>(http, clock, states, store, authority, observer, audit);
        return *auth;
    }
    // A stored validated application `cid-A`/`sec-1` (records V1), loaded by start().
    void stored_application() {
        store.values[Slot::application] = application_bytes("cid-A", "sec-1");
    }
    // A stored `02` grant, validated as stored when start() runs (keyed by its access token).
    void start_healthy(Slot slot, const GrantFields &g, std::string_view expires_in = "5011271") {
        store.values[slot] = grant_bytes(g);
        std::string scopes = "[";
        for (const auto &v : g.scopes)
            scopes += (scopes.size() > 1 ? ",\"" : "\"") + v + "\"";
        http.validate_by_token[g.access] =
            HttpResponse{200,
                         {},
                         json({{"client_id", "\"" + g.client_id + "\""},
                               {"login", "\"" + g.login + "\""},
                               {"scopes", scopes + "]"},
                               {"user_id", "\"" + g.user_id + "\""},
                               {"expires_in", expires_in}})};
    }
};

// Test-side TWA1 grant parser from the layout table (independent of the codec).
inline std::optional<GrantFields> parse_grant(const Bytes &b) {
    std::size_t at = 0;
    auto take = [&](std::size_t n) -> std::optional<std::uint64_t> {
        if (at + n > b.size())
            return std::nullopt;
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < n; ++i)
            v = (v << 8) | b[at++];
        return v;
    };
    auto str = [&](std::string &out) {
        auto n = take(2);
        if (!n || at + *n > b.size())
            return false;
        out.assign(b.begin() + at, b.begin() + at + *n);
        at += *n;
        return true;
    };
    GrantFields g;
    if (b.size() < 16 || take(4) != 0x54574101u || take(1) != 3u)
        return std::nullopt;
    g.role = unsigned(*take(1)), g.state = unsigned(*take(1)), g.reason = unsigned(*take(1));
    g.generation = *take(8);
    if (!str(g.client_id) || !str(g.user_id) || !str(g.login) || !str(g.access) || !str(g.refresh))
        return std::nullopt;
    auto expires = take(8), count = take(2);
    if (!expires || !count)
        return std::nullopt;
    g.expires = *expires;
    g.scopes.resize(*count);
    for (auto &scope : g.scopes)
        if (!str(scope))
            return std::nullopt;
    return at == b.size() ? std::optional<GrantFields>(g) : std::nullopt;
}
// C333-4: a staged grant equals the expected fields, with expires_utc_ms not asserted.
inline bool same_grant(const Bytes &staged, GrantFields expected) {
    auto got = parse_grant(staged);
    if (!got)
        return false;
    expected.expires = got->expires;
    return grant_bytes(*got) == grant_bytes(expected);
}

template <class T> bool refused_with(const Outcome<T> &outcome, Refusal expected) {
    return std::holds_alternative<Refusal>(outcome) && std::get<Refusal>(outcome) == expected;
}
} // namespace twitch_test
