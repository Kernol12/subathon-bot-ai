// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

#include <QJsonObject>
#include <QMap>
#include <QPointer>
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
    virtual void previewSeveral(const QByteArray &authorization, const QByteArray &body,
                                Completion completion) = 0;
    virtual void decideReview(const QByteArray &authorization, const QByteArray &body,
                              Completion completion) = 0;
    virtual void cancelReview() = 0;
    virtual void readCredited(const QByteArray &authorization, const QByteArray &body,
                              Completion completion) = 0; // of a CreditedModel
    virtual void readHistory(const QByteArray &authorization, const QByteArray &body,
                             Completion completion) = 0; // of one tip there, in place of it
    virtual void previewRefund(const QByteArray &authorization, const QByteArray &body,
                               Completion completion) = 0; // the same
    virtual void recordRefund(const QByteArray &authorization, const QByteArray &body,
                              Completion completion) = 0;
    virtual void cancelCredited() = 0; // any of the four
    virtual void readRates(const QByteArray &authorization, const QByteArray &body,
                           Completion completion) = 0; // of a RatesModel, beside the others
    virtual void chooseRates(const QByteArray &authorization, const QByteArray &body,
                             Completion completion) = 0;
    virtual void refreshRates(const QByteArray &authorization, const QByteArray &body,
                              Completion completion) = 0;
    virtual void cancelRates() = 0; // any of the three
};
std::unique_ptr<ReviewTransport> makeReviewHttp(const class QUrl &origin); // the real port

// One page of the held support (http-api-contribution-review-v1 §3). It is read on entry, by
// refresh() and by next(), and forgotten when its page is left or the session ends or is renewed.
// An automatic credit that was cut off can be resumed (§5), once for each confirmation. The same
// request ends the open attempt of an Accept that was cut off, which credits nothing.
// For the rest a card can be opened that calculates what an acceptance would credit now. Such an
// estimate can be accepted with a reason. A tip without a value also takes one of three rates: the
// recorded one, or one typed by hand in either direction. The other side of a card, which has no
// choices, shows what holds an acceptance or would be lost, and can reject the support for good.
// Without a clear answer that decision is kept until the session ends, only retry() sends it again,
// and nothing else can be decided or ended meanwhile. Detach before replacing a borrowed session or
// port.
// Instead of one card up to five can be selected, each for one side, and previewed in one read.
// It ends with any other read, the session or the start of a sign-out. What is ready there can be
// confirmed at once, with one reason for each side. Then one decision follows the other, each as it
// was previewed, and the first result that is not as expected ends this. Nothing that was not sent
// by then is ever sent, and an unclear one is kept as above, where not even a refused retry settles
// it.
class ReviewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed) // why there are no rows, or empty
    // The lines of each contribution. A line has a "caption" and a "word", which are catalog IDs,
    // and a "text" to be shown as it is; each can be empty.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(bool canRefresh READ canRefresh NOTIFY cardChanged)
    Q_PROPERTY(bool canNext READ canNext NOTIFY changed)
    Q_PROPERTY(QString noticeId READ noticeId NOTIFY cardChanged)
    Q_PROPERTY(QList<int> resumable READ resumable NOTIFY changed)
    Q_PROPERTY(QList<int> releasable READ releasable NOTIFY changed)
    Q_PROPERTY(int asked READ asked NOTIFY cardChanged)
    Q_PROPERTY(QList<int> previewable READ previewable NOTIFY changed)
    Q_PROPERTY(int previewed READ previewed NOTIFY cardChanged)
    Q_PROPERTY(bool rejecting READ rejecting NOTIFY cardChanged) // whether that is for a Reject
    // What the owner can allow for this one tip, each as {"word", "on", "currency"}: the last is
    // the currency of the tip, which a word can name.
    Q_PROPERTY(QVariantList choices READ choices NOTIFY cardChanged)
    Q_PROPERTY(QVariantList detail READ detail NOTIFY cardChanged) // lines as those of a row
    Q_PROPERTY(bool canChoose READ canChoose NOTIFY cardChanged)   // or type the rate
    Q_PROPERTY(bool canCalculate READ canCalculate NOTIFY cardChanged)
    // Whether a rate is to be typed, that text, and whether it is wrong, which an empty one is not.
    Q_PROPERTY(bool manual READ manual NOTIFY cardChanged)
    Q_PROPERTY(QString rate READ rate WRITE setRate NOTIFY cardChanged)
    Q_PROPERTY(bool badRate READ badRate NOTIFY cardChanged)
    // The reason of the decision, which belongs to the open card and is typed on a ready preview.
    Q_PROPERTY(bool canReason READ canReason NOTIFY reasonChanged)
    Q_PROPERTY(QString reason READ reason WRITE setReason NOTIFY reasonChanged)
    Q_PROPERTY(bool badReason READ badReason NOTIFY reasonChanged)
    Q_PROPERTY(bool canAccept READ canAccept NOTIFY reasonChanged)
    Q_PROPERTY(bool canReject READ canReject NOTIFY reasonChanged)
    // Whether several can be selected and whether they are. Then each row says whether it is "open"
    // to that, its "side" ("accept", "reject" or empty) and, as above, its choices, rate and
    // detail.
    Q_PROPERTY(bool canMany READ canMany NOTIFY cardChanged)
    Q_PROPERTY(bool many READ many NOTIFY cardChanged)
    Q_PROPERTY(QVariantList picks READ picks NOTIFY cardChanged)
    Q_PROPERTY(bool canPreviewMany READ canPreviewMany NOTIFY cardChanged)
    // For the acceptances and then for the rejections: whether one is ready and "asks" for a
    // reason, and whether that is "bad". setReason() takes them.
    Q_PROPERTY(QVariantList reasons READ reasons NOTIFY reasonChanged)
    Q_PROPERTY(bool canConfirmMany READ canConfirmMany NOTIFY reasonChanged)
    // Each row of the last confirmation with its "side" and its "lines", which end with what became
    // of it, and whether the rest needs another preview.
    Q_PROPERTY(QVariantList report READ report NOTIFY cardChanged)
    Q_PROPERTY(bool previewAgain READ previewAgain NOTIFY cardChanged)
    // What became of the last decision, as the lines of a row, and whether that is not known.
    Q_PROPERTY(QVariantList result READ result NOTIFY changed)
    Q_PROPERTY(bool unconfirmed READ unconfirmed NOTIFY changed)
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY cardChanged)
    Q_PROPERTY(QString retryId READ retryId NOTIFY changed) // what the button of that says

  public:
    explicit ReviewModel(std::function<QTimeZone()> zone) : zone_(std::move(zone)) {
        connect(this, &ReviewModel::changed, this, &ReviewModel::cardChanged);
        connect(this, &ReviewModel::cardChanged, this, &ReviewModel::reasonChanged);
    }
    ~ReviewModel() override { clear(); }
    void bind(ConnectionModel &connection, LoginModel &login, ReviewTransport &transport);
    void detach();
    // A rate is typed with the decimal sign of this language, or else of QLocale().
    void setLanguageModel(class LanguageModel &language);
    bool offered() const { return offered_; }
    QString statusId() const { return status_; }
    QVariantList rows() const { return rows_; }
    bool canRefresh() const { return open_ && connected_ && sent_.isEmpty() && !running_; }
    bool canNext() const { return !next_.isEmpty(); }
    QString noticeId() const;                              // what became of the last Resume
    QList<int> resumable() const { return units_.keys(); } // the rows of an automatic credit
    QList<int> releasable() const { return ends_.keys(); } // the rows of a cut-off acceptance
    int asked() const { return asked_; }                   // the row with the question, or -1
    // The rows without an open attempt, and the one of them whose card is open, or -1.
    QList<int> previewable() const { return offers_.keys(); }
    int previewed() const { return previewed_; }
    QVariantList choices() const { return choices(previewed_); }
    QVariantList detail() const { return detail_; }
    bool canChoose() const { return canChoose(previewed_); }
    bool canCalculate() const { return canChoose() && drafts_[previewed_].isComplete(); }
    bool manual() const { return drafts_.value(previewed_).isManual(); }
    QString rate() const { return drafts_.value(previewed_).rate; }
    void setRate(const QString &rate) { setRate(rate, previewed_); }
    bool badRate() const { return drafts_.value(previewed_).isWrong(); }
    bool canReason() const { return !ready_.isEmpty(); }
    QString reason() const { return reason_; }
    void setReason(const QString &reason); // as it is typed, which sends nothing
    bool badReason() const { return !reason_.isEmpty() && !isReason(reason_); }
    // Each decision takes only its own ready preview.
    bool canAccept() const { return canCalculate() && canDecide("accept"); }
    bool rejecting() const { return drafts_.value(previewed_).rejects; }
    bool canReject() const { return canRefresh() && rejecting() && canDecide("reject"); }
    bool canMany() const { return severalOffered() && !many_ && !offers_.isEmpty(); }
    bool many() const { return many_; }
    QVariantList picks() const;
    bool canPreviewMany() const;
    QVariantList reasons() const;
    bool canConfirmMany() const;
    QVariantList report() const;
    bool previewAgain() const;
    QVariantList result() const;
    bool unconfirmed() const { return open_ && !kept_.isEmpty() && !sent_.contains("reason"); }
    bool canRetry() const { return unconfirmed() && canRefresh() && !(joint_ && signingOut()); }
    QString retryId() const {
        return keepsReject() ? "review.retry_reject" : "review.retry_accept";
    }

    Q_INVOKABLE void enter(); // reads the first page, as soon as the server offers it
    Q_INVOKABLE void leave();
    Q_INVOKABLE void refresh(); // from the first page
    Q_INVOKABLE void next();
    Q_INVOKABLE void ask(int row);        // whether to resume it, which sends nothing
    Q_INVOKABLE void askRelease(int row); // the same for the end of a cut-off acceptance
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void confirm(); // resumes or ends it, then reads from the first page
    // Opens a card with no choice made, and ends another card or a question.
    Q_INVOKABLE void openPreview(int row);
    Q_INVOKABLE void closePreview();
    Q_INVOKABLE void choose(const QString &word) { choose(word, previewed_); } // or takes it back
    Q_INVOKABLE void calculate(); // the only one that asks for a preview
    Q_INVOKABLE void accept();    // what was calculated, once
    Q_INVOKABLE void retry();     // the kept decision, byte for byte
    // Opens the other side of a card and asks for its preview at once.
    Q_INVOKABLE void previewReject(int row);
    Q_INVOKABLE void reject(); // what was previewed there, once
    // Starts a selection with nothing in it, which closePreview() ends. Another side of a row
    // starts without its choices.
    Q_INVOKABLE void startMany();
    Q_INVOKABLE void pick(int row, bool rejects);
    Q_INVOKABLE void unpick(int row);
    Q_INVOKABLE void choose(const QString &word, int row);
    Q_INVOKABLE void setRate(const QString &rate, int row);
    Q_INVOKABLE void previewMany();
    Q_INVOKABLE void setReason(const QString &reason, bool rejects);
    Q_INVOKABLE void confirmMany(); // every row that is ready, once

  signals:
    void changed();
    void cardChanged();   // alone while the page stays: a question or a preview
    void reasonChanged(); // alone while a reason is typed
    void offeredChanged();

  private:
    bool signedIn() const { return login_ && login_->state() == LoginModel::State::SignedIn; }
    void sessionChanged();
    void clear();
    void openCard(int row, bool rejecting);
    void endPreview();
    void withdraw();
    void forget();
    static bool isReason(const QString &reason);
    bool canDecide(const QString &intent) const {
        return ready_["intent"] == intent && kept_.isEmpty() && isReason(reason_);
    }
    void decide();
    bool keepsReject() const;
    QVariantList choices(int row) const;
    bool canChoose(int row) const {
        return canRefresh() && drafts_.contains(row) && !drafts_[row].rejects &&
               !offers_[row].interrupted;
    }
    bool signingOut() const { return login_->signOutId() == u"overlay.running"; }
    bool severalOffered() const;
    bool canPick(int row) const;
    QJsonObject requestOf(int row) const;
    QVariantList linesFor(int row, const HttpReply &reply, const QJsonObject &asked,
                          QString &revision);
    void takeMany(const HttpReply &reply, const QJsonArray &asked);
    bool asksReason(bool rejects) const;
    bool sendNext();
    void halt();
    void dropReport();
    void askAbout(const QMap<int, QJsonObject> &attempts, int row);
    void request(const QString &after = {});
    void send(const QJsonObject &body);
    void complete(const TransportResult &result);
    QString take(const HttpReply &reply, const QString &after);

    std::function<QTimeZone()> zone_;
    QPointer<class LanguageModel> language_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    ReviewTransport *transport_ = nullptr;
    std::unique_ptr<QObject> links_; // all connections end with it
    quint64 generation_ = 0;
    quint64 session_ = 0; // of the last request or change, or 0
    bool offered_ = false, connected_ = false, open_ = false;
    bool returned_ = false; // read again by itself after a loss, and not answered since
    enum class Outcome { None, Released, Unsure, Smaller } outcome_ = Outcome::None;
    bool ending_ = false;   // the last Resume was for an acceptance, also once it is lost
    QString status_, next_; // the latter is a receipt
    QJsonObject sent_;      // the request that waits for its answer, or empty
    QVariantList rows_;
    QMap<int, QJsonObject> units_; // the attempt of each row that can be resumed
    QMap<int, QJsonObject> ends_;  // and of each whose acceptance was cut off
    struct Offer {
        QJsonObject pair;
        QStringList choices;      // as the page names them, in the order of the contract
        QString currency;         // of a tip
        bool interrupted = false; // the server has an open attempt, which the list did not show
    };
    QMap<int, Offer> offers_; // each row that can be previewed
    int asked_ = -1, previewed_ = -1;
    struct Draft {
        bool rejects = false;
        QStringList chosen;
        QString rate, spelled; // as it was typed, and as the contract spells it or empty if wrong
        QVariantList detail;   // of a selected row
        QJsonObject ready;     // as ready_, while that row can be confirmed
        QJsonObject award;     // what its acceptance would credit then
        bool isManual() const;
        bool isWrong() const { return !rate.isEmpty() && spelled.isEmpty(); }
        bool isComplete() const { return !isManual() || !spelled.isEmpty(); }
    };
    QMap<int, Draft> drafts_;             // of the open card, or of each selected row
    bool several_ = false, many_ = false; // whether several were offered, and are selected
    QVariantList detail_;                 // of the open card, or above a selection
    QJsonObject ready_; // the previewed request with its revision, while it can be decided
    QString reason_, reasons_[2]; // of the open card, and of each side of a selection
    QByteArray kept_; // the decision that was sent and has no clear answer yet, or empty
    QVariantList support_, result_; // the support of that one, and the last clear answer
    bool joint_ = false;            // whether it was confirmed together with others
    struct Step {
        QVariantList support;
        bool rejects = false;
        QJsonObject request; // as in its draft, with the reason, until it is sent or given up
        QJsonObject award;   // as in its draft
        QVariantList lines;  // why it is skipped or what became of it, or none yet
    };
    QList<Step> steps_;    // the rows of the last confirmation
    int step_ = -1;        // the last of them that was to be sent
    bool running_ = false; // until the last one is answered or the rest is given up
};

} // namespace subathon::desktop
