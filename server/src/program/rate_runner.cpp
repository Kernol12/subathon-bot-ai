// SPDX-License-Identifier: GPL-3.0-or-later
#include "rate_runner.hpp"

#include <QElapsedTimer>
#include <QThread>
#include <QUuid>
#include <algorithm>
#include <subathon/server/twitch_http_adapter.hpp>
#include <utility>

namespace subathon::server::program {
namespace rs = rate_sync;
namespace {
constexpr std::int64_t second = 1000;

bool same(const std::string &text, QByteArrayView word) {
    return QByteArrayView(text).compare(word, Qt::CaseInsensitive) == 0;
}

// The one GET, on the worker. The time since the handoff belongs to its deadline.
RateExchange fetch(twitch::HttpPort &port, const FrankfurterHttpRequest &request,
                   std::chrono::steady_clock::time_point handoff) {
    const auto spent =
        std::chrono::ceil<std::chrono::milliseconds>(std::chrono::steady_clock::now() - handoff);
    if (spent >= request.deadline)
        return twitch::TransportFailure::not_sent;
    return port.exchange({request.method,
                          request.url,
                          request.headers,
                          {},
                          request.deadline - spent,
                          std::min(request.max_wire_body_bytes, request.max_decoded_body_bytes),
                          request.max_header_bytes});
}

// The time from `now` to `end`, at most one look at the clocks. The whole one may not fit.
std::int64_t left(rs::Ms now, rs::Ms end) {
    const auto rest = rs::Number(end) - rs::Number(now);
    return end <= now ? 0 : std::int64_t(std::min(rest, rs::Number(RateRunner::observe_ms)));
}
// The same to the first time of `target` that a clock can reach. Without any time: at once.
std::int64_t until(const rs::Clock &target, const rs::Clock &now) {
    if (!target.utc && !target.tick)
        return 0;
    auto rest = RateRunner::observe_ms;
    if (target.utc && now.utc)
        rest = std::min(rest, left(*now.utc, *target.utc));
    if (target.tick && now.tick && target.tick->epoch == now.tick->epoch)
        rest = std::min(rest, left(now.tick->ms, target.tick->ms));
    return rest;
}
// Whether a clock came, went or began anew, or the two moved apart by more than a second.
bool changed(const rs::Clock &a, const rs::Clock &b) {
    if (a.utc.has_value() != b.utc.has_value() || a.tick.has_value() != b.tick.has_value())
        return true;
    if (!a.tick || a.tick->epoch != b.tick->epoch)
        return a.tick.has_value();
    if (!a.utc)
        return false;
    const auto apart = (rs::Number(*b.utc) - rs::Number(*a.utc)) -
                       (rs::Number(b.tick->ms) - rs::Number(a.tick->ms));
    return apart + second > 2 * second; // Unsigned, so that no difference overflows.
}
} // namespace

RatePorts production_rate_ports(const Program &program) {
    const auto unique = [] {
        return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    };
    QElapsedTimer elapsed;
    elapsed.start();
    return {[&program, elapsed, epoch = unique()] {
                return rs::Clock{program.sample_utc_ms(), rs::Tick{epoch, elapsed.elapsed()}};
            },
            [] {
                return std::make_unique<twitch::TwitchHttpAdapter>(
                    twitch::TwitchHttpAdapter::Frankfurter{});
            },
            unique};
}

rs::Completion rate_completion(RateExchange result, rs::Clock receipt) {
    if (const auto *failure = std::get_if<twitch::TransportFailure>(&result))
        return {*failure == twitch::TransportFailure::not_sent ? rs::Sent::no : rs::Sent::possibly,
                std::move(receipt), FrankfurterTransportFailure::transport};
    auto &reply = std::get<twitch::HttpResponse>(result);
    const auto size = reply.body.size();
    if (std::ranges::any_of(reply.headers, [](const auto &field) {
            return same(field.first, "Content-Encoding") && !same(field.second, "identity");
        }))
        reply.body.clear();
    return {rs::Sent::yes, std::move(receipt),
            FrankfurterHttpFrame{
                reply.status, std::move(reply.headers), std::move(reply.body), size, {}, {}}};
}

struct RateRunner::Impl {
    struct Answer {
        rs::Ticket ticket;
        rs::Completion done;
    };

    RateRunner &owner;
    QByteArray installation;
    SqliteWriter &writer;
    detail::LiveScheduler &alarm;
    RatePorts ports;

    std::unique_ptr<twitch::HttpPort> http; // Used by the worker only.
    QThread worker;
    QObject desk;                       // Lives on the worker and takes its jobs.
    std::optional<rs::Service> service; // From ready to the last settlement, and its right.
    std::optional<rs::Ticket> away;     // The request that the worker has.
    std::optional<Answer> kept;         // Until its save is known.

    std::optional<rs::Clock> target; // What the service armed last, until it arms again.
    bool fresh = false;              // Armed by the present step.
    rs::Clock seen;                  // The clocks that the service saw last, for its arm.
    std::int64_t pause = 0;          // Before a target that is reached already.
    unsigned failures = 0;           // Steps in a row that the store did not save.
    std::uint64_t turn = 0;          // Of the armed wake. An older one does nothing.

    bool old_fetch = false, old_basis = false; // The warnings that the log has already.

    bool uncertain = false; // The writer does not know what became of a change.
    bool halted = false;    // Until the server starts again.
    bool closed = false, draining = false;
    const Owner *by = nullptr; // Of the present call, which may do only this.
    rs::Action may{};
    bool saved = false, cut = false; // What the store made of it, see Change.
    std::function<void()> drained;   // Waits for the open exchange.

    Impl(RateRunner &runner, const std::string &of, SqliteWriter &store,
         detail::LiveScheduler &scheduler, RatePorts given)
        : owner(runner), installation(QByteArray::fromStdString(of)), writer(store),
          alarm(scheduler), ports(std::move(given)) {}
    ~Impl() {
        alarm.cancel();
        end();
    }

    rs::Ports service_ports() {
        const auto own = [of = installation](rs::Action action, const rs::Ref &actor,
                                             const QByteArray &asked) {
            return action == rs::Action::internal_sync && actor.empty() && asked == of;
        };
        rs::Ports p;
        p.run = [this](const SqliteWriter::Work &work) {
            auto result = writer.run_idle_owner_work(work);
            uncertain |= result.transaction == TransactionOutcome::outcome_unknown ||
                         result.error == WorkError::uncertain_outcome;
            const bool done = result.transaction == TransactionOutcome::committed;
            cut |= saved && !done;
            saved |= done;
            return result;
        };
        p.allowed = [this, own](rs::Action action, const rs::Ref &actor, const QByteArray &asked) {
            if (action == rs::Action::internal_sync)
                return own(action, actor, asked);
            return by && action == may && actor == by->account && asked == installation &&
                   by->allowed();
        };
        p.clock = [this] { return seen = ports.clock(); };
        p.work = ports.ref;
        p.send = [this](rs::Dispatch &&dispatch) { send(std::move(dispatch)); };
        p.publisher = rs::make_publisher(
            {installation,
             [own, of = installation] { return own(rs::Action::internal_sync, {}, of); },
             "frankfurter-ecb-eur-v1",
             [ref = ports.ref] {
                 auto revision = ref();
                 return rs::NewRefs{std::move(revision), ref()};
             }});
        p.arm = [this](const std::optional<rs::Clock> &at) { target = at, fresh = true; };
        return p;
    }

    void send(rs::Dispatch &&dispatch) {
        away = std::move(dispatch.ticket);
        const auto job = [this, request = std::move(dispatch.request),
                          handoff = std::chrono::steady_clock::now()] {
            QMetaObject::invokeMethod(
                &owner,
                [this, result = fetch(*http, request, handoff)]() mutable {
                    deliver(std::move(result));
                },
                Qt::QueuedConnection);
        };
        QMetaObject::invokeMethod(&desk, job, Qt::QueuedConnection);
    }
    // On the Qt thread again. Every later try to save the answer keeps this receipt.
    void deliver(RateExchange result) {
        kept = Answer{*std::exchange(away, {}), rate_completion(std::move(result), ports.clock())};
        if (closed)
            save_last();
        else if (!halted) {
            step();
            if (!kept)
                warn();
            schedule();
        }
        finish();
    }

    // One change of the service: the answer that waits, or what is due. The service asks for its
    // restore itself, first of all and after a request that it could not take back.
    void step() {
        fresh = false;
        bool looked = !kept;
        auto reply = kept ? service->settle(kept->ticket, kept->done) : service->wake();
        if (reply.cause == rs::Cause::not_restored)
            looked = false, reply = service->restore();
        const auto cause = reply.cause;
        const auto *damage = cause == rs::Cause::corrupt       ? "corrupt"
                             : cause == rs::Cause::unsupported ? "unsupported"
                             : cause == rs::Cause::limit       ? "limit"
                                                               : nullptr;
        halted = uncertain || cause == rs::Cause::unresolved || damage;
        if (halted && damage && !uncertain)
            qCritical("rates.refused (%s)", damage);
        else if (halted)
            qCritical("rates.restart_required");
        const bool again = cause == rs::Cause::unavailable || cause == rs::Cause::not_saved;
        failures = again ? failures + 1 : 0;
        if (!again)
            kept.reset();
        // A look that found nothing to do is not repeated at once.
        pause = !looked || reply.outcome == rs::Outcome::accepted ? 0 : fresh ? second : observe_ms;
    }
    // Arms the one wake: the next try after a failure, else the next target or look at the clocks.
    void schedule() {
        ++turn;
        if (closed || halted)
            return alarm.cancel();
        auto delay = target ? until(*target, ports.clock()) : observe_ms;
        if (failures)
            delay = std::min(observe_ms, second << std::min(failures - 1, 6U));
        else if (!delay)
            delay = pause;
        alarm.arm(delay, [this, own = turn] { wake(own); });
    }
    void wake(std::uint64_t own) {
        if (own != turn)
            return;
        const auto now = ports.clock();
        pause = 0;
        if (uncertain || failures || changed(seen, now) || (target && !until(*target, now)))
            step();
        warn();
        schedule();
    }
    // One line when the last fetch or the rates in force become old (#1577). A failed read or an
    // unknown age says nothing. The look is not one of the service: it changes no wake.
    void warn() {
        if (closed || halted || uncertain)
            return;
        const auto before = seen;
        const auto read = service->warnings();
        seen = before;
        const auto *now = std::get_if<rs::Warnings>(&read);
        if (!now)
            return;
        const auto tell = [](bool &old, rs::Warning warning, const char *line) {
            if (warning == rs::Warning::unknown)
                return;
            const bool due = warning == rs::Warning::due;
            if (due && !old)
                qWarning("%s", line);
            old = due;
        };
        tell(old_fetch, now->fetch, "rates.fetch_old");
        tell(old_basis, now->basis, "rates.basis_old");
    }

    // Whether the owner gets an answer.
    bool open() const { return service && !closed && !halted && !uncertain; }
    // One call of the service, with the owner's right for this action alone.
    auto as(const Owner &who, rs::Action action, const auto &call) {
        by = &who, may = action;
        saved = cut = false;
        auto result = call();
        by = nullptr;
        return result;
    }
    // A change that arms moves the wake at once. Any other one leaves it and its clocks alone.
    Change change(const Owner &who, rs::Action action, const auto &call) {
        if (!open())
            return {{rs::Outcome::rejected, rs::Cause::unavailable, {}, {}, false}};
        const auto before = seen;
        fresh = false;
        const auto reply = as(who, action, call);
        halted = uncertain;
        if (halted)
            qCritical("rates.restart_required");
        // What the store refused may be a reservation to give back. The next step restores it.
        const bool again =
            reply.cause == rs::Cause::unavailable || reply.cause == rs::Cause::not_saved;
        if (again)
            failures = std::max(failures, 1U);
        if (fresh || again || halted) {
            pause = 0;
            schedule();
        } else
            seen = before;
        return {reply, saved, cut};
    }

    // The one try during a stop. Without it the next start closes the request as interrupted.
    void save_last() {
        if (kept && !halted)
            step();
        kept.reset();
    }
    void finish() {
        if (away || !drained)
            return;
        end();
        std::exchange(drained, {})();
    }
    void end() {
        worker.quit();
        worker.wait();
        http.reset();
        service.reset();
    }
};

RateRunner::RateRunner(const std::string &installation, SqliteWriter &writer,
                       detail::LiveScheduler &alarm, RatePorts ports)
    : impl_(std::make_unique<Impl>(*this, installation, writer, alarm, std::move(ports))) {}
RateRunner::~RateRunner() = default;

void RateRunner::ready() {
    auto &i = *impl_;
    if (i.closed || i.service)
        return;
    i.http = i.ports.http();
    i.desk.moveToThread(&i.worker);
    i.worker.start();
    i.service.emplace(i.installation, i.service_ports());
    i.step();
    i.warn();
    i.schedule();
}

std::variant<rs::View, rs::Cause> RateRunner::view(const Owner &who) {
    auto &i = *impl_;
    if (!i.open())
        return rs::Cause::unavailable;
    const auto before = i.seen;
    auto read =
        i.as(who, rs::Action::view_usage_cache, [&] { return i.service->view(who.account); });
    i.seen = before;
    return read;
}
RateRunner::Change RateRunner::choose(const Owner &who, const std::string &key,
                                      std::uint64_t expected) {
    const auto utc = impl_->ports.clock().utc; // Of the change log. Without it nothing is chosen.
    const auto now = view(who);
    const auto *chosen = std::get_if<rs::View>(&now);
    if (!utc || (!chosen && std::get<rs::Cause>(now) != rs::Cause::not_chosen))
        return {{rs::Outcome::rejected, rs::Cause::unavailable, {}, {}, false}};
    const auto settings =
        chosen ? chosen->settings
               : rs::Settings{"Frankfurter/ECB", "EUR", std::chrono::year{2026} / 12 / 23};
    return impl_->change(who, rs::Action::configure_provider, [&] {
        return impl_->service->choose({who.account, who.account, key, expected}, settings,
                                      rs::make_settings_log(*utc));
    });
}
RateRunner::Change RateRunner::refresh(const Owner &who, const std::string &key,
                                       std::uint64_t expected) {
    return impl_->change(who, rs::Action::manual_sync, [&] {
        return impl_->service->request_newest({who.account, who.account, key, expected});
    });
}

void RateRunner::stop() {
    impl_->closed = true;
    impl_->schedule(); // Only cancels.
    impl_->save_last();
}

RateRunner::Drain RateRunner::drain(const std::unique_ptr<RateRunner> &runner, Drain next) {
    return [&runner, next = std::move(next)](std::function<void()> drained) {
        if (!runner)
            return next(std::move(drained));
        runner->stop();
        auto &i = *runner->impl_;
        if (std::exchange(i.draining, true))
            return; // The first request goes on, once.
        i.drained = [next, drained = std::move(drained)] { next(drained); };
        i.finish();
    };
}
} // namespace subathon::server::program
