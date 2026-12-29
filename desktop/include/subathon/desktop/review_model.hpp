// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

#include <QJsonObject>
#include <QMap>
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
    virtual void resumeReview(const QByteArray &authorization, const QByteArray &body,
                              Completion completion) = 0;
    virtual void previewReview(const QByteArray &authorization, const QByteArray &body,
                               Completion completion) = 0;
    virtual void cancelReview() = 0;
};
std::unique_ptr<ReviewTransport> makeReviewHttp(const class QUrl &origin); // the real port

// One page of the held support (http-api-contribution-review-v1 §3). It is read on entry, by
// refresh() and by next(), and forgotten when its page is left or the session ends or is renewed.
// An automatic credit that was cut off can be resumed (§5), once for each confirmation.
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
    Q_PROPERTY(int asked READ asked NOTIFY questionChanged)

  public:
    explicit ReviewModel(std::function<QTimeZone()> zone) : zone_(std::move(zone)) {
        connect(this, &ReviewModel::changed, this, &ReviewModel::questionChanged);
    }
    ~ReviewModel() override { clear(); }
    void bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport);
    void detach();
    bool offered() const { return offered_; }
    QString statusId() const { return status_; }
    QVariantList rows() const { return rows_; }
    bool canRefresh() const { return open_ && connected_ && sent_.isEmpty(); }
    bool canNext() const { return !next_.isEmpty(); }
    QString noticeId() const;                              // what became of the last Resume
    QList<int> resumable() const { return units_.keys(); } // the rows of an automatic credit
    int asked() const { return asked_; }                   // the row with the question, or -1
    // The preview of one contribution (§3), which is not built yet.
    QList<int> previewable() const { return {}; }
    int previewed() const { return -1; }
    QVariantList choices() const { return {}; }
    QVariantList detail() const { return {}; }
    bool canCalculate() const { return false; }
    Q_INVOKABLE void openPreview(int) {}
    Q_INVOKABLE void closePreview() {}
    Q_INVOKABLE void choose(const QString &) {}
    Q_INVOKABLE void calculate() {}

    Q_INVOKABLE void enter(); // reads the first page, as soon as the server offers it
    Q_INVOKABLE void leave();
    Q_INVOKABLE void refresh(); // from the first page
    Q_INVOKABLE void next();
    Q_INVOKABLE void ask(int row); // whether to resume it, which sends nothing
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void confirm(); // resumes it, then reads from the first page

  signals:
    void changed();
    void questionChanged(); // alone while the page stays
    void offeredChanged();

  private:
    bool signedIn() const { return login_ && login_->state() == LoginModel::State::SignedIn; }
    void sessionChanged();
    void clear();
    void request(const QString &after = {});
    void send(const QJsonObject &body);
    void complete(const TransportResult &result);
    QString take(const HttpReply &reply, const QString &after);

    std::function<QTimeZone()> zone_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    ReviewTransport *transport_ = nullptr;
    std::unique_ptr<QObject> links_; // all connections end with it
    quint64 generation_ = 0;
    quint64 session_ = 0; // of the last request or change, or 0
    bool offered_ = false, connected_ = false, open_ = false;
    bool returned_ = false; // read again by itself after a loss, and not answered since
    enum class Outcome { None, Released, Unsure } outcome_ = Outcome::None;
    QString status_, next_; // the latter is a receipt
    QJsonObject sent_;      // the request that waits for its answer, or empty
    QVariantList rows_;
    QMap<int, QJsonObject> units_; // the attempt of each row that can be resumed
    int asked_ = -1;
};

} // namespace subathon::desktop
