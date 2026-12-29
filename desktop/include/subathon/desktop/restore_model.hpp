// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

#include <QTimeZone>
#include <QVariantMap>
#include <memory>

namespace subathon::desktop {

// Reads a restored copy that waits for its owner, and continues it. One request at a time; the
// names are this port's own.
class RestoreTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~RestoreTransport() = default;
    virtual void readRestore(const QByteArray &authorization, Completion completion) = 0;
    virtual void continueRestore(const QByteArray &authorization, const QByteArray &body,
                                 Completion completion) = 0;
    virtual void cancelRestore() = 0;
};

// The review of a restored event (http-api-restore-v1): the saved clock as the server says it, and
// Continue, once for each question that was confirmed after a read. Nothing is sent before enter().
// Detach before replacing a borrowed session or port.
class RestoreModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY changed)
    // Why there are no facts, or that the server has confirmed the Continue. All IDs are of the
    // catalog.
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    // Beside that: the copy had changed, or it is not known what became of the last Continue.
    Q_PROPERTY(QString noticeId READ noticeId NOTIFY changed)
    // The texts "restored" and, of an event that had started, "main", "grace", "saved" and "end",
    // which is empty without a fixed one; also "lifecycle" and "phase" as the server names them,
    // the IDs "reasons", and "waiting" (for the confirmation of the end) and "reached".
    Q_PROPERTY(QVariantMap facts READ facts NOTIFY changed)
    Q_PROPERTY(bool canAsk READ canAsk NOTIFY changed)
    Q_PROPERTY(bool asking READ asking NOTIFY changed)
    Q_PROPERTY(bool canCheck READ canCheck NOTIFY changed)

  public:
    // The zone in which moments are shown.
    explicit RestoreModel(std::function<QTimeZone()> zone);
    ~RestoreModel() override;
    void bind(ConnectionModel &connection, LoginModel &login, RestoreTransport &transport);
    void detach();
    bool offered() const;
    QString statusId() const;
    QString noticeId() const;
    QVariantMap facts() const;
    bool canAsk() const;
    bool asking() const;
    bool canCheck() const;

    Q_INVOKABLE void enter();   // reads once
    Q_INVOKABLE void ask();     // whether to continue, which sends nothing
    Q_INVOKABLE void dismiss(); // takes the question back
    Q_INVOKABLE void confirm(); // continues from what was read
    Q_INVOKABLE void check();   // asks the server again what it offers, and then reads once

  signals:
    void changed();
};

} // namespace subathon::desktop
