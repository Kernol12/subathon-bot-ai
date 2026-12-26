// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"

#include <QLocale>
#include <QTimeZone>
#include <QVariantMap>

namespace subathon::desktop {

class TimeSetupTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~TimeSetupTransport() = default;
    virtual void readTime(const QByteArray &authorization, Completion completion) = 0;
    virtual void saveTime(const QByteArray &authorization, const QByteArray &body,
                          Completion completion) = 0;
    virtual void cancelTime() = 0;
};

// The time settings of the first Start (http-api-setup-time-v1), read once a second. The server
// alone says whether they are fixed. Detach before replacing a borrowed session or read port.
class TimeSetupModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY changed)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    // The settings as texts, all of one read. Empty while statusId says why there are none.
    Q_PROPERTY(QVariantMap display READ display NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    // `zone` is asked on every good read; the hard end is shown in it.
    TimeSetupModel(Clock &wake, std::function<Time()> now, std::function<QTimeZone()> zone);
    ~TimeSetupModel() override;
    void setLanguageModel(LanguageModel &language);
    void bind(ConnectionModel &connection, LoginModel &login, TimeSetupTransport &transport);
    void detach();
    bool offered() const { return offered_; }
    QString statusId() const;
    QVariantMap display() const;
    // The page was entered: forgets what is known and reads anew.
    Q_INVOKABLE void enter();

    // #1763: not there yet.
    bool editing() const { return false; }
    bool saving() const { return false; }
    bool compared() const { return false; }
    bool matching() const { return false; }
    bool canSave() const { return false; }
    QString initial() const { return {}; }
    QString maximum() const { return {}; }
    QStringList messageIds() const { return {}; }
    QString errorField() const { return {}; }
    QString errorId() const { return {}; }
    void edit() {}
    void change(const QString &, const QString &) {}
    void save() {}
    void discard() {}

  signals:
    void changed();

  private:
    QString decode(const HttpReply &reply);
    bool addEnd(QVariantMap &facts, qint64 utc);
    // Forgets the settings and says why there are none.
    void forget(const QString &status);
    void cancel();
    void sessionChanged();
    void update();
    void complete(const TransportResult &result);

    Clock &wake_;
    std::function<Time()> now_;
    std::function<QTimeZone()> zone_;
    QLocale locale_{QLocale::English};
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    TimeSetupTransport *transport_ = nullptr;
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last request was sent with
    bool offered_ = false, connected_ = false, pending_ = false;
    Time nextPoll_{0}, expires_{0};
    QString status_;
    QVariantMap facts_; // what display() says, but for the words of the hard end
    QDate end_;
};

} // namespace subathon::desktop
