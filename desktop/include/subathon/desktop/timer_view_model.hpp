// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"
#include "subathon/desktop/timer_status_model.hpp"

namespace subathon::desktop {

// One protected operation at a time, completed on the owning event loop.
class TimerTransport {
  public:
    enum class Kind { Read, Start, ManualPause };
    using Completion = std::function<void(TransportResult)>;

    virtual ~TimerTransport() = default;
    virtual void request(Kind kind, const QByteArray &authorization, const QByteArray &body,
                         Completion completion) = 0;
    virtual void cancel() = 0;
};

class TimerViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool visible READ visible NOTIFY changed)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    Q_PROPERTY(QString phaseId READ phaseId NOTIFY changed)
    Q_PROPERTY(QStringList reasonIds READ reasonIds NOTIFY changed)
    Q_PROPERTY(QString countdownText READ countdownText NOTIFY changed)
    Q_PROPERTY(QString readErrorId READ readErrorId NOTIFY changed)
    Q_PROPERTY(QString commandMessageId READ commandMessageId NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool canStart READ canStart NOTIFY changed)
    Q_PROPERTY(bool canPause READ canPause NOTIFY changed)
    Q_PROPERTY(bool canResume READ canResume NOTIFY changed)
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY changed)

  public:
    TimerViewModel(ConnectionModel &connection, LoginModel &login, TimerTransport &transport,
                   Clock &wake, TimerStatusModel::Clock now, QObject *parent = nullptr);

    ~TimerViewModel() override;

    TimerStatusView view() const;
    bool visible() const;
    QString statusId() const;
    QString phaseId() const;
    QStringList reasonIds() const;
    QString countdownText() const;
    // Main as its share of this maximum, in degrees of the dial's 270; -1 while either is unknown.
    Q_INVOKABLE int sweepOf(const QString &maximumMs) const;
    QString readErrorId() const;
    QString commandMessageId() const;
    bool busy() const;
    bool canStart() const;
    bool canPause() const;
    bool canResume() const;
    bool canRetry() const;

    Q_INVOKABLE void start();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void retry();

  signals:
    void changed();

  private:
    using Kind = TimerTransport::Kind;
    enum class Intent { Start, Pause, Resume };
    struct Attempt {
        Intent intent;
        QByteArray body;
    };

    void sessionChanged();
    void cancel();
    void update();
    void dispatch(Kind kind);
    void complete(Kind kind, const TransportResult &result);
    void acceptRead(const HttpReply &reply);
    bool fresh() const;
    std::optional<Intent> availableIntent() const;
    void submit(Intent intent);

    ConnectionModel &connection_;
    LoginModel &login_;
    TimerTransport &transport_;
    Clock &wake_;
    TimerStatusModel::Clock now_;
    mutable TimerStatusModel projector_;
    std::optional<qint64> observationUtcMs_;
    QStringList reasons_;
    std::optional<TimerDuration> lastGood_;
    TimerDuration nextPoll_{0};
    bool visible_ = false;
    bool connected_ = false;
    bool needsRead_ = false;
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last request was sent with
    std::optional<Kind> pending_;
    std::optional<Attempt> attempt_;
    QString readError_;
    QString commandMessage_;
};

} // namespace subathon::desktop
