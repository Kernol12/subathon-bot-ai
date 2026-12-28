// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

#include <QVariantMap>

namespace subathon::desktop {
class GuidedSetupModel;
class MilestoneViewModel;
class TimeSetupModel;
class TimerViewModel;

class MilestoneSetupTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~MilestoneSetupTransport() = default;
    virtual void readTargets(const QByteArray &authorization, Completion completion) = 0;
    virtual void cancelTargets() = 0;
};

// The saved milestones of the next Start (http-api-setup-milestones-v1), only to be shown.
class MilestoneSetupModel final : public QObject {
    Q_OBJECT

  public:
    using Time = std::chrono::milliseconds;
    struct Sources {
        TimerViewModel *timer;
        MilestoneViewModel *progress;
        TimeSetupModel *time;
        GuidedSetupModel *guided;
    };
    MilestoneSetupModel(Clock &, std::function<Time()>) {}
    void bind(ConnectionModel &, LoginModel &, MilestoneSetupTransport &, const Sources & = {}) {}
    void detach() {}
    bool offered() const { return false; }
    QString statusId() const { return {}; }
    QString stateId() const { return {}; }
    QVariantMap display() const { return {}; }
    int selected() const { return -1; }
    Q_INVOKABLE void enter() {}
    Q_INVOKABLE void leave() {}
    Q_INVOKABLE void select(int) {}
};

} // namespace subathon::desktop
