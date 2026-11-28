// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ingress_fixture.hpp"
#include "session_host_candidate.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QThread>

namespace session_host_test {
using namespace session_ingress_test;
namespace host = session_host_candidate;

inline const host::Registry registry{{1, 2}, {1, 2}, {1, 2}};
constexpr host::BindingIdentities installed{1, 1, 1};

class Producer final : public sp::ReadinessProducer {
  public:
    void acknowledge(const sp::Readiness &ready) { pending_ = ready; }

    void settle(bool published) {
        if (published)
            active_ = std::move(pending_);
        pending_.reset();
    }

    sp::ReadinessState query(const sp::Readiness &request) noexcept override {
        return request == active_ || request == pending_ ? sp::ReadinessState::live
                                                         : sp::ReadinessState::unavailable;
    }

  private:
    std::optional<sp::Readiness> active_, pending_;
};

struct QtOwner {
    QObject lifetime;
    sp::Owner identity;
    std::shared_ptr<sp::ReadinessProducer> producer;
    std::unique_ptr<sp::Policy> policy;

    explicit QtOwner(sp::Identity id)
        : identity{id, 1}, producer(std::make_shared<Producer>()),
          policy(host::compose_policy(lifetime, identity, producer, producer)) {}

    sp::Pin publish(const sp::Facts &facts = reference_facts(), si::Binding *binding = nullptr,
                    bool drained = false) {
        return publish_with(*policy, facts, binding, drained, true);
    }

    sp::Pin publish_with(sp::Policy &target_policy, const sp::Facts &facts, si::Binding *binding,
                         bool drained, bool adopt_acknowledgment) {
        auto &source = static_cast<Producer &>(*producer);
        const auto pin =
            host::publish(target_policy, binding, facts, installed, registry, ++acknowledgment,
                          drained, [&](const sp::Readiness &ready) { source.acknowledge(ready); });
        source.settle(adopt_acknowledgment && pin != nullptr);
        return pin;
    }

  private:
    sp::Identity acknowledgment = 20;
};

class QtApplication {
  public:
    void drain(QObject &receiver) {
        QCoreApplication::sendPostedEvents(&receiver, QEvent::MetaCall);
    }

  private:
    int argc_ = 1;
    char name_[3] = "s4";
    char *argv_[2] = {name_, nullptr};
    QCoreApplication app_{argc_, argv_};
};

// One real Foundation per selector. As in the S3 fixture, the SDK runs on its
// framework thread and invokes the ordinary callback on IO0.
class LiveFoundation {
  public:
    enum class Ending { clean, cancel, stop, disconnect };
    enum class Install { ordinary, after_registration };

    explicit LiveFoundation(QtOwner &owner, bool fail_wipe = false,
                            Install install = Install::ordinary)
        : owner_(owner), fail_wipe_(fail_wipe) {
        static auto *const logs = new fx::LogObservation;
        logs_ = logs;
        fx::bind_checked_log(*logs_);
        scratch_.acquire();
        scratch_.initial_directories();
        if (ws::linked_backend() != ws::Backend::admitted_corrected)
            throw std::runtime_error("FIXTURE: corrected native backend");
        auto profile = ws::create_profile(
            {1, 1, 64, 64, 16, 2, 128, 256, 256, 64, 256, 254, 8, 50, 50, 100, 50}, clock_);
        native_ = take<std::unique_ptr<ws::Profile>>(profile);
        auto created =
            bh::create({2, 1, 1, 1, 1, 8192, 4, 5000, 5000, 5000, 5000, 10}, routes_,
                       {"/foundation/ws", nullptr, nullptr, nullptr}, clock_,
                       {this, connected, request, ready, ended, removed, drained, nullptr});
        foundation_ = take<std::unique_ptr<bh::Foundation>>(created);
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
            .setClientMaxBodySize(4096)
            .setClientMaxMemoryBodySize(4096);
        app.enableReusePort(true);
        app.setBeforeListenSockOptCallback([](int fd) {
            int zero = 0, reuse = 0, address = 0;
            socklen_t size = sizeof(int);
            if (::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &zero, sizeof(zero)) ||
                ::getsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &reuse, &size) || reuse ||
                ::getsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &address, &size) || address != 1)
                fx::terminal_fixture();
        });
        bh::Endpoints endpoints{};
        std::memcpy(endpoints.address.data(), "127.0.0.1", 10);
        if (install == Install::after_registration) {
            auto result = bh::register_listeners(*foundation_, app, endpoints);
            take<bh::Done>(result);
            listeners_registered_for_refusal_probe_ = true;
        }
        composed = host::install_then_register(*foundation_, routes_, admitted(), binding_, [&] {
            ++registration_attempts;
            if (install == Install::ordinary) {
                auto result = eo::install_erasure_observer(*foundation_, {this, observe_target});
                take<bh::Done>(result);
            }
            return std::holds_alternative<bh::Done>(
                bh::register_listeners(*foundation_, app, endpoints));
        });
    }

    ~LiveFoundation() {
        stop();
        if (!scratch_.remove(http_port_ != 0))
            fx::terminal_fixture();
    }

    void start() {
        if (!composed && !listeners_registered_for_refusal_probe_)
            throw std::runtime_error("FIXTURE: cannot start refused composition");
        auto &app = drogon::app();
        app.registerBeginningAdvice([this, &app] {
            app.getLoop()->queueInLoop([this, &app] {
                const auto endpoints = app.getListeners();
                const bool valid = endpoints.size() == 2 && endpoints[0].toPort() &&
                                   endpoints[1].toPort() != endpoints[0].toPort();
                app.getIOLoop(0)->queueInLoop([this, valid, port = endpoints[0].toPort()] {
                    update([&] {
                        http_port_ = valid ? port : 0;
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
            fx::terminal_fixture();
    }

    sp::Pin publish(const sp::Facts &facts = reference_facts(), bool drained = false) {
        return owner_.publish(facts, binding_.get(), drained);
    }

    void retire_producer() { host::retire(owner_.producer, binding_.get()); }

    void send(unsigned index) {
        client_ports.at(index) = clients_.at(index).connect(http_port_);
        clients_.at(index).send(upstream(fx::desktop));
    }

    void close_client(unsigned index) {
        auto &client = clients_.at(index);
        (void)::shutdown(client.get(), SHUT_WR);
        std::array<char, 8192> response{};
        (void)client.read(response, true);
        wire_clean &= client.finish_wire();
        client.reset();
    }

    template <class Predicate> bool wait(Predicate predicate) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, 7s, [&] { return predicate() || failed_; }) && !failed_;
    }

    void stop() noexcept {
        if (!framework_.joinable())
            return;
        issue_stop();
        if (!wait([&] { return returned_ && drained_; }))
            fx::terminal_fixture();
        framework_.join();
        for (auto &peer : peers_)
            peer.reset();
        const auto finished = foundation_->finish();
        if (fail_wipe_) {
            const auto *error = std::get_if<bh::Error>(&finished);
            quarantined = error && *error == bh::Error::wipe_failed;
            (void)binding_.release();
            (void)foundation_.release();
        } else if (!std::holds_alternative<bh::Done>(finished))
            fx::terminal_fixture();
        binding_.reset();
        foundation_.reset();
        for (auto &client : clients_)
            wire_clean &= client.finish_wire();
        logs_clean = logs_->clean();
    }

    // IO observations are read after wait(), while no further request is in flight.
    unsigned requests = 0, removals = 0, target_wipes_during_release = 0;
    unsigned queue_calls = 0;
    bool queue_posted = true, queued_after_release = true;
    bool quarantined = false, wire_clean = true, logs_clean = false;
    bool composed = false;
    unsigned registration_attempts = 0;
    Ending ending = Ending::clean;
    std::array<std::uint16_t, 2> client_ports{};
    std::vector<si::Handoff> received;

  private:
    template <class T, class Result> static T take(Result &result) {
        if (auto *value = std::get_if<T>(&result))
            return std::move(*value);
        throw std::runtime_error("FIXTURE: native control result");
    }

    template <class F> void update(F f) {
        {
            std::lock_guard lock(mutex_);
            f();
        }
        changed_.notify_all();
    }

    void issue_stop() noexcept { (void)foundation_->stop({clock_->ns.load() + 5'000'000'000ULL}); }

    static LiveFoundation &self(void *owner) { return *static_cast<LiveFoundation *>(owner); }

    static void connected(void *owner, bh::Peer peer) {
        auto &s = self(owner);
        auto slot = std::ranges::find_if(s.peers_, [](const auto &entry) { return !entry; });
        if (slot == s.peers_.end() || !std::holds_alternative<bh::Done>(peer.context(&*slot)) ||
            !std::holds_alternative<bh::Done>(s.foundation_->admission(peer, bh::Pause::admitted)))
            return s.update([&] { s.failed_ = true; });
        slot->emplace(std::move(peer));
    }

    static void request(void *owner, void *peer, bh::Request request) {
        auto &s = self(owner);
        if (s.ending == Ending::stop)
            std::thread([&s] { s.issue_stop(); }).join();
        if (s.ending == Ending::disconnect) {
            auto &handle = *static_cast<std::optional<bh::Peer> *>(peer);
            (void)s.foundation_->close(*handle);
        } else if (s.ending != Ending::stop) {
            auto reserved = request.reserve_reply({200, 0, false});
            if (auto *reply = std::get_if<bh::Reply>(&reserved)) {
                if (s.ending == Ending::cancel)
                    reply->cancel();
                else
                    (void)reply->commit();
            }
        }
        bool release_returned = false;
        host::release(
            request,
            [&s, &release_returned](bh::Request &owned_request) {
                s.releasing_ = true;
                std::optional<si::Handoff> handoff;
                if (s.binding_)
                    handoff = s.binding_->release(owned_request);
                else
                    owned_request.release_raw();
                s.releasing_ = false;
                release_returned = true;
                return handoff;
            },
            [&s, &release_returned](si::Handoff handoff) {
                ++s.queue_calls;
                s.queued_after_release &= release_returned;
                s.queue_posted &= QMetaObject::invokeMethod(
                    &s.owner_.lifetime,
                    [&s, handoff = std::move(handoff)]() mutable {
                        s.received.push_back(std::move(handoff));
                    },
                    Qt::QueuedConnection);
            });
        s.update([&] { ++s.requests; });
    }

    static bool observe_target(void *owner, eo::ErasureEvent event,
                               std::span<const std::byte>) noexcept {
        if (event.region != eo::Region::target || event.phase != eo::Phase::before_sodium)
            return true;
        auto &s = self(owner);
        if (s.releasing_)
            ++s.target_wipes_during_release;
        return !s.fail_wipe_;
    }

    static void ready(void *, void *) {}
    static void ended(void *, void *, bh::End) {}
    static void removed(void *owner, void *context) {
        auto &s = self(owner);
        static_cast<std::optional<bh::Peer> *>(context)->reset();
        s.update([&] { ++s.removals; });
    }

    static void drained(void *owner) {
        auto &s = self(owner);
        s.update([&] { s.drained_ = true; });
        drogon::app().quit();
    }

    QtOwner &owner_;
    bool fail_wipe_;
    fx::Deadline watchdog_;
    bool listeners_registered_for_refusal_probe_ = false;
    fx::OwnedScratch scratch_;
    std::shared_ptr<fx::Clock> clock_ = std::make_shared<fx::Clock>();
    std::array<bh::Route, 1> routes_{bh::Route{"GET", target, 4096, 4096, 4096}};
    std::unique_ptr<ws::Profile> native_;
    std::unique_ptr<si::Binding> binding_;
    std::unique_ptr<bh::Foundation> foundation_;
    std::array<std::optional<bh::Peer>, 2> peers_;
    std::array<fx::Socket, 2> clients_;
    std::thread framework_;
    fx::LogObservation *logs_ = nullptr;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::uint16_t http_port_ = 0;
    bool releasing_ = false, failed_ = false, returned_ = false, drained_ = false;
};
} // namespace session_host_test
