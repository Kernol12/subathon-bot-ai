// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

namespace subathon::desktop {

// One operation at a time, completed on the owning event loop. The names are this port's own,
// so that one object can serve it beside the other ports.
struct ElementsSetupTransport {
    using Completion = std::function<void(TransportResult)>;
    virtual ~ElementsSetupTransport() = default;
    // Reads the state, or stores a token when there is a `body`.
    virtual void requestElements(const QByteArray &authorization, const QByteArray &body,
                                 Completion completion) = 0;
    virtual void cancelElements() = 0;
};

// The StreamElements token (http-api-streamelements-setup-v1). It reads the server's state every
// second and sends a token only when the owner saves one, never a second time by itself. After an
// answer that proves nothing it keeps the revision that was sent, never the token, and every later
// read judges it.
class ElementsSetupModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY changed)
    // The state in words, or why there is none; empty until the first answer.
    Q_PROPERTY(QString stateId READ stateId NOTIFY changed)
    // What became of the last action, in the order to show it.
    Q_PROPERTY(QStringList messageIds READ messageIds NOTIFY changed)
    // In the present state a token can be entered.
    Q_PROPERTY(bool enterable READ enterable NOTIFY changed)
    // The same, and nothing is on its way.
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    // The form is open. It closes by itself when the state it was opened for is gone.
    Q_PROPERTY(bool open READ open NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    ElementsSetupModel(Clock &wake, std::function<Time()> now);
    ~ElementsSetupModel() override;
    void bind(ConnectionModel &connection, LoginModel &login, ElementsSetupTransport &transport);
    void detach();
    bool offered() const { return offered_; }
    QString stateId() const;
    QStringList messageIds() const;
    bool enterable() const;
    bool ready() const { return enterable() && !busy_; }
    bool open() const { return open_; }

    // Opens the form, or says that the sign-in is too old for it.
    Q_INVOKABLE void enter();
    // Cancel, and leaving the page: closes the form and drops what is settled.
    Q_INVOKABLE void dismiss();
    // Sends the token of the open form once, or says that it cannot be used.
    Q_INVOKABLE void save(QString token);

  signals:
    void changed();

  private:
    bool offered_ = false;
    bool busy_ = false;
    bool open_ = false;
};

} // namespace subathon::desktop
