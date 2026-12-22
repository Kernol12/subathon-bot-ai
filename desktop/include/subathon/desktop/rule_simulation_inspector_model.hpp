// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/milestone_command_preview_model.hpp"
#include "subathon/desktop/modifier_instance_model.hpp"
#include "subathon/desktop/rule_editor_model.hpp"

namespace subathon::desktop {

struct RuleSimulationInput {
    QString eventId;
    RuleEventType event;
    QStringList capturedContext;
    std::optional<QString> sourceActor;
    bool operator==(const RuleSimulationInput &) const = default;
};

enum class RuleSkipKind { Group, Tie, Exclusion };

struct RuleSkippedMatch {
    QString rule;
    RuleSkipKind reason;
    QString explanation;
    bool operator==(const RuleSkippedMatch &) const = default;
};

// Requested and applied records are separate, each with its own supplied value.
struct RuleSimulatedEffect {
    QString id;
    QString target;
    QString rule;
    QString action;
    QString version;
    QString value;
    bool operator==(const RuleSimulatedEffect &) const = default;
};

struct RuleSimulatedMessage {
    QString text;
    MilestoneSender sender;
    bool operator==(const RuleSimulatedMessage &) const = default;
};

struct RuleGeneratedEvent {
    QString id;
    QString name;
    RuleEventType event;
    QString parent;
    QString root;
    bool operator==(const RuleGeneratedEvent &) const = default;
};

enum class RuleChainLimitKind { Depth, Count };

struct RuleLimitDiagnostic {
    RuleChainLimitKind kind;
    QString limit;
    QString observed;
    QString detail;
    bool operator==(const RuleLimitDiagnostic &) const = default;
};

struct RuleSimulationReport {
    RuleSimulationInput input;
    QStringList matches;
    QStringList winners;
    QList<RuleSkippedMatch> skipped;
    QList<RuleWarning> warnings;
    QList<ModifierInstanceRef> modifiers;
    QList<RuleSimulatedEffect> requested;
    QList<RuleSimulatedEffect> applied;
    QList<MilestoneGroupDisposition> milestones;
    QList<RuleSimulatedMessage> messages;
    QList<RuleGeneratedEvent> generated;
    QList<RuleLimitDiagnostic> limits;
    bool operator==(const RuleSimulationReport &) const = default;
};

class RuleSimulationSource {
  public:
    virtual ~RuleSimulationSource() = default;
    virtual RuleSimulationReport simulate(const RuleSimulationInput &input) = 0;
};

class RuleSimulationInspectorModel : public QObject {
    Q_OBJECT

  public:
    explicit RuleSimulationInspectorModel(RuleSimulationSource &source, QObject *parent = nullptr);

    // Request a scripted inspection. Its reply changes only the inspector view.
    void run(const RuleSimulationInput &input);
    std::optional<RuleSimulationReport> view() const;

  signals:
    void changed();

  private:
    RuleSimulationSource &source_;
    std::optional<RuleSimulationReport> view_;
};

} // namespace subathon::desktop
