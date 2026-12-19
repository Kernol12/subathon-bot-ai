// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/http_transport.hpp"

#include <QNetworkAccessManager>

namespace subathon::desktop {

QtHttpTransport::QtHttpTransport(const QUrl &origin, std::chrono::milliseconds timeout)
    : origin_(origin), timeout_(timeout) {}

QtHttpTransport::~QtHttpTransport() = default;

TransportResult QtHttpTransport::post(const QString &, const QByteArray &) {
    return TransportFailure{};
}

TransportResult QtHttpTransport::send(const QByteArray &, const QString &,
                                      const QList<std::pair<QByteArray, QByteArray>> &,
                                      const QByteArray &) {
    return TransportFailure{};
}

} // namespace subathon::desktop
