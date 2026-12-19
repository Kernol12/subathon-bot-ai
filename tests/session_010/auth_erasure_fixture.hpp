// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1127 (API-013-NATIVE) capture-lane rig: the actual #591 Foundation and the S3 binding with
// the #1129 AUTH hook on loopback, on a profile the test chooses (advisor 1127.2 Q2 = A,
// 1127.4 points 5 and 6): P peers (HTTP quota P - 1, native 1), I input slots, B = 4096 and
// the AUTH route's ceilings. It records every E2 erasure notification as nonsecret metadata
// (no bytes or pointers are kept), the handoffs its sink receives after release, and per-peer
// reads and removals. The #1129 Ingress rig stays unchanged. Include from exactly ONE
// translation unit per binary (ingress_fixture.hpp defines a linker wrap).
#include "../qt/api_013/test_grammar.hpp"
#include "bounded_http_auth_credits.hpp"
#include "ingress_fixture.hpp"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <vector>

namespace session_ingress_test::erasure {
namespace tg = subathon::server::session_ingress::testing;
namespace sx = subathon::server::session_ingress;
namespace credits = subathon::server::bounded_http::auth_credits;

// The canary: the scanners' readable literal (secret_scanner.hpp), so wire and log scans see it.
constexpr auto canary = "CNY-s11-7q9"sv;
// Whole owned capacities (C:480-482; AC l.59-60), with B = 4096 in every profile here.
constexpr std::uint32_t receive_bytes = 65544, records_bytes = 1024, arena_bytes = 32768,
                        method_bytes = 16, target_bytes = 2048, body_bytes = 4096;

struct Profile {
    bh::U64 peers = 11, input = 9, output = 9; // Q2 = A: I = 9, P and HTTP quota >= 10
    bh::U64 request_ms = 5000;
    // AUTH route (index 1): body ceiling 4096 (C:478, Q6), header projection ceiling 36864 and
    // a stated total ceiling 40960; AC C07's semantic bound 32768 binds first for any head.
    bh::U64 auth_header = 36864, auth_total = 40960;
    bool close_reply = false; // every reply ends its connection
};

// One E2 notification (account_capture_observer.hpp), metadata only.
struct Wipe {
    void *peer;
    bh::U64 sequence, call;
    bh::U64 credits; // AUTH credits held at this notification
    eo::Region region;
    bh::RawUse use;
    eo::Phase phase;
    std::uint32_t size;
    std::uint32_t first, end; // nonzero bytes lie in [first, end); first == end: all zero
    bool canary;              // the canary literal occurs in the span
};
// One sink post: the handoff `release` returned, and how many notifications preceded it.
struct Post {
    unsigned peer;
    std::size_t wipes_before;
    sx::Handoff handoff;
};

class Rig {
  public:
    std::shared_ptr<tg::TestGrammar> grammar = std::make_shared<tg::TestGrammar>();
    std::shared_ptr<tg::FakePort> port = std::make_shared<tg::FakePort>();

    explicit Rig(Profile profile = {}, bool publish_first = true)
        : profile_(profile), peers_(profile.peers), clients_(profile.peers + 1),
          reads_(profile.peers), removed_(profile.peers) {
        wipes_.reserve(8192);
        routes_ = {
            bh::Route{"GET", target, 4096, 4096, 4096},
            bh::Route{"POST", auth_target, body_bytes, profile.auth_header, profile.auth_total}};
        static auto *const logs = new fx::LogObservation; // process-retained sink target
        logs_ = logs;
        fx::bind_checked_log(*logs);
        scratch_.acquire();
        scratch_.initial_directories();
        if (ws::linked_backend() != ws::Backend::admitted_corrected)
            throw std::runtime_error("FIXTURE: corrected native backend");
        auto profile_result = ws::create_profile(
            {1, 1, 64, 64, 16, 2, 128, 256, 256, 64, 256, 254, 8, 50, 50, 100, 50}, clock_);
        native_ = take<std::unique_ptr<ws::Profile>>(profile_result);
        auto created =
            bh::create({profile.peers, profile.peers - 1, 1, profile.input, profile.output,
                        body_bytes, 4, 5000, 5000, profile.request_ms, 5000, 10},
                       routes_, {"/foundation/ws", nullptr, nullptr, nullptr}, clock_,
                       {this, connected, request, ready, ended, removed, drained, read});
        foundation_ = take<std::unique_ptr<bh::Foundation>>(created);
        binding_ = si::Binding::install(*foundation_, routes_, admitted());
        if (!binding_ || !binding_->install_auth({1}, {grammar, port}))
            throw std::runtime_error("FIXTURE: binding or AUTH hook installation refused");
        require(eo::install_erasure_observer(*foundation_, {this, observe}));
        if (publish_first)
            binding_->publish(next(auth_facts()));
        auto &app = drogon::app();
        app.disableSigtermHandling()
            .setThreadNum(1)
            .setIdleConnectionTimeout(0)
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
            .setDocumentRoot((std::filesystem::path(scratch_.path()) / "empty").string())
            .setUploadPath((std::filesystem::path(scratch_.path()) / "upload").string())
            .setClientMaxBodySize(body_bytes)
            .setClientMaxMemoryBodySize(body_bytes);
        app.enableReusePort(true);
        app.setBeforeListenSockOptCallback([](int fd) {
            int zero = 0, reuse = 0, address = 0;
            socklen_t size = sizeof(int);
            if (::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &zero, sizeof(zero)) ||
                ::getsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &reuse, &size) || reuse ||
                ::getsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &address, &size) || address != 1)
                fx::terminal_fixture();
        });
        bh::Endpoints bind{};
        std::memcpy(bind.address.data(), "127.0.0.1", 10);
        require(bh::register_listeners(*foundation_, app, bind));
        app.registerBeginningAdvice([this, &app] {
            app.getLoop()->queueInLoop([this, &app] {
                const auto endpoints = app.getListeners();
                const bool valid = endpoints.size() == 2 && endpoints[0].toPort();
                app.getIOLoop(0)->queueInLoop([this, valid, http = endpoints[0].toPort()] {
                    update([&] {
                        http_port_ = valid ? http : 0;
                        failed_ |= !valid;
                    });
                });
            });
        });
        framework_ = std::thread([this, &app] {
            app.run();
            update([&] { returned_ = true; });
        });
        if (!wait([&] { return http_port_ != 0; }))
            throw std::runtime_error("FIXTURE: listener readiness");
    }
    ~Rig() { stop(); }

    // Owner thread: one real S2 publication; returns its pin (as the #1129 rig does).
    sp::Pin next(const sp::Facts &facts) {
        const auto attempt = policy_->suspend();
        const auto candidate = attempt ? policy_->validate(*attempt, facts, {}) : std::nullopt;
        auto pin = candidate ? policy_->publish(candidate->attempt,
                                                {*candidate, ++ack_, facts.profile, facts.listener,
                                                 facts.configuration, facts.address},
                                                std::nullopt)
                             : nullptr;
        if (!pin)
            throw std::runtime_error("FIXTURE: S2 policy publication");
        return pin;
    }
    si::Binding &binding() { return *binding_; }
    bh::Foundation &foundation() { return *foundation_; }
    fx::Socket &client(unsigned i) { return clients_.at(i); }
    // Peer i is the i-th accepted connection; its context is the address of its handle slot.
    void *context(unsigned i) { return &peers_.at(i); }
    // Connects client i and waits until the Foundation accepted it as peer i.
    void connect(unsigned i) {
        (void)clients_.at(i).connect(http_port_);
        if (!wait([&] { return connected_ > i; }))
            throw std::runtime_error("FIXTURE: peer not accepted");
    }
    // Connects client i without waiting for an accept (the kernel may hold it in the backlog).
    void connect_unaccepted(unsigned i) { (void)clients_.at(i).connect(http_port_); }
    void send(unsigned i, std::string_view raw) {
        if (clients_.at(i).get() < 0)
            connect(i);
        clients_.at(i).send(raw);
    }
    // Reads client i through EOF (a refusal closes it).
    std::string through_eof(unsigned i) {
        std::array<char, 4096> bytes{};
        return {bytes.data(), clients_.at(i).read(bytes, true)};
    }
    // Waits until peer i read at least `bytes` (cumulative per-peer read samples).
    bool read_at_least(unsigned i, bh::U64 bytes) {
        return wait([&] { return reads_.at(i) >= bytes; });
    }
    bool removed(unsigned i, std::chrono::milliseconds limit = 7s) {
        return wait([&] { return bool(removed_.at(i)); }, limit);
    }
    // Moves the elapsed source forward; the 10 ms scan tick samples it.
    void advance(std::chrono::milliseconds by) {
        clock_->ns.fetch_add(static_cast<std::uint64_t>(by.count()) * 1'000'000ULL);
    }
    // IO0 inspection, run on the IO loop and published to this thread.
    bh::Observation inspect() {
        std::optional<bh::Observation> out;
        drogon::app().getIOLoop(0)->queueInLoop([&] {
            auto result = foundation_->inspect();
            update([&] {
                if (auto *o = std::get_if<bh::Observation>(&result))
                    out = *o;
                else
                    failed_ = true;
            });
        });
        if (!wait([&] { return out.has_value(); }))
            throw std::runtime_error("FIXTURE: inspect");
        return *out;
    }
    bh::U64 held() { return credits::held(*foundation_); }

    template <class Predicate>
    bool wait(Predicate predicate, std::chrono::milliseconds limit = 7s) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, limit, [&] { return predicate() || failed_; }) && !failed_;
    }
    template <class F> void update(F f) {
        {
            std::lock_guard lock(mutex_);
            f();
        }
        changed_.notify_all();
    }
    // Copies of the recorded notifications and posts, read under the rig's lock.
    std::vector<Wipe> wipes() {
        std::lock_guard lock(mutex_);
        return wipes_;
    }
    std::vector<Wipe> wipes_of(unsigned peer) {
        std::lock_guard lock(mutex_);
        std::vector<Wipe> out;
        for (const auto &w : wipes_)
            if (w.peer == &peers_.at(peer))
                out.push_back(w);
        return out;
    }
    unsigned requests() {
        std::lock_guard lock(mutex_);
        return requests_;
    }
    unsigned requests_of(unsigned peer) {
        std::lock_guard lock(mutex_);
        return static_cast<unsigned>(
            std::count(request_peers_.begin(), request_peers_.end(), peer));
    }

    // Stop, drain, join and finish; then drain and scan every client wire.
    void stop() noexcept {
        if (!framework_.joinable())
            return;
        (void)foundation_->stop({clock_->ns.load() + 5'000'000'000ULL});
        if (!wait([&] { return returned_ && drained_; }))
            fx::terminal_fixture();
        framework_.join();
        for (auto &peer : peers_)
            peer.reset();
        if (!std::holds_alternative<bh::Done>(foundation_->finish()))
            fx::terminal_fixture();
        held_after_finish = credits::held(*foundation_);
        binding_.reset();
        foundation_.reset();
        for (auto &c : clients_) {
            if (c.get() >= 0) {
                try {
                    std::array<char, 65664> rest{};
                    (void)c.read(rest, true);
                } catch (...) {
                    wire_drained = false;
                }
                c.reset();
            }
            wire_clean &= c.finish_wire();
        }
        logs_clean = logs_->clean();
        if (!scratch_.remove(true))
            fx::terminal_fixture();
    }

    // Owner-thread settings, set before the traffic they affect.
    std::function<void()> during_request; // IO0, once, at the start of the next request
    enum class Ending { commit, cancel, stop } ending = Ending::commit;
    // Published by IO0; read under wait() or after stop().
    std::vector<Post> posts;
    bool overflow = false;
    bool wire_clean = true, wire_drained = true, logs_clean = false;
    bh::U64 held_after_finish = ~bh::U64{0};

  private:
    Profile profile_;
    fx::Deadline watchdog_;
    fx::OwnedScratch scratch_;
    std::shared_ptr<fx::Clock> clock_ = std::make_shared<fx::Clock>();
    std::shared_ptr<Readiness> readiness_ = std::make_shared<Readiness>();
    std::unique_ptr<sp::Policy> policy_ = sp::Policy::construct({11, 1}, {4, 4, 3}, readiness_);
    sp::Identity ack_ = 20;
    std::vector<bh::Route> routes_;
    std::unique_ptr<ws::Profile> native_;
    std::unique_ptr<bh::Foundation> foundation_;
    std::unique_ptr<si::Binding> binding_;
    std::vector<std::optional<bh::Peer>> peers_;
    std::vector<fx::Socket> clients_;
    std::vector<bh::U64> reads_;
    std::vector<char> removed_;
    std::vector<Wipe> wipes_;
    std::vector<unsigned> request_peers_;
    unsigned connected_ = 0, requests_ = 0;
    std::uint16_t http_port_ = 0;
    std::thread framework_;
    fx::LogObservation *logs_ = nullptr;
    // Recursive: wait() predicates read through the locking accessors below.
    std::recursive_mutex mutex_;
    std::condition_variable_any changed_;
    bool failed_ = false, returned_ = false, drained_ = false;

    template <class T, class Result> static T take(Result &result) {
        if (auto *value = std::get_if<T>(&result))
            return std::move(*value);
        throw std::runtime_error("FIXTURE: native control result");
    }
    static void require(bh::Result<bh::Done> result) { (void)take<bh::Done>(result); }
    static Rig &self(void *owner) { return *static_cast<Rig *>(owner); }
    unsigned index(void *context) const {
        return static_cast<unsigned>(static_cast<std::optional<bh::Peer> *>(context) -
                                     peers_.data());
    }

    static bool observe(void *owner, eo::ErasureEvent event,
                        std::span<const std::byte> bytes) noexcept {
        auto &s = self(owner);
        const auto nonzero = [](std::byte b) { return b != std::byte{}; };
        const auto first = std::find_if(bytes.begin(), bytes.end(), nonzero);
        const auto last = std::find_if(bytes.rbegin(), bytes.rend(), nonzero);
        const auto *marker = reinterpret_cast<const std::byte *>(canary.data());
        Wipe w{event.tag.peer_context,
               event.tag.sequence,
               event.call,
               credits::held(*s.foundation_),
               event.region,
               event.tag.use,
               event.phase,
               static_cast<std::uint32_t>(bytes.size()),
               static_cast<std::uint32_t>(first - bytes.begin()),
               static_cast<std::uint32_t>(bytes.rend() - last),
               std::search(bytes.begin(), bytes.end(), marker, marker + canary.size()) !=
                   bytes.end()};
        if (first == bytes.end())
            w.first = w.end = 0;
        s.update([&] {
            if (s.wipes_.size() == s.wipes_.capacity())
                s.overflow = true;
            else
                s.wipes_.push_back(w);
        });
        return true;
    }
    static void connected(void *owner, bh::Peer peer) {
        auto &s = self(owner);
        if (s.connected_ == s.peers_.size() ||
            !std::holds_alternative<bh::Done>(peer.context(&s.peers_[s.connected_])) ||
            !std::holds_alternative<bh::Done>(s.foundation_->admission(peer, bh::Pause::admitted)))
            return s.update([&] { s.failed_ = true; });
        s.peers_[s.connected_].emplace(std::move(peer));
        s.update([&] { ++s.connected_; });
    }
    static void request(void *owner, void *context, bh::Request request) {
        auto &s = self(owner);
        if (auto action = std::exchange(s.during_request, {}))
            action();
        if (s.ending == Ending::stop) // from an ordinary thread, as the host issues it
            std::thread([&s] {
                (void)s.foundation_->stop({s.clock_->ns.load() + 5'000'000'000ULL});
            }).join();
        auto reserved = request.reserve_reply({200, 4, s.profile_.close_reply});
        bool replied = false;
        if (auto *reply = std::get_if<bh::Reply>(&reserved); reply && s.ending == Ending::cancel) {
            reply->cancel();
            replied = true;
        } else if (reply) {
            replied = std::holds_alternative<bh::Done>(
                          reply->fill(nullptr,
                                      [](void *, std::span<std::byte> bytes) -> bh::U64 {
                                          if (bytes.size() != 4)
                                              return 0;
                                          std::memcpy(bytes.data(), "diag", 4);
                                          return 4;
                                      })) &&
                      std::holds_alternative<bh::Done>(reply->commit());
        }
        auto handoff = s.binding_->release(request);
        const auto peer = s.index(context);
        s.update([&] {
            s.failed_ |= !replied && s.ending != Ending::stop;
            // The sink (AuthHandoffSink shape): one post per returned handoff, after release.
            if (handoff)
                s.posts.push_back({peer, s.wipes_.size(), std::move(*handoff)});
            s.request_peers_.push_back(peer);
            ++s.requests_;
        });
    }
    static void ready(void *, void *) {}
    static void ended(void *, void *, bh::End) {}
    static void removed(void *owner, void *context) {
        auto &s = self(owner);
        static_cast<std::optional<bh::Peer> *>(context)->reset();
        s.update([&] { s.removed_.at(s.index(context)) = 1; });
    }
    static void drained(void *owner) {
        self(owner).update([&] { self(owner).drained_ = true; });
        drogon::app().quit();
    }
    static void read(void *owner, void *context, bh::ReadSample sample) {
        auto &s = self(owner);
        s.update([&] { s.reads_.at(s.index(context)) = sample.bytes_read; });
    }
};

// ---- Oracles over recorded notifications (expected values from C:480-482, never the code) ----
// The completed (after_sodium) notifications of `region` in `wipes`.
inline std::vector<Wipe> after(const std::vector<Wipe> &wipes, eo::Region region) {
    std::vector<Wipe> out;
    for (const auto &w : wipes)
        if (w.region == region && w.phase == eo::Phase::after_sodium)
            out.push_back(w);
    return out;
}
inline std::vector<Wipe> before(const std::vector<Wipe> &wipes, eo::Region region) {
    std::vector<Wipe> out;
    for (const auto &w : wipes)
        if (w.region == region && w.phase == eo::Phase::before_sodium)
            out.push_back(w);
    return out;
}
// Some completed wipe of `region` covers its whole capacity `size` and left it all zero.
inline bool whole(const std::vector<Wipe> &wipes, eo::Region region, std::uint32_t size) {
    for (const auto &w : after(wipes, region))
        if (w.size == size && w.first == w.end)
            return true;
    return false;
}
// The same, for a receive wipe with the given use.
inline bool whole_receive(const std::vector<Wipe> &wipes, bh::RawUse use) {
    for (const auto &w : after(wipes, eo::Region::receive))
        if (w.use == use && w.size == receive_bytes && w.first == w.end)
            return true;
    return false;
}
// Positive control: some before_sodium span of `region` held the canary.
inline bool held_canary(const std::vector<Wipe> &wipes, eo::Region region) {
    for (const auto &w : before(wipes, region))
        if (w.canary)
            return true;
    return false;
}
// Positive control: some before_sodium span of `region` held a nonzero byte.
inline bool held_bytes(const std::vector<Wipe> &wipes, eo::Region region) {
    for (const auto &w : before(wipes, region))
        if (w.first != w.end)
            return true;
    return false;
}
// No copy: every before_sodium span of `region` was all zero, and at least one was observed.
inline bool never_copied(const std::vector<Wipe> &wipes, eo::Region region) {
    const auto spans = before(wipes, region);
    return !spans.empty() &&
           std::all_of(spans.begin(), spans.end(), [](const Wipe &w) { return w.first == w.end; });
}
} // namespace session_ingress_test::erasure
