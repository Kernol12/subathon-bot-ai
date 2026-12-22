// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/milestone_action_queue_model.hpp"

#include <variant>

namespace subathon::desktop {

struct RuleEventType {
    QString type;
    QString schema;
    bool operator==(const RuleEventType &) const = default;
};

struct RuleTrigger {
    QString kind;
    RuleEventType event;
    bool operator==(const RuleTrigger &) const = default;
};

enum class RuleGroupKind { All, Any, Not };
enum class RuleFieldSource { Event, Context };

struct RuleFieldCondition {
    RuleFieldSource source;
    QString field;
    QString type;
    QString comparison;
    QString operand;
    bool operator==(const RuleFieldCondition &) const = default;
};

struct RuleMoneyCondition {
    RuleFieldSource source;
    QString field;
    QString comparison;
    QString amount;
    QString currency;
    bool operator==(const RuleMoneyCondition &) const = default;
};

struct RuleCondition {
    std::variant<RuleGroupKind, RuleFieldCondition, RuleMoneyCondition> predicate;
    QList<RuleCondition> children; // Populated by groups.
    bool operator==(const RuleCondition &) const = default;
};

enum class RuleActionKind {
    TimeChange,
    ScoreChange,
    CounterChange,
    ActivateModifier,
    ExtendModifier,
    TerminateModifier,
    ChatMessage,
    Announcement,
    Animation,
    TimerControl,
    NamedEvent,
    ConnectorAction
};

struct RuleActionOption {
    RuleActionKind kind;
    QString label;
    bool operator==(const RuleActionOption &) const = default;
};

struct RuleActionParameter {
    QString name;
    QString type;
    QString value;
    bool operator==(const RuleActionParameter &) const = default;
};

struct RuleAction {
    RuleActionKind kind;
    QList<RuleActionParameter> parameters;
    std::optional<MilestoneSender> sender;
    bool operator==(const RuleAction &) const = default;
};

struct RuleExecutionLimit {
    QString name;
    QString value;
    bool operator==(const RuleExecutionLimit &) const = default;
};

struct RuleDefinition {
    QString id;
    QString version;
    QString name;
    QString description;
    bool enabled;
    QList<RuleTrigger> triggers;
    RuleCondition condition;
    QString priority;
    std::optional<QString> group;
    QString tieOrder;
    QStringList exclusions;
    QList<RuleAction> actions;
    QList<RuleExecutionLimit> executionLimits;
    bool operator==(const RuleDefinition &) const = default;
};

struct RuleCustomEvent {
    QString id;
    QString version;
    QString name;
    RuleEventType event;
    QStringList contexts;
    QString root;
    QString parent;
    QString depthLimit;
    QString countLimit;
    bool operator==(const RuleCustomEvent &) const = default;
};

enum class RuleWarningKind {
    EqualPriority,
    InvalidExclusion,
    InvalidReference,
    UnsupportedAction,
    Capability
};

struct RuleWarning {
    RuleWarningKind kind;
    QString subject;
    QString detail;
    std::optional<QString> winner;
    bool operator==(const RuleWarning &) const = default;
};

struct RuleEditorSnapshot {
    QList<RuleDefinition> rules;
    QList<RuleCustomEvent> customEvents;
    QList<RuleActionOption> actionOptions;
    QList<RuleWarning> warnings;
    bool operator==(const RuleEditorSnapshot &) const = default;
};

class RuleEditorModel : public QObject {
    Q_OBJECT

  public:
    explicit RuleEditorModel(QObject *parent = nullptr);

    // The scripted observation supplies every saved version, choice and warning in display order.
    void acceptSnapshot(const RuleEditorSnapshot &snapshot);
    std::optional<RuleEditorSnapshot> view() const;

  signals:
    void changed();

  private:
    std::optional<RuleEditorSnapshot> view_;
};

} // namespace subathon::desktop
