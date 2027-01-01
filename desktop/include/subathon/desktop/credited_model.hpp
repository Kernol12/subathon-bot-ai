// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/review_model.hpp"
#include <optional>

namespace subathon::desktop {

// One page of the credited support (http-api-credited-support-v1). It is read on entry and by hand,
// never by itself, and forgotten when it is left, when the connection is lost and when the session
// ends or is renewed. Of a tip on it the refunds (http-api-support-refund-v1) can be read, one at a
// time and only when a person asks, and a loss or a denial forgets them too. Once its latest one is
// shown, a further one can be previewed for an amount, which records nothing, and then recorded
// with a reason. Without a clear answer that command is kept for this session and no other one is
// made. It is sent again only by hand, after a read that shows no later refund, which would end
// it. Detach before replacing a borrowed session or port.
class CreditedModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed) // why there are no rows, or empty
    // The lines of each credit, as in ReviewModel. "values" has the named values of a word.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(bool canRefresh READ canRefresh NOTIFY previewChanged)
    Q_PROPERTY(bool canNext READ canNext NOTIFY changed)
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY changed)
    Q_PROPERTY(QList<int> tips READ tips NOTIFY changed) // the rows whose refunds can be read
    Q_PROPERTY(int chosen READ chosen NOTIFY changed)    // the one whose refunds are open, or -1
    Q_PROPERTY(QString historyStatusId READ historyStatusId NOTIFY changed) // why no refund shows
    Q_PROPERTY(QVariantList report READ report NOTIFY changed) // one refund, as the lines of a row
    Q_PROPERTY(bool canEarlier READ canEarlier NOTIFY previewChanged)
    Q_PROPERTY(bool canPreview READ canPreview NOTIFY previewChanged)
    Q_PROPERTY(bool previewing READ previewing NOTIFY previewChanged) // whether that is open
    // As it is typed, whether that is wrong, which an untouched one is not, and its currency.
    Q_PROPERTY(QString refundAmount READ refundAmount WRITE setRefundAmount NOTIFY previewChanged)
    Q_PROPERTY(bool badAmount READ badAmount NOTIFY previewChanged)
    Q_PROPERTY(QString refundCurrency READ refundCurrency NOTIFY previewChanged)
    Q_PROPERTY(bool canCalculate READ canCalculate NOTIFY previewChanged)
    Q_PROPERTY(bool hasOffer READ hasOffer NOTIFY previewChanged) // to take all that is left
    // What the refund would do, or why that is not known, as the lines of a row.
    Q_PROPERTY(QVariantList previewLines READ previewLines NOTIFY previewChanged)
    // Why it was made, as it is typed, whether it can be recorded so and whether that is wrong.
    Q_PROPERTY(QString refundReason READ refundReason WRITE setRefundReason NOTIFY previewChanged)
    Q_PROPERTY(bool hasReason READ hasReason NOTIFY previewChanged)
    Q_PROPERTY(bool badReason READ badReason NOTIFY previewChanged)
    Q_PROPERTY(bool recordable READ recordable NOTIFY previewChanged) // but for a choice
    // The possible ways to handle missing time, as the contract names them, and the chosen one.
    Q_PROPERTY(QStringList policies READ policies NOTIFY previewChanged)
    Q_PROPERTY(QString policy READ policy WRITE setPolicy NOTIFY previewChanged)
    Q_PROPERTY(int pendingRow READ pendingRow NOTIFY changed) // the tip of the kept command, or -1
    Q_PROPERTY(QVariantList repeatLines READ repeatLines NOTIFY changed) // what can be sent again

  public:
    explicit CreditedModel(std::function<QTimeZone()> zone) : zone_(std::move(zone)) {
        connect(this, &CreditedModel::changed, this, &CreditedModel::previewChanged);
    }
    ~CreditedModel() override { clear(); }
    void bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport);
    void detach();
    // As in ReviewModel. Another language ends a preview that waits and forgets the amount.
    void setLanguageModel(LanguageModel &language);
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
    bool canEarlier() const { return canRefresh() && position_ > 1 && !previewing_; }
    bool canPreview() const;
    bool previewing() const { return previewing_; }
    QString refundAmount() const { return amount_; }
    void setRefundAmount(const QString &amount); // as it is typed, which sends nothing
    bool badAmount() const { return touched_ && spelled_.isEmpty(); }
    QString refundCurrency() const { return openTip()["currency"].toString(); }
    bool canCalculate() const { return canRefresh() && latest_ && !spelled_.isEmpty(); }
    bool hasOffer() const { return !offer().isEmpty(); }
    QVariantList previewLines() const { return preview_; }
    QString refundReason() const { return reason_; }
    void setRefundReason(const QString &reason); // the same, and the preview stays
    bool hasReason() const;
    bool badReason() const { return explained_ && !hasReason(); }
    bool recordable() const { return canRefresh() && !quote_.isEmpty() && hasReason(); }
    QStringList policies() const;
    QString policy() const { return policy_; }
    void setPolicy(const QString &policy);
    int pendingRow() const;
    QVariantList repeatLines() const;
    Q_INVOKABLE void enter();
    Q_INVOKABLE void leave();
    Q_INVOKABLE void refresh(); // from the first page, or from the latest refund of the open tip
    Q_INVOKABLE void next();
    Q_INVOKABLE void retry();          // the page that was lost or not available
    Q_INVOKABLE void history(int row); // opens the refunds of this tip, the latest first
    Q_INVOKABLE void earlier();
    Q_INVOKABLE void close();        // back to the page as it was read
    Q_INVOKABLE void beginPreview(); // without an amount, which sends nothing
    Q_INVOKABLE void calculateRefund();
    Q_INVOKABLE void previewFull(); // the same for all that is left, in place of what was typed
    Q_INVOKABLE void confirmRefund();
    Q_INVOKABLE void repeatRefund();

  signals:
    void changed();
    void previewChanged(); // alone while the page stays: another amount or its answer
    void offeredChanged();

  private:
    struct Command {
        QJsonObject sent;
        QJsonValue asked; // what it is to take, from its preview
        QByteArray bytes;
        bool repeated = false;
    };
    void sessionChanged();
    void clear();
    void endHistory();
    void endPreview();
    void withdraw(); // the preview and the choice about it
    QJsonValue openTip() const { return tips_.value(chosen_).value("tip"); }
    QString offer() const;
    void ask(const QString &amount);
    void request(QString after = {});
    void readRefund(qint64 position); // or 0 for the latest
    void send(decltype(&ReviewTransport::readCredited) read, const QJsonObject &body);
    void complete(const TransportResult &result);
    void awaitRefund();
    void record(const Command &command);
    void completeRecord(const HttpReply &reply);
    QVariantList takeRecord(const HttpReply &reply);
    void forgetBalance();
    QString take(const HttpReply &reply);
    QString takeRefund(const HttpReply &reply);

    std::function<QTimeZone()> zone_;
    QPointer<LanguageModel> language_;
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
    std::optional<qint64> latest_; // the position of the latest one while that is shown, 0 for none
    bool previewing_ = false, touched_ = false;
    QString amount_, spelled_; // as it was typed, and as the contract spells it or empty if wrong
    QString sent_;             // the amount of the preview that waits for its answer, or empty
    QVariantList preview_;
    QJsonObject quote_; // the whole preview if it can be recorded
    QString reason_, policy_;
    bool explained_ = false;                  // whether a reason was typed
    std::optional<Command> recording_, kept_; // under way, and sent without a clear answer
    bool outdated_ = false; // whether the page is older than a refund of the open tip
};

} // namespace subathon::desktop
