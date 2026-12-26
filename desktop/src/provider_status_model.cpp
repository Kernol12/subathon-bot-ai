// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/provider_status_model.hpp"
#include "http_json.hpp"
#include "provider_status_json.hpp"

#include <QPointer>

namespace subathon::desktop {
using namespace std::chrono_literals;

ProviderStatusModel::ProviderStatusModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {}

ProviderStatusModel::~ProviderStatusModel() { cancel(); }

void ProviderStatusModel::bind(ConnectionModel &connection, LoginModel &login,
                               ProviderTransport &transport) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    connect(login_, &LoginModel::changed, this, &ProviderStatusModel::sessionChanged);
    sessionChanged();
}

void ProviderStatusModel::cancel() {
    ++generation_;
    wake_.cancel();
    if (std::exchange(pending_, false))
        transport_->cancelProviders();
}

void ProviderStatusModel::detach() {
    if (!login_)
        return;
    disconnect(login_, nullptr, this, nullptr);
    cancel();
    login_ = nullptr;
    connection_ = nullptr;
    transport_ = nullptr;
    active_ = steps_ = false;
    rows_.clear();
    status_.clear();
    emit changed();
}

void ProviderStatusModel::sessionChanged() {
    const bool signedIn = login_->state() == LoginModel::State::SignedIn;
    const auto state = connection_->state();
    if (signedIn && connection_->hasCapability("api.provider-status.v1")) {
        if (active_)
            return;
        active_ = true;
        if (rows_.isEmpty() && !steps_)
            status_ = "provider.loading";
        next_ = now_();
    } else {
        cancel();
        active_ = false;
        // The guide asks the owner to stop the server. Keep its static text during
        // renegotiation, but never carry it into a different session or capability set.
        if (!signedIn ||
            (state != ConnectionState::Reconnecting && state != ConnectionState::Offline)) {
            steps_ = false;
            rows_.clear();
            status_ = signedIn && state == ConnectionState::Connected ? "provider.absent" : "";
        } else if (status_ == "provider.loading") {
            status_ = "provider.unavailable";
        }
        // Facts that stay until they expire no longer say that the channel is a different one.
        for (auto &value : rows_) {
            auto row = value.toMap();
            if (row.value("refusalId").toString() != "provider.refusal.channel_mismatch")
                continue;
            row.remove("refusalId");
            row.remove("reportedChannelId");
            value = row;
        }
    }
    update();
}

bool ProviderStatusModel::expired() const { return !rows_.isEmpty() && now_() >= expires_; }

QString ProviderStatusModel::statusId() const {
    return expired() ? QStringLiteral("provider.unavailable") : status_;
}

QVariantList ProviderStatusModel::rows() const { return expired() ? QVariantList{} : rows_; }

void ProviderStatusModel::update() {
    const auto now = now_();
    if (expired()) {
        rows_.clear();
        status_ = "provider.unavailable";
    }
    const bool send = active_ && !pending_ && now >= next_;
    if (send) {
        ++generation_;
        pending_ = true;
        next_ = now + 1s;
    }
    // Expiry must still fire while a read is outstanding or the connection is down.
    std::optional<Time> due;
    if (active_ && !pending_)
        due = next_;
    if (!rows_.isEmpty() && (!due || expires_ < *due))
        due = expires_;
    wake_.cancel();
    const auto generation = generation_;
    QPointer<ProviderStatusModel> self(this);
    if (due) {
        wake_.singleShot(*due - now, [self, generation] {
            if (self && self->generation_ == generation)
                self->update();
        });
    }
    emit changed();
    if (!send || !self || generation != generation_)
        return;
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    transport_->readProviders(authorization, [self, generation](TransportResult result) {
        if (self && self->generation_ == generation && self->pending_)
            self->complete(result);
    });
}

void ProviderStatusModel::complete(const TransportResult &result) {
    pending_ = false;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply)
        return connection_->transportLost();
    if (reply->status == 401 && login_->denied(session_))
        return;
    const auto received = now_();
    if (received >= next_)
        next_ = received + 1s;
    if (reply->status == 401) // for an earlier session: it tells nothing about the state
        return update();
    rows_ = providerRows(*reply);
    if (!rows_.isEmpty()) {
        expires_ = received + 3001ms;
        steps_ = true;
        status_.clear();
    } else if (reply->status == 403) {
        steps_ = false;
        status_ = "provider.denied";
    } else if (reply->status == 503 &&
               http_json::hasExactlyOne(*reply, "content-type", "application/json",
                                        Qt::CaseInsensitive) &&
               http_json::failureCode(*reply) == u"unavailable") {
        status_ = "provider.unavailable";
    } else {
        status_ = "provider.protocol";
    }
    update();
}

} // namespace subathon::desktop
