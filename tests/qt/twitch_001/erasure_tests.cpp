// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 (#333) erasure gate (advisor 333.43; design 333.48): no reply or callback byte
// survives cleanup in a heap block. This executable replaces every global operator new/delete
// form. While a flow is scanned, each freed block is searched before release; after the flow's
// cleanup, every live block is searched. A block matches when it holds any `fragment`-byte window
// of a synthetic value, so truncated copies count. The fakes here keep no copy in operator-new
// memory: replies are built before the scan and moved out, requests are inspected in place, and
// the store keeps its records in malloc blocks that it wipes.
// Limitations (333.48 condition 5; T333I4-1): (1) stack and register residue (333.43's
// structural grep and review); (2) sodium_malloc blocks (libsodium wipes them); (3) the production
// HTTP adapter's buffers (outside the fakes; owned by #1118, 333.53); (4) malloc-family blocks
// (malloc, realloc, calloc, strdup) and Qt containers, which allocate with malloc, are not scanned:
// the suite relies on 333.43's structural property that the Twitch sources hold reply bytes only in
// std::string and wire::Text; (5) copies shorter than `fragment` bytes are not detected. N1 and the
// controls P1-P3 pass before I4; E1-E5 were intended red until I4, and E6 (probe response headers)
// until I5.
#include "fixture.hpp"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>

using namespace twitch_test;

namespace {
// The match window (333.48 condition 3: fixed, at most 16 bytes; set in the test review).
constexpr std::size_t fragment = 12;

// Zeroes n bytes; the barrier keeps the store from being dropped before a free.
void wipe(void *p, std::size_t n) noexcept {
    std::memset(p, 0, n);
    asm volatile("" : : "r"(p) : "memory");
}
void sink(const void *p) noexcept { asm volatile("" : : "r"(p) : "memory"); }

// Every operator-new block sits behind a header on one intrusive list, so the live scan can walk
// them all. The hook takes a lock and never allocates or copies.
struct Block {
    Block *prev, *next;
    std::size_t size;
    void *raw;
};
static_assert(sizeof(Block) % alignof(std::max_align_t) == 0);
constinit Block live_head{&live_head, &live_head, 0, nullptr};
constinit std::mutex live_lock;
constinit std::atomic<bool> armed{false};
constinit std::atomic<int> freed_hits{0};
// The synthetic values, as views of static storage; set before a scan.
constinit std::array<std::string_view, 8> needles{};
constinit std::size_t needle_count = 0;

bool holds_needle(const unsigned char *p, std::size_t n) noexcept {
    for (std::size_t k = 0; k < needle_count; ++k)
        for (std::size_t at = 0; at + fragment <= needles[k].size(); ++at) {
            const auto *w = reinterpret_cast<const unsigned char *>(needles[k].data()) + at;
            if (std::search(p, p + n, w, w + fragment) != p + n)
                return true;
        }
    return false;
}
void *hooked_new(std::size_t size, std::size_t align) noexcept {
    align = std::max(align, alignof(std::max_align_t));
    const std::size_t head = (sizeof(Block) + align - 1) / align * align;
    if (size > SIZE_MAX - head - align)
        return nullptr;
    void *raw = align == alignof(std::max_align_t)
                    ? std::malloc(head + size)
                    : std::aligned_alloc(align, (head + size + align - 1) / align * align);
    if (!raw)
        return nullptr;
    auto *user = static_cast<unsigned char *>(raw) + head;
    std::memset(user, 0, size); // no stale bytes from an earlier, unscanned use of the memory
    auto *b = reinterpret_cast<Block *>(user) - 1;
    b->size = size;
    b->raw = raw;
    std::lock_guard lock(live_lock);
    b->prev = &live_head;
    b->next = live_head.next;
    live_head.next->prev = b;
    live_head.next = b;
    return user;
}
void hooked_delete(void *p) noexcept {
    if (!p)
        return;
    auto *b = static_cast<Block *>(p) - 1;
    {
        std::lock_guard lock(live_lock);
        b->prev->next = b->next;
        b->next->prev = b->prev;
    }
    if (armed.load() && holds_needle(static_cast<unsigned char *>(p), b->size))
        freed_hits.fetch_add(1);
    wipe(p, b->size);
    std::free(b->raw);
}
int live_hits() noexcept {
    std::lock_guard lock(live_lock);
    int n = 0;
    for (auto *b = live_head.next; b != &live_head; b = b->next)
        n += holds_needle(reinterpret_cast<const unsigned char *>(b + 1), b->size);
    return n;
}
} // namespace

void *operator new(std::size_t n) {
    if (auto *p = hooked_new(n, 0))
        return p;
    throw std::bad_alloc();
}
void *operator new[](std::size_t n) { return ::operator new(n); }
void *operator new(std::size_t n, const std::nothrow_t &) noexcept { return hooked_new(n, 0); }
void *operator new[](std::size_t n, const std::nothrow_t &) noexcept { return hooked_new(n, 0); }
void *operator new(std::size_t n, std::align_val_t a) {
    if (auto *p = hooked_new(n, std::size_t(a)))
        return p;
    throw std::bad_alloc();
}
void *operator new[](std::size_t n, std::align_val_t a) { return ::operator new(n, a); }
void *operator new(std::size_t n, std::align_val_t a, const std::nothrow_t &) noexcept {
    return hooked_new(n, std::size_t(a));
}
void *operator new[](std::size_t n, std::align_val_t a, const std::nothrow_t &) noexcept {
    return hooked_new(n, std::size_t(a));
}
void operator delete(void *p) noexcept { hooked_delete(p); }
void operator delete[](void *p) noexcept { hooked_delete(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { hooked_delete(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { hooked_delete(p); }
void operator delete(void *p, std::size_t) noexcept { hooked_delete(p); }
void operator delete[](void *p, std::size_t) noexcept { hooked_delete(p); }
void operator delete(void *p, std::align_val_t) noexcept { hooked_delete(p); }
void operator delete[](void *p, std::align_val_t) noexcept { hooked_delete(p); }
void operator delete(void *p, std::size_t, std::align_val_t) noexcept { hooked_delete(p); }
void operator delete[](void *p, std::size_t, std::align_val_t) noexcept { hooked_delete(p); }
void operator delete(void *p, std::align_val_t, const std::nothrow_t &) noexcept {
    hooked_delete(p);
}
void operator delete[](void *p, std::align_val_t, const std::nothrow_t &) noexcept {
    hooked_delete(p);
}

namespace {
// Synthetic 40-byte values (above the std::string small buffer; letters and digits only, so
// form and JSON encoding leave them unchanged; no `x`, `y` or `#`, which P3 uses as padding).
constexpr std::string_view access_token = "mWWNbFSkkVcQP6Vm5PdFVD8Q3a5gp44QsfOgkRCS";
constexpr std::string_view refresh_token = "LbEzsGIB8DRItd5JVAGPaZqgZeEaZokpTEKC9A7J";
constexpr std::string_view code = "2ZUthzm4FKv7B3oQjDaFqbqqTaRPKN7MvmgTSeTs";
constexpr std::string_view old_access = "IsMUFAf9Lj4tmmTCJt2SvZgiffI54KsMZZmv75md";
constexpr std::string_view old_refresh = "rUEPCUMappMdJ9LZt2VIi5d7eoh43ZqrfIIpHT88";
constexpr std::string_view app_token = "br74LJkgPURoUqFPe8Or9vIpap5JOofDnqedoO9c";
constexpr std::string_view secret = "mOECWpADTIasV7SscGkIdgCNhhAczk4hpg8PGg88";

// 333.52: a synthetic value built at runtime from a fixed seed (never a literal in source), 40
// bytes of letters and digits without `x`, `y` or `#`, in static storage outside the heap.
std::string_view generated(std::array<char, 40> &out, std::uint32_t seed) {
    constexpr std::string_view alphabet = "ABCDEFGHJKLMNPQRSTUVWZabcdefghijkmnpqrstuvwz23456789";
    for (auto &c : out) {
        seed = seed * 1664525u + 1013904223u;
        c = alphabet[(seed >> 24) % alphabet.size()];
    }
    return {out.data(), out.size()};
}

struct Hits {
    int freed = 0, live = 0;
};
// Scans `flow` for the given values: freed blocks while it runs, then every live block.
template <class F> Hits scan(std::initializer_list<std::string_view> values, F &&flow) {
    needle_count = 0;
    for (auto v : values)
        needles[needle_count++] = v;
    freed_hits = 0;
    armed = true;
    flow();
    armed = false;
    return {freed_hits.load(), live_hits()};
}
std::span<const unsigned char> bytes(std::string_view v) {
    return {reinterpret_cast<const unsigned char *>(v.data()), v.size()};
}
bool contains(std::span<const unsigned char> hay, std::string_view v) {
    const auto w = bytes(v);
    return std::search(hay.begin(), hay.end(), w.begin(), w.end()) != hay.end();
}
std::string quoted(std::string_view v) { return "\"" + std::string(v) + "\""; }

// A record in a malloc block, outside the hook's list; wiped before release.
struct Kept {
    unsigned char *data = nullptr;
    std::size_t size = 0;
    Kept() = default;
    explicit Kept(std::span<const unsigned char> b)
        : data(static_cast<unsigned char *>(std::malloc(b.size() + 1))), size(b.size()) {
        if (!data)
            throw std::bad_alloc();
        std::memcpy(data, b.data(), size);
    }
    Kept(Kept &&o) noexcept
        : data(std::exchange(o.data, nullptr)), size(std::exchange(o.size, 0)) {}
    Kept &operator=(Kept &&o) noexcept {
        std::swap(data, o.data);
        std::swap(size, o.size);
        return *this;
    }
    ~Kept() {
        if (data)
            wipe(data, size);
        std::free(data);
    }
    std::span<const unsigned char> view() const { return {data, size}; }
};

// GrantStore with state §3 "Units" behaviour (guards, then in-unit authority, then writes),
// keeping records only in Kept blocks; loads hand out SecretBytes.
struct ErasingStore final : GrantStore {
    explicit ErasingStore(FakeAuthority &a) : authority(a) {}
    FakeAuthority &authority;
    std::map<Slot, Kept> values;
    StageOutcome stage(std::span<const SlotGuard> guards, std::span<const SlotWrite> writes,
                       const std::optional<UnitAuthority> &unit) override {
        for (const auto &g : guards) {
            auto it = values.find(g.slot);
            if ((it == values.end()) != !g.bytes ||
                (g.bytes && !std::ranges::equal(it->second.view(), *g.bytes)))
                return {StageResult::stale, std::nullopt};
        }
        std::optional<ManagementDecision> decision;
        if (unit && !(decision = authority.in_unit({}, unit->binding, unit->operation, unit->role,
                                                   unit->require_fresh)))
            return {StageResult::denied, std::nullopt};
        for (const auto &w : writes)
            values[w.slot] = Kept(w.bytes);
        return {StageResult::committed, decision};
    }
    // #963 C2 (advisor 963.8 (a)): a management unit is stage()'s unit. A UnitAuthority context
    // takes stage()'s in-unit authority path, a ConsoleUnit context runs as stage(..., nullopt).
    // Each context is recorded for inspection, as FakeStore does; no audit storage.
    std::vector<ManagementContext> contexts;
    StageOutcome stage_management(std::span<const SlotGuard> guards,
                                  std::span<const SlotWrite> writes,
                                  const ManagementContext &context) override {
        contexts.push_back(context);
        const auto *session = std::get_if<UnitAuthority>(&context.unit);
        return stage(guards, writes,
                     session ? std::optional<UnitAuthority>(*session) : std::nullopt);
    }
    LoadResult load(std::span<const Slot> wanted) override {
        std::vector<LoadedSlot> out;
        for (auto slot : wanted)
            if (auto it = values.find(slot); it != values.end())
                out.push_back({slot, SecretBytes::copy_of(it->second.view())});
            else
                out.push_back({slot, SlotMissing{}});
        return out;
    }
    bool holds(Slot slot, std::string_view v) const {
        auto it = values.find(slot);
        return it != values.end() && contains(it->second.view(), v);
    }
};

// HttpPort answering from per-endpoint queues built before the scan; a reply is moved out, so
// no copy is left behind. A request's form is only searched in place, for `watched`.
struct ErasingHttp final : HttpPort {
    std::map<Endpoint, std::deque<HttpResponse>> replies;
    std::map<Endpoint, int> sent;
    std::string_view watched;
    bool form_carried = false;
    void reply(Endpoint e, int status, std::string body,
               std::vector<std::pair<std::string, std::string>> headers = {}) {
        replies[e].push_back(HttpResponse{status, std::move(headers), std::move(body)});
    }
    std::variant<HttpResponse, TransportFailure> exchange(const HttpRequest &request) override {
        const auto e = endpoint_of(request.url);
        ++sent[e];
        form_carried =
            form_carried || (!watched.empty() && contains(bytes(request.form_body), watched));
        auto &queue = replies[e];
        if (queue.empty())
            return TransportFailure::not_sent;
        std::variant<HttpResponse, TransportFailure> out{std::move(queue.front())};
        queue.pop_front();
        return out;
    }
    // Wipes the replies that no request consumed (test-owned, so not the service's copies).
    void wipe_unused() {
        for (auto &[e, queue] : replies)
            for (auto &r : queue) {
                wipe(r.body.data(), r.body.size());
                for (auto &[name, value] : r.headers)
                    wipe(value.data(), value.size());
            }
    }
};

std::string validate_body(std::string_view client_id, std::string_view login,
                          std::string_view scopes, std::string_view user) {
    return json({{"client_id", quoted(client_id)},
                 {"login", login},
                 {"scopes", scopes},
                 {"user_id", quoted(user)},
                 {"expires_in", "5011271"}});
}

// The fakes, the service, and session S1 with every right (as fixture.hpp's Harness).
struct Rig {
    ErasingHttp http;
    FakeClock clock;
    FakeStateSource states;
    FakeAuthority authority;
    ErasingStore store{authority};
    RecordingObserver observer;
    RecordingAudit audit;
    std::unique_ptr<Authorization> auth;
    explicit Rig(bool stored_application = true) {
        FakeAuthority::Session all;
        all.account = "acct-1";
        for (auto op :
             {Operation::configure_application, Operation::link_grant, Operation::disconnect_grant})
            for (int role : {0, 1, 2})
                all.rights.insert({op, role});
        authority.sessions["S1"] = all;
        if (stored_application)
            store.values[Slot::application] = Kept(application_bytes("cid-A", secret));
        auth =
            std::make_unique<Authorization>(http, clock, states, store, authority, observer, audit);
    }
    // start(), and the broadcaster's registered scope chat:read.
    void ready() {
        auth->start();
        auth->register_required_scopes(GrantRole::broadcaster, "c1", ScopeSet{{"chat:read"}});
    }
    std::string begin(GrantRole role) {
        auto out = auth->begin_authorization(binding(), role, AuthorizationIntent::link, context());
        auto *url = std::get_if<std::string>(&out);
        if (!url || url->find('?') == std::string::npos)
            return {};
        return param(decode_params(std::string_view(*url).substr(url->find('?') + 1)), "state")
            .value_or("");
    }
    // The callback query is built in one reserved buffer and wiped after the call.
    Outcome<GrantHealth> callback(std::string_view state) {
        CallbackQuery q;
        q.raw_query.reserve(256);
        q.raw_query.append("code=").append(code).append("&state=").append(state);
        auto out = auth->complete_callback(q);
        wipe(q.raw_query.data(), q.raw_query.size());
        return out;
    }
    void settle() {
        for (int i = 0; i < 4; ++i)
            auth->maintain();
    }
    // A scan whose flow ends with the unused replies wiped.
    template <class F> Hits scanned(std::initializer_list<std::string_view> values, F &&flow) {
        return scan(values, [&] {
            flow();
            http.wipe_unused();
        });
    }
    // Token exchange 200 with the synthetic pair.
    void exchange_ok() {
        http.reply(Endpoint::token, 200,
                   json({{"access_token", quoted(access_token)},
                         {"refresh_token", quoted(refresh_token)}}));
    }
};
std::optional<GrantState> state_of(const Outcome<GrantHealth> &out) {
    auto *g = std::get_if<GrantHealth>(&out);
    return g ? std::optional(g->state) : std::nullopt;
}
} // namespace

class TwitchErasure : public QObject {
    Q_OBJECT
  private slots:
    // Negative control: the I3 probe path (state §4 Probe step 3) leaves neither the secret nor
    // the application token behind.
    void N1_probe_path_clean() {
        Rig r(false);
        r.auth->start();
        r.http.reply(Endpoint::token, 200, json({{"access_token", quoted(app_token)}}));
        r.http.reply(Endpoint::validate, 200,
                     json({{"client_id", "\"cid-A\""},
                           {"login", "null"},
                           {"scopes", "[]"},
                           {"user_id", "null"},
                           {"expires_in", "5011271"}}));
        std::optional<ApplicationState> state;
        const auto hits = r.scanned({app_token, secret}, [&] {
            auto out = r.auth->submit_application(binding(), "cid-A", bytes(secret), context());
            if (auto *g = std::get_if<ApplicationGuidance>(&out))
                state = g->state;
        });
        QCOMPARE(state, std::optional(ApplicationState::validated));
        QCOMPARE(hits.freed, 0);
        QCOMPARE(hits.live, 0);
    }

    // E6 (333.53 I5d; V333I3-4, C333I3-3): the probe's replies are wiped whole, response headers
    // included, on every exit (T333I5-4): the success path; a token 200 whose body carries no
    // usable token (provider_unclassified, no validate); a validate reply for another client
    // (client_mismatch). Each reply echoes the application token in a header value; neither the
    // header nor the body leaves a copy behind.
    void E6_probe_reply_headers_wiped_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("validated") << 0;
        QTest::newRow("token_body_unusable") << 1;
        QTest::newRow("validate_client_mismatch") << 2;
    }
    void E6_probe_reply_headers_wiped() {
        QFETCH(int, variant);
        static std::array<char, 40> storage{};
        const auto echoed = generated(storage, 333053u);
        Rig r(false);
        r.auth->start();
        r.http.reply(Endpoint::token, 200,
                     variant == 1 ? json({{"token_type", "\"bearer\""}})
                                  : json({{"access_token", quoted(echoed)}}),
                     {{"X-Echo", std::string(echoed)}});
        r.http.reply(Endpoint::validate, 200,
                     json({{"client_id", variant == 2 ? "\"cid-B\"" : "\"cid-A\""},
                           {"login", "null"},
                           {"scopes", "[]"},
                           {"user_id", "null"},
                           {"expires_in", "5011271"}}),
                     {{"X-Echo", std::string(echoed)}});
        std::optional<ApplicationState> state;
        std::optional<Refusal> refused;
        const auto hits = r.scanned({echoed, secret}, [&] {
            auto out = r.auth->submit_application(binding(), "cid-A", bytes(secret), context());
            if (auto *g = std::get_if<ApplicationGuidance>(&out))
                state = g->state;
            if (auto *f = std::get_if<Refusal>(&out))
                refused = *f;
        });
        if (variant == 0)
            QCOMPARE(state, std::optional(ApplicationState::validated));
        else
            QCOMPARE(refused, std::optional(variant == 1 ? Refusal::provider_unclassified
                                                         : Refusal::client_mismatch));
        if (variant == 1)
            QCOMPARE(r.http.sent[Endpoint::validate], 0);
        QCOMPARE(hits.freed, 0);
        QCOMPARE(hits.live, 0);
    }

    // P1: an unwiped std::string copy freed during the scan is found.
    void P1_freed_copy_found() {
        const auto hits = scan({access_token}, [] {
            std::string copy(access_token);
            sink(copy.data());
        });
        QVERIFY(hits.freed >= 1);
        QCOMPARE(hits.live, 0);
    }

    // P2: a copy still live after the flow is found by the live scan.
    void P2_live_copy_found() {
        std::string *kept = nullptr;
        const auto hits = scan({access_token}, [&] {
            kept = new std::string(access_token);
            sink(kept->data());
        });
        wipe(kept->data(), kept->size());
        delete kept;
        QVERIFY(hits.live >= 1);
        QCOMPARE(hits.freed, 0);
    }

    // P3: a `fragment`-byte piece of the value, padded so the whole value is absent, is found;
    // one byte shorter is not (the window is exactly `fragment`).
    void P3_fragment_found() {
        const auto padded = [](std::size_t n) {
            return std::string(16, 'x') + std::string(access_token.substr(5, n)) + "#" +
                   std::string(16, 'y');
        };
        auto piece = padded(fragment), shorter = padded(fragment - 1);
        const auto freed_in_scan = [](std::string &s) {
            return scan({access_token}, [&] {
                std::string local = std::move(s);
                sink(local.data());
            });
        };
        const auto hit = freed_in_scan(piece), miss = freed_in_scan(shorter);
        QVERIFY(hit.freed >= 1);
        QCOMPARE(miss.freed, 0);
        QCOMPARE(miss.live, 0);
    }

    // E1 (state §7 steps 9-17; §3 cleanup): a linked broadcaster holds the pair in the store
    // only; the code, the token reply and the validate request leave nothing behind.
    void E1_link_healthy() {
        Rig r;
        r.ready();
        const auto state = r.begin(GrantRole::broadcaster);
        r.exchange_ok();
        r.http.reply(Endpoint::validate, 200,
                     validate_body("cid-A", "\"caster\"", "[\"chat:read\"]", "u-100"));
        std::optional<GrantState> got;
        const auto hits = r.scanned({access_token, refresh_token, code}, [&] {
            got = state_of(r.callback(state));
            r.settle();
        });
        QCOMPARE(got, std::optional(GrantState::healthy));
        QVERIFY(r.store.holds(Slot::broadcaster, access_token));
        QVERIFY(r.store.holds(Slot::broadcaster, refresh_token));
        QCOMPARE(hits.freed, 0);
        QCOMPARE(hits.live, 0);
    }

    // E2 (§7 step 13; §3 l.139 cleanup): scope_mismatch after the exchange; the cleanup revoke
    // carries the access token and is wiped too.
    void E2_scope_mismatch_cleanup() {
        Rig r;
        r.ready();
        const auto state = r.begin(GrantRole::broadcaster);
        r.exchange_ok();
        r.http.reply(Endpoint::validate, 200,
                     validate_body("cid-A", "\"caster\"", "[\"bits:read\"]", "u-100"));
        r.http.watched = access_token;
        std::optional<Refusal> refused;
        const auto hits = r.scanned({access_token, refresh_token, code}, [&] {
            auto out = r.callback(state);
            if (auto *f = std::get_if<Refusal>(&out))
                refused = *f;
            r.settle();
        });
        QCOMPARE(refused, std::optional(Refusal::scope_mismatch));
        QCOMPARE(r.http.sent[Endpoint::revoke], 1);
        QVERIFY(r.http.form_carried);
        QCOMPARE(hits.freed, 0);
        QCOMPARE(hits.live, 0);
    }

    // E3 (333.44/45: no copy before classification succeeds): a validate reply for another
    // client echoes the access token in `login` and in a scope element.
    void E3_rejected_validate_echo() {
        Rig r;
        r.ready();
        const auto state = r.begin(GrantRole::broadcaster);
        r.exchange_ok();
        r.http.reply(Endpoint::validate, 200,
                     validate_body("cid-B", quoted(access_token), "[" + quoted(access_token) + "]",
                                   "u-100"));
        std::optional<Refusal> refused;
        const auto hits = r.scanned({access_token, refresh_token, code}, [&] {
            auto out = r.callback(state);
            if (auto *f = std::get_if<Refusal>(&out))
                refused = *f;
            r.settle();
        });
        QCOMPARE(refused, std::optional(Refusal::client_mismatch));
        QCOMPARE(hits.freed, 0);
        QCOMPARE(hits.live, 0);
    }

    // E4 (§7 step 12): the code reaches the exchange form; a 503 whose body echoes it is
    // provider_unclassified, and neither the form nor the body survives.
    void E4_exchange_error_echoes_code() {
        Rig r;
        r.ready();
        const auto state = r.begin(GrantRole::broadcaster);
        r.http.reply(Endpoint::token, 503,
                     json({{"message", "\"invalid code " + std::string(code) + "\""}}));
        r.http.watched = code;
        std::optional<Refusal> refused;
        const auto hits = r.scanned({code}, [&] {
            auto out = r.callback(state);
            if (auto *f = std::get_if<Refusal>(&out))
                refused = *f;
            r.settle();
        });
        QCOMPARE(refused, std::optional(Refusal::provider_unclassified));
        QVERIFY(r.http.form_carried);
        QCOMPARE(r.http.sent[Endpoint::validate], 0);
        QCOMPARE(hits.freed, 0);
        QCOMPARE(hits.live, 0);
    }

    // E5 (§5 start-up validation; §5-§6 refresh): a stored `02`@1 whose validation is 401
    // refreshes to g + 1; neither the old nor the new pair is left behind.
    void E5_startup_refresh() {
        Rig r;
        {
            GrantFields g{2,
                          2,
                          0,
                          1,
                          "cid-A",
                          "u-200",
                          "botty",
                          std::string(old_access),
                          std::string(old_refresh),
                          0,
                          {"chat:read"}};
            r.store.values[Slot::bot] = Kept(grant_bytes(g)); // the hook zeroes the temporaries
        }
        r.http.reply(Endpoint::validate, 401, "{}");
        r.exchange_ok();
        r.http.reply(Endpoint::validate, 200,
                     validate_body("cid-A", "\"botty\"", "[\"chat:read\"]", "u-200"));
        GrantHealth health;
        const auto hits = r.scanned({old_access, old_refresh, access_token, refresh_token}, [&] {
            r.auth->start();
            for (int i = 0; i < 6 && r.auth->health(GrantRole::bot).state != GrantState::healthy;
                 ++i)
                r.auth->maintain();
            health = r.auth->health(GrantRole::bot);
        });
        QCOMPARE(health.state, GrantState::healthy);
        QCOMPARE(health.generation, 2u);
        QVERIFY(r.store.holds(Slot::bot, access_token));
        QCOMPARE(hits.freed, 0);
        QCOMPARE(hits.live, 0);
    }
};

QTEST_GUILESS_MAIN(TwitchErasure)
#include "erasure_tests.moc"
