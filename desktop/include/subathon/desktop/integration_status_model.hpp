// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>

#include <optional>

namespace subathon::desktop {

enum class IntegrationProvider { Twitch, StreamElements };
enum class IntegrationSupport { Unknown, Unsupported, Supported };
enum class IntegrationHealth { Unknown, Disconnected, Connecting, Connected };
enum class IntegrationGap { Unknown, Open, Unrecoverable, Recovered, None };
enum class IntegrationEventField {
    SourceTimestamp,
    ActorId,
    ActorDisplayName,
    Money,
    PaymentEvidence,
    DeliveryId,
    EventId,
    ActivityId,
    PaymentId,
    RefundTarget
};

struct IntegrationFieldCapability {
    IntegrationEventField field{};
    IntegrationSupport support{IntegrationSupport::Unknown};
    bool operator==(const IntegrationFieldCapability &) const = default;
};

struct IntegrationEventCapability {
    QString name;
    IntegrationSupport support{IntegrationSupport::Unknown};
    QList<IntegrationFieldCapability> fields;
    bool operator==(const IntegrationEventCapability &) const = default;
};

struct IntegrationFeatures {
    IntegrationSupport history{IntegrationSupport::Unknown};
    IntegrationSupport gapReplay{IntegrationSupport::Unknown};
    IntegrationSupport refunds{IntegrationSupport::Unknown};
    IntegrationSupport sendChat{IntegrationSupport::Unknown};
    bool operator==(const IntegrationFeatures &) const = default;
};

enum class IntegrationEvidencePolicy {
    AcceptWithEvidenceLabel,
    RequireReview,
    RecordWithoutProgression
};
enum class IntegrationCatchUpPolicy { Review, ApplyAutomatically, RecordWithoutCredit };
enum class IntegrationFirstConnectionMode { NewSupportOnly, ImportFromDate };

struct IntegrationFirstConnection {
    IntegrationFirstConnectionMode mode;
    QString startDate;
    bool operator==(const IntegrationFirstConnection &) const = default;
};

struct IntegrationProviderStatus {
    IntegrationProvider provider{};
    QList<IntegrationEventCapability> events;
    IntegrationFeatures features;
    IntegrationHealth health{IntegrationHealth::Unknown};
    IntegrationGap gap{IntegrationGap::Unknown};
    std::optional<IntegrationEvidencePolicy> evidence;
    std::optional<IntegrationCatchUpPolicy> catchUp;
    std::optional<IntegrationFirstConnection> firstConnection;
    bool operator==(const IntegrationProviderStatus &) const = default;
};

struct IntegrationSupportSources {
    QString supportName;
    QList<IntegrationProvider> candidates;
    QList<IntegrationProvider> authoritative;
    bool operator==(const IntegrationSupportSources &) const = default;
};

struct IntegrationSourceSelection {
    QList<IntegrationSupportSources> overlaps;
    bool operator==(const IntegrationSourceSelection &) const = default;
};

struct IntegrationStatusSnapshot {
    QString version;
    QList<IntegrationProviderStatus> providers;
    std::optional<IntegrationSourceSelection> sourceSelection;
    bool operator==(const IntegrationStatusSnapshot &) const = default;
};

class IntegrationStatusModel : public QObject {
    Q_OBJECT

  public:
    explicit IntegrationStatusModel(QObject *parent = nullptr);

    // Each observation replaces all saved choices, including any now absent.
    void acceptSnapshot(const IntegrationStatusSnapshot &snapshot);
    std::optional<IntegrationStatusSnapshot> view() const;

  signals:
    void changed();

  private:
    std::optional<IntegrationStatusSnapshot> view_;
};

} // namespace subathon::desktop
