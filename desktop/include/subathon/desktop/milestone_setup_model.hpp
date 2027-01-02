// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"

#include <QPointer>
#include <QVariantMap>
#include <memory>

namespace subathon::desktop {
class GuidedSetupModel;
class MilestoneViewModel;
class TimeSetupModel;
class TimerViewModel;
namespace milestone_json {
struct Saved;
}

class MilestoneSetupTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~MilestoneSetupTransport() = default;
    virtual void readTargets(const QByteArray &authorization, Completion completion) = 0;
    // One request at a time, a read or a save; cancelTargets() ends either.
    virtual void saveTargets(const QByteArray &authorization, const QByteArray &body,
                             Completion completion) = 0;
    virtual QByteArray targetsHost() const = 0; // as the field of a request names the server
    virtual void cancelTargets() = 0;
};

// The saved milestones (http-api-setup-milestones-v1), read once a second while their page is
// open, and one of them added, changed or removed at a time before the first Start. Once anything
// says that the event has started, that stays so for the session. Detach before replacing a
// borrowed session or port.
class MilestoneSetupModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed) // why there are none to show
    // "time.locked" once the event has started, or "milestone.before" with a present read.
    Q_PROPERTY(QString stateId READ stateId NOTIFY changed)
    Q_PROPERTY(QVariantMap display READ display NOTIFY changed) // targets and names, or empty
    Q_PROPERTY(int selected READ selected NOTIFY changed)       // an index, or -1
    // Whether a draft can begin, and with a new milestone.
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY changed)
    Q_PROPERTY(bool canAdd READ canAdd NOTIFY changed)
    // The draft, or empty: its "kind" ("edit", "add" or "remove"), "points" and "name" as typed and
    // the "index" of its milestone in display() or -1. It is "saving"; it is "compared" and can
    // only be discarded, since the server has fixed or changed the settings; or it is "matching"
    // them, and then "canSave" if there is something to save. "field" is the first input that is
    // wrong, "milestonePoints" or "milestoneName", and "problem" says why.
    Q_PROPERTY(QVariantMap draft READ draft NOTIFY changed)
    // What became of the draft, apart from what statusId and stateId say.
    Q_PROPERTY(QStringList messageIds READ messageIds NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    struct Sources { // what else can say that the event has started
        TimerViewModel *timer;
        MilestoneViewModel *progress;
        TimeSetupModel *time;
        GuidedSetupModel *guided;
    };
    MilestoneSetupModel(Clock &wake, std::function<Time()> now);
    ~MilestoneSetupModel() override;
    // The saved points follow its chosen format, else the system as it is at each reply.
    void setLanguageModel(LanguageModel &language);
    void bind(ConnectionModel &connection, LoginModel &login, MilestoneSetupTransport &transport,
              const Sources &sources = {});
    void detach();
    bool offered() const { return offered_; }
    QString statusId() const;
    QString stateId() const;
    QVariantMap display() const;
    int selected() const;
    bool canEdit() const;
    bool canAdd() const;
    QVariantMap draft() const;
    QStringList messageIds() const;

    Q_INVOKABLE void enter(); // reads from now on, as soon as the server offers it
    // Ends that and forgets what was read, but not the draft. A save that is out goes on.
    Q_INVOKABLE void leave();
    Q_INVOKABLE void select(int index);
    // Begin a draft of the chosen milestone, of a new one, or of the end of the chosen one.
    Q_INVOKABLE void edit() { begin("edit"); }
    Q_INVOKABLE void add() { begin("add"); }
    Q_INVOKABLE void remove() { begin("remove"); }
    Q_INVOKABLE void change(const QString &points, const QString &name); // as typed
    // Checks the draft and sends it once, never again by itself.
    Q_INVOKABLE void save();
    Q_INVOKABLE void discard();

  signals:
    void changed();
    void offeredChanged();

  private:
    bool signedIn() const;
    bool fresh() const { return saved_ && now_() < expires_; }
    void learnStart();
    void sessionChanged();
    void clear();
    void start(const QString &chosen = {});
    struct Draft;
    void begin(const QString &kind);
    bool sending() const;
    bool compared() const;
    bool matching() const;
    bool canSave() const;
    void settle(const HttpReply &reply);
    void update(bool news = false);
    void request();
    MilestoneSetupTransport::Completion answer(); // of the request that goes out now
    void complete(const TransportResult &result);

    Clock &wake_;
    std::function<Time()> now_;
    std::optional<QLocale> numbers_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    MilestoneSetupTransport *transport_ = nullptr;
    QPointer<TimerViewModel> timer_;
    QPointer<MilestoneViewModel> progress_;
    QPointer<TimeSetupModel> time_;
    QPointer<GuidedSetupModel> guided_;
    std::unique_ptr<QObject> links_; // all connections end with it
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last read or write was sent with
    bool offered_ = false, connected_ = false, open_ = false, pending_ = false, started_ = false;
    Time nextPoll_{0}, expires_{0};
    QString status_, chosen_; // the latter is a reference
    std::unique_ptr<milestone_json::Saved> saved_;
    std::unique_ptr<Draft> draft_;
    std::pair<QString, QString> confirmed_; // configuration and revision of the last save
};

} // namespace subathon::desktop
