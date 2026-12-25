// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/provider_status_model.hpp"

namespace subathon::desktop::test {

inline HttpReply providerCapabilities() {
    return negotiatedWith({"api.login.v1", "api.provider-status.v1"});
}

inline HttpReply providers(bool known = true) {
    return reply(200,
                 example(known ? "provider-status-known.json" : "provider-status-unknown.json"));
}

struct ProviderPeer : ProviderTransport {
    int reads = 0;
    bool valid = true;
    QByteArray bearer = timerAuthorization();
    Completion current;
    Completion stale;

    void readProviders(const QByteArray &authorization, Completion completion) override {
        ++reads;
        valid = valid && !current && authorization == bearer;
        current = std::move(completion);
    }
    void cancelProviders() override { stale = std::exchange(current, {}); }
    bool deliver(TransportResult result) {
        if (!valid || !current)
            return false;
        std::exchange(current, {})(std::move(result));
        return true;
    }
};

struct ProviderRig : TimerRig {
    FakeClock poll;
    ProviderPeer peer;
    ProviderStatusModel model{poll, [this] { return poll.now(); }};

    explicit ProviderRig(HttpReply caps = providerCapabilities()) : TimerRig(std::move(caps)) {
        model.bind(connection, login, peer);
    }

    bool first() {
        signIn();
        return peer.deliver(providers()) && !model.rows().isEmpty() && model.showSteps();
    }
    bool next(TransportResult result) {
        poll.advance(std::chrono::seconds(1));
        return peer.deliver(std::move(result));
    }

    QStringList values() const {
        QStringList result;
        for (const auto &row : model.rows()) {
            const auto fields = row.toMap();
            result << fields.value("value", fields.value("literal")).toString();
        }
        return result;
    }
};

} // namespace subathon::desktop::test
