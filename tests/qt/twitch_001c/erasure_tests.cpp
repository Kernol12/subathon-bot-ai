// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001c (#1118) erasure rows on the 333.48 pattern: one invocation per row of EXAMPLES.md
// (`server_twitch_001c_erasure <row>`). This executable replaces every global operator new/delete
// form (D14: the hook is copied unchanged from tests/qt/twitch_001/erasure_tests.cpp, the #333 I4
// gate). While a flow is scanned, each freed block is searched before release; after the flow's
// cleanup, every live block is searched. A block matches when it holds any `fragment`-byte window
// of a synthetic value, so truncated copies count. "Cleanup" is what the service does (wire::wipe,
// ReplyWipe and send's request wipe in twitch_authorization.cpp): every request and result string
// is wiped over its whole capacity, then destroyed. Synthetic values are built at runtime (333.52)
// into static storage; expected values are views of it or Qt containers, so the test itself keeps
// no copy in operator-new memory. The loopback peer keeps its bytes in Qt containers (malloc).
// Limitations (header contract): Qt, OpenSSL and kernel buffers (malloc or outside the process
// heap) are not scanned; stack and register residue; copies shorter than `fragment` bytes.
#include "support.hpp"

#include <QCoreApplication>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <new>
#include <string>

using namespace twitch_001c;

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
using namespace std::chrono_literals;
using Result = std::variant<tw::HttpResponse, tw::TransportFailure>;
using Views = std::vector<std::pair<std::string_view, std::string_view>>;

// The synthetic access token <A>, client secret <S> and refresh token <R>.
std::array<char, 40> a_store, s_store, r_store;
std::string_view A, S, R;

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

// wire::wipe: a string's whole capacity.
void wipe_string(std::string &text) noexcept { wipe(text.data(), text.capacity()); }

// A whole-value comparison that allocates nothing: status, every field in order, and the body.
bool matches(const Result &got, int status, const Views &headers, std::string_view body) {
    const auto *r = std::get_if<tw::HttpResponse>(&got);
    if (!r || r->status != status || r->body != body || r->headers.size() != headers.size())
        return false;
    for (std::size_t i = 0; i < headers.size(); ++i)
        if (r->headers[i].first != headers[i].first || r->headers[i].second != headers[i].second)
            return false;
    return true;
}
bool failed_with(const Result &got, tw::TransportFailure failure) {
    const auto *f = std::get_if<tw::TransportFailure>(&got);
    return f && *f == failure;
}

// One exchange under the scan for `values`. `judge` sees the result before cleanup and must not
// allocate; then the request and the result are wiped and destroyed, as the service does.
template <class J>
Hits exchange_scanned(tw::TwitchHttpAdapter &adapter, tw::HttpRequest request,
                      std::initializer_list<std::string_view> values, J &&judge) {
    return scan(values, [&] {
        Result result = adapter.exchange(request);
        judge(result);
        wipe_string(request.form_body);
        for (auto &[name, value] : request.headers)
            wipe_string(value);
        if (auto *response = std::get_if<tw::HttpResponse>(&result)) {
            wipe_string(response->body);
            for (auto &[name, value] : response->headers)
                wipe_string(value);
        }
        result = tw::TransportFailure::not_sent;
        {
            [[maybe_unused]] auto gone = std::move(request);
        }
    });
}

void expect_clean(const Hits &hits, std::string_view what) {
    check(hits.freed == 0 && hits.live == 0,
          std::string(what) + ": " + std::to_string(hits.freed) + " freed and " +
              std::to_string(hits.live) + " live blocks hold a synthetic value window, want none");
}

tw::HttpRequest validate(std::string_view token, std::chrono::milliseconds deadline = 5000ms) {
    tw::HttpRequest out;
    out.method = "GET";
    out.url = "https://id.twitch.tv/oauth2/validate";
    out.headers.emplace_back("Authorization", "OAuth " + std::string(token));
    out.deadline = deadline;
    return out;
}

// The peer must have received one request (the row's precondition).
void expect_request_seen(Peer &peer, std::string_view what) {
    const auto seen = peer.observed();
    check(seen.encrypted == 1 && seen.received.size() == 1 && !seen.received.front().isEmpty(),
          std::string(what) + ": the peer received the request");
}

// The token reply body {"access_token":"<A>"}, in a Qt container.
QByteArray token_body() { return "{\"access_token\":\"" + bytes(A) + "\"}"; }

void e1() {
    const auto body = token_body();
    const auto length = std::to_string(body.size()); // two digits: no heap block
    Peer peer(
        answering("id", "HTTP/1.1 200 OK\r\nContent-Length: " + bytes(length) + "\r\n\r\n" + body));
    auto adapter = adapter_for(peer.port());
    tw::HttpRequest request;
    request.method = "POST";
    request.url = "https://id.twitch.tv/oauth2/token";
    request.headers.emplace_back("Content-Type", "application/x-www-form-urlencoded");
    request.form_body =
        "grant_type=client_credentials&client_id=cid-A&client_secret=" + std::string(S);
    const Views want{{"Content-Length", length}};
    bool ok = false;
    const auto hits = exchange_scanned(*adapter, std::move(request), {A}, [&](const Result &got) {
        ok = matches(got, 200, want, {body.constData(), static_cast<std::size_t>(body.size())});
    });
    check(ok, "E1: result {200, [(Content-Length, <size>)], {\"access_token\":\"<A>\"}}");
    expect_clean(hits, "E1");
}

void e2() {
    Peer peer(answering("id", "HTTP/1.1 200 OK\r\nX-Token: " + bytes(A) +
                                  "\r\nContent-Length: 2\r\n\r\nok"));
    auto adapter = adapter_for(peer.port());
    const Views want{{"X-Token", A}, {"Content-Length", "2"}};
    bool ok = false;
    const auto hits =
        exchange_scanned(*adapter, validate("public-token-e2"), {A},
                         [&](const Result &got) { ok = matches(got, 200, want, "ok"); });
    check(ok, "E2: result {200, [(X-Token, <A>), (Content-Length, 2)], ok}");
    expect_clean(hits, "E2");
}

void e3() {
    const auto body = token_body();
    const auto first = body.left(30), second = body.mid(30); // <A> spans bytes 17-56
    const auto chunk = [](const QByteArray &data) {
        return QByteArray::number(data.size(), 16) + "\r\n" + data + "\r\n";
    };
    Peer peer(answering("id", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n" +
                                  chunk(first) + chunk(second) + "0\r\n\r\n"));
    auto adapter = adapter_for(peer.port());
    const Views want{{"Transfer-Encoding", "chunked"}};
    bool ok = false;
    const auto hits =
        exchange_scanned(*adapter, validate("public-token-e3"), {A}, [&](const Result &got) {
            ok = matches(got, 200, want, {body.constData(), static_cast<std::size_t>(body.size())});
        });
    check(ok, "E3: result {200, [(Transfer-Encoding, chunked)], the joined body}");
    expect_clean(hits, "E3");
}

void e4() {
    // 65 body bytes, <A> within the first 64.
    const auto body = "pre-" + bytes(A) + QByteArray(21, 'b');
    check(body.size() == 65, "fixture: E4 body is 65 bytes");
    Peer peer(answering("id", "HTTP/1.1 200 OK\r\nContent-Length: 65\r\n\r\n" + body));
    auto adapter = adapter_for(peer.port());
    auto request = validate("public-token-e4");
    request.max_body_bytes = 64;
    bool ok = false;
    const auto hits = exchange_scanned(*adapter, std::move(request), {A}, [&](const Result &got) {
        ok = failed_with(got, tw::TransportFailure::outcome_unknown);
    });
    check(ok, "E4: outcome_unknown");
    expect_request_seen(peer, "E4");
    expect_clean(hits, "E4");
}

void e5() {
    // A 100-byte body announced; 60 bytes with <A> are sent, then the peer stalls.
    const auto part = "pre-" + bytes(A) + QByteArray(16, 'b');
    Peer peer(answering("id", "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n" + part));
    auto adapter = adapter_for(peer.port());
    bool ok = false;
    const auto hits =
        exchange_scanned(*adapter, validate("public-token-e5", 500ms), {A}, [&](const Result &got) {
            ok = failed_with(got, tw::TransportFailure::outcome_unknown);
        });
    check(ok, "E5: outcome_unknown");
    expect_request_seen(peer, "E5");
    expect_clean(hits, "E5");
}

void e6() {
    {
        Peer peer(answering("id", "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok"));
        auto adapter = adapter_for(peer.port());
        tw::HttpRequest request;
        request.method = "POST";
        request.url = "https://id.twitch.tv/oauth2/token";
        request.headers.emplace_back("Content-Type", "application/x-www-form-urlencoded");
        request.form_body = "grant_type=refresh_token&refresh_token=" + std::string(R) +
                            "&client_id=cid-A&client_secret=" + std::string(S);
        const Views want{{"Content-Length", "2"}};
        bool ok = false;
        const auto hits =
            exchange_scanned(*adapter, std::move(request), {S, R},
                             [&](const Result &got) { ok = matches(got, 200, want, "ok"); });
        check(ok, "E6 POST: result {200, [(Content-Length, 2)], ok}");
        expect_clean(hits, "E6 POST");
    }
    {
        Peer peer(answering("id", "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok"));
        auto adapter = adapter_for(peer.port());
        const Views want{{"Content-Length", "2"}};
        bool ok = false;
        const auto hits = exchange_scanned(*adapter, validate(A), {A}, [&](const Result &got) {
            ok = matches(got, 200, want, "ok");
        });
        check(ok, "E6 GET: result {200, [(Content-Length, 2)], ok}");
        expect_clean(hits, "E6 GET");
    }
}

void e7() {
    Peer peer(answering("id", "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok"));
    auto adapter = adapter_for(peer.port());
    tw::HttpRequest request;
    request.method = "POST";
    request.url = "https://id.twitch.tv/oauth2/token";
    request.headers.emplace_back("X-V", "a\nb");
    request.form_body =
        "grant_type=client_credentials&client_id=cid-A&client_secret=" + std::string(S);
    bool ok = false;
    const auto hits = exchange_scanned(*adapter, std::move(request), {S}, [&](const Result &got) {
        ok = failed_with(got, tw::TransportFailure::not_sent);
    });
    check(ok, "E7: not_sent");
    check(peer.observed().accepted == 0, "E7: the peer saw nothing");
    expect_clean(hits, "E7");
}

// P1: an unwiped std::string copy freed during the scan is found.
void p1() {
    const auto hits = scan({A}, [] {
        std::string copy(A);
        sink(copy.data());
    });
    check(hits.freed >= 1 && hits.live == 0, "P1: the freed copy is found");
}

// P2: a copy still live after the flow is found by the live scan.
void p2() {
    std::string *kept = nullptr;
    const auto hits = scan({A}, [&] {
        kept = new std::string(A);
        sink(kept->data());
    });
    wipe(kept->data(), kept->size());
    delete kept;
    check(hits.live >= 1 && hits.freed == 0, "P2: the live copy is found");
}

// P3: a `fragment`-byte piece of the value, padded so the whole value is absent, is found; one
// byte shorter is not (the window is exactly `fragment`).
void p3() {
    const auto padded = [](std::size_t n) {
        return std::string(16, 'x') + std::string(A.substr(5, n)) + "#" + std::string(16, 'y');
    };
    auto piece = padded(fragment), shorter = padded(fragment - 1);
    const auto freed_in_scan = [](std::string &s) {
        return scan({A}, [&] {
            std::string local = std::move(s);
            sink(local.data());
        });
    };
    const auto hit = freed_in_scan(piece), miss = freed_in_scan(shorter);
    check(hit.freed >= 1, "P3: the 12-byte piece is found");
    check(miss.freed == 0 && miss.live == 0, "P3: the 11-byte piece is not found");
}

struct Row {
    std::string_view name;
    void (*run)();
};
const Row rows[] = {
    {"e1-body-token", e1},
    {"e2-field-token", e2},
    {"e3-chunk-split-token", e3},
    {"e4-over-bound-token", e4},
    {"e5-stalled-token", e5},
    {"e6-request-secrets", e6},
    {"e7-refused-request-secret", e7},
    {"p1-freed-copy-found", p1},
    {"p2-live-copy-found", p2},
    {"p3-fragment-window", p3},
};
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    A = generated(a_store, 0x1118A);
    S = generated(s_store, 0x1118B);
    R = generated(r_store, 0x1118C);
    if (argc != 2) {
        std::cerr << "usage: server_twitch_001c_erasure <row>\n";
        return 2;
    }
    for (const auto &row : rows) {
        if (row.name == argv[1]) {
            row.run();
            return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    std::cerr << "unknown row " << argv[1] << '\n';
    return 2;
}
