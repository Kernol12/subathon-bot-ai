// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

namespace subathon::desktop {

class MilestoneTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~MilestoneTransport() = default;
    virtual void readProgress(const QByteArray &authorization, Completion completion) = 0;
    virtual void cancelProgress() = 0;
};

struct MilestoneFill {
    quint64 numerator;
    quint64 denominator;
    int fillMillionths;
    QString percent;
    bool operator==(const MilestoneFill &) const = default;
};

struct MilestoneDisplay {
    QString positionId;
    QString score;
    QString count;
    QString previous;
    QString next;
    QString remaining;
    QString deficit;
    std::optional<MilestoneFill> fill;
    bool operator==(const MilestoneDisplay &) const = default;
};

// Inert until the progress reader is connected to the shell.
class MilestoneViewModel final : public QObject {
  public:
    MilestoneViewModel(Clock &, std::function<std::chrono::milliseconds()>) {}
    void bind(ConnectionModel &, LoginModel &, MilestoneTransport &) {}
    bool visible() const { return false; }
    QString statusId() const { return {}; }
    std::optional<MilestoneDisplay> view() const { return {}; }
};

} // namespace subathon::desktop
