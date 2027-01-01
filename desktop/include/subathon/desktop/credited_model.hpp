// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/review_model.hpp"

namespace subathon::desktop {

// One page of the credited support (http-api-credited-support-v1). It is read on entry and by hand,
// never by itself, and forgotten when it is left, when the connection is lost and when the session
// ends or is renewed. Detach before replacing a borrowed session or port.
class CreditedModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed) // why there are no rows, or empty
    // The lines of each credit, as in ReviewModel. "values" has the named values of a word.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(bool canRefresh READ canRefresh NOTIFY changed)
    Q_PROPERTY(bool canNext READ canNext NOTIFY changed)
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY changed)

  public:
    explicit CreditedModel(std::function<QTimeZone()> zone) : zone_(std::move(zone)) {}
    ~CreditedModel() override { clear(); }
    void bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport);
    void detach();
    bool offered() const { return offered_; }
    QString statusId() const { return status_; }
    QVariantList rows() const { return rows_; }
    bool canRefresh() const { return open_ && connected_ && !waiting_; }
    bool canNext() const { return canRefresh() && !next_.isEmpty(); }
    bool canRetry() const { return canRefresh() && status_ == u"credit.unavailable"; }
    Q_INVOKABLE void enter();
    Q_INVOKABLE void leave();
    Q_INVOKABLE void refresh(); // from the first page
    Q_INVOKABLE void next();
    Q_INVOKABLE void retry(); // the page that was lost or not available

  signals:
    void changed();
    void offeredChanged();

  private:
    void sessionChanged();
    void clear();
    void request(QString after = {});
    void complete(const TransportResult &result);
    QString take(const HttpReply &reply);

    std::function<QTimeZone()> zone_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    ReviewTransport *transport_ = nullptr;
    std::unique_ptr<QObject> links_; // all connections end with it
    quint64 generation_ = 0, session_ = 0;
    bool offered_ = false, connected_ = false, open_ = false, waiting_ = false;
    QString status_, mark_, next_; // the receipts before this page and before the next one
    QVariantList rows_;
};

} // namespace subathon::desktop
