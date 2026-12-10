// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace subathon::desktop {

enum class SourceVisibility { Present, Unknown, Hidden };
enum class ContributionPayment { Confirmed, Unconfirmed, Unknown, NotApplicable };
enum class ContributionValuation { Ready, MissingRate };
enum class ContributionReviewState { NotRequired, Pending, Accepted, Rejected };
enum class ContributionApplication { NotApplied, Applied };
enum class ContributionReversal { None, Partial, Full };

struct ContributionSourceField {
    SourceVisibility visibility;
    std::optional<QString> text;
    bool operator==(const ContributionSourceField &) const = default;
};

struct ContributionEvent {
    QString id;
    QString type;
    QString schemaVersion;
    QString origin;
    QString connection;
    QStringList providerIds; // Scoped references supplied by the fixture source.
    std::optional<QString> sourceTime;
    QString arrivalTime;
    std::optional<QString> sourceActor;
    std::optional<QString> parent;
    std::optional<QString> root;
    QStringList linkedRecords;
    QString arrivalContext;
    bool operator==(const ContributionEvent &) const = default;
};

struct ContributionStates {
    ContributionPayment payment;
    ContributionValuation valuation;
    ContributionReviewState review;
    ContributionApplication application;
    ContributionReversal reversal;
    bool operator==(const ContributionStates &) const = default;
};

struct ContributionSummary {
    QString id;
    ContributionEvent event;
    ContributionSourceField amount;
    ContributionSourceField currency;
    ContributionSourceField identity;
    ContributionStates states;
    bool operator==(const ContributionSummary &) const = default;
};

struct ContributionMoney {
    QString amount;
    QString currency;
    bool operator==(const ContributionMoney &) const = default;
};

struct ContributionRate {
    QString snapshot;
    QString source;
    QString pair;
    QString fetched;
    QString effective;
    QString publishedAt;
    QString fetchedAt;
    std::optional<QString> overrideRef;
    bool operator==(const ContributionRate &) const = default;
};

struct ContributionOverride {
    QString revision;
    QString actor;
    QString reason;
    std::optional<ContributionRate> rate;
    bool operator==(const ContributionOverride &) const = default;
};

struct ContributionEffect {
    QString id;
    QString target;
    QString contribution;
    QString event;
    QString rule;
    QString action;
    QString ruleVersion;
    QString requested;
    std::optional<QString> actual;
    std::optional<QString> cap;
    std::optional<QString> rounding;
    std::optional<QString> originalEffect;
    bool operator==(const ContributionEffect &) const = default;
};

struct ContributionCalculation {
    QStringList matchedRules;
    QStringList excludedRules;
    QStringList modifiers;
    std::optional<ContributionRate> rate;
    std::optional<ContributionOverride> override;
    QList<ContributionEffect> intended;
    bool operator==(const ContributionCalculation &) const = default;
};

struct ContributionDetail {
    ContributionSummary summary;
    ContributionCalculation calculation;
    QList<ContributionEffect> applied;
    bool operator==(const ContributionDetail &) const = default;
};

class ContributionListModel : public QObject {
    Q_OBJECT

  public:
    explicit ContributionListModel(QObject *parent = nullptr);

    // An injected observation supplies the entire ordered list and its details.
    void acceptSnapshot(const QList<ContributionDetail> &sample);
    QList<ContributionSummary> rows() const;
    std::optional<ContributionDetail> detail(const QString &id) const;

  signals:
    void changed();

  private:
    QList<ContributionDetail> sample_;
};

} // namespace subathon::desktop
