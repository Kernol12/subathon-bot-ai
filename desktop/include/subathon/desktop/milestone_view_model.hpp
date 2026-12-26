// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

#include <QVariantMap>

namespace subathon::desktop {

class MilestoneTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~MilestoneTransport() = default;
    virtual void readProgress(const QByteArray &authorization, Completion completion) = 0;
    virtual void cancelProgress() = 0;
};

struct MilestoneFill {
    quint64 numerator;
    quint64 denominator;
    int fillMillionths;
    QString percent;
    bool operator==(const MilestoneFill &) const = default;
};

struct MilestoneDisplay {
    QString positionId;
    QString score;
    QString count;
    QString previous;
    QString next;
    QString remaining;
    QString deficit;
    std::optional<MilestoneFill> fill;
    QStringList targets{}; // every one, ascending
    int reached = 0;       // so many from the start, as the server counts them
    bool operator==(const MilestoneDisplay &) const = default;
};

// Stable shell object. Detach before replacing any borrowed session or read port.
class MilestoneViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool visible READ visible NOTIFY changed)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    Q_PROPERTY(QVariantMap display READ display NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    MilestoneViewModel(Clock &wake, std::function<Time()> now);
    ~MilestoneViewModel() override;
    void bind(ConnectionModel &connection, LoginModel &login, MilestoneTransport &transport);
    void detach();
    bool visible() const { return visible_; }
    QString statusId() const;
    std::optional<MilestoneDisplay> view() const;
    QVariantMap display() const;

  signals:
    void changed();

  private:
    void cancel();
    void sessionChanged();
    void update();
    void complete(const TransportResult &result);

    Clock &wake_;
    std::function<Time()> now_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    MilestoneTransport *transport_ = nullptr;
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last request was sent with
    bool visible_ = false;
    bool connected_ = false;
    bool pending_ = false;
    Time nextPoll_{0};
    Time expires_{0};
    QString status_;
    std::optional<MilestoneDisplay> sample_;
};

} // namespace subathon::desktop
