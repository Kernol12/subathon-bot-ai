// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/rate_status_model.hpp"

#include <variant>

namespace subathon::desktop {

struct RateReportingCurrencyDraft {
    QString currency{};
    bool operator==(const RateReportingCurrencyDraft &) const = default;
};

struct RateScheduleDraft {
    QString interval{};
    bool operator==(const RateScheduleDraft &) const = default;
};

struct RateManualSyncDraft {
    bool operator==(const RateManualSyncDraft &) const = default;
};

struct RateOverrideDraft {
    QString from{};
    QString to{};
    QString rate{};
    RateOverrideKind kind{RateOverrideKind::Unknown};
    std::optional<QString> replaces{};
    bool operator==(const RateOverrideDraft &) const = default;
};

struct RateOverrideRemovalDraft {
    QString from{};
    QString to{};
    QString reference{};
    bool operator==(const RateOverrideRemovalDraft &) const = default;
};

struct RateHistoricalRateDraft {
    QString from{};
    QString to{};
    QString date{};
    QString rate{};
    QString source{};
    bool operator==(const RateHistoricalRateDraft &) const = default;
};

using RateCommandDraft =
    std::variant<RateReportingCurrencyDraft, RateScheduleDraft, RateManualSyncDraft,
                 RateOverrideDraft, RateOverrideRemovalDraft, RateHistoricalRateDraft>;

struct RateCommandRequest {
    QString operationId{};
    QString expectedVersion{};
    RateCommandDraft draft{};
    bool operator==(const RateCommandRequest &) const = default;
};

struct RatePairChange {
    QString from{};
    QString to{};
    std::optional<QString> before{};
    std::optional<QString> after{};
    bool operator==(const RatePairChange &) const = default;
};

struct RatePinConflict {
    QString from{};
    QString to{};
    QString reference{};
    QString detail{};
    bool operator==(const RatePinConflict &) const = default;
};

enum class RateConversionState { Unknown, Converted, Unconverted };
enum class RateTotalCompleteness { Unknown, Complete, Partial };

struct RatePreviewAmount {
    QString label{};
    QString originalAmount{};
    QString originalCurrency{};
    std::optional<QString> convertedAmount{};
    std::optional<QString> conversionSource{};
    RateConversionState state{RateConversionState::Unknown};
    bool operator==(const RatePreviewAmount &) const = default;
};

struct RatePreviewTotal {
    QString label{};
    std::optional<QString> amount{};
    QString currency{};
    RateTotalCompleteness completeness{RateTotalCompleteness::Unknown};
    bool operator==(const RatePreviewTotal &) const = default;
};

struct RateCommandNotice {
    QString subject{};
    QString detail{};
    bool operator==(const RateCommandNotice &) const = default;
};

struct RateCommandPreview {
    RateCommandDraft draft{};
    std::optional<QList<RatePairChange>> affectedRates{};
    std::optional<QList<RatePinConflict>> conflicts{};
    std::optional<QList<RatePreviewAmount>> amounts{};
    std::optional<QList<RatePreviewTotal>> totals{};
    QList<RateCommandNotice> notices{};
    bool operator==(const RateCommandPreview &) const = default;
};

struct RateSaveConflict {
    QString version{};
    std::optional<RateCommandDraft> current{};
    bool operator==(const RateSaveConflict &) const = default;
};

enum class RateSaveOutcome { NotReported, Accepted, ValidationRejected, Forbidden, StaleConflict };

struct RateSaveResult {
    RateSaveOutcome outcome{RateSaveOutcome::NotReported};
    std::optional<int> statusCode{};
    QString detail{};
    std::optional<QString> savedVersion{};
    std::optional<RateSaveConflict> conflict{};
    bool operator==(const RateSaveResult &) const = default;
};

class RateCommandSource {
  public:
    virtual ~RateCommandSource() = default;
    virtual RateCommandPreview preview(const RateCommandRequest &request) = 0;
    virtual RateSaveResult save(const RateCommandRequest &request) = 0;
};

class RateCommandPreviewModel : public QObject {
    Q_OBJECT

  public:
    // The source is borrowed and must outlive this model.
    explicit RateCommandPreviewModel(RateCommandSource &source, QObject *parent = nullptr);

    void showPreview(const RateCommandRequest &request);
    std::optional<RateCommandPreview> preview() const;
    // Save the original request even if the reply shows a revised draft.
    void requestSave();
    std::optional<RateSaveResult> result() const;

  signals:
    void changed();

  private:
    struct ShownPreview {
        RateCommandRequest request{};
        RateCommandPreview reply{};
    };

    RateCommandSource &source_;
    std::optional<ShownPreview> shown_{};
    std::optional<RateSaveResult> result_{};
};

} // namespace subathon::desktop
