// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"

#include <QJsonObject>
#include <QLocale>
#include <QTimeZone>
#include <QVariantMap>

namespace subathon::desktop {

class TimeSetupTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~TimeSetupTransport() = default;
    virtual void readTime(const QByteArray &authorization, Completion completion) = 0;
    // One request at a time, a read or a save; cancelTime() ends either.
    virtual void saveTime(const QByteArray &authorization, const QByteArray &body,
                          Completion completion) = 0;
    virtual void cancelTime() = 0;
};

// The time settings of the first Start (http-api-setup-time-v1), read once a second, and one draft
// of all six. The server alone says whether the settings are fixed, and only its confirmation makes
// a draft saved. The draft outlasts a loss and a renewed session, and ends with the session. Detach
// before replacing a borrowed session or port.
class TimeSetupModel final : public QObject {
    Q_OBJECT
    // With a signal of its own: the menu is built from it, also while a page is being entered.
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    // The settings as texts, all of one read. Empty while statusId says why there are none.
    Q_PROPERTY(QVariantMap display READ display NOTIFY changed)
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY changed)
    Q_PROPERTY(bool editing READ editing NOTIFY changed) // there is a draft
    Q_PROPERTY(bool saving READ saving NOTIFY changed)
    // The server has fixed or changed the settings since the draft began, so that it can only be
    // compared and discarded.
    Q_PROPERTY(bool compared READ compared NOTIFY changed)
    // The settings that are shown are those the draft began with.
    Q_PROPERTY(bool matching READ matching NOTIFY changed)
    Q_PROPERTY(bool canSave READ canSave NOTIFY changed)    // matching, and the draft differs
    Q_PROPERTY(QString initial READ initial NOTIFY changed) // as typed
    Q_PROPERTY(QString maximum READ maximum NOTIFY changed)
    // The rest of the draft, under the names of display. The hard end and the grace period are as
    // typed, and "moment" is what the hard end means, as long as it means something.
    Q_PROPERTY(QVariantMap entries READ entries NOTIFY changed)
    // What became of the draft, apart from what statusId says about the reads.
    Q_PROPERTY(QStringList messageIds READ messageIds NOTIFY changed)
    // The first input that is wrong and why: "timeInitial", "timeMaximum", "timeDate", "timeClock"
    // or "timePeriod".
    Q_PROPERTY(QString errorField READ errorField NOTIFY changed)
    Q_PROPERTY(QString errorId READ errorId NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    // `zone` is asked on every good read; the hard end is shown in it. A draft keeps the one that
    // it began with.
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

    bool editing() const { return !base_.isEmpty(); }
    bool saving() const { return !sent_.isEmpty(); }
    bool compared() const { return !moved_.isEmpty(); }
    bool matching() const { return editing() && !compared() && present(); }
    bool canEdit() const;
    bool canSave() const;
    QString initial() const { return initial_; }
    QString maximum() const { return maximum_; }
    QVariantMap entries() const;
    QStringList messageIds() const;
    QString errorField() const { return errorField_; }
    QString errorId() const { return errorId_; }

    // Begins a draft with the settings that are shown.
    Q_INVOKABLE void edit();
    // Take over what the inputs hold: the limits, the hard end and the settings at zero. Until
    // changeEnd the hard end stays what was read; both of its texts empty mean none.
    Q_INVOKABLE void change(const QString &initial, const QString &maximum);
    Q_INVOKABLE void changeEnd(const QString &date, const QString &clock);
    Q_INVOKABLE void changeZero(bool graceApplies, const QString &period, bool shared);
    // Checks the draft and sends it once, never again by itself.
    Q_INVOKABLE void save();
    Q_INVOKABLE void discard();

  signals:
    void changed();
    void offeredChanged();

  private:
    bool available() const;
    bool present() const; // current settings are shown
    QString decode(const HttpReply &reply);
    // The settings as read, with the draft's in their place. What is wrong is missing.
    QJsonObject candidate() const;
    bool changeable() const { return editing() && !saving() && !compared(); }
    void corrected();
    // Forgets the settings and says why there are none.
    void forget(const QString &status);
    void clearDraft();
    void cancel();
    void sessionChanged();
    void update();
    void request();
    void complete(const TransportResult &result);
    void settle(const QByteArray &sent, const HttpReply &reply);

    Clock &wake_;
    std::function<Time()> now_;
    std::function<QTimeZone()> askZone_;
    QLocale locale_{QLocale::English};
    QString sign_{"."}; // of the durations in display(); facts_ and the inputs have a point
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    TimeSetupTransport *transport_ = nullptr;
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last request was sent with
    bool offered_ = false, connected_ = false, pending_ = false;
    Time nextPoll_{0}, expires_{0};
    QString status_;
    QVariantMap facts_; // what display() says, but for the words of the hard end
    QJsonObject wire_;  // the members facts_ was made from
    QTimeZone zone_;    // the zone facts_ was made in
    QJsonObject base_;  // the members the draft began with
    QTimeZone draftZone_;
    QString initial_, maximum_, date_, clock_, period_;
    bool endEdited_ = false, graceApplies_ = false, shared_ = false;
    QString moved_;     // why the draft no longer matches: the settings are changed or fixed
    QByteArray sent_;   // the save that is out
    QByteArray unsure_; // the last one without a usable answer, kept with its ID for the owner
    QString refusal_, errorField_, errorId_;
    QString saved_; // the revision of the confirmed save
};

} // namespace subathon::desktop
