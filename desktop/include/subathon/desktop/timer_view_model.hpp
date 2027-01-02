// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"
#include "subathon/desktop/timer_status_model.hpp"

#include <QJsonObject>
#include <QVariantMap>

namespace subathon::desktop {

// One protected operation at a time, completed on the owning event loop.
class TimerTransport {
  public:
    // AdjustmentRead and Correction only with api.timer-adjustment.v1, DebtRead only with
    // api.timer-debt.v1. Of the three reads the one that says most replaces the others.
    enum class Kind { Read, Start, ManualPause, AdjustmentRead, Correction, DebtRead };
    using Completion = std::function<void(TransportResult)>;

    virtual ~TimerTransport() = default;
    virtual void request(Kind kind, const QByteArray &authorization, const QByteArray &body,
                         Completion completion) = 0;
    virtual void cancel() = 0;
};

class TimerViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool visible READ visible NOTIFY changed)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    Q_PROPERTY(QString phaseId READ phaseId NOTIFY changed)
    Q_PROPERTY(QStringList reasonIds READ reasonIds NOTIFY changed)
    Q_PROPERTY(QString countdownText READ countdownText NOTIFY changed)
    // The time debt that is left, from the reading whose time is shown: `duration`, `unknown` on a
    // server that does not say it, and `finished`. Empty without a debt and before the Start.
    Q_PROPERTY(QVariantMap debt READ debt NOTIFY changed)
    Q_PROPERTY(QString readErrorId READ readErrorId NOTIFY changed)
    Q_PROPERTY(QString commandMessageId READ commandMessageId NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool canStart READ canStart NOTIFY changed)
    Q_PROPERTY(bool canPause READ canPause NOTIFY changed)
    Q_PROPERTY(bool canResume READ canResume NOTIFY changed)
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY changed)
    // Time that is added or removed by hand. Without the offer no correction can be made.
    Q_PROPERTY(bool correctionOffered READ correctionOffered NOTIFY changed)
    Q_PROPERTY(bool canCorrect READ canCorrect NOTIFY changed)
    Q_PROPERTY(bool canRetryCorrection READ canRetryCorrection NOTIFY changed)
    Q_PROPERTY(CorrectionState correctionState READ correctionState NOTIFY changed)
    // What is wrong with an entry or why the server refused, or empty.
    Q_PROPERTY(QString correctionMessageId READ correctionMessageId NOTIFY changed)
    // `requested` and, once it is recorded, `main` and those of `repaid`, `added`, `limited` and
    // `unapplied` that are not zero, as durations.
    Q_PROPERTY(QVariantMap correctionAmounts READ correctionAmounts NOTIFY changed)

  public:
    // A removal waits in Question for confirmRemoval(). Conflict and Refused changed nothing.
    // Unconfirmed blocks new corrections until a retry settles it or the session ends.
    enum class CorrectionState {
        None,
        NotPositive,
        Invalid,
        Question,
        Sending,
        Recorded,
        Conflict,
        Refused,
        Unconfirmed
    };
    Q_ENUM(CorrectionState)

    // What becomes of the part of a removal that is more than the time left.
    enum class RemovalPolicy { StopAtZero, CarryTimeDebt };
    Q_ENUM(RemovalPolicy)

    TimerViewModel(ConnectionModel &connection, LoginModel &login, TimerTransport &transport,
                   Clock &wake, TimerStatusModel::Clock now, QObject *parent = nullptr);

    ~TimerViewModel() override;

    // Spells the debt and the amounts in the chosen format. Without one the debt follows the system
    // as it is now, and each amount as it was when that came.
    void setLanguageModel(LanguageModel &language);

    TimerStatusView view() const;
    bool visible() const;
    QString statusId() const;
    // What the last read under this sign-in says, only as long as a command could be based on it.
    std::optional<TimerLifecycle> lifecycleOf(quint64 session) const;
    QString phaseId() const;
    QStringList reasonIds() const;
    QString countdownText() const;
    QVariantMap debt() const;
    // Main as its share of this maximum, in degrees of the dial's 270; -1 while either is unknown.
    Q_INVOKABLE int sweepOf(const QString &maximumMs) const;
    QString readErrorId() const;
    QString commandMessageId() const;
    bool busy() const;
    bool canStart() const;
    bool canPause() const;
    bool canResume() const;
    bool canRetry() const;
    bool correctionOffered() const;
    bool canCorrect() const;
    bool canRetryCorrection() const;
    CorrectionState correctionState() const { return correctionState_; }
    QString correctionMessageId() const { return correctionMessage_; }
    QVariantMap correctionAmounts() const;

    Q_INVOKABLE void start();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void retry();
    // The duration as H:MM, H:MM:SS or H:MM:SS.mmm without a sign; the reason may be empty.
    Q_INVOKABLE void addTime(const QString &duration, const QString &reason);
    Q_INVOKABLE void removeTime(const QString &duration, const QString &reason);
    // Sends the removal in question. Any other number than the two choices sends nothing.
    Q_INVOKABLE void confirmRemoval(RemovalPolicy policy);
    Q_INVOKABLE void cancelRemoval();
    Q_INVOKABLE void retryCorrection();

  signals:
    void changed();
    // Only if lifecycleOf() says something else, or the same under another sign-in, and never for a
    // frame. Also if a read ran out before the next one came.
    void observed();

  private:
    using Kind = TimerTransport::Kind;
    enum class Intent { Start, Pause, Resume };
    struct Attempt {
        Intent intent;
        QByteArray body;
    };
    // One that is asked about, out or unconfirmed. The question holds the request until it has a
    // choice. Every sending has the same bytes.
    struct Correction {
        QJsonObject request;
        qint64 requestedMs;
        std::optional<RemovalPolicy> policy = {}; // of a removal that was sent
        QByteArray body = {};
        bool uncertain = false; // an earlier sending may have been stored
    };

    struct Amount {
        QString name;
        qint64 ms;
        bool sign; // also of a positive one
        QLocale usual;
    };

    void sessionChanged();
    void cancel();
    void update();
    void observe();
    void dispatch(Kind kind);
    void complete(Kind kind, const TransportResult &result);
    void acceptRead(const HttpReply &reply, Kind kind);
    bool fresh() const;
    bool current() const;
    std::optional<Intent> availableIntent() const;
    void submit(Intent intent);
    void correct(const QString &duration, const QString &reason, bool removal);
    void sendCorrection();
    void settleCorrection(const HttpReply *reply);
    void forgetCorrection();

    ConnectionModel &connection_;
    LoginModel &login_;
    TimerTransport &transport_;
    Clock &wake_;
    TimerStatusModel::Clock now_;
    mutable TimerStatusModel projector_;
    std::optional<qint64> observationUtcMs_;
    QStringList reasons_;
    std::optional<TimerDuration> lastGood_;
    TimerDuration nextPoll_{0};
    bool visible_ = false;
    bool connected_ = false;
    bool needsRead_ = false;
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last request was sent with
    // That of the last good read.
    quint64 goodSession_ = 0;
    std::optional<std::pair<TimerLifecycle, quint64>> observation_; // as observed() last told it
    std::optional<Kind> pending_;
    std::optional<Attempt> attempt_;
    QString readError_;
    QString commandMessage_;
    QString revision_;             // of the last good read, unless that was a plain one
    std::optional<qint64> debtMs_; // of the last good read, if it says so
    quint64 correctionSession_ = 0;
    std::optional<Correction> correction_;
    CorrectionState correctionState_ = CorrectionState::None;
    QString correctionMessage_;
    QList<Amount> correctionAmounts_;
    std::optional<QLocale> format_; // the chosen one
    QMetaObject::Connection languageConnection_;
};

} // namespace subathon::desktop
