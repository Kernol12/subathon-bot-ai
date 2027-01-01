// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/review_model.hpp"

namespace subathon::desktop {

// The exchange rates of the server (http-api-rates-v1), which the page only reads so far: on entry,
// by hand, and once after a connection that was lost and came back with the same session. They are
// forgotten when the page is left, the connection is lost or the session ends or is renewed. Detach
// before replacing a borrowed session or port.
class RatesModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed) // why there are no rows, or empty
    // Lines as in ReviewModel. One with a text and a word has both: a value and what it means.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(bool canCheck READ canCheck NOTIFY changed)

  public:
    explicit RatesModel(std::function<QTimeZone()> zone) : zone_(std::move(zone)) {}
    ~RatesModel() override { clear(); }
    void bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport);
    void detach();
    bool offered() const { return offered_; }
    QString statusId() const { return status_; }
    QVariantList rows() const { return rows_; }
    bool canCheck() const { return open_ && connected_ && !waiting_; }
    Q_INVOKABLE void enter();
    Q_INVOKABLE void leave();
    Q_INVOKABLE void check(); // reads them again

  signals:
    void changed();
    void offeredChanged();

  private:
    void sessionChanged();
    void clear();
    void request();
    void complete(const TransportResult &result);
    QString take(const HttpReply &reply);

    std::function<QTimeZone()> zone_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    ReviewTransport *transport_ = nullptr;
    std::unique_ptr<QObject> links_; // all connections end with it
    quint64 generation_ = 0, session_ = 0;
    bool offered_ = false, connected_ = false, open_ = false, waiting_ = false;
    bool returned_ = false; // read again by itself after a loss, and not answered since
    QString status_;
    QVariantList rows_;
};

} // namespace subathon::desktop
