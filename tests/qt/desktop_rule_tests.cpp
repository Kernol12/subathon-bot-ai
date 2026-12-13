// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/rule_command_preview_model.hpp"
#include "subathon/desktop/rule_simulation_inspector_model.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>

#include <tuple>

namespace {

using namespace subathon::desktop;
using namespace Qt::StringLiterals;

QJsonObject fixture(const char *fileName) {
    QFile file(QStringLiteral(SUBATHON_DESKTOP_RULE_FIXTURES "/") + QString::fromLatin1(fileName));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Cannot open rule fixture %s", fileName);
    const auto document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        qFatal("Invalid rule fixture %s", fileName);
    return document.object();
}

QString text(const QJsonValue &value) {
    if (!value.isString())
        qFatal("Expected rule fixture string");
    return value.toString();
}

std::optional<QString> optionalText(const QJsonValue &value) {
    return value.isNull() ? std::nullopt : std::optional{text(value)};
}

QJsonArray array(const QJsonValue &value) {
    if (!value.isArray())
        qFatal("Expected rule fixture array");
    return value.toArray();
}

template <typename Decode> auto entries(const QJsonValue &value, Decode decode) {
    QList<decltype(decode(QJsonValue{}))> result;
    for (const auto entry : array(value))
        result.append(decode(entry));
    return result;
}

QStringList strings(const QJsonValue &value) { return entries(value, text); }

template <typename Kind> Kind named(const QJsonValue &value, const QStringList &names) {
    const auto index = names.indexOf(text(value));
    if (index < 0)
        qFatal("Unrecognised rule fixture tag %s", qPrintable(text(value)));
    return static_cast<Kind>(index);
}

RuleActionKind actionKind(const QJsonValue &value) {
    return named<RuleActionKind>(value, {"TimeChange", "ScoreChange", "CounterChange",
                                         "ActivateModifier", "ExtendModifier", "TerminateModifier",
                                         "ChatMessage", "Announcement", "Animation", "TimerControl",
                                         "NamedEvent", "ConnectorAction"});
}

MilestoneSender sender(const QJsonValue &value) {
    return named<MilestoneSender>(value, {"Default", "Bot", "Broadcaster"});
}

RuleEventType eventType(const QJsonValue &value) {
    const auto fields = array(value);
    return {text(fields.at(0)), text(fields.at(1))};
}

RuleCondition condition(const QJsonValue &value) {
    const auto node = array(value);
    const auto tag = text(node.at(0));
    const auto fields = array(node.at(1));
    if (tag == u"Money") {
        const auto source = named<RuleFieldSource>(fields.at(0), {"Event", "Context"});
        return {RuleMoneyCondition{source, text(fields.at(1)), text(fields.at(2)),
                                   text(fields.at(3)), text(fields.at(4))},
                {}};
    }
    if (tag == u"Event" || tag == u"Context") {
        const auto source = named<RuleFieldSource>(node.at(0), {"Event", "Context"});
        return {RuleFieldCondition{source, text(fields.at(0)), text(fields.at(1)),
                                   text(fields.at(2)), text(fields.at(3))},
                {}};
    }
    return {named<RuleGroupKind>(node.at(0), {"All", "Any", "Not"}),
            entries(node.at(1), condition)};
}

RuleAction action(const QJsonValue &value) {
    const auto fields = array(value);
    const auto parameters = entries(fields.at(1), [](const QJsonValue &parameter) {
        const auto triple = array(parameter);
        return RuleActionParameter{text(triple.at(0)), text(triple.at(1)), text(triple.at(2))};
    });
    const auto choice = fields.at(2);
    return {actionKind(fields.at(0)), parameters,
            choice.isNull() ? std::nullopt : std::optional{sender(choice)}};
}

RuleSimulationInput simulationInput(const QJsonValue &value) {
    const auto fields = array(value);
    return {text(fields.at(0)), eventType(fields.at(1)), strings(fields.at(2)),
            optionalText(fields.at(3))};
}

RuleSimulatedEffect effect(const QJsonValue &value) {
    const auto fields = array(value);
    return {text(fields.at(0)), text(fields.at(1)), text(fields.at(2)),
            text(fields.at(3)), text(fields.at(4)), text(fields.at(5))};
}

// Only fixture references are resolved here. All model decisions are supplied records.
class Fixtures {
  public:
    RuleEditorSnapshot snapshot(const QString &accepted = {}) const {
        auto ruleKeys = strings(editor_["ruleOrder"]);
        auto eventKeys = strings(editor_["eventOrder"]);
        if (accepted == u"rule")
            ruleKeys[0] = text(commands_[accepted].toObject()["saved"]);
        if (accepted == u"event")
            eventKeys[0] = text(commands_[accepted].toObject()["saved"]);
        RuleEditorSnapshot sample;
        for (const auto &key : ruleKeys)
            sample.rules.append(rule(key));
        for (const auto &key : eventKeys)
            sample.customEvents.append(customEvent(key));
        sample.actionOptions = entries(editor_["options"], [](const QJsonValue &entry) {
            const auto fields = array(entry);
            return RuleActionOption{actionKind(fields.at(0)), text(fields.at(1))};
        });
        sample.warnings = warnings(editor_["warningOrder"]);
        return sample;
    }

    RuleSaveRequest request(const QString &kind, bool invalid = false) const {
        const auto fields = array(commands_[kind].toObject()[invalid ? "invalid" : "request"]);
        return {text(fields.at(0)), text(fields.at(1)), draft(kind, text(fields.at(2)))};
    }

    RuleEditPreview preview(const QString &kind, const QString &key = u"preview"_s) const {
        const auto fields = array(commands_[kind].toObject()[key]);
        return {draft(kind, text(fields.at(0))),
                entries(fields.at(1),
                        [](const QJsonValue &entry) {
                            const auto pair = array(entry);
                            return RuleGroupWinner{text(pair.at(0)), text(pair.at(1))};
                        }),
                entries(fields.at(2),
                        [](const QJsonValue &entry) {
                            const auto pair = array(entry);
                            return RuleExclusionWinner{text(pair.at(0)), strings(pair.at(1))};
                        }),
                warnings(fields.at(3))};
    }

    RuleSaveResult result(const QString &kind, const QString &outcome) const {
        const auto fields = array(commands_[kind].toObject()["results"].toObject()[outcome]);
        const auto status = fields.at(1);
        if (!status.isNull() && !status.isDouble())
            qFatal("Invalid fixture status code");
        std::optional<RuleSaveConflict> conflict;
        if (outcome == u"stale")
            conflict = RuleSaveConflict{text(fields.at(4)), preview(kind, u"current"_s)};
        return {named<RuleSaveOutcome>(
                    fields.at(0), {"Accepted", "ValidationRejected", "Forbidden", "StaleConflict"}),
                status.isNull() ? std::nullopt : std::optional{status.toInt()}, text(fields.at(2)),
                optionalText(fields.at(3)), conflict};
    }

    RuleSimulationInput simulationRequest(const QString &key) const {
        return simulationInput(simulations_[key].toObject()["request"]);
    }

    RuleSimulationReport simulationReport(const QString &key) const {
        const auto record = simulations_[key].toObject();
        RuleSimulationReport report;
        report.input = simulationInput(record["input"]);
        report.matches = strings(record["matches"]);
        report.winners = strings(record["winners"]);
        report.skipped = entries(record["skipped"], [](const QJsonValue &entry) {
            const auto fields = array(entry);
            return RuleSkippedMatch{
                text(fields.at(0)),
                named<RuleSkipKind>(fields.at(1), {"Group", "Tie", "Exclusion"}),
                text(fields.at(2))};
        });
        report.warnings = warnings(record["warnings"]);
        report.modifiers = entries(record["modifiers"], [](const QJsonValue &entry) {
            const auto fields = array(entry);
            return ModifierInstanceRef{text(fields.at(0)), text(fields.at(1))};
        });
        report.requested = entries(record["requested"], effect);
        report.applied = entries(record["applied"], effect);
        report.milestones = entries(record["milestones"], [](const QJsonValue &entry) {
            const auto fields = array(entry);
            const auto state =
                named<MilestoneGroupState>(fields.at(1), {"Queued", "Deferred", "Skipped",
                                                          "Performed", "Held", "Interrupted"});
            return MilestoneGroupDisposition{text(fields.at(0)), state};
        });
        report.messages = entries(record["messages"], [](const QJsonValue &entry) {
            const auto fields = array(entry);
            return RuleSimulatedMessage{text(fields.at(0)), sender(fields.at(1))};
        });
        report.generated = entries(record["generated"], [](const QJsonValue &entry) {
            const auto fields = array(entry);
            return RuleGeneratedEvent{text(fields.at(0)), text(fields.at(1)),
                                      eventType(fields.at(2)), text(fields.at(3)),
                                      text(fields.at(4))};
        });
        report.limits = entries(record["limits"], [](const QJsonValue &entry) {
            const auto fields = array(entry);
            return RuleLimitDiagnostic{named<RuleChainLimitKind>(fields.at(0), {"Depth", "Count"}),
                                       text(fields.at(1)), text(fields.at(2)), text(fields.at(3))};
        });
        return report;
    }

  private:
    QJsonObject definition(const QString &section, const QString &key) const {
        const auto record = editor_[section].toObject().value(key);
        if (!record.isObject())
            qFatal("Missing rule fixture definition %s", qPrintable(key));
        const auto fields = record.toObject();
        if (!fields.contains("base"))
            return fields;
        auto assembled = definition(section, text(fields["base"]));
        for (auto field = fields.constBegin(); field != fields.constEnd(); ++field)
            if (field.key() != u"base")
                assembled.insert(field.key(), field.value());
        return assembled;
    }

    RuleDefinition rule(const QString &key) const {
        const auto record = definition(u"rules"_s, key);
        const auto identity = array(record["identity"]);
        const auto ranking = array(record["ranking"]);
        const auto triggers = entries(
            editor_["triggers"].toObject()[text(record["triggers"])], [](const QJsonValue &entry) {
                const auto pair = array(entry);
                return RuleTrigger{text(pair.at(0)), eventType(pair.at(1))};
            });
        const auto actionRecords = editor_["actions"].toObject();
        const auto actions = entries(
            editor_["actionSets"].toObject()[text(record["actions"])],
            [&actionRecords](const QJsonValue &name) { return action(actionRecords[text(name)]); });
        const auto limits = entries(
            editor_["limits"].toObject()[text(record["limits"])], [](const QJsonValue &entry) {
                const auto pair = array(entry);
                return RuleExecutionLimit{text(pair.at(0)), text(pair.at(1))};
            });
        if (!record["enabled"].isBool())
            qFatal("Expected rule fixture enabled flag");
        return {text(identity.at(0)),
                text(identity.at(1)),
                text(identity.at(2)),
                text(identity.at(3)),
                record["enabled"].toBool(),
                triggers,
                condition(editor_["conditions"].toObject()[text(record["condition"])]),
                text(ranking.at(0)),
                optionalText(ranking.at(1)),
                text(ranking.at(2)),
                strings(record["exclusions"]),
                actions,
                limits};
    }

    RuleCustomEvent customEvent(const QString &key) const {
        const auto record = definition(u"events"_s, key);
        const auto identity = array(record["identity"]);
        const auto chain = array(record["chain"]);
        return {text(identity.at(0)),       text(identity.at(1)),        text(identity.at(2)),
                eventType(record["event"]), strings(record["contexts"]), text(chain.at(0)),
                text(chain.at(1)),          text(chain.at(2)),           text(chain.at(3))};
    }

    RuleEdit draft(const QString &kind, const QString &key) const {
        if (kind == u"rule")
            return rule(key);
        return customEvent(key);
    }

    QList<RuleWarning> warnings(const QJsonValue &references) const {
        const auto records = editor_["warnings"].toObject();
        return entries(references, [&records](const QJsonValue &reference) {
            const auto fields = array(records[text(reference)]);
            return RuleWarning{
                named<RuleWarningKind>(fields.at(0),
                                       {"EqualPriority", "InvalidExclusion", "InvalidReference",
                                        "UnsupportedAction", "Capability"}),
                text(fields.at(1)), text(fields.at(2)), optionalText(fields.at(3))};
        });
    }

    const QJsonObject editor_ = fixture("editor.json");
    const QJsonObject commands_ = fixture("commands.json");
    const QJsonObject simulations_ = fixture("simulations.json");
};

class ScriptedCommand final : public RuleCommandSource {
  public:
    ScriptedCommand(const RuleEditPreview &preview, const RuleSaveResult &result)
        : preview_(preview), result_(result) {}

    RuleEditPreview preview(const RuleSaveRequest &request) override {
        previews.append(request);
        return preview_;
    }

    RuleSaveResult save(const RuleSaveRequest &request) override {
        submissions.append(request);
        return result_;
    }

    QList<RuleSaveRequest> previews;
    QList<RuleSaveRequest> submissions;

  private:
    RuleEditPreview preview_;
    RuleSaveResult result_;
};

class ScriptedSimulation final : public RuleSimulationSource {
  public:
    explicit ScriptedSimulation(const RuleSimulationReport &report) : report_(report) {}

    RuleSimulationReport simulate(const RuleSimulationInput &input) override {
        requests.append(input);
        return report_;
    }

    QList<RuleSimulationInput> requests;

  private:
    RuleSimulationReport report_;
};

class DesktopRuleTests : public QObject {
    Q_OBJECT

  private slots:
    void editor() {
        RuleEditorModel model;
        const auto saved = fixtures_.snapshot();
        model.acceptSnapshot(saved);
        QCOMPARE(model.view().value_or(RuleEditorSnapshot{}).rules, saved.rules);
    }

    void choices() {
        RuleEditorModel model;
        const auto saved = fixtures_.snapshot();
        model.acceptSnapshot(saved);
        const auto shown = model.view().value_or(RuleEditorSnapshot{});
        QCOMPARE(shown.actionOptions, saved.actionOptions);
        QCOMPARE(shown.customEvents, saved.customEvents);
        QCOMPARE(shown.rules.value(0).actions, saved.rules.at(0).actions);
    }

    void warnings() {
        RuleEditorModel model;
        const auto saved = fixtures_.snapshot();
        model.acceptSnapshot(saved);
        QCOMPARE(model.view().value_or(RuleEditorSnapshot{}).warnings, saved.warnings);
    }

    void preview() {
        const auto saved = fixtures_.snapshot();
        const auto request = fixtures_.request(u"rule"_s);
        const auto expected = fixtures_.preview(u"rule"_s);
        ScriptedCommand source(expected, fixtures_.result(u"rule"_s, u"accepted"_s));
        RuleEditorModel editor;
        RuleCommandPreviewModel model(source);
        editor.acceptSnapshot(saved);

        model.showPreview(request);

        QCOMPARE(model.preview(), std::optional{expected});
        QCOMPARE(source.previews, QList{request});
        QVERIFY(source.submissions.isEmpty());
        QVERIFY(!model.result().has_value());
        QCOMPARE(editor.view(), std::optional{saved});
    }

    void save_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QString>("outcome");
        for (const auto &kind : {u"rule"_s, u"event"_s})
            for (const auto &outcome : {u"accepted"_s, u"rejected"_s, u"forbidden"_s, u"stale"_s})
                QTest::newRow(qPrintable(kind + u'-' + outcome)) << kind << outcome;
    }

    void save() {
        QFETCH(QString, kind);
        QFETCH(QString, outcome);
        const auto saved = fixtures_.snapshot();
        const bool invalid = outcome == u"rejected";
        const auto request = fixtures_.request(kind, invalid);
        const auto expected = fixtures_.preview(kind, invalid ? u"invalidPreview"_s : u"preview"_s);
        const auto feedback = fixtures_.result(kind, outcome);
        ScriptedCommand source(expected, feedback);
        RuleEditorModel editor;
        RuleCommandPreviewModel model(source);
        editor.acceptSnapshot(saved);

        model.showPreview(request);
        const auto beforePreview = model.preview();
        const auto beforeEditor = editor.view();
        const auto earlySubmissions = source.submissions;
        const auto earlyResult = model.result();
        model.requestSave();

        QCOMPARE(model.result(), std::optional{feedback});
        QCOMPARE(source.previews, QList{request});
        QCOMPARE(source.submissions, QList{request});
        QVERIFY(earlySubmissions.isEmpty());
        QVERIFY(!earlyResult.has_value());
        QCOMPARE(beforePreview, std::optional{expected});
        QCOMPARE(model.preview(), beforePreview);
        QCOMPARE(beforeEditor, std::optional{saved});
        QCOMPARE(editor.view(), beforeEditor);

        if (outcome == u"accepted") {
            const auto updated = fixtures_.snapshot(kind);
            editor.acceptSnapshot(updated);
            QCOMPARE(editor.view(), std::optional{updated});
        }
    }

    void simulation_data() {
        QTest::addColumn<QString>("example");
        for (const auto *tag : {"tie", "invalid-exclusion", "unsupported"})
            QTest::newRow(tag) << QString::fromLatin1(tag);
    }

    void simulation() {
        QFETCH(QString, example);
        const auto saved = fixtures_.snapshot();
        const auto request = fixtures_.request(u"rule"_s);
        const auto preview = fixtures_.preview(u"rule"_s);
        const auto feedback = fixtures_.result(u"rule"_s, u"stale"_s);
        const auto input = fixtures_.simulationRequest(example);
        const auto expected = fixtures_.simulationReport(example);
        ScriptedCommand commandSource(preview, feedback);
        ScriptedSimulation simulationSource(expected);
        RuleEditorModel editor;
        RuleCommandPreviewModel command(commandSource);
        RuleSimulationInspectorModel inspector(simulationSource);
        editor.acceptSnapshot(saved);
        command.showPreview(request);
        command.requestSave();
        const auto beforeEditor = editor.view();
        const auto beforePreview = command.preview();
        const auto beforeResult = command.result();
        QSignalSpy editorChanges(&editor, &RuleEditorModel::changed);
        QSignalSpy commandChanges(&command, &RuleCommandPreviewModel::changed);

        inspector.run(input);
        const auto shown = inspector.view();

        QCOMPARE(shown, std::optional{expected});
        QCOMPARE(simulationSource.requests, QList{input});
        QCOMPARE(beforeEditor, std::optional{saved});
        QCOMPARE(beforePreview, std::optional{preview});
        QCOMPARE(beforeResult, std::optional{feedback});
        QCOMPARE(editor.view(), beforeEditor);
        QCOMPARE(command.preview(), beforePreview);
        QCOMPARE(command.result(), beforeResult);
        QCOMPARE(commandSource.previews, QList{request});
        QCOMPARE(commandSource.submissions, QList{request});
        QVERIFY(editorChanges.isEmpty());
        QVERIFY(commandChanges.isEmpty());
    }

    void authoredText() {
        LanguageModel language(u"en_US"_s, {});
        const auto saved = fixtures_.snapshot();
        const auto rulePreview = fixtures_.preview(u"rule"_s);
        const auto ruleResult = fixtures_.result(u"rule"_s, u"stale"_s);
        const auto eventPreview = fixtures_.preview(u"event"_s);
        const auto eventResult = fixtures_.result(u"event"_s, u"stale"_s);
        const auto report = fixtures_.simulationReport(u"tie"_s);
        ScriptedCommand ruleSource(rulePreview, ruleResult);
        ScriptedCommand eventSource(eventPreview, eventResult);
        ScriptedSimulation simulationSource(report);
        RuleEditorModel editor;
        RuleCommandPreviewModel rule(ruleSource);
        RuleCommandPreviewModel event(eventSource);
        RuleSimulationInspectorModel inspector(simulationSource);
        editor.acceptSnapshot(saved);
        rule.showPreview(fixtures_.request(u"rule"_s));
        rule.requestSave();
        event.showPreview(fixtures_.request(u"event"_s));
        event.requestSave();
        inspector.run(fixtures_.simulationRequest(u"tie"_s));
        QCOMPARE(language.language(), u"en"_s);
        const auto english = std::tuple{editor.view(),   rule.preview(), rule.result(),
                                        event.preview(), event.result(), inspector.view()};

        QVERIFY(language.setLanguage(u"de"_s));
        QCOMPARE(language.language(), u"de"_s);
        const auto german = std::tuple{editor.view(),   rule.preview(), rule.result(),
                                       event.preview(), event.result(), inspector.view()};
        const auto expected = std::tuple{std::optional{saved},       std::optional{rulePreview},
                                         std::optional{ruleResult},  std::optional{eventPreview},
                                         std::optional{eventResult}, std::optional{report}};
        QCOMPARE(english, expected);
        QCOMPARE(german, expected);
    }

  private:
    const Fixtures fixtures_;
};

} // namespace

QTEST_GUILESS_MAIN(DesktopRuleTests)
#include "desktop_rule_tests.moc"
