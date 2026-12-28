// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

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
    virtual void cancelTargets() = 0;
};

// The saved milestones (http-api-setup-milestones-v1), only to be shown, and read once a second
// while their page is open. Once anything says that the event has started, that stays so for the
// session. Detach before replacing a borrowed session or port.
class MilestoneSetupModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed) // why there are none to show
    // "time.locked" once the event has started, or "milestone.before" with a present read.
    Q_PROPERTY(QString stateId READ stateId NOTIFY changed)
    Q_PROPERTY(QVariantMap display READ display NOTIFY changed) // targets and names, or empty
    Q_PROPERTY(int selected READ selected NOTIFY changed)       // an index, or -1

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
    void bind(ConnectionModel &connection, LoginModel &login, MilestoneSetupTransport &transport,
              const Sources &sources = {});
    void detach();
    bool offered() const { return offered_; }
    QString statusId() const;
    QString stateId() const;
    QVariantMap display() const;
    int selected() const;

    Q_INVOKABLE void enter(); // reads from now on, as soon as the server offers it
    Q_INVOKABLE void leave(); // ends that and forgets what was read
    Q_INVOKABLE void select(int index);

  signals:
    void changed();
    void offeredChanged();

  private:
    bool signedIn() const;
    bool fresh() const { return saved_ && now_() < expires_; }
    void learnStart();
    void sessionChanged();
    void clear();
    void start();
    void update(bool news = false);
    void request();
    void complete(const TransportResult &result);

    Clock &wake_;
    std::function<Time()> now_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    MilestoneSetupTransport *transport_ = nullptr;
    QPointer<TimerViewModel> timer_;
    QPointer<MilestoneViewModel> progress_;
    QPointer<TimeSetupModel> time_;
    QPointer<GuidedSetupModel> guided_;
    std::unique_ptr<QObject> links_; // all connections end with it
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last read was sent with
    bool offered_ = false, connected_ = false, open_ = false, pending_ = false, started_ = false;
    Time nextPoll_{0}, expires_{0};
    QString status_, chosen_; // the latter is a reference
    std::unique_ptr<milestone_json::Saved> saved_;
};

} // namespace subathon::desktop
