// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"

#include <QLocale>
#include <QTimeZone>
#include <QVariantMap>

namespace subathon::desktop {

class MilestoneTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~MilestoneTransport() = default;
    // One of the two at a time. The details are the progress with names and times.
    virtual void readProgress(const QByteArray &authorization, Completion completion) = 0;
    virtual void readDetails(const QByteArray &authorization, Completion completion) = 0;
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
    QStringList targets{}; // every one, ascending
    int reached = 0;       // so many from the start, as the server counts them
    // From the details alone, one for every target: empty without a name, nothing if not known.
    QStringList names{};
    QList<std::optional<qint64>> reachedUtcMs{};
    bool operator==(const MilestoneDisplay &) const = default;
};

// With what its points are made from, so that another format can write them anew.
struct MilestoneSample {
    MilestoneDisplay display{};
    qint64 score = 0;
    QList<qint64> targets{};
    QLocale usual{}; // that of the system at the reply
};

// Stable shell object. Detach before replacing any borrowed session or read port.
class MilestoneViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool visible READ visible NOTIFY changed)
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    Q_PROPERTY(QVariantMap display READ display NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    // Times are shown in the present `zone`.
    MilestoneViewModel(Clock &wake, std::function<Time()> now,
                       std::function<QTimeZone()> zone = &QTimeZone::systemTimeZone);
    ~MilestoneViewModel() override;
    // The dates follow the chosen format, else the language. The points follow
    // that format, else the system as it is at each reply.
    void setLanguageModel(LanguageModel &language);
    void bind(ConnectionModel &connection, LoginModel &login, MilestoneTransport &transport);
    void detach();
    bool visible() const { return visible_; }
    QString statusId() const;
    std::optional<MilestoneDisplay> view() const;
    QVariantMap display() const;

  signals:
    void changed();

  private:
    void cancel();
    void sessionChanged();
    void update();
    void complete(const TransportResult &result, bool details);

    Clock &wake_;
    std::function<Time()> now_;
    std::function<QTimeZone()> zone_;
    QLocale locale_; // of the dates
    std::optional<QLocale> numbers_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    MilestoneTransport *transport_ = nullptr;
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last request was sent with
    bool visible_ = false;
    bool connected_ = false;
    bool pending_ = false;
    Time nextPoll_{0};
    Time expires_{0};
    QString status_;
    std::optional<MilestoneSample> sample_;
};

} // namespace subathon::desktop
