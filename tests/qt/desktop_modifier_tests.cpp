// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/modifier_instance_model.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>

#include <utility>

namespace {

using namespace subathon::desktop;
using namespace Qt::StringLiterals;

QJsonObject fixture(const char *name) {
    QFile file(QStringLiteral(SUBATHON_DESKTOP_MODIFIER_FIXTURES "/") + QString::fromLatin1(name));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Cannot read modifier fixture %s", name);
    const auto doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        qFatal("Invalid modifier fixture %s", name);
    return doc.object();
}

QString text(const QJsonValue &v) {
    if (!v.isString())
        qFatal("Expected modifier fixture text");
    return v.toString();
}

bool flag(const QJsonValue &v) {
    if (!v.isBool())
        qFatal("Expected modifier fixture flag");
    return v.toBool();
}

template <typename Decode> auto entries(const QJsonValue &v, Decode decode) {
    if (!v.isArray())
        qFatal("Expected modifier fixture list");
    QList<decltype(decode(QJsonValue{}))> values;
    for (const auto item : v.toArray())
        values.append(decode(item));
    return values;
}

QStringList strings(const QJsonValue &v) { return entries(v, text); }

// Fixture names follow the declaration order of the public enums.
template <typename Enum> Enum named(const QJsonValue &v, const QStringList &names) {
    const auto index = names.indexOf(text(v));
    if (index < 0)
        qFatal("Unknown modifier fixture tag %s", qPrintable(text(v)));
    return static_cast<Enum>(index);
}

ModifierOperator combination(const QJsonValue &v) {
    return named<ModifierOperator>(v, {"Multiply", "AddBonuses", "Highest", "Lowest", "Priority"});
}

ModifierTarget target(const QJsonValue &v) {
    const auto a = v.toArray();
    return {text(a.at(0)), text(a.at(1)), combination(a.at(2)), combination(a.at(3)),
            text(a.at(4)), text(a.at(5)), text(a.at(6)),        text(a.at(7))};
}

ModifierDurationChoice duration(const QJsonValue &v) {
    const auto a = v.toArray();
    const auto choice = text(a.at(0));
    if (choice == u"KeepRemaining" && a.size() == 1)
        return KeepModifierRemaining{};
    if (choice == u"Restart" && a.size() == 1)
        return RestartModifier{};
    if (choice == u"SetRemaining" && a.size() == 2)
        return SetModifierRemaining{text(a.at(1))};
    qFatal("Invalid modifier duration choice");
}

class Fixtures {
  public:
    QList<ModifierDefinition> definitions(const QString &key) const {
        return entries(samples_.value(key), [this](const auto &id) { return definition(id); });
    }

    ModifierSnapshot sample(const QString &key) const {
        const auto a = record("samples", key);
        std::optional<QStringList> history;
        if (!a.at(3).isUndefined())
            history = strings(a.at(3));
        return {text(a.at(0)), text(a.at(1)), instances(a.at(2)), history, context(a.at(4), key)};
    }

    ModifierCommandRequest request(const QString &key) const {
        const auto row = commands_.value(key).toObject();
        const auto op = text(row.value("operation"));
        const auto revision = text(row.value("revision"));
        if (key == u"edit")
            return {op, revision, definition(row.value("proposed"))};
        const auto selected = entries(row.value("selected"), [](const QJsonValue &item) {
            const auto a = item.toArray();
            return ModifierSelection{{text(a.at(0)), text(a.at(1))}, text(a.at(2)), text(a.at(3))};
        });
        return {op, revision, UpdateModifierInstances{selected, duration(row.value("duration"))}};
    }

    ModifierPreview preview(const QString &key, const QString &which = u"preview"_s) const {
        const auto a = commands_.value(key).toObject().value(which).toArray();
        if (key == u"edit")
            return {ModifierDefinitionPreview{definition(a.at(0)), definition(a.at(1))}, context()};
        return {ModifierUpdatePreview{instances(a.at(0)), instances(a.at(1)), duration(a.at(2))},
                context()};
    }

    ModifierCommandResult result(const QString &key, const QString &outcome) const {
        const auto tag = key == u"edit" && outcome == u"stale" ? u"staleEdit"_s : outcome;
        const auto a = commands_.value("results").toObject().value(tag).toArray();
        std::optional<int> status;
        if (!a.at(1).isNull())
            status = a.at(1).toInt();
        std::optional<ModifierConflict> conflict;
        if (outcome == u"stale")
            conflict = ModifierConflict{text(a.at(3)), preview(key, u"changed"_s)};
        return {named<ModifierOutcome>(a.at(0), {"Current", "Rejected", "Stale"}), status,
                text(a.at(2)), conflict};
    }

  private:
    QJsonArray record(const QString &section, const QJsonValue &key) const {
        const auto v = samples_.value(section).toObject().value(text(key));
        if (!v.isArray())
            qFatal("Missing modifier record %s", qPrintable(text(key)));
        return v.toArray();
    }

    ModifierDefinition definition(const QJsonValue &key) const {
        const auto a = record("definitions", key);
        return {text(a.at(0)),
                text(a.at(1)),
                text(a.at(2)),
                entries(record("targets", a.at(3)), target),
                strings(a.at(4)),
                text(a.at(5)),
                text(a.at(6)),
                named<ModifierClock>(a.at(7), {"ActiveSubathon", "RealElapsed"}),
                text(a.at(8)),
                strings(a.at(9)),
                named<ModifierScope>(a.at(10), {"IncludeTriggering", "SubsequentOnly"}),
                flag(a.at(11)),
                flag(a.at(12)),
                flag(a.at(13)),
                named<ModifierReactivation>(a.at(14), {"Extend", "Restart", "Replace", "Ignore"})};
    }

    QList<ModifierInstance> instances(const QJsonValue &keys) const {
        return entries(keys, [this](const QJsonValue &key) {
            const auto a = record("instances", key);
            std::optional<QString> remaining;
            if (!a.at(3).isNull())
                remaining = text(a.at(3));
            return ModifierInstance{
                {text(a.at(0)), text(a.at(1))},
                definition(a.at(2)),
                remaining,
                named<ModifierState>(a.at(4), {"Active", "Expired", "Unknown", "Recovery"}),
                flag(a.at(5))};
        });
    }

    ModifierContext context(const QJsonValue &credited = {}, const QString &key = {}) const {
        const auto o = samples_.value("context").toObject();
        const auto a = o.value("pending").toArray();
        const auto c = a.at(4).toArray();
        const ModifierCalculation calculation{target(record("targets", c.at(0)).at(0)),
                                              strings(c.at(1)), text(c.at(2)), strings(c.at(3)),
                                              text(c.at(4))};
        const auto released = samples_.value("released").toObject().value(key);
        if (!released.isUndefined())
            return {{}, strings(released)};
        const ModifierInstanceRef ref{text(a.at(1)), text(a.at(2))};
        const ModifierArrival held{text(a.at(0)), ref, text(a.at(3)), calculation, text(a.at(5))};
        return {{held}, strings(credited.isArray() ? credited : o.value("credited"))};
    }

    const QJsonObject samples_ = fixture("snapshots.json");
    const QJsonObject commands_ = fixture("commands.json");
};

class ScriptedSource final : public ModifierCommandSource {
  public:
    ScriptedSource(QList<ModifierPreview> replies, ModifierCommandResult feedback)
        : replies_(std::move(replies)), feedback_(std::move(feedback)) {}

    ModifierPreview preview(const ModifierCommandRequest &request) override {
        previews.append(request);
        if (replies_.isEmpty())
            return {};
        return replies_.takeFirst();
    }

    ModifierCommandResult result(const ModifierCommandRequest &request) override {
        submissions.append(request);
        return feedback_;
    }

    QList<ModifierCommandRequest> previews;
    QList<ModifierCommandRequest> submissions;

  private:
    QList<ModifierPreview> replies_;
    ModifierCommandResult feedback_;
};

class DesktopModifierTests : public QObject {
    Q_OBJECT

  private slots:
    void definitions() {
        ModifierDefinitionModel model;
        const auto expected = fixtures_.definitions(u"current"_s);
        QSignalSpy changes(&model, &ModifierDefinitionModel::changed);
        model.acceptSnapshot(expected);
        QCOMPARE(model.view(), expected);
        QVERIFY(!changes.isEmpty());
    }

    void clocks_data() {
        QTest::addColumn<QStringList>("samples");
        QTest::newRow("progression") << QStringList{"main", "grace"};
        for (const auto *tag : {"hidden", "pause", "finish", "freeze", "count", "unknown",
                                "expired", "updated", "no-history"})
            QTest::newRow(tag) << QStringList{"main", QString::fromLatin1(tag)};
        QTest::newRow("review") << QStringList{"main", "review", "resolved"};
    }

    void clocks() {
        QFETCH(QStringList, samples);
        ModifierInstanceModel model;
        QSignalSpy changes(&model, &ModifierInstanceModel::changed);
        QList<std::optional<ModifierSnapshot>> shown, expected;
        QList<bool> notified;
        for (const auto &key : samples) {
            const auto sample = fixtures_.sample(key);
            expected.append(std::optional{sample});
            const auto count = changes.size();
            model.acceptSnapshot(sample);
            shown.append(model.view());
            notified.append(changes.size() > count);
        }
        QCOMPARE(shown, expected);
        QVERIFY(!notified.contains(false));
    }

    void commands_data() {
        QTest::addColumn<QString>("command");
        QTest::addColumn<QString>("outcome");
        for (const auto &command : {u"edit"_s, u"keep"_s, u"restart"_s, u"set"_s})
            for (const auto &outcome : {u"current"_s, u"rejected"_s, u"forbidden"_s, u"stale"_s})
                QTest::newRow(qPrintable(command + u'-' + outcome)) << command << outcome;
    }

    void commands() {
        QFETCH(QString, command);
        QFETCH(QString, outcome);
        const auto request = fixtures_.request(command);
        const auto preview = fixtures_.preview(command);
        const auto reply = fixtures_.result(command, outcome);
        ScriptedSource source({preview}, reply);
        ModifierCommandPreviewModel model(source);
        ModifierDefinitionModel definitions;
        ModifierInstanceModel instances;
        const auto current = fixtures_.definitions(u"current"_s);
        const auto main = fixtures_.sample(u"main"_s);
        definitions.acceptSnapshot(current);
        instances.acceptSnapshot(main);

        QSignalSpy changes(&model, &ModifierCommandPreviewModel::changed);
        model.showPreview(request);
        const auto shown = model.preview();
        const auto earlyResult = model.result();
        const auto earlyCalls = source.submissions;
        const auto firstCalls = source.previews;
        const auto beforeDefinitions = definitions.view();
        const auto beforeInstances = instances.view();
        const auto notifications = changes.size();
        model.requestResult();

        QCOMPARE(model.result(), std::optional{reply});
        QCOMPARE(shown, std::optional{preview});
        QCOMPARE(earlyResult, std::nullopt);
        QVERIFY(earlyCalls.isEmpty());
        QCOMPARE(firstCalls, QList{request});
        QCOMPARE(source.submissions, QList{request});
        QCOMPARE(source.previews, QList{request});
        QCOMPARE(model.preview(), shown);
        QCOMPARE(beforeDefinitions, current);
        QCOMPARE(beforeInstances, std::optional{main});
        QCOMPARE(definitions.view(), current);
        QCOMPARE(instances.view(), std::optional{main});
        QVERIFY(notifications > 0);
        QVERIFY(changes.size() > notifications);

        if (command == u"edit" && outcome == u"current") {
            const auto revised = fixtures_.definitions(u"revised"_s);
            definitions.acceptSnapshot(revised);
            QCOMPARE(definitions.view(), revised);
            QCOMPARE(instances.view(), std::optional{main});
        }
    }

    void replacement_data() {
        QTest::addColumn<bool>("submitFirst");
        QTest::newRow("latest") << false;
        QTest::newRow("clear") << true;
    }

    void replacement() {
        QFETCH(bool, submitFirst);
        const auto first = fixtures_.request(u"edit"_s);
        const auto second = fixtures_.request(u"set"_s);
        const auto original = fixtures_.preview(u"edit"_s);
        const auto next = fixtures_.preview(u"set"_s);
        const auto reply = submitFirst ? fixtures_.result(u"edit"_s, u"stale"_s)
                                       : fixtures_.result(u"set"_s, u"current"_s);
        ScriptedSource source({original, next}, reply);
        ModifierCommandPreviewModel model(source);
        model.showPreview(first);
        const auto initial = model.preview();
        if (submitFirst)
            model.requestResult();
        const auto prior = model.result();
        model.showPreview(second);
        const auto replaced = model.preview();
        const auto cleared = model.result();
        if (!submitFirst)
            model.requestResult();

        QCOMPARE(replaced, std::optional{next});
        QCOMPARE(initial, std::optional{original});
        QCOMPARE(cleared, std::nullopt);
        QCOMPARE(prior, submitFirst ? std::optional{reply} : std::nullopt);
        QCOMPARE(model.result(), submitFirst ? std::nullopt : std::optional{reply});
        QCOMPARE(model.preview(), replaced);
        QCOMPARE(source.previews, (QList{first, second}));
        QCOMPARE(source.submissions, QList{submitFirst ? first : second});
    }

  private:
    const Fixtures fixtures_;
};

} // namespace

QTEST_GUILESS_MAIN(DesktopModifierTests)
#include "desktop_modifier_tests.moc"
