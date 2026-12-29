// SPDX-License-Identifier: GPL-3.0-or-later
#include "program.hpp"
#include "timer_ports.hpp"

#include <QTimer>
#include <utility>

namespace subathon::server::program {
Program::Program(ReferenceClockSampler &sampler, ReferenceEntropy &entropy,
                 detail::LiveScheduler &scheduler, FreshStore fresh)
    : sampler_(sampler), entropy_(entropy), scheduler_(scheduler), fresh_store_(std::move(fresh)),
      gate_(std::make_unique<ProviderGate>()) {}

Program::~Program() = default;

void Program::finish(Status status) {
    startup_.status = status;
    auto done = std::move(completion_);
    done(std::move(startup_));
}

// enter() can span a read, the Freeze commit and a resync. Only the clock's actual
// state establishes readiness. Yield to the owner loop while those works are pending.
// #1468: a running clock (a started head) opens the provider gate (EQ A); review_pending
// serves with the timer family unavailable (1468.2 Q4); every other latch stays unready.
void Program::await_entry() {
    using detail::LiveUnavailable;
    if (stopping_)
        return finish(Status::stopped);
    const auto reason = unavailable();
    if (reason == LiveUnavailable::entering) {
        QTimer::singleShot(1, &writer_, [this] { await_entry(); });
        return;
    }
    if (!reason)
        gate_->open();
    finish(!reason || reason == LiveUnavailable::not_started ||
                   reason == LiveUnavailable::review_pending
               ? Status::ready
               : Status::clock_unavailable);
}

std::optional<detail::LiveConfig> Program::live_config(const std::string &ref) const {
    const auto *file = configuration();
    if (!bound_ || !file || ref != file->configuration_ref)
        return {};
    return detail::LiveConfig{ref, file->timer.config};
}

// #1468 (EQ A): the provider gate (timer_ports.hpp). Defined with the program, which opens it.
void ProviderGate::enroll(Connect connect) {
    if (open_)
        return connect();
    waiting_.push_back(std::move(connect));
}
bool ProviderGate::is_open() const { return open_; }
void ProviderGate::open() {
    if (open_)
        return;
    open_ = true;
    for (auto &connect : std::exchange(waiting_, {}))
        connect();
}

const ServerFileConfiguration *Program::configuration() const {
    return saved_ ? saved_.get() : file_ ? &*file_ : nullptr;
}

void Program::publish(const SqliteWorkResult &work,
                      std::unique_ptr<const ServerFileConfiguration> next) noexcept {
    if (next && work.transaction == TransactionOutcome::committed)
        saved_ = std::move(next);
}

void Program::publish_backups(const SqliteWorkResult &work,
                              const std::optional<BackupSettings> &next) noexcept {
    if (next && work.transaction == TransactionOutcome::committed)
        backups_ = *next;
}

std::optional<detail::LiveUnavailable> Program::unavailable() const {
    if (!clock_)
        return detail::LiveUnavailable::stopped;
    return clock_->unavailable();
}

std::optional<std::int64_t> Program::sample_utc_ms() const {
    const auto result = sampler_.sample();
    if (const auto *sample = std::get_if<ReferenceClockSample>(&result))
        return sample->utc_ms;
    return std::nullopt;
}

std::variant<detail::LiveCut, detail::LiveUnavailable>
Program::project(const ApplicationStateSnapshot &head) {
    if (!clock_)
        return detail::LiveUnavailable::stopped;
    return clock_->project(head);
}

ProviderGate &Program::providers() { return *gate_; }

StorageError Program::enqueue(SqliteWriter::Work work, SqliteWriter::WorkCompletion completion) {
    if (stopping_)
        return StorageError::shutting_down;
    return writer_.enqueue_work(std::move(work), std::move(completion));
}

void Program::stop(std::function<void()> drained) {
    // Close admission before cancelling the wake, even if cancellation calls back into us.
    stopping_ = true;
    clock_.reset();
    // The writer delivers accepted completions and removes its connection before drained.
    const auto closed = [this, drained = std::move(drained)] {
        store_lock_.release();
        drained();
    };
    if (writer_.shutdown(closed) != StorageError::none)
        qFatal("Server writer shutdown was not admitted");
}

// #1467: the production entry (program.hpp). bind() calls `activate` before clock entry.
void Program::start(QStringList arguments, StorageLimits writer_limits, Activate activate,
                    std::function<void(Startup)> done, Restricted restricted) {
    if (started_ || stopping_)
        return done({});
    limits_ = writer_limits;
    activate_ = std::move(activate);
    restricted_ = std::move(restricted);
    start(std::move(arguments), std::move(done));
}
} // namespace subathon::server::program
