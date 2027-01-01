// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/review_model.hpp"

namespace subathon::desktop {

// One page of the credited support (http-api-credited-support-v1). It is read on entry and by hand,
// never by itself, and forgotten when it is left, when the connection is lost and when the session
// ends or is renewed. Of a tip on it the refunds (http-api-support-refund-v1) can be read, one at a
// time and only when a person asks, and a loss or a denial forgets them too. Detach before
// replacing a borrowed session or port.
class CreditedModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed) // why there are no rows, or empty
    // The lines of each credit, as in ReviewModel. "values" has the named values of a word.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(bool canRefresh READ canRefresh NOTIFY changed)
    Q_PROPERTY(bool canNext READ canNext NOTIFY changed)
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY changed)
    Q_PROPERTY(QList<int> tips READ tips NOTIFY changed) // the rows whose refunds can be read
    Q_PROPERTY(int chosen READ chosen NOTIFY changed)    // the one whose refunds are open, or -1
    Q_PROPERTY(QString historyStatusId READ historyStatusId NOTIFY changed) // why no refund shows
    Q_PROPERTY(QVariantList report READ report NOTIFY changed) // one refund, as the lines of a row
    Q_PROPERTY(bool canEarlier READ canEarlier NOTIFY changed)

  public:
    explicit CreditedModel(std::function<QTimeZone()> zone) : zone_(std::move(zone)) {}
    ~CreditedModel() override { clear(); }
    void bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport);
    void detach();
    bool offered() const { return offered_; }
    QString statusId() const { return status_; }
    QVariantList rows() const { return rows_; }
    bool canRefresh() const { return open_ && connected_ && !waiting_; }
    bool canNext() const { return canRefresh() && chosen_ == -1 && !next_.isEmpty(); }
    bool canRetry() const { return canRefresh() && status_ == u"credit.unavailable"; }
    QList<int> tips() const {
        return refunds_ && canRefresh() && chosen_ == -1 ? tips_.keys() : QList<int>{};
    }
    int chosen() const { return chosen_; }
    QString historyStatusId() const { return historyStatus_; }
    QVariantList report() const { return report_; }
    bool canEarlier() const { return canRefresh() && position_ > 1; }
    Q_INVOKABLE void enter();
    Q_INVOKABLE void leave();
    Q_INVOKABLE void refresh(); // from the first page, or from the latest refund of the open tip
    Q_INVOKABLE void next();
    Q_INVOKABLE void retry();          // the page that was lost or not available
    Q_INVOKABLE void history(int row); // opens the refunds of this tip, the latest first
    Q_INVOKABLE void earlier();
    Q_INVOKABLE void close(); // back to the page as it was read

  signals:
    void changed();
    void offeredChanged();

  private:
    void sessionChanged();
    void clear();
    void endHistory();
    void request(QString after = {});
    void readRefund(qint64 position); // or 0 for the latest
    void send(decltype(&ReviewTransport::readCredited) read, const QJsonObject &body);
    void complete(const TransportResult &result);
    QString take(const HttpReply &reply);
    QString takeRefund(const HttpReply &reply);

    std::function<QTimeZone()> zone_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    ReviewTransport *transport_ = nullptr;
    std::unique_ptr<QObject> links_; // all connections end with it
    quint64 generation_ = 0, session_ = 0;
    bool offered_ = false, connected_ = false, open_ = false, waiting_ = false;
    bool refunds_ = false;         // whether the server offers those too
    QString status_, mark_, next_; // the receipts before this page and before the next one
    QVariantList rows_, report_;
    QMap<int, QJsonObject> tips_; // as the server sent them
    int chosen_ = -1;
    QString historyStatus_;
    qint64 asked_ = 0, position_ = 0; // of a refund, the latter of the shown one or 0
};

} // namespace subathon::desktop
