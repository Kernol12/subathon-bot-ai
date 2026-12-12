// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/modifier_definition_model.hpp"

#include <optional>
#include <variant>

namespace subathon::desktop {

enum class ModifierState { Active, Expired, Unknown, Recovery };

struct ModifierInstanceRef {
    QString id;
    QString revision;
    bool operator==(const ModifierInstanceRef &) const = default;
};

struct ModifierInstance {
    ModifierInstanceRef instance;
    ModifierDefinition captured;
    std::optional<QString> remaining;
    ModifierState state;
    bool displayVisible;
    bool operator==(const ModifierInstance &) const = default;
};

struct ModifierCalculation {
    ModifierTarget rule;
    QStringList memberTerms;
    QString groupFactor;
    QStringList groupTerms;
    QString finalFactor;
    bool operator==(const ModifierCalculation &) const = default;
};

struct ModifierArrival {
    QString contribution;
    ModifierInstanceRef instance;
    QString definitionVersion;
    ModifierCalculation calculation;
    QString requested;
    bool operator==(const ModifierArrival &) const = default;
};

struct ModifierContext {
    QList<ModifierArrival> pending;
    QStringList creditedEffects;
    bool operator==(const ModifierContext &) const = default;
};

struct ModifierSnapshot {
    QString observedAt;
    QString clockSituation;
    QList<ModifierInstance> instances;
    std::optional<QStringList> updateHistory;
    ModifierContext context;
    bool operator==(const ModifierSnapshot &) const = default;
};

class ModifierInstanceModel : public QObject {
    Q_OBJECT

  public:
    explicit ModifierInstanceModel(QObject *parent = nullptr);

    // Only complete server observations advance the display. Visibility never controls state.
    void acceptSnapshot(const ModifierSnapshot &sample);
    std::optional<ModifierSnapshot> view() const;

  signals:
    void changed();

  private:
    std::optional<ModifierSnapshot> view_;
};

struct KeepModifierRemaining {
    bool operator==(const KeepModifierRemaining &) const = default;
};

struct RestartModifier {
    bool operator==(const RestartModifier &) const = default;
};

struct SetModifierRemaining {
    QString duration;
    bool operator==(const SetModifierRemaining &) const = default;
};

using ModifierDurationChoice =
    std::variant<KeepModifierRemaining, RestartModifier, SetModifierRemaining>;

struct ModifierSelection {
    ModifierInstanceRef instance;
    QString definition;
    QString version;
    bool operator==(const ModifierSelection &) const = default;
};

struct UpdateModifierInstances {
    QList<ModifierSelection> selected;
    ModifierDurationChoice duration;
    bool operator==(const UpdateModifierInstances &) const = default;
};

struct ModifierCommandRequest {
    QString operationId;
    QString expectedRevision;
    std::variant<ModifierDefinition, UpdateModifierInstances> command;
    bool operator==(const ModifierCommandRequest &) const = default;
};

struct ModifierDefinitionPreview {
    ModifierDefinition before;
    ModifierDefinition after;
    bool operator==(const ModifierDefinitionPreview &) const = default;
};

struct ModifierUpdatePreview {
    QList<ModifierInstance> before;
    QList<ModifierInstance> after;
    ModifierDurationChoice duration;
    bool operator==(const ModifierUpdatePreview &) const = default;
};

struct ModifierPreview {
    std::variant<ModifierDefinitionPreview, ModifierUpdatePreview> change;
    ModifierContext preserved;
    bool operator==(const ModifierPreview &) const = default;
};

struct ModifierConflict {
    QString revision;
    ModifierPreview current;
    bool operator==(const ModifierConflict &) const = default;
};

enum class ModifierOutcome { Current, Rejected, Stale };

struct ModifierCommandResult {
    ModifierOutcome outcome;
    std::optional<int> statusCode;
    QString detail;
    std::optional<ModifierConflict> conflict;
    bool operator==(const ModifierCommandResult &) const = default;
};

// Both replies come from the injected source. Neither changes the observed snapshots.
class ModifierCommandSource {
  public:
    virtual ~ModifierCommandSource() = default;
    virtual ModifierPreview preview(const ModifierCommandRequest &request) = 0;
    virtual ModifierCommandResult result(const ModifierCommandRequest &request) = 0;
};

class ModifierCommandPreviewModel : public QObject {
    Q_OBJECT

  public:
    explicit ModifierCommandPreviewModel(ModifierCommandSource &source, QObject *parent = nullptr);

    // Replace the request and shown preview together, clearing earlier feedback.
    void showPreview(const ModifierCommandRequest &request);
    std::optional<ModifierPreview> preview() const;
    // Submit the shown request unchanged. A conflict belongs alongside the original preview.
    void requestResult();
    std::optional<ModifierCommandResult> result() const;

  signals:
    void changed();

  private:
    struct ShownPreview {
        ModifierCommandRequest request;
        ModifierPreview reply;
    };

    ModifierCommandSource &source_;
    std::optional<ShownPreview> shown_;
    std::optional<ModifierCommandResult> result_;
};

} // namespace subathon::desktop
