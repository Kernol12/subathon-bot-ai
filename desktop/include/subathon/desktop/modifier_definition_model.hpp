// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

namespace subathon::desktop {

enum class ModifierClock { ActiveSubathon, RealElapsed };
enum class ModifierOperator { Multiply, AddBonuses, Highest, Lowest, Priority };
enum class ModifierReactivation { Extend, Restart, Replace, Ignore };
enum class ModifierScope { IncludeTriggering, SubsequentOnly };

// One target (time, score or a specific counter) with both levels of stacking.
struct ModifierTarget {
    QString target;
    QString group;
    ModifierOperator groupOperator;
    ModifierOperator targetOperator;
    QString memberPriority;
    QString memberTieRank;
    QString groupPriority;
    QString groupTieRank;
    bool operator==(const ModifierTarget &) const = default;
};

struct ModifierDefinition {
    QString id;
    QString version;
    QString name;
    QList<ModifierTarget> targets;
    QStringList predicates;
    QString factor;
    QString duration;
    ModifierClock clock;
    QString activationSource;
    QStringList triggers;
    ModifierScope scope;
    bool activationEvent;
    bool expiryEvent;
    bool postFinish;
    ModifierReactivation reactivation;
    bool operator==(const ModifierDefinition &) const = default;
};

class ModifierDefinitionModel : public QObject {
    Q_OBJECT

  public:
    explicit ModifierDefinitionModel(QObject *parent = nullptr);

    // Replace the ordered definitions for future activations. Existing captures are separate.
    void acceptSnapshot(const QList<ModifierDefinition> &sample);
    QList<ModifierDefinition> view() const;

  signals:
    void changed();

  private:
    QList<ModifierDefinition> view_;
};

} // namespace subathon::desktop
