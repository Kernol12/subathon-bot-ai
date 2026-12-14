// SPDX-License-Identifier: GPL-3.0-or-later
#include <betterplace/public_polling.hpp>

// Callable placeholders for the Careful tests commit. No adapter implementation.
namespace subathon::betterplace {
Dispatch next_public_poll(PublicPollState &, std::optional<Elapsed>) {
    return DispatchRefusal::selection_unavailable;
}

PollResult complete_public_poll(PublicPollState &, PublicHttpResult) {
    return PollFailure::selection_unavailable;
}

server::ConnectorReport PublicPollState::report() const { return {}; }
} // namespace subathon::betterplace
