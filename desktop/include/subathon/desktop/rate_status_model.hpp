// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace subathon::desktop {

enum class RateSyncState { Unknown, NeverSucceeded, Succeeded, Failed };
enum class RateWarning { Unknown, Clear, Due };
enum class RateQuota { Unknown, NotPublished };
enum class RateFallback { Unknown, Disabled };
enum class RateOverrideKind { Unknown, Temporary, Pinned };

struct RateSyncFailure {
    QString detail{};
    std::optional<QString> failedAt{};
    std::optional<QString> nextRetry{};
    bool operator==(const RateSyncFailure &) const = default;
};

struct RateSyncStatus {
    RateSyncState state{RateSyncState::Unknown};
    std::optional<QString> interval{};
    std::optional<QString> lastSuccessfulFetch{};
    std::optional<QString> nextScheduledFetch{};
    std::optional<RateSyncFailure> failure{};
    bool operator==(const RateSyncStatus &) const = default;
};

// The server supplies both ages and warning decisions independently.
struct RateFreshness {
    std::optional<QString> fetchAge{};
    std::optional<QString> publicationAge{};
    std::optional<QString> fetchWarningAfter{};
    std::optional<QString> publicationWarningAfter{};
    RateWarning fetchWarning{RateWarning::Unknown};
    RateWarning publicationWarning{RateWarning::Unknown};
    bool operator==(const RateFreshness &) const = default;
};

struct RateUsage {
    std::optional<QString> localRequests{};
    std::optional<QString> localSince{};
    RateQuota authoritative{RateQuota::Unknown};
    std::optional<QString> providerLimit{};
    bool operator==(const RateUsage &) const = default;
};

struct RateManualOverride {
    QString reference{};
    RateOverrideKind kind{RateOverrideKind::Unknown};
    std::optional<QString> setAt{};
    bool operator==(const RateManualOverride &) const = default;
};

struct RateEntry {
    QString from{};
    QString to{};
    std::optional<QString> fetchedRate{};
    std::optional<QString> effectiveRate{};
    std::optional<QString> source{};
    std::optional<QString> rateTimestamp{};
    std::optional<QString> fetchedAt{};
    std::optional<RateManualOverride> manualOverride{};
    bool operator==(const RateEntry &) const = default;
};

struct RateStatusSnapshot {
    QString version{};
    std::optional<QString> reportingCurrency{};
    RateSyncStatus sync{};
    RateFreshness freshness{};
    RateUsage usage{};
    RateFallback fallback{RateFallback::Unknown};
    std::optional<QList<RateEntry>> rates{};
    std::optional<QStringList> missingCurrencies{};
    bool operator==(const RateStatusSnapshot &) const = default;
};

class RateStatusModel : public QObject {
    Q_OBJECT

  public:
    explicit RateStatusModel(QObject *parent = nullptr);

    void acceptSnapshot(const RateStatusSnapshot &snapshot);
    std::optional<RateStatusSnapshot> view() const;

  signals:
    void changed();

  private:
    std::optional<RateStatusSnapshot> view_{};
};

} // namespace subathon::desktop
