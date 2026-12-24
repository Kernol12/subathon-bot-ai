// SPDX-License-Identifier: GPL-3.0-or-later
// #1338: bounded-http-foundation correction 21, the public reply profile (§5) and the route
// pool (§3), on the real successor foundation over loopback. One case per row of the final
// examples table (draft abebd17c with errata E1-E3 and advisor 1338.3). Every expected head is
// written out from the contract literals by hand, never taken from the foundation. One
// process per case: the Drogon application runs once per process.
#include <subathon/server/bounded_http.hpp>
#include <subathon/server/native_websocket_profile.hpp>

#include <arpa/inet.h>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <drogon/drogon.h>
#include <filesystem>
#include <functional>
#include <gtest/gtest.h>
#include <mutex>
#include <optional>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <trantor/net/EventLoop.h>
#include <unistd.h>
#include <vector>

namespace subathon::server::bounded_http {
// Readable failure output for Error values, in the declaration order of bounded_http.hpp.
inline void PrintTo(Error e, std::ostream *out) {
    static constexpr const char *names[] = {"invalid_config",
                                            "arithmetic_overflow",
                                            "allocation_failure",
                                            "unavailable",
                                            "wrong_thread",
                                            "reentrant",
                                            "revoked",
                                            "resource_limit",
                                            "expired",
                                            "elapsed_unavailable",
                                            "stopping",
                                            "invalid_state",
                                            "invalid_size",
                                            "already_replied",
                                            "callback_failed",
                                            "incomplete_shutdown",
                                            "wipe_failed"};
    *out << names[static_cast<int>(e)];
}
} // namespace subathon::server::bounded_http

namespace {
namespace bh = subathon::server::bounded_http;
namespace ws = subathon::server::native_ws;
using namespace std::chrono_literals;

constexpr bh::U64 E = 4096; // reply_bytes of the generic setup; W = E + 128
constexpr std::uint64_t ms = 1000000;

// --- Expected bytes, from the contract text (§5, correction 21) ---------------------------
const std::string plain_ok =
    "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: keep-alive\r\n\r\n{}";
const std::string J = "Content-Length: 2\r\nConnection: keep-alive\r\nCache-Control: no-store\r\n"
                      "Content-Type: application/json\r\nX-Content-Type-Options: nosniff\r\n\r\n";
const std::string refusal_400 =
    "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
constexpr bh::PublicHeaders j_flags{true, true, false, true, false}; // no_store, json, nosniff
constexpr bh::PublicHeaders no_store{true, false, false, false, false};
constexpr bh::PublicHeaders json{false, true, false, false, false};
constexpr bh::PublicHeaders html{false, false, true, false, false};
constexpr bh::PublicHeaders nosniff{false, false, false, true, false};
constexpr bh::PublicHeaders upgrade{false, false, false, false, true};

// --- Fixture -----------------------------------------------------------------------------
// A fixed elapsed source: deadlines never pass during a case.
class Clock final : public ws::ElapsedSource {
  public:
    std::variant<ws::ElapsedInstant, ws::ElapsedUnavailable> sample() const noexcept override {
        return ws::ElapsedInstant{500 * ms};
    }
};
[[noreturn]] void terminal_fixture() noexcept { std::_Exit(90); }

// One loopback client socket.
class Client {
  public:
    explicit Client(std::uint16_t port) {
        fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd_ < 0)
            throw std::runtime_error("FIXTURE: socket");
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(fd_, reinterpret_cast<sockaddr *>(&address), sizeof(address)))
            throw std::runtime_error("FIXTURE: connect");
    }
    Client(const Client &) = delete;
    Client &operator=(const Client &) = delete;
    ~Client() { ::close(fd_); }
    void send(std::string_view bytes) {
        while (!bytes.empty()) {
            const auto n = ::send(fd_, bytes.data(), bytes.size(), MSG_NOSIGNAL);
            if (n <= 0)
                throw std::runtime_error("FIXTURE: send");
            bytes.remove_prefix(static_cast<std::size_t>(n));
        }
    }
    // Reads until `want` bytes have arrived (then 150 ms more for any extra byte), until the
    // peer closes, or for at most 3 s. `closed` is true once EOF or a reset was seen.
    std::string read(std::size_t want) {
        std::string got;
        std::array<char, 8192> buffer{};
        const auto until = std::chrono::steady_clock::now() + 3s;
        std::optional<std::chrono::steady_clock::time_point> settle;
        while (!closed) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= until || (settle && now >= *settle))
                break;
            pollfd p{fd_, POLLIN, 0};
            if (::poll(&p, 1, 10) != 1)
                continue;
            const auto n = ::recv(fd_, buffer.data(), buffer.size(), 0);
            if (n > 0)
                got.append(buffer.data(), static_cast<std::size_t>(n));
            else if (n == 0 || errno == ECONNRESET)
                closed = true;
            if (!settle && got.size() >= want)
                settle = std::chrono::steady_clock::now() + 150ms;
        }
        return got;
    }
    // Reads until the peer closes (at most 3 s).
    std::string read_to_close() { return read(static_cast<std::size_t>(-1)); }
    bool closed = false;

  private:
    int fd_ = -1;
};

std::string request(std::string_view method, std::string_view target) {
    return std::string(method) + " " + std::string(target) + " HTTP/1.1\r\nHost: localhost\r\n\r\n";
}

// What one request callback observed, in order.
struct Record {
    std::uint32_t route = 0xffffffffU;
    std::vector<std::optional<bh::Error>> reserves; // nullopt: a Reply was issued
    std::vector<bh::Counts> counts;                 // inspect().current snapshots
    std::vector<bool> sent;                         // fill + commit both succeeded
};
using Handler = std::function<void(unsigned, bh::Request &, bh::Foundation &, Record &)>;

// The real successor foundation with one HTTP listener on 127.0.0.1 and a native profile on
// the same clock. Limits: 5 peers (4 HTTP), 4 input and 4 output slots, B = E = 4096.
class Rig {
  public:
    Rig(std::vector<bh::Route> routes, Handler handler)
        : routes_(std::move(routes)), handler_(std::move(handler)) {
        scratch_ = make_scratch();
        native_ = take<std::unique_ptr<ws::Profile>>(ws::create_profile(
            {1, 1, 64, 64, 16, 2, 128, 256, 256, 64, 256, 254, 8, 50, 50, 100, 50}, clock_));
        auto created =
            bh::create(limits(), routes_, {"/foundation/ws", nullptr, nullptr, nullptr}, clock_,
                       {this, on_connected, on_request, [](void *, void *) {},
                        [](void *, void *, bh::End) {}, on_removed, on_drained, nullptr});
        if (!std::holds_alternative<std::unique_ptr<bh::Foundation>>(created))
            throw std::runtime_error("create refused the route table");
        foundation_ = std::move(std::get<std::unique_ptr<bh::Foundation>>(created));
        auto &app = drogon::app();
        app.disableSigtermHandling().setThreadNum(1).setIdleConnectionTimeout(0).setFileTypes({});
        app.setLogLevel(trantor::Logger::kFatal);
        app.setHomePage("").setImplicitPageEnable(false).enableGzip(false).enableBrotli(false);
        app.enableDateHeader(false).enableServerHeader(false).disableSession();
        app.enableRequestStream(false).enableCompressedRequest(false);
        app.setDocumentRoot((scratch_ / "empty").string())
            .setUploadPath((scratch_ / "upload").string())
            .setClientMaxBodySize(4096)
            .setClientMaxMemoryBodySize(4096);
        bh::Endpoints bind{};
        std::memcpy(bind.address.data(), "127.0.0.1", 10);
        (void)take<bh::Done>(bh::register_listeners(*foundation_, app, bind));
        app.registerBeginningAdvice([this, &app] {
            app.getLoop()->queueInLoop([this, &app] {
                const auto port = app.getListeners().at(0).toPort();
                app.getIOLoop(0)->queueInLoop([this, port] { update([&] { port_ = port; }); });
            });
        });
        framework_ = std::thread([&app] { app.run(); });
        if (!wait([&] { return port_ != 0; }))
            throw std::runtime_error("FIXTURE: listener readiness");
    }
    Rig(const Rig &) = delete;
    Rig &operator=(const Rig &) = delete;
    ~Rig() {
        (void)foundation_->stop({600 * ms + 5000 * ms});
        if (!wait([&] { return drained_; }))
            terminal_fixture();
        framework_.join();
        for (auto &peer : peers_)
            peer.reset();
        if (!std::holds_alternative<bh::Done>(foundation_->finish()))
            terminal_fixture();
        foundation_.reset();
        native_.reset();
        std::error_code ignored;
        std::filesystem::remove_all(scratch_, ignored);
    }
    static bh::Limits limits() { return {5, 4, 1, 4, 4, 4096, E, 5000, 5000, 5000, 5000, 10}; }
    // create alone, for the rows whose route table must be refused before any listener.
    // nullopt: a Foundation was created (and is discarded unregistered, before its profile).
    static std::optional<bh::Error> create_only(std::vector<bh::Route> routes) {
        auto clock = std::make_shared<Clock>();
        auto native = take<std::unique_ptr<ws::Profile>>(ws::create_profile(
            {1, 1, 64, 64, 16, 2, 128, 256, 256, 64, 256, 254, 8, 50, 50, 100, 50}, clock));
        auto result =
            bh::create(limits(), routes, {"/foundation/ws", nullptr, nullptr, nullptr}, clock,
                       {nullptr, on_connected, on_request, [](void *, void *) {},
                        [](void *, void *, bh::End) {}, on_removed, on_drained, nullptr});
        if (const auto *error = std::get_if<bh::Error>(&result))
            return *error;
        const bool created = std::holds_alternative<std::unique_ptr<bh::Foundation>>(result);
        result = bh::Error::unavailable; // destroys a created Foundation first
        return created ? std::nullopt : std::optional(bh::Error::unavailable);
    }
    std::uint16_t port() const { return port_; }
    // Waits until n request callbacks have returned.
    bool requests(std::size_t n) {
        return wait([&] { return records_.size() >= n; });
    }
    std::vector<Record> records() {
        std::lock_guard lock(mutex_);
        return records_;
    }

  private:
    std::shared_ptr<Clock> clock_ = std::make_shared<Clock>();
    std::vector<bh::Route> routes_;
    Handler handler_;
    std::filesystem::path scratch_;
    std::unique_ptr<ws::Profile> native_;
    std::unique_ptr<bh::Foundation> foundation_;
    std::array<std::optional<bh::Peer>, 8> peers_;
    unsigned connected_ = 0;
    std::thread framework_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<Record> records_;
    std::uint16_t port_ = 0;
    bool drained_ = false;

    static std::filesystem::path make_scratch() {
        auto pattern = (std::filesystem::temp_directory_path() / "public-profile-XXXXXX").string();
        if (!::mkdtemp(pattern.data()))
            throw std::runtime_error("FIXTURE: scratch");
        const std::filesystem::path path(pattern);
        std::filesystem::create_directory(path / "empty");
        std::filesystem::create_directory(path / "upload");
        return path;
    }
    template <class T, class R> static T take(R result) {
        if (auto *value = std::get_if<T>(&result))
            return std::move(*value);
        throw std::runtime_error("FIXTURE: foundation control result");
    }
    template <class P> bool wait(P predicate) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, 7s, predicate);
    }
    template <class F> void update(F f) {
        {
            std::lock_guard lock(mutex_);
            f();
        }
        changed_.notify_all();
    }
    static Rig &self(void *owner) { return *static_cast<Rig *>(owner); }
    static void on_connected(void *owner, bh::Peer peer) {
        auto &s = self(owner);
        auto &slot = s.peers_[s.connected_++ % s.peers_.size()];
        if (!std::holds_alternative<bh::Done>(peer.context(&slot)) ||
            !std::holds_alternative<bh::Done>(s.foundation_->admission(peer, bh::Pause::admitted)))
            return;
        slot.emplace(std::move(peer));
    }
    static void on_request(void *owner, void *, bh::Request request) {
        auto &s = self(owner);
        Record record;
        (void)request.visit(&record, [](void *r, bh::RequestView v) {
            static_cast<Record *>(r)->route = v.route_index;
        });
        const auto index = static_cast<unsigned>(s.records_.size());
        s.handler_(index, request, *s.foundation_, record);
        s.update([&] { s.records_.push_back(std::move(record)); });
    }
    static void on_removed(void *, void *context) {
        static_cast<std::optional<bh::Peer> *>(context)->reset();
    }
    static void on_drained(void *owner) {
        self(owner).update([&] { self(owner).drained_ = true; });
        drogon::app().quit();
    }
};

// --- Handler steps (IO0, inside the request callback) -------------------------------------
std::optional<bh::Reply> reserve(bh::Request &request, bh::ReplySize size, Record &record) {
    auto result = request.reserve_reply(size);
    if (auto *reply = std::get_if<bh::Reply>(&result)) {
        record.reserves.emplace_back(std::nullopt);
        return std::move(*reply);
    }
    record.reserves.emplace_back(std::get_if<bh::Error>(&result)
                                     ? std::optional(std::get<bh::Error>(result))
                                     : std::optional(bh::Error::unavailable)); // NI
    return std::nullopt;
}
void send(bh::Reply &reply, std::string_view body, Record &record) {
    struct Body {
        std::string_view value;
    } data{body};
    const auto filled = reply.fill(&data, [](void *d, std::span<std::byte> into) -> bh::U64 {
        const auto value = static_cast<Body *>(d)->value;
        if (into.size() != value.size())
            return 0;
        std::memcpy(into.data(), value.data(), value.size());
        return value.size();
    });
    record.sent.push_back(std::holds_alternative<bh::Done>(filled) &&
                          std::holds_alternative<bh::Done>(reply.commit()));
}
void snapshot(bh::Foundation &foundation, Record &record) {
    const auto observed = foundation.inspect();
    record.counts.push_back(std::holds_alternative<bh::Observation>(observed)
                                ? std::get<bh::Observation>(observed).current
                                : bh::Counts{});
}
// One public or plain reply: reserve, then fill with `body` and commit.
Handler reply_with(bh::ReplySize size, std::string body = "{}") {
    return [size, body](unsigned, bh::Request &request, bh::Foundation &, Record &record) {
        if (auto reply = reserve(request, size, record))
            send(*reply, body, record);
    };
}
// The "Refused" observation: the refused reserve, the slot count right after it, then one
// valid reserve on the same request, filled and committed. An unexpectedly issued first
// Reply is cancelled, so its bytes never reach the wire.
Handler refused_then(bh::ReplySize refused, bh::ReplySize valid = {200, 2, false},
                     std::string body = "{}") {
    return [refused, valid, body](unsigned, bh::Request &request, bh::Foundation &foundation,
                                  Record &record) {
        snapshot(foundation, record);
        if (auto unexpected = reserve(request, refused, record))
            unexpected->cancel();
        snapshot(foundation, record);
        if (auto reply = reserve(request, valid, record))
            send(*reply, body, record);
    };
}
std::vector<bh::Route> generic_routes() { return {{"GET", "/public", 4096, 0, 0}}; }

// --- Row checks ----------------------------------------------------------------------------
// One public reply on route 0: the reserve succeeds and the wire carries exactly `wire`.
void expect_reply(bh::ReplySize size, const std::string &wire, bool close = false,
                  std::string body = "{}") {
    Rig rig(generic_routes(), reply_with(size, std::move(body)));
    Client client(rig.port());
    client.send(request("GET", "/public"));
    const auto got = close ? client.read_to_close() : client.read(wire.size());
    ASSERT_TRUE(rig.requests(1));
    const auto record = rig.records().at(0);
    ASSERT_EQ(record.reserves.size(), 1U);
    EXPECT_EQ(record.reserves[0], std::nullopt) << "reserve_reply refused";
    EXPECT_EQ(record.sent, std::vector<bool>{true});
    EXPECT_EQ(got, wire);
    EXPECT_EQ(client.closed, close);
}
// The "Refused" definition for one or more ReplySize values, each on its own request of one
// keep-alive connection: invalid_size, no output slot held after it, then the valid plain
// reply, and on the wire only that plain reply.
void expect_refused(const std::vector<bh::ReplySize> &sizes) {
    std::vector<bh::ReplySize> copy = sizes;
    Rig rig(generic_routes(), [copy](unsigned index, bh::Request &request,
                                     bh::Foundation &foundation, Record &record) {
        refused_then(copy.at(index))(index, request, foundation, record);
    });
    Client client(rig.port());
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        client.send(request("GET", "/public"));
        EXPECT_EQ(client.read(plain_ok.size()), plain_ok) << "request " << i;
        EXPECT_FALSE(client.closed) << "request " << i;
    }
    ASSERT_TRUE(rig.requests(sizes.size()));
    const auto records = rig.records();
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        const auto &r = records.at(i);
        ASSERT_EQ(r.reserves.size(), 2U) << "request " << i;
        EXPECT_EQ(r.reserves[0], std::optional(bh::Error::invalid_size)) << "request " << i;
        ASSERT_EQ(r.counts.size(), 2U);
        EXPECT_EQ(r.counts[0].output_slots, 0U) << "request " << i;
        EXPECT_EQ(r.counts[1].output_slots, 0U) << "no output slot held, request " << i;
        EXPECT_EQ(r.reserves[1], std::nullopt) << "following valid reserve, request " << i;
        EXPECT_EQ(r.sent, std::vector<bool>{true}) << "request " << i;
    }
}
bh::ReplySize with_correlation(std::string_view correlation) {
    return {200, 2, false, {}, correlation};
}

// --- S: the closed status set and status lines ---------------------------------------------
TEST(PublicProfile, S01_Status200) {
    expect_reply({200, 2, false, j_flags}, "HTTP/1.1 200 OK\r\n" + J + "{}");
}
TEST(PublicProfile, S02_Status400) {
    expect_reply({400, 2, false, j_flags}, "HTTP/1.1 400 Bad Request\r\n" + J + "{}");
}
TEST(PublicProfile, S03_Status403) {
    expect_reply({403, 2, false, j_flags}, "HTTP/1.1 403 Forbidden\r\n" + J + "{}");
}
TEST(PublicProfile, S04_Status406) {
    expect_reply({406, 2, false, j_flags}, "HTTP/1.1 406 Not Acceptable\r\n" + J + "{}");
}
TEST(PublicProfile, S05_Status409) {
    expect_reply({409, 2, false, j_flags}, "HTTP/1.1 409 Conflict\r\n" + J + "{}");
}
TEST(PublicProfile, S06_Status413) {
    expect_reply({413, 2, false, j_flags}, "HTTP/1.1 413 Payload Too Large\r\n" + J + "{}");
}
TEST(PublicProfile, S07_Status415) {
    expect_reply({415, 2, false, j_flags}, "HTTP/1.1 415 Unsupported Media Type\r\n" + J + "{}");
}
TEST(PublicProfile, S08_Status422) {
    expect_reply({422, 2, false, j_flags}, "HTTP/1.1 422 Unprocessable Content\r\n" + J + "{}");
}
TEST(PublicProfile, S09_Status431) {
    expect_reply({431, 2, false, j_flags},
                 "HTTP/1.1 431 Request Header Fields Too Large\r\n" + J + "{}");
}
TEST(PublicProfile, S10_Status503) {
    expect_reply({503, 2, false, j_flags}, "HTTP/1.1 503 Service Unavailable\r\n" + J + "{}");
}
TEST(PublicProfile, S11_StatusOutsideSetRefused) {
    expect_refused({{201, 2, false, j_flags},
                    {401, 2, false, j_flags},
                    {404, 2, false, j_flags},
                    {405, 2, false, j_flags},
                    {500, 2, false, j_flags}});
}

// --- H: the closed header table, one entry at a time, and its fixed order -------------------
const std::string ok_head = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: keep-alive\r\n";
TEST(PublicProfile, H01_NoStore) {
    expect_reply({200, 2, false, no_store}, ok_head + "Cache-Control: no-store\r\n\r\n{}");
}
TEST(PublicProfile, H02_Json) {
    expect_reply({200, 2, false, json}, ok_head + "Content-Type: application/json\r\n\r\n{}");
}
TEST(PublicProfile, H03_Html) {
    expect_reply({200, 2, false, html},
                 ok_head + "Content-Type: text/html; charset=utf-8\r\n\r\n{}");
}
TEST(PublicProfile, H04_Nosniff) {
    expect_reply({200, 2, false, nosniff}, ok_head + "X-Content-Type-Options: nosniff\r\n\r\n{}");
}
TEST(PublicProfile, H05_Upgrade) {
    expect_reply({200, 2, false, upgrade},
                 ok_head + "X-Subathon-Upgrade: compatible-client-or-server\r\n\r\n{}");
}
TEST(PublicProfile, H06_Correlation) {
    expect_reply(with_correlation("0a1b"), ok_head + "X-Subathon-Correlation-Id: 0a1b\r\n\r\n{}");
}
TEST(PublicProfile, H07_FixedOrder) {
    expect_reply({409, 2, false, {true, true, false, true, true}, "0a1b"},
                 "HTTP/1.1 409 Conflict\r\nContent-Length: 2\r\nConnection: keep-alive\r\n"
                 "Cache-Control: no-store\r\nContent-Type: application/json\r\n"
                 "X-Content-Type-Options: nosniff\r\n"
                 "X-Subathon-Upgrade: compatible-client-or-server\r\n"
                 "X-Subathon-Correlation-Id: 0a1b\r\n\r\n{}");
}
TEST(PublicProfile, H08_JsonAndHtmlRefused) {
    expect_refused({{200, 2, false, {false, true, true, false, false}}});
}
TEST(PublicProfile, H09_Correlation512) {
    std::string value;
    for (int i = 0; i < 256; ++i)
        value += "ab";
    ASSERT_EQ(value.size(), 512U);
    expect_reply(with_correlation(value),
                 ok_head + "X-Subathon-Correlation-Id: " + value + "\r\n\r\n{}");
}

// --- I: the correlation check fails closed ---------------------------------------------------
TEST(PublicProfile, I01_CrRefused) {
    expect_refused({with_correlation(std::string_view("0a\rb", 4))});
}
TEST(PublicProfile, I02_LfRefused) {
    expect_refused({with_correlation(std::string_view("0a\nb", 4))});
}
TEST(PublicProfile, I03_UppercaseRefused) { expect_refused({with_correlation("0A1B")}); }
TEST(PublicProfile, I04_NonHexRefused) { expect_refused({with_correlation("0g")}); }
TEST(PublicProfile, I05_OddRefused) { expect_refused({with_correlation("0a1")}); }
TEST(PublicProfile, I06_OverLengthRefused) {
    std::string value;
    for (int i = 0; i < 257; ++i)
        value += "ab";
    ASSERT_EQ(value.size(), 514U);
    expect_refused({with_correlation(value)});
}

// --- Z: close and the slot bounds ------------------------------------------------------------
TEST(PublicProfile, Z01_CloseAfterDrain) {
    expect_reply({200, 2, true, no_store},
                 "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n"
                 "Cache-Control: no-store\r\n\r\n{}",
                 true);
}
TEST(PublicProfile, Z02_HeadPlusBodyAtW) {
    const std::string body(4063, 'x');
    Rig rig(generic_routes(),
            refused_then({409, 4064, false, j_flags}, {409, 4063, false, j_flags}, body));
    Client client(rig.port());
    client.send(request("GET", "/public"));
    const std::string wire = "HTTP/1.1 409 Conflict\r\nContent-Length: 4063\r\nConnection: "
                             "keep-alive\r\nCache-Control: no-store\r\nContent-Type: "
                             "application/json\r\nX-Content-Type-Options: nosniff\r\n\r\n" +
                             body;
    ASSERT_EQ(wire.size(), 4224U); // = W
    EXPECT_EQ(client.read(wire.size()), wire);
    EXPECT_FALSE(client.closed);
    ASSERT_TRUE(rig.requests(1));
    const auto r = rig.records().at(0);
    ASSERT_EQ(r.reserves.size(), 2U);
    EXPECT_EQ(r.reserves[0], std::optional(bh::Error::invalid_size)) << "4064: head + bytes > W";
    ASSERT_EQ(r.counts.size(), 2U);
    EXPECT_EQ(r.counts[1].output_slots, 0U) << "no output slot held after the refusal";
    EXPECT_EQ(r.reserves[1], std::nullopt) << "4063 admitted";
    EXPECT_EQ(r.sent, std::vector<bool>{true});
}
TEST(PublicProfile, Z03_BytesOverERefused) { expect_refused({{200, 4097, false, no_store}}); }

// --- R: the route cap and the shared target pool ---------------------------------------------
// count routes `GET /r<i>`, each with body ceiling B.
std::vector<bh::Route> numbered_routes(std::size_t count, std::vector<std::string> &storage) {
    storage.clear();
    storage.reserve(count);
    std::vector<bh::Route> routes;
    for (std::size_t i = 0; i < count; ++i) {
        storage.push_back("/r" + std::to_string(i));
        routes.push_back({"GET", storage.back(), 4096, 0, 0});
    }
    return routes;
}
// Requests on `targets` (method, target) in order on one connection; each is dispatched with
// the expected route index and answered with the plain reply.
void expect_dispatch(std::vector<bh::Route> routes,
                     const std::vector<std::pair<std::string, std::string>> &targets,
                     const std::vector<std::uint32_t> &indices) {
    Rig rig(std::move(routes), reply_with({200, 2, false}));
    Client client(rig.port());
    for (const auto &[method, target] : targets) {
        client.send(request(method, target));
        EXPECT_EQ(client.read(plain_ok.size()), plain_ok) << target.size();
    }
    ASSERT_TRUE(rig.requests(targets.size()));
    std::vector<std::uint32_t> seen;
    for (const auto &r : rig.records())
        seen.push_back(r.route);
    EXPECT_EQ(seen, indices);
}
TEST(PublicProfile, R01_NineRoutes) {
    std::vector<std::string> storage;
    auto routes = numbered_routes(9, storage);
    expect_dispatch(routes, {{"GET", "/r8"}}, {8});
}
TEST(PublicProfile, R02_TwentyFourRoutes) {
    std::vector<std::string> storage;
    auto routes = numbered_routes(24, storage);
    expect_dispatch(routes, {{"GET", "/r23"}}, {23});
}
TEST(PublicProfile, R03_OneHundredTwentyNineRoutesRefused) {
    std::vector<std::string> storage;
    EXPECT_EQ(Rig::create_only(numbered_routes(129, storage)),
              std::optional(bh::Error::invalid_config));
}
TEST(PublicProfile, R04_PoolEdge) {
    // 1338.3: each target as long as a 2048-byte request line allows for its method
    // (GET: 2048 - 15 = 2033; POST: 2048 - 16 = 2032), the third filling the pool to 4096.
    const std::string t0 = "/" + std::string(2032, 'a'), t1 = "/" + std::string(2031, 'b'),
                      t2 = "/" + std::string(30, 'c');
    ASSERT_EQ(t0.size() + t1.size() + t2.size(), 4096U);
    ASSERT_EQ(request("GET", t0).find("\r\n") + 2, 2048U);
    ASSERT_EQ(request("POST", t1).find("\r\n") + 2, 2048U);
    expect_dispatch({{"GET", t0, 4096, 0, 0}, {"POST", t1, 4096, 0, 0}, {"GET", t2, 4096, 0, 0}},
                    {{"GET", t0}, {"POST", t1}, {"GET", t2}}, {0, 1, 2});
}
TEST(PublicProfile, R05_PoolPastRefused) {
    // E1: 3 routes of 2048, 1 and 2048 target bytes, 4097 in total; each within 2048.
    const std::string t0 = "/" + std::string(2047, 'a'), t2 = "/" + std::string(2047, 'c');
    ASSERT_EQ(t0.size() + 1 + t2.size(), 4097U);
    EXPECT_EQ(Rig::create_only(
                  {{"GET", t0, 4096, 0, 0}, {"GET", "/", 4096, 0, 0}, {"GET", t2, 4096, 0, 0}}),
              std::optional(bh::Error::invalid_config));
}

// --- U: what stays unchanged -----------------------------------------------------------------
TEST(PublicProfile, U01_PlainProfileUnchanged) {
    Rig rig(generic_routes(),
            [](unsigned index, bh::Request &request, bh::Foundation &f, Record &record) {
                reply_with({200, 4, index == 1}, "diag")(index, request, f, record);
            });
    Client client(rig.port());
    client.send(request("GET", "/public"));
    const std::string keep =
        "HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: keep-alive\r\n\r\ndiag";
    ASSERT_EQ(keep.size(), 66U);
    EXPECT_EQ(client.read(keep.size()), keep);
    EXPECT_FALSE(client.closed);
    client.send(request("GET", "/public"));
    const std::string close =
        "HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ndiag";
    EXPECT_EQ(client.read_to_close(), close);
    EXPECT_TRUE(client.closed);
}
TEST(PublicProfile, U02_RefusalLiteralUnchanged) {
    ASSERT_EQ(refusal_400.size(), 66U);
    std::vector<std::string> storage;
    Rig rig(numbered_routes(24, storage), reply_with({200, 2, false}));
    for (const auto &[method, target] : std::vector<std::pair<std::string, std::string>>{
             {"GET", "/missing"}, {"POST", "/r0"}, {"GET", "/r0?a=1"}, {"GET", "/r0?"}}) {
        Client client(rig.port());
        client.send(request(method, target));
        EXPECT_EQ(client.read_to_close(), refusal_400) << method << " " << target;
        EXPECT_TRUE(client.closed) << method << " " << target;
    }
    EXPECT_TRUE(rig.records().empty()) << "no refused request is dispatched";
}
bool same(const bh::Counts &a, const bh::Counts &b) {
    return a.peers == b.peers && a.http_peers == b.http_peers && a.native_peers == b.native_peers &&
           a.retiring_peers == b.retiring_peers && a.handles == b.handles &&
           a.input_slots == b.input_slots && a.output_slots == b.output_slots &&
           a.input_capacity == b.input_capacity && a.output_capacity == b.output_capacity &&
           a.control_capacity == b.control_capacity && a.metadata_charge == b.metadata_charge &&
           a.pending_wakes == b.pending_wakes && a.transient_fds == b.transient_fds &&
           a.constructed == b.constructed && a.native_retiring == b.native_retiring &&
           a.sdk_retained_peers == b.sdk_retained_peers;
}
TEST(PublicProfile, U03_SameSlotCounters) {
    Rig rig(generic_routes(),
            [](unsigned index, bh::Request &request, bh::Foundation &foundation, Record &record) {
                const bh::ReplySize size = index == 0 ? bh::ReplySize{200, 2, false, no_store}
                                                      : bh::ReplySize{200, 2, false};
                snapshot(foundation, record);
                auto reply = reserve(request, size, record);
                snapshot(foundation, record);
                if (reply)
                    send(*reply, "{}", record);
            });
    Client client(rig.port());
    client.send(request("GET", "/public"));
    (void)client.read(87);
    client.send(request("GET", "/public"));
    EXPECT_EQ(client.read(plain_ok.size()), plain_ok);
    ASSERT_TRUE(rig.requests(2));
    const auto records = rig.records();
    for (const auto &r : records) {
        ASSERT_EQ(r.reserves.size(), 1U);
        EXPECT_EQ(r.reserves[0], std::nullopt);
        ASSERT_EQ(r.counts.size(), 2U);
        // Expected change of one reservation: one W slot plus its 128 metadata.
        auto expected = r.counts[0];
        expected.output_slots += 1;
        expected.output_capacity += E + 128;
        expected.metadata_charge += 128;
        expected.handles = r.counts[1].handles; // the issued Reply handle, compared below
        EXPECT_TRUE(same(expected, r.counts[1])) << "only the slot counters change";
    }
    // The public and the plain reservation change every counter alike, handles included.
    EXPECT_EQ(records[0].counts[1].handles - records[0].counts[0].handles,
              records[1].counts[1].handles - records[1].counts[0].handles);
}
} // namespace
