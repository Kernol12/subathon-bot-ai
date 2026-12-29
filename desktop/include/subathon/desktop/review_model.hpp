// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

#include <QTimeZone>
#include <QVariantList>
#include <memory>

namespace subathon::desktop {

class ReviewTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~ReviewTransport() = default;
    virtual void readReview(const QByteArray &authorization, const QByteArray &body,
                            Completion completion) = 0;
    virtual void resumeReview(const QByteArray &, const QByteArray &, Completion) {}
    virtual void cancelReview() = 0;
};
std::unique_ptr<ReviewTransport> makeReviewHttp(const class QUrl &origin); // the real port

// One page of the held support (http-api-contribution-review-v1 §3), only shown. It is read on
// entry, by refresh() and by next(), and forgotten when its page is left or the session ends.
// Detach before replacing a borrowed session or port.
class ReviewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed) // why there are no rows, or empty
    // The lines of each contribution. A line has a "caption" and a "word", which are catalog IDs,
    // and a "text" to be shown as it is; each can be empty.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(bool canRefresh READ canRefresh NOTIFY changed)
    Q_PROPERTY(bool canNext READ canNext NOTIFY changed)
    Q_PROPERTY(QString noticeId READ noticeId NOTIFY changed)
    Q_PROPERTY(QList<int> resumable READ resumable NOTIFY changed)
    Q_PROPERTY(int asked READ asked NOTIFY changed)

  public:
    explicit ReviewModel(std::function<QTimeZone()> zone) : zone_(std::move(zone)) {}
    ~ReviewModel() override { clear(); }
    void bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport);
    void detach();
    bool offered() const { return offered_; }
    QString statusId() const { return status_; }
    QVariantList rows() const { return rows_; }
    bool canRefresh() const { return open_ && connected_ && !pending_; }
    bool canNext() const { return !next_.isEmpty(); }
    QString noticeId() const { return {}; }
    QList<int> resumable() const { return {}; }
    int asked() const { return -1; }

    Q_INVOKABLE void enter(); // reads the first page, as soon as the server offers it
    Q_INVOKABLE void leave();
    Q_INVOKABLE void refresh(); // from the first page
    Q_INVOKABLE void next();
    Q_INVOKABLE void ask(int) {}
    Q_INVOKABLE void dismiss() {}
    Q_INVOKABLE void confirm() {}

  signals:
    void changed();
    void offeredChanged();

  private:
    bool signedIn() const { return login_ && login_->state() == LoginModel::State::SignedIn; }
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
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last read was sent with
    bool offered_ = false, connected_ = false, open_ = false, pending_ = false;
    bool returned_ = false;         // read again by itself after a loss, and not answered since
    QString status_, after_, next_; // the last two are receipts
    QVariantList rows_;
};

} // namespace subathon::desktop
