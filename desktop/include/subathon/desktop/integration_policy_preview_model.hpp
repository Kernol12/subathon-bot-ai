// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/integration_status_model.hpp"

#include <variant>

namespace subathon::desktop {

struct IntegrationEvidenceDraft {
    IntegrationProvider provider;
    IntegrationEvidencePolicy policy;
    bool operator==(const IntegrationEvidenceDraft &) const = default;
};

struct IntegrationCatchUpDraft {
    IntegrationProvider provider;
    IntegrationCatchUpPolicy policy;
    bool operator==(const IntegrationCatchUpDraft &) const = default;
};

struct IntegrationFirstConnectionDraft {
    IntegrationProvider provider;
    IntegrationFirstConnection policy;
    bool operator==(const IntegrationFirstConnectionDraft &) const = default;
};

using IntegrationPolicyDraft =
    std::variant<IntegrationEvidenceDraft, IntegrationSourceSelection, IntegrationCatchUpDraft,
                 IntegrationFirstConnectionDraft>;

struct IntegrationPolicyRequest {
    QString operationId;
    QString expectedVersion;
    IntegrationPolicyDraft draft;
    bool operator==(const IntegrationPolicyRequest &) const = default;
};

struct IntegrationPolicyNotice {
    QString subject;
    QString detail;
    bool operator==(const IntegrationPolicyNotice &) const = default;
};

struct IntegrationPolicyPreview {
    IntegrationPolicyDraft draft;
    QList<IntegrationPolicyNotice> notices;
    bool operator==(const IntegrationPolicyPreview &) const = default;
};

struct IntegrationSaveConflict {
    QString version;
    IntegrationPolicyDraft current;
    bool operator==(const IntegrationSaveConflict &) const = default;
};

enum class IntegrationSaveOutcome { Accepted, ValidationRejected, Forbidden, StaleConflict };

struct IntegrationSaveResult {
    IntegrationSaveOutcome outcome;
    std::optional<int> statusCode;
    QString detail;
    std::optional<QString> savedVersion;
    std::optional<IntegrationSaveConflict> conflict;
    bool operator==(const IntegrationSaveResult &) const = default;
};

class IntegrationPolicySource {
  public:
    virtual ~IntegrationPolicySource() = default;
    virtual IntegrationPolicyPreview preview(const IntegrationPolicyRequest &request) = 0;
    virtual IntegrationSaveResult save(const IntegrationPolicyRequest &request) = 0;
};

class IntegrationPolicyPreviewModel : public QObject {
    Q_OBJECT

  public:
    // The source is borrowed and must outlive this model.
    explicit IntegrationPolicyPreviewModel(IntegrationPolicySource &source,
                                           QObject *parent = nullptr);

    void showPreview(const IntegrationPolicyRequest &request);
    std::optional<IntegrationPolicyPreview> preview() const;
    // Save the original request even when the server returned a revised draft.
    void requestSave();
    std::optional<IntegrationSaveResult> result() const;

  signals:
    void changed();

  private:
    struct ShownPreview {
        IntegrationPolicyRequest request;
        IntegrationPolicyPreview reply;
    };

    IntegrationPolicySource &source_;
    std::optional<ShownPreview> shown_;
    std::optional<IntegrationSaveResult> result_;
};

} // namespace subathon::desktop
