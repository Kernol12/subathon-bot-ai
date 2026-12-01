// SPDX-License-Identifier: GPL-3.0-or-later
// API-040 (#1020) ordered-peer fixture. It reuses the host suite's actual store,
// elapsed source, log and fake IO owner, and adds a scripted dispatcher and a fake
// native side. Expected values come from api-host-lifecycle-v1-corrections*.md.
#pragma once
#include "../support/api_host_fixture.hpp"
#include <map>

namespace api040 {
using namespace api_host_fixture;
using K = hooks::EventKind;
using Kind = host::OrderedStep::Kind;
inline std::string text(std::span<const std::byte> b) {
    return {reinterpret_cast<const char *>(b.data()), b.size()};
}
// The protocol layer's ordered Close for cause missed, supplied at host start (§1.8).
inline const host::CloseFrame miss_close{4500, "miss"};

// One item the native side admitted, in admission order.
struct Item {
    host::OutputKind kind;
    std::string correlation, bytes;
    bool operator==(const Item &) const = default;
};
// #1023 seams N-b and N-d as preconditions (corrections-2 §1.14, §1.18): the step
// copies into native output or refuses and never writes. Pending output is bounded
// by bytes (native profile §4 l.149: 1048590), never by one pending message.
// Two simplifications, enough for PR1 and left to PR3: it counts payload bytes
// only, not frame-header wire bytes, and pending output never drains.
struct FakeNative final : host::NativeAdmission {
    std::vector<Item> items;
    std::vector<std::string> attempts; // every step's payload, refused ones included
    std::uint64_t pending = 0, bound = 1048590;
    unsigned refuse_next = 0; // the next n steps refuse
    FakeNative() {
        items.reserve(64);
        attempts.reserve(64);
    }
    bool admit(host::OutputKind k, std::span<const std::byte> c,
               std::span<const std::byte> b) noexcept override {
        attempts.push_back(text(b));
        if (refuse_next) {
            --refuse_next;
            return false;
        }
        if (b.size() > bound - pending)
            return false;
        pending += b.size();
        items.push_back({k, text(c), text(b)});
        return true;
    }
};
// Scripted dispatcher state. The first correlation byte selects a script; by
// default a command forwards one committing installation read and replies with
// its correlation. Every entry records its correlation and ConnectionRef.
struct Script {
    std::vector<std::string> entered;
    std::vector<bool> has_ref;
    std::map<char, std::function<void(host::CommandHandle &)>> on;
    std::optional<host::CommandHandle> active;
    std::optional<host::ConnectionRef> ref;
    std::atomic<unsigned> closed{0}, woke{0}; // callbacks may race the test's reads
    // Wake commands (§1.7) and close notices (§1.3) call these when set.
    std::function<void(host::CommandHandle &, host::ConnectionRef &)> on_wake;
    std::function<void()> on_closed;
    CallbackFailure failures;
};
class ScriptDispatcher final : public host::CommandDispatcher {
  public:
    explicit ScriptDispatcher(std::shared_ptr<Script> s) : s_(std::move(s)) {}
    host::OwnedReply diagnostic(host::CommandView) override { return reply("diag"); }
    void execute(host::CommandHandle h, host::CommandView v) override {
        auto &s = *s_;
        const auto id = text(v.correlation);
        s.entered.push_back(id);
        auto ref = h.connection();
        s.has_ref.push_back(ref.has_value());
        if (ref)
            s.ref = std::move(ref);
        s.active.emplace(std::move(h));
        s.failures.call([&] {
            if (const auto f = s.on.find(id.at(0)); f != s.on.end())
                return f->second(*s.active);
            admitted(s.active->forward([](auto c) { return read_installation(c); },
                                       [&s, id](auto result) {
                                           s.failures.call([&] {
                                               require(result.transaction ==
                                                           TransactionOutcome::committed,
                                                       "Default unit commits");
                                               success(s.active->finish(reply(id)), "Reply");
                                           });
                                       }));
        });
    }
    void connection_closed(host::ConnectionRef) override {
        ++s_->closed;
        if (s_->on_closed)
            s_->on_closed();
    }
    void wake(host::CommandHandle h, host::ConnectionRef ref) override {
        ++s_->woke;
        s_->failures.call([&] {
            if (s_->on_wake)
                s_->on_wake(h, ref);
        });
    }

  private:
    std::shared_ptr<Script> s_;
};
// The suite's Rig with the scripted dispatcher and the startup ordered Close. The
// test thread is the Qt owner: while it waits in transport->on_io, no Qt turn runs.
struct ORig : Rig {
    std::shared_ptr<Script> script = std::make_shared<Script>();
    FakeNative native;
    // The OrderedWake context. The host's observer hook co-owns it, so it outlives every
    // wake the host can post, including at stop in ~Rig after ORig's members are gone.
    std::shared_ptr<std::atomic<unsigned>> wake_count = std::make_shared<std::atomic<unsigned>>(0);
    std::atomic<unsigned> &wakes = *wake_count;
    explicit ORig(std::function<void(host::Options &)> configure = {}, bool ordered_close = true) {
        host::Options o;
        o.store_path = store.path.toStdString();
        o.writer_limits = account_sessions_fixture::limits();
        o.writer_limits.pending_batches = 128;
        if (ordered_close)
            o.ordered_close = miss_close;
        if (configure)
            configure(o);
        instance.reset(); // the base Rig's cold host, never started
        instance =
            hooks::HostAccess::create(std::move(o), std::make_unique<TransportOwner>(transport),
                                      std::make_unique<ScriptDispatcher>(script),
                                      {elapsed, [l = log, w = wake_count](const auto &e) {
                                           (void)w; // keeps the wake context alive
                                           l->add(e);
                                       }});
        script->on['R'] = [](host::CommandHandle &h) { success(h.finish(), "R ends, no reply"); };
    }
    host::OrderedWake wake_binding() {
        return {wake_count.get(),
                [](void *c) noexcept { ++*static_cast<std::atomic<unsigned> *>(c); }};
    }
    host::Result<host::Admitted> mark(const host::PeerLease &p) {
        return transport->on_io(
            [&] { return transport->ingress->mark_ordered(p, wake_binding()); });
    }
    // Submissions in one IO task, so all happen before any of them can enter.
    using Sub = std::pair<const host::PeerLease *, std::string_view>;
    std::vector<host::Result<host::Admitted>> try_each(std::vector<Sub> subs) {
        return transport->on_io([&] {
            std::vector<host::Result<host::Admitted>> out;
            for (const auto &[peer, id] : subs)
                out.push_back(transport->ingress->try_submit(
                    *peer, bytes(id), host::RouteId::installation, bytes("data")));
            return out;
        });
    }
    void submit_all(const host::PeerLease &p, std::initializer_list<std::string_view> ids) {
        std::vector<Sub> subs;
        for (auto id : ids)
            subs.emplace_back(&p, id);
        for (auto &result : try_each(std::move(subs)))
            success(std::move(result), "Admit command");
    }
    std::size_t done() const {
        return log->count(K::command_ended) + log->count(K::command_cancelled);
    }
    // Waits until n commands ended or were cancelled in total.
    void resolved(std::size_t n) {
        require(QTest::qWaitFor(
                    [&] {
                        script->failures.check();
                        return done() >= n;
                    },
                    wait_ms),
                "Commands resolved");
        transport->check();
    }
    // Runs R on p (no reply) and returns the ConnectionRef its handle yields.
    host::ConnectionRef ref_of(const host::PeerLease &p) {
        const auto n = done() + 1;
        success(submit(p, "R"), "Admit R");
        resolved(n);
        require(script->ref.has_value(), "Ordered command yields its ConnectionRef");
        return *script->ref;
    }
    // One IO fence section.
    host::OrderedStep step(const host::PeerLease &p) {
        return transport->on_io(
            [&] { return success(transport->ingress->ordered_step(p, native), "IO step"); });
    }
    // One IO turn: fence sections until one admits nothing.
    std::vector<host::OrderedStep> turn(const host::PeerLease &p) {
        return transport->on_io([&] {
            std::vector<host::OrderedStep> steps;
            do
                steps.push_back(
                    success(transport->ingress->ordered_step(p, native), "IO fence section"));
            while (steps.back().kind == Kind::admitted && steps.size() < 64);
            return steps;
        });
    }
};
// A refusal check that names the step that failed.
template <class T>
void failure(const host::Result<T> &result, host::Failure expected, const char *where) {
    require(std::holds_alternative<host::Failure>(result) &&
                std::get<host::Failure>(result) == expected,
            where);
}
// A payload whose retained capacity equals its size, so a host charging capacity
// charges exactly the payload bytes (the fixture checks this, not the host).
inline host::OwnedReply exact(std::string_view s) {
    auto r = reply(s);
    r.bytes.shrink_to_fit();
    require(r.bytes.capacity() == r.bytes.size(), "Payload capacity equals its size");
    return r;
}
// Waits until no association or response charge remains, then checks it stays so.
inline void require_released(Rig &r, const char *where) {
    const auto clear = [&] {
        const auto s = r.instance->inspect();
        return s.associations == 0 && s.response.capacity == 0 && s.response.copies == 0 &&
               s.response.metadata == 0;
    };
    require(QTest::qWaitFor(clear, wait_ms), where);
    QCoreApplication::processEvents();
    require(clear(), where);
}
inline void require_missed(const std::vector<host::OrderedStep> &steps, const char *where) {
    const auto &s = steps.back();
    require(s.kind == Kind::close && s.cause == host::LatchCause::missed && s.close &&
                s.close->code == miss_close.code && s.close->reason == miss_close.reason,
            where);
}
inline Item push_item(std::string bytes) { return {host::OutputKind::push, "", std::move(bytes)}; }
inline Item reply_item(std::string id) { return {host::OutputKind::reply, id, id}; }
} // namespace api040
