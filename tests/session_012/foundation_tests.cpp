// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606) T2 real-foundation rows RF01-RF15 of case-table-t2 v4 (606.12, 606.19):
// bounded-http-foundation R4 correction 20, the first-read observation, on the real foundation
// and the real SESSION-010 binding over loopback. One selector per process. The elapsed source
// is a test clock the foundation samples; each row names the instant of the read and of the
// request callback. Expected values come from the correction text and TB §2-§5, never from
// the foundation. Request literals, facts and registry are the SESSION-010 S3 fixture's.
#include "../session_010/ingress_fixture.hpp"

#include <functional>

namespace {
using namespace session_ingress_test;
constexpr std::uint64_t ms = 1000000;
using Take = bh::Result<bh::FirstRead>;

class Clock final : public ws::ElapsedSource {
  public:
    std::atomic<std::uint64_t> ns{500 * ms};
    std::atomic<bool> available{true};
    std::variant<ws::ElapsedInstant, ws::ElapsedUnavailable> sample() const noexcept override {
        if (!available)
            return ws::ElapsedUnavailable{};
        return ws::ElapsedInstant{ns.load()};
    }
};
// What one request callback saw: the row's takes (on IO0 unless the row says otherwise) and
// the handoff SESSION-010 `release` gave.
struct Seen {
    std::vector<Take> takes;
    std::optional<si::Handoff> handoff;
};

// Real foundation with the S3 binding and g1 published. Limits: 1 HTTP peer; accept 5000,
// idle 6000, request 7000 and output 8000 ms, all distinct, so R pins request_ms (T606T2A-5).
class Rig {
  public:
    // Per request callback (by index): the clock on entry and on exit, the row's IO0 hook
    // (before reply and release, or after them with after_release) and whether to retain the
    // handle for a later IO0 turn (RF06).
    std::vector<std::uint64_t> enter_ms, exit_ms;
    std::function<void(unsigned, bh::Request &, Seen &)> hook;
    bool retain = false, after_release = false;
    std::vector<Seen> seen;
    std::optional<Take> late; // RF06: the take in a later IO0 turn
    unsigned connected = 0, removed = 0;
    std::uint64_t read_bytes = 0;
    std::shared_ptr<Clock> clock = std::make_shared<Clock>();
    std::array<fx::Socket, 2> clients;

    // `http`: HTTP peers; 2 is opt-in, for RF15 only (606.19).
    explicit Rig(std::uint64_t http = 1) {
        static auto *const logs = new fx::LogObservation;
        fx::bind_checked_log(*logs);
        scratch_.acquire();
        scratch_.initial_directories();
        native_ = take<std::unique_ptr<ws::Profile>>(ws::create_profile(
            {1, 1, 64, 64, 16, 2, 128, 256, 256, 64, 256, 254, 8, 50, 50, 100, 50}, clock));
        foundation_ = take<std::unique_ptr<bh::Foundation>>(
            bh::create({http + 1, http, 1, 1, 1, 8192, 4, 5000, 6000, 7000, 8000, 10}, routes_,
                       {"/foundation/ws", nullptr, nullptr, nullptr}, clock,
                       {this, on_connected, on_request, [](void *, void *) {},
                        [](void *, void *, bh::End) {}, on_removed, on_drained, on_read}));
        binding_ = si::Binding::install(*foundation_, routes_, admitted());
        if (!binding_)
            throw std::runtime_error("FIXTURE: binding installation refused");
        const auto attempt = policy_->suspend();
        const auto facts = reference_facts();
        const auto candidate = attempt ? policy_->validate(*attempt, facts, {}) : std::nullopt;
        binding_->publish(candidate
                              ? policy_->publish(candidate->attempt,
                                                 {*candidate, 21, facts.profile, facts.listener,
                                                  facts.configuration, facts.address},
                                                 std::nullopt)
                              : nullptr);
        auto &app = drogon::app();
        app.disableSigtermHandling().setThreadNum(1).setIdleConnectionTimeout(0).setFileTypes({});
        app.setHomePage("").setImplicitPageEnable(false).enableGzip(false).enableBrotli(false);
        app.enableDateHeader(false).enableServerHeader(false).disableSession();
        app.enableRequestStream(false).enableCompressedRequest(false);
        app.setDocumentRoot((std::filesystem::path(scratch_.path()) / "empty").string())
            .setUploadPath((std::filesystem::path(scratch_.path()) / "upload").string())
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
        framework_ = std::thread([this, &app] { app.run(); });
        if (!wait([&] { return port_ != 0; }))
            throw std::runtime_error("FIXTURE: listener readiness");
    }
    ~Rig() {
        clock->available = true;
        (void)foundation_->stop({clock->ns.load() + 5000 * ms});
        if (!wait([&] { return drained_; }))
            fx::terminal_fixture();
        framework_.join();
        for (auto &peer : peers_)
            peer.reset();
        if (!std::holds_alternative<bh::Done>(foundation_->finish()))
            fx::terminal_fixture();
        binding_.reset();
        foundation_.reset();
        if (!scratch_.remove(true))
            fx::terminal_fixture();
    }
    void at(std::uint64_t t_ms) { clock->ns = t_ms * ms; }
    void send(unsigned i, std::string_view raw) {
        if (clients.at(i).get() < 0)
            (void)clients.at(i).connect(port_);
        clients.at(i).send(raw);
    }
    // Reads client i until the 4-byte reply body "diag" has arrived.
    void read_reply(unsigned i) {
        std::string got;
        std::array<char, 512> buffer{};
        for (int turn = 0; turn < 700 && !got.ends_with("diag"); ++turn) {
            const auto n = ::recv(clients.at(i).get(), buffer.data(), buffer.size(), 0);
            if (n > 0)
                got.append(buffer.data(), n);
            else
                std::this_thread::sleep_for(10ms);
        }
        if (!got.ends_with("diag"))
            throw std::runtime_error("FIXTURE: reply");
    }
    // True once client i's connection has ended (EOF or reset) within 7 s.
    bool ended(unsigned i) {
        std::array<char, 1024> buffer{};
        for (int turn = 0; turn < 700; ++turn) {
            const auto n = ::recv(clients.at(i).get(), buffer.data(), buffer.size(), 0);
            if (n == 0 || (n < 0 && errno == ECONNRESET))
                return true;
            if (n < 0)
                std::this_thread::sleep_for(10ms);
        }
        return false;
    }
    template <class P> bool wait(P predicate) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, 7s, [&] { return predicate() || failed_; }) && !failed_;
    }
    bool requests(std::size_t n) {
        return wait([&] { return seen.size() >= n; });
    }

  private:
    fx::Deadline watchdog_;
    fx::OwnedScratch scratch_;
    std::shared_ptr<Readiness> readiness_ = std::make_shared<Readiness>();
    std::unique_ptr<sp::Policy> policy_ = sp::Policy::construct({11, 1}, {4, 4, 3}, readiness_);
    std::array<bh::Route, 1> routes_{bh::Route{"GET", target, 4096, 4096, 4096}};
    std::unique_ptr<ws::Profile> native_;
    std::unique_ptr<bh::Foundation> foundation_;
    std::unique_ptr<si::Binding> binding_;
    std::array<std::optional<bh::Peer>, 2> peers_;
    std::optional<bh::Request> retained_;
    std::thread framework_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::uint16_t port_ = 0;
    bool failed_ = false, drained_ = false;

    template <class T, class R> static T take(R result) {
        if (auto *value = std::get_if<T>(&result))
            return std::move(*value);
        throw std::runtime_error("FIXTURE: foundation control result");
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
        auto &slot = s.peers_[s.connected % 2];
        if (!std::holds_alternative<bh::Done>(peer.context(&slot)) ||
            !std::holds_alternative<bh::Done>(s.foundation_->admission(peer, bh::Pause::admitted)))
            return s.update([&] { s.failed_ = true; });
        slot.emplace(std::move(peer));
        s.update([&] { ++s.connected; });
    }
    static void on_request(void *owner, void *, bh::Request request) {
        auto &s = self(owner);
        const auto index = static_cast<unsigned>(s.seen.size());
        if (index < s.enter_ms.size())
            s.at(s.enter_ms[index]);
        Seen seen;
        if (s.hook && !s.after_release)
            s.hook(index, request, seen);
        auto reserved = request.reserve_reply({200, 4, false});
        auto *reply = std::get_if<bh::Reply>(&reserved);
        const bool replied = reply &&
                             std::holds_alternative<bh::Done>(
                                 reply->fill(nullptr,
                                             [](void *, std::span<std::byte> bytes) -> bh::U64 {
                                                 std::memcpy(bytes.data(), "diag", 4);
                                                 return 4;
                                             })) &&
                             std::holds_alternative<bh::Done>(reply->commit());
        seen.handoff = s.binding_->release(request);
        if (s.hook && s.after_release) // RF14: the producer step's position, after release
            s.hook(index, request, seen);
        if (s.retain) { // RF06: a take on the retained handle in a later IO0 turn
            s.retained_.emplace(std::move(request));
            drogon::app().getIOLoop(0)->queueInLoop([&s] {
                auto late = bh::take_first_read(*s.retained_);
                s.retained_.reset();
                s.update([&] { s.late = std::move(late); });
            });
        }
        if (index < s.exit_ms.size())
            s.at(s.exit_ms[index]);
        s.update([&] {
            s.failed_ |= !replied;
            s.seen.push_back(std::move(seen));
        });
    }
    static void on_removed(void *owner, void *context) {
        static_cast<std::optional<bh::Peer> *>(context)->reset();
        self(owner).update([&] { ++self(owner).removed; });
    }
    static void on_drained(void *owner) {
        self(owner).update([&] { self(owner).drained_ = true; });
        drogon::app().quit();
    }
    static void on_read(void *owner, void *, bh::ReadSample sample) {
        self(owner).update([&] { self(owner).read_bytes = sample.bytes_read; });
    }
};

const bh::FirstRead *value(const Take &t) { return std::get_if<bh::FirstRead>(&t); }
bool is(const Take &t, bh::Error e) {
    const auto *error = std::get_if<bh::Error>(&t);
    return error && *error == e;
}
// The record's key is the handoff's Provenance key, exactly (correction 20 "Key").
void expect_record(const Take &t, const Seen &s, std::uint64_t anchor_ms, std::uint64_t deadline_ms,
                   const char *row) {
    const auto *r = value(t);
    ASSERT_NE(r, nullptr) << row << ": no FirstRead value";
    ASSERT_TRUE(s.handoff.has_value()) << row << ": no handoff";
    const auto &p = s.handoff->provenance;
    EXPECT_EQ(r->listener, p.listener) << row;
    EXPECT_EQ(r->connection, p.connection) << row;
    EXPECT_EQ(r->sequence, p.sequence) << row;
    EXPECT_EQ(r->anchor.nanoseconds, anchor_ms * ms) << row;
    EXPECT_EQ(r->request_deadline.nanoseconds, deadline_ms * ms) << row;
}
auto take_at(unsigned wanted, int times = 1) {
    return [wanted, times](unsigned index, bh::Request &request, Seen &seen) {
        for (int i = 0; index == wanted && i < times; ++i)
            seen.takes.push_back(bh::take_first_read(request));
    };
}
std::string twice(std::string_view first, std::string_view second) {
    return upstream(first) + upstream(second);
}
} // namespace

// RF01: read at 1000, callback at 1300: anchor 1000 (not 1300), R = 1000 + 7000.
TEST(Session012Foundation, RF01_first_read) {
    Rig f;
    f.enter_ms = {1300};
    f.hook = take_at(0);
    f.at(1000);
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.requests(1));
    expect_record(f.seen[0].takes.at(0), f.seen[0], 1000, 8000, "RF01_first_read");
}
// RF02 (expected pass; control RF02c): a buffered successor, started at 1400, has no record.
TEST(Session012Foundation, RF02_buffered_successor) {
    Rig f;
    f.enter_ms = {1300, 1450};
    f.exit_ms = {1400};
    f.hook = take_at(1);
    f.at(1000);
    f.send(0, twice(fx::desktop, fx::desktop));
    ASSERT_TRUE(f.requests(2));
    EXPECT_TRUE(is(f.seen[1].takes.at(0), bh::Error::unavailable)) << "RF02_buffered_successor";
}
// RF02c: RF02's write; the predecessor's own record.
TEST(Session012Foundation, RF02c_predecessor) {
    Rig f;
    f.enter_ms = {1300, 1450};
    f.exit_ms = {1400};
    f.hook = take_at(0);
    f.at(1000);
    f.send(0, twice(fx::desktop, fx::desktop));
    ASSERT_TRUE(f.requests(2)); // both callbacks done: no stop during the successor's (T606T2A-8)
    expect_record(f.seen[0].takes.at(0), f.seen[0], 1000, 8000, "RF02c_predecessor");
}
// RF03 (expected pass; control RF01): the second take in the same callback has no value.
TEST(Session012Foundation, RF03_second_take) {
    Rig f;
    f.enter_ms = {1300};
    f.hook = take_at(0, 2);
    f.at(1000);
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.requests(1));
    EXPECT_TRUE(is(f.seen[0].takes.at(1), bh::Error::unavailable)) << "RF03_second_take";
}
// RF04: request 1 leaves its record unread; request 2, read at 2000 on the same connection
// after request 1's reply, has its own record.
TEST(Session012Foundation, RF04_cleared_unread_then_fresh) {
    Rig f;
    f.enter_ms = {1300, 2300};
    f.hook = take_at(1);
    f.at(1000);
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.requests(1));
    f.read_reply(0);
    f.at(2000);
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.requests(2));
    expect_record(f.seen[1].takes.at(0), f.seen[1], 2000, 9000, "RF04_cleared_unread_then_fresh");
}
// RF05 (expected pass; control RF04): request 1 is refused at release (TB19, two
// Authorization fields) and leaves its record unread; its buffered successor has none.
TEST(Session012Foundation, RF05_unread_then_buffered) {
    Rig f;
    f.enter_ms = {1300, 1450};
    f.exit_ms = {1400};
    f.hook = take_at(1);
    f.at(1000);
    f.send(0, twice(fx::a, fx::desktop));
    ASSERT_TRUE(f.requests(2));
    EXPECT_TRUE(is(f.seen[1].takes.at(0), bh::Error::unavailable)) << "RF05_unread_then_buffered";
}
// RF06 (expected pass; control RF01): a take after the issuing callback returned.
TEST(Session012Foundation, RF06_after_callback) {
    Rig f;
    f.enter_ms = {1300};
    f.retain = true;
    f.at(1000);
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.wait([&] { return f.late.has_value(); }));
    EXPECT_TRUE(is(*f.late, bh::Error::unavailable)) << "RF06_after_callback";
}
// RF07: off IO0 inside the callback, wrong_thread with nothing read or cleared; the take on
// IO0 afterwards still gets the record.
TEST(Session012Foundation, RF07_off_io0) {
    Rig f;
    f.enter_ms = {1300};
    f.hook = [](unsigned, bh::Request &request, Seen &seen) {
        std::thread([&] { seen.takes.push_back(bh::take_first_read(request)); }).join();
        seen.takes.push_back(bh::take_first_read(request));
    };
    f.at(1000);
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.requests(1));
    EXPECT_TRUE(is(f.seen[0].takes.at(0), bh::Error::wrong_thread)) << "RF07_off_io0";
    expect_record(f.seen[0].takes.at(1), f.seen[0], 1000, 8000, "RF07_off_io0 then IO0");
}
// RF08 (expected pass; control RF01): a failed sample at Q's first positive read ends the
// peer: the connection closes and no request callback (so no record) exists. (a) unavailable;
// (b) regressed below the IO owner's prior sample (the accept at 1000).
TEST(Session012Foundation, RF08_sample_unavailable) {
    Rig f;
    f.at(1000);
    f.send(0, "");
    ASSERT_TRUE(f.wait([&] { return f.connected == 1; }));
    f.clock->available = false;
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.ended(0) && f.wait([&] { return f.removed == 1; })) << "RF08 peer end";
    EXPECT_TRUE(f.seen.empty()) << "RF08_sample_unavailable";
}
TEST(Session012Foundation, RF08_sample_regressed) {
    Rig f;
    f.at(1000);
    f.send(0, "");
    ASSERT_TRUE(f.wait([&] { return f.connected == 1; }));
    f.at(900);
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.ended(0) && f.wait([&] { return f.removed == 1; })) << "RF08 peer end";
    EXPECT_TRUE(f.seen.empty()) << "RF08_sample_regressed";
}
// RF09: connection 1's partial head (read at 1000) ends with its peer; connection 2's
// request, read at 3000, has its own record.
TEST(Session012Foundation, RF09_peer_end_clears) {
    Rig f;
    f.enter_ms = {3300};
    f.hook = take_at(0);
    f.at(1000);
    f.send(0, "GET /api/reference/v1/timer HTTP/1.1\r\nHost: timer.example\r\n");
    ASSERT_TRUE(f.wait([&] { return f.read_bytes > 0; }));
    f.clients[0].reset();
    ASSERT_TRUE(f.wait([&] { return f.removed == 1; }));
    f.at(3000);
    f.send(1, upstream(fx::desktop));
    ASSERT_TRUE(f.requests(1));
    expect_record(f.seen[0].takes.at(0), f.seen[0], 3000, 10000, "RF09_peer_end_clears");
}
// RF10 (T606T2A-1): a later positive read inside the started request (the rest of its head
// at 1200) writes nothing: anchor 1000, R = 1000 + 7000, never from 1200 (BH l.585, l.614).
TEST(Session012Foundation, RF10_split_head) {
    Rig f;
    f.enter_ms = {1300};
    f.hook = take_at(0);
    const auto raw = upstream(fx::desktop);
    f.at(1000);
    f.send(0, raw.substr(0, 40));
    ASSERT_TRUE(f.wait([&] { return f.read_bytes > 0; }));
    f.at(1200);
    f.send(0, raw.substr(40));
    ASSERT_TRUE(f.requests(1));
    expect_record(f.seen[0].takes.at(0), f.seen[0], 1000, 8000, "RF10_split_head");
}
// RF11 (T606T2A-1): a buffered successor (its first bytes in P1's read at 1000, started after
// P1's callback) whose head a later positive read at 1600 completes has no record.
TEST(Session012Foundation, RF11_split_successor) {
    Rig f;
    f.enter_ms = {1300, 1650};
    f.exit_ms = {1400};
    f.hook = take_at(1);
    const auto second = upstream(fx::desktop);
    f.at(1000);
    f.send(0, upstream(fx::desktop) + second.substr(0, 40));
    ASSERT_TRUE(f.requests(1));
    f.at(1600);
    f.send(0, second.substr(40));
    ASSERT_TRUE(f.requests(2));
    EXPECT_TRUE(is(f.seen[1].takes.at(0), bh::Error::unavailable)) << "RF11_split_successor";
}
// RF12 (T606T2A-2): off IO0 with no readable record (RF02's buffered successor), the thread
// check comes first: wrong_thread, not unavailable (BH l.435-436, l.613).
TEST(Session012Foundation, RF12_off_io0_no_record) {
    Rig f;
    f.enter_ms = {1300, 1450};
    f.exit_ms = {1400};
    f.hook = [](unsigned index, bh::Request &request, Seen &seen) {
        if (index == 1)
            std::thread([&] { seen.takes.push_back(bh::take_first_read(request)); }).join();
    };
    f.at(1000);
    f.send(0, twice(fx::desktop, fx::desktop));
    ASSERT_TRUE(f.requests(2));
    EXPECT_TRUE(is(f.seen[1].takes.at(0), bh::Error::wrong_thread)) << "RF12_off_io0_no_record";
}
// RF13 (T606T2A-3): inside the callback a moved-from handle reads nothing; the moved-to
// handle then gets the record and goes back for the reply and release (BH l.615).
TEST(Session012Foundation, RF13_moved_from_handle) {
    Rig f;
    f.enter_ms = {1300};
    f.hook = [](unsigned, bh::Request &request, Seen &seen) {
        bh::Request moved = std::move(request);
        seen.takes.push_back(bh::take_first_read(request));
        seen.takes.push_back(bh::take_first_read(moved));
        request = std::move(moved);
    };
    f.at(1000);
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.requests(1));
    EXPECT_TRUE(is(f.seen[0].takes.at(0), bh::Error::unavailable)) << "RF13_moved_from_handle";
    expect_record(f.seen[0].takes.at(1), f.seen[0], 1000, 8000, "RF13_moved_from_handle moved-to");
}
// RF14 (T606T2A-4): RF01's inputs, the take after the reply and SESSION-010 release inside
// the issuing callback, where #606's producer step takes: RF01's value (BH l.614).
TEST(Session012Foundation, RF14_take_after_release) {
    Rig f;
    f.enter_ms = {1300};
    f.after_release = true;
    f.hook = take_at(0);
    f.at(1000);
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.requests(1));
    expect_record(f.seen[0].takes.at(0), f.seen[0], 1000, 8000, "RF14_take_after_release");
}
// RF15 (T606T2AR1-1): connection 1's handle, kept past its callback (after reply and release),
// is stale in connection 2's callback: unavailable, never connection 2's record; connection 2's
// own handle then gets its record (BH l.609, l.615). Two HTTP peers (opt-in).
TEST(Session012Foundation, RF15_stale_handle) {
    Rig f(2);
    std::optional<bh::Request> stale;
    f.enter_ms = {1300, 3300};
    f.after_release = true;
    f.hook = [&stale](unsigned index, bh::Request &request, Seen &seen) {
        if (index == 0) {
            stale.emplace(std::move(request));
            return;
        }
        seen.takes.push_back(bh::take_first_read(*stale));
        seen.takes.push_back(bh::take_first_read(request));
        stale.reset();
    };
    f.at(1000);
    f.send(0, upstream(fx::desktop));
    ASSERT_TRUE(f.requests(1));
    f.clients[0].reset();
    f.at(3000);
    f.send(1, upstream(fx::desktop));
    ASSERT_TRUE(f.requests(2));
    EXPECT_TRUE(is(f.seen[1].takes.at(0), bh::Error::unavailable)) << "RF15_stale_handle";
    expect_record(f.seen[1].takes.at(1), f.seen[1], 3000, 10000, "RF15_stale_handle own");
}
