// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/connection_state.hpp"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>
#include <utility>
#include <variant>

namespace subathon::desktop {

// One complete HTTP response as the transport received it. Header names keep their wire case.
struct HttpReply {
    int status = 0;
    QList<std::pair<QByteArray, QByteArray>> headers;
    QByteArray body;
};

// No response: connection refused or lost, or the request timed out.
struct TransportFailure {};

using TransportResult = std::variant<HttpReply, TransportFailure>;

// POSTs one JSON body to an api.v1 path. DESKTOP-001A provides fake transports only; the live
// QtNetwork transport, session headers and login belong to later tasks.
class NegotiateTransport {
  public:
    virtual ~NegotiateTransport() = default;
    virtual TransportResult post(const QString &path, const QByteArray &body) = 0;
};

// Result of one negotiation. `capabilities` lists only capabilities this client understands
// (unknown response identifiers are ignored, wire §5); it is empty unless Connected.
// `failureCode` is the closed CommonFailure code of a recognized failure reply, else empty.
struct NegotiateOutcome {
    ConnectionState state = ConnectionState::Offline;
    std::optional<IncompatibleReason> reason;
    QStringList capabilities;
    QString failureCode;
};

// Negotiates api.v1 (http-api-v1 §3) with one POST to /api/v1/negotiate offering exactly
// ["api.v1"] and the given required capabilities. Classification fails closed: only a valid
// negotiated 200 is Connected; 503/unavailable and transport failure are Offline; every other
// status or body is Incompatible. It never retries; ConnectionModel owns retries.
class NegotiateClient {
  public:
    NegotiateClient(NegotiateTransport &transport, QStringList requiredCapabilities);

    NegotiateOutcome negotiate();

  private:
    NegotiateTransport &transport_;
    QStringList requiredCapabilities_;
};

} // namespace subathon::desktop
