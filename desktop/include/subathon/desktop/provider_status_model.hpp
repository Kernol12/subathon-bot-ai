// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

#include <QVariantList>

namespace subathon::desktop {

struct ProviderTransport {
    using Completion = std::function<void(TransportResult)>;
    virtual ~ProviderTransport() = default;
    virtual void readProviders(const QByteArray &authorization, Completion completion) = 0;
    virtual void cancelProviders() = 0;
};

class ProviderStatusModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(bool showSteps READ showSteps NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    ProviderStatusModel(Clock &wake, std::function<Time()> now);
    ~ProviderStatusModel() override;
    void bind(ConnectionModel &connection, LoginModel &login, ProviderTransport &transport);
    void detach();
    QString statusId() const;
    QVariantList rows() const;
    bool showSteps() const { return steps_; }

  signals:
    void changed();

  private:
    void sessionChanged();
    void cancel();
    void update();
    void complete(const TransportResult &result);
    bool expired() const;

    Clock &wake_;
    std::function<Time()> now_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    ProviderTransport *transport_ = nullptr;
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last request was sent with
    bool active_ = false;
    bool pending_ = false;
    bool steps_ = false;
    Time next_{};
    Time expires_{};
    QString status_;
    QVariantList rows_;
};

} // namespace subathon::desktop
