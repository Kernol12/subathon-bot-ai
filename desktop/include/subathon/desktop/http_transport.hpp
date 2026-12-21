// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/negotiate_client.hpp"

#include "subathon/desktop/timer_view_model.hpp"

#include <QPointer>
#include <QUrl>

#include <chrono>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace subathon::desktop {

// One configured origin. A synchronous request may run a nested event loop.
class QtHttpTransport final : public NegotiateTransport, public TimerTransport {
  public:
    static constexpr auto kRequestTimeout = std::chrono::seconds(10);

    static bool acceptsOrigin(const QUrl &origin);
    explicit QtHttpTransport(const QUrl &origin,
                             std::chrono::milliseconds timeout = kRequestTimeout);
    ~QtHttpTransport() override;

    void request(Kind kind, const QByteArray &authorization, const QByteArray &body,
                 Completion completion) override;
    void cancel() override;

    // Adds X-Subathon-CSRF: 1 for /api/v1/owner-setup only; never an Origin.
    TransportResult post(const QString &path, const QByteArray &body) override;
    TransportResult send(const QByteArray &method, const QString &path,
                         const QList<std::pair<QByteArray, QByteArray>> &headers,
                         const QByteArray &body);

  private:
    QNetworkReply *begin(const QByteArray &method, const QString &path,
                         const QList<std::pair<QByteArray, QByteArray>> &headers,
                         const QByteArray &body);
    QPointer<QNetworkReply> timerReply_;
    QUrl origin_;
    std::chrono::milliseconds timeout_;
    std::unique_ptr<QNetworkAccessManager> network_;
    QPointer<QNetworkReply> active_;
};

} // namespace subathon::desktop
