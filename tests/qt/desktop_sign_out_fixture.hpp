// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_timer_view_fixture.hpp"

namespace subathon::desktop::test {

// Holds each sign-out until the test answers it. Every name is its own (see the port).
struct SignOutPeer : SignOutTransport {
    int signOuts = 0, signOutsCancelled = 0; // cancelled: every call, also with nothing waiting
    QByteArray signOutBearer = timerAuthorization(); // of the next sign-out
    Completion signOutPending, signOutLate;  // late: cancelled exactly once

    void endSession(const QByteArray &authorization, Completion completion) override {
        // A wrong token or a second request beside the first spoils the count.
        signOuts += !signOutPending && authorization == signOutBearer ? 1 : 1000;
        signOutPending = std::move(completion);
    }
    void cancelEndSession() override {
        ++signOutsCancelled;
        signOutLate = std::exchange(signOutPending, {});
    }
    // Status 0 is a lost answer.
    static TransportResult signOutReply(int status) {
        return status ? TransportResult(reply(status, "{}")) : TransportFailure{};
    }
    bool answerSignOut(TransportResult result) {
        if (!signOutPending)
            return false;
        std::exchange(signOutPending, {})(std::move(result));
        return true;
    }
};

} // namespace subathon::desktop::test
