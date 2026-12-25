// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"

#include <QLocale>
#include <QVariantMap>
#include <memory>

namespace subathon::desktop {
namespace guided {
struct Status;
struct Trial;
} // namespace guided

struct GuidedSetupTransport {
    using Completion = std::function<void(TransportResult)>;
    virtual ~GuidedSetupTransport() = default;
    virtual void readSetup(const QByteArray &authorization, Completion completion) = 0;
    virtual void runTrial(const QByteArray &authorization, const QString &bits,
                          Completion completion) = 0;
    virtual void cancelSetup() = 0;
    virtual void cancelTrial() = 0;
};

class GuidedSetupModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap status READ status NOTIFY changed)
    Q_PROPERTY(QVariantMap result READ result NOTIFY changed)
    Q_PROPERTY(QStringList blockerIds READ blockerIds NOTIFY changed)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    Q_PROPERTY(QString trialId READ trialId NOTIFY changed)
    Q_PROPERTY(bool offered READ offered NOTIFY changed)
    Q_PROPERTY(bool pending READ pending NOTIFY changed)
    Q_PROPERTY(bool expanded READ expanded NOTIFY changed)
    Q_PROPERTY(QString bits READ bits NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    GuidedSetupModel(Clock &wake, std::function<Time()> now);
    ~GuidedSetupModel() override;
    void setLanguageModel(LanguageModel &language);
    void bind(ConnectionModel &connection, LoginModel &login, GuidedSetupTransport &transport);
    void detach();
    QVariantMap status() const;
    QVariantMap result() const;
    QStringList blockerIds() const;
    QString statusId() const;
    QString trialId() const;
    bool offered() const { return offered_; }
    bool pending() const { return running_; }
    bool expanded() const { return expanded_; }
    QString bits() const { return bits_; }
    Q_INVOKABLE void edit(const QString &bits);
    Q_INVOKABLE void submit();
    Q_INVOKABLE void toggle();

  signals:
    void changed();

  private:
    void sessionChanged();
    void clear();
    void poll();
    void complete(bool trial, const TransportResult &result);
    bool expired() const;
    void answer();

    Clock &wake_;
    std::function<Time()> now_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    GuidedSetupTransport *transport_ = nullptr;
    QMetaObject::Connection languageConnection_;
    QLocale locale_{"en"};
    quint64 readGeneration_ = 0, trialGeneration_ = 0;
    quint64 readSession_ = 0, trialSession_ = 0; // those the last requests were sent with
    bool active_ = false, offered_ = false, reading_ = false, running_ = false;
    bool answered_ = false, expanded_ = false, chosen_ = false;
    Time next_{}, expires_{};
    QString statusId_, trialId_, bits_;
    std::unique_ptr<guided::Status> status_;
    std::unique_ptr<guided::Trial> trial_;
};

} // namespace subathon::desktop
