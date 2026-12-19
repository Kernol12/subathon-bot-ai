// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/connection_model.hpp"

#include <QStringList>

namespace subathon::desktop {

// Initial-owner setup (http-api-owner-setup-v1), offered next to login while the server
// advertises api.owner-setup.v1. The client never asks whether an owner exists (§4); every
// refusal is one 503 with one label. Memory only: the setup code and password are wiped
// after the request, and the recovery codes once acknowledgeCodes() confirms they were
// shown or the connection leaves Connected. Nothing is retried automatically.
class OwnerSetupModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(State state READ state NOTIFY changed)
    Q_PROPERTY(bool canSetUp READ canSetUp NOTIFY changed)
    Q_PROPERTY(QString labelId READ labelId NOTIFY changed)
    Q_PROPERTY(QStringList recoveryCodes READ recoveryCodes NOTIFY changed)

  public:
    // Completed: 200 with 8 valid codes. Unavailable: any 503. Failed: any other reply.
    // NoAnswer: no reply; the code may already be used (§4, lost answer).
    enum class State { Idle, Completed, Unavailable, Failed, NoAnswer };
    Q_ENUM(State)

    OwnerSetupModel(ConnectionModel &connection, NegotiateTransport &transport,
                    QObject *parent = nullptr);
    ~OwnerSetupModel() override;

    State state() const;
    bool canSetUp() const;
    QString labelId() const;
    QStringList recoveryCodes() const;

    // Sends one POST /api/v1/owner-setup when canSetUp; otherwise sends nothing.
    Q_INVOKABLE void submit(QString setupCode, const QString &username, QString password);
    // The codes were shown: wipe them. They are never shown again.
    Q_INVOKABLE void acknowledgeCodes();

  signals:
    void changed();

  private:
    void wipeCodes();

    ConnectionModel &connection_;
    NegotiateTransport &transport_;
    QStringList codes_;
    State state_ = State::Idle;
    bool busy_ = false;
};

} // namespace subathon::desktop
