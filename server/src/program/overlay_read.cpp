// SPDX-License-Identifier: GPL-3.0-or-later
#include "milestone_read.hpp"
#include "overlay_transport.hpp"
#include "public_reply.hpp"
#include "timer_ports.hpp"
#ifdef SUBATHON_OVERLAY_READ_PROBE
#include "overlay_read.hpp"
#endif
#include <memory>
#include <utility>

namespace subathon::server::timer_lifecycle {
// The same encoder as the account GET.
api_negotiation::Reply state_reply(const StateRead &);
} // namespace subathon::server::timer_lifecycle

namespace subathon::server::program {
namespace {
namespace ot = overlay_transport;
using overlay::Answer;
using public_reply::failure;

class Read final : public std::enable_shared_from_this<Read> {
  public:
    Read(Program &program, SqliteReader &reader, overlay::Verifier &verifier, bool label,
         overlay::Presentation saved, ot::Current current, ot::Done done)
        : program_(program), reader_(reader), verifier_(verifier), label_(label), saved_(saved),
          current_(std::move(current)), done_(std::move(done)) {}

    // A check can finish inline. Its continuation owns the read before admission.
    void check() {
        if (!current_())
            return finish(failure(503, "unavailable"));
        overlay::Reply reply = [self = shared_from_this()](Answer answer) {
            self->checked(answer);
        };
#ifdef SUBATHON_OVERLAY_READ_PROBE
        auto &hook = testing::overlay_probe.check;
        if (hook && hook(saved_.projection, reply))
            return;
#endif
        verifier_.check(saved_.projection, saved_, std::move(reply));
    }

  private:
    void checked(Answer answer) {
        if (!current_() || answer == Answer::unavailable)
            return finish(failure(503, "unavailable"));
        if (answer != Answer::permit)
            return finish(failure(403, "not_authorized"));
        if (observation_)
            return finish(std::move(*observation_));

#ifdef SUBATHON_OVERLAY_READ_PROBE
        ++testing::overlay_probe.observations;
#endif
        if (saved_.projection == overlay::Projection::progress) {
            observation_ = program_.unavailable()
                               ? failure(503, "unavailable")
                               : milestone::observe(
                                     reader_, program_.configuration(), milestone::Stored{},
                                     label_ ? milestone::Body::label : milestone::Body::progress);
            return check();
        }
        TimerPorts::read_overlay(program_,
                                 [self = shared_from_this()](timer_lifecycle::StateRead read) {
                                     self->observation_ = timer_lifecycle::state_reply(read);
                                     self->check();
                                 });
#ifdef SUBATHON_OVERLAY_READ_PROBE
        if (!observation_ && testing::overlay_probe.timer_pending)
            testing::overlay_probe.timer_pending();
#endif
    }

    void finish(ot::Reply reply) {
        auto done = std::exchange(done_, {});
        if (!done)
            return;
        [[maybe_unused]] const bool delivered = done(std::move(reply));
#ifdef SUBATHON_OVERLAY_READ_PROBE
        if (delivered)
            ++testing::overlay_probe.answers;
#endif
    }

    Program &program_;
    SqliteReader &reader_;
    overlay::Verifier &verifier_;
    const bool label_;
    const overlay::Presentation saved_;
    ot::Current current_;
    ot::Done done_;
    std::optional<ot::Reply> observation_;
};
} // namespace

overlay_transport::Ports overlay_ports(Program &program, SqliteReader &reader,
                                       overlay::Verifier &verifier) {
    return {verifier, [&](const ot::Route &route, overlay::Presentation saved, ot::Current current,
                          ot::Done done) {
                std::make_shared<Read>(program, reader, verifier, route.label, saved,
                                       std::move(current), std::move(done))
                    ->check();
            }};
}
} // namespace subathon::server::program
