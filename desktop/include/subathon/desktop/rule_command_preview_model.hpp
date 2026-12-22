// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/rule_editor_model.hpp"

namespace subathon::desktop {

using RuleEdit = std::variant<RuleDefinition, RuleCustomEvent>;

struct RuleSaveRequest {
    QString operationId;
    QString expectedVersion;
    RuleEdit draft;
    bool operator==(const RuleSaveRequest &) const = default;
};

struct RuleGroupWinner {
    QString group;
    QString winner;
    bool operator==(const RuleGroupWinner &) const = default;
};

struct RuleExclusionWinner {
    QString winner;
    QStringList excluded;
    bool operator==(const RuleExclusionWinner &) const = default;
};

struct RuleEditPreview {
    RuleEdit draft;
    QList<RuleGroupWinner> groupWinners;
    QList<RuleExclusionWinner> exclusionWinners;
    QList<RuleWarning> warnings;
    bool operator==(const RuleEditPreview &) const = default;
};

struct RuleSaveConflict {
    QString version;
    RuleEditPreview current;
    bool operator==(const RuleSaveConflict &) const = default;
};

enum class RuleSaveOutcome { Accepted, ValidationRejected, Forbidden, StaleConflict };

struct RuleSaveResult {
    RuleSaveOutcome outcome;
    std::optional<int> statusCode;
    QString detail;
    std::optional<QString> savedVersion;
    std::optional<RuleSaveConflict> conflict;
    bool operator==(const RuleSaveResult &) const = default;
};

class RuleCommandSource {
  public:
    virtual ~RuleCommandSource() = default;
    virtual RuleEditPreview preview(const RuleSaveRequest &request) = 0;
    virtual RuleSaveResult save(const RuleSaveRequest &request) = 0;
};

class RuleCommandPreviewModel : public QObject {
    Q_OBJECT

  public:
    explicit RuleCommandPreviewModel(RuleCommandSource &source, QObject *parent = nullptr);

    // Display the scripted preview and retain the exact request for an explicit save.
    void showPreview(const RuleSaveRequest &request);
    std::optional<RuleEditPreview> preview() const;
    // The feedback stays alongside the shown preview. Saved versions arrive by editor snapshot.
    void requestSave();
    std::optional<RuleSaveResult> result() const;

  signals:
    void changed();

  private:
    struct ShownPreview {
        RuleSaveRequest request;
        RuleEditPreview reply;
    };

    RuleCommandSource &source_;
    std::optional<ShownPreview> shown_;
    std::optional<RuleSaveResult> result_;
};

} // namespace subathon::desktop
