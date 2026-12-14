// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/milestone_track_model.hpp"

#include <QTest>

using namespace subathon::desktop;

class DesktopMilestoneR11793Tests : public QObject {
    Q_OBJECT

  private slots:
    void suppliedTrackText() {
        // The canonical deficit and percentage texts deliberately differ from the arithmetic
        // result at any precision. The track view must preserve the supplied text.
        const MilestoneTrackSnapshot sample{
            {{"a",
              "1000",
              "Paper stars",
              {{"chat-a", MilestoneActionKind::Chat, QStringLiteral("Merci pour les étoiles !"),
                MilestoneSender::Bot}}},
             {"b", "2000.25", "Second landmark", {}}},
            {"1100", {"a"}, QStringLiteral("b"), "17", "12"},
            {{"a", "950", "1000"}},
        };
        MilestoneTrackModel model;
        model.acceptSnapshot(sample);
        const auto view = model.view();
        QVERIFY(view.has_value());

        // MilestoneProgress text: actualScore, completed, next, deficit, displayPercent.
        QCOMPARE(view->progress.actualScore, QStringLiteral("1100"));
        QCOMPARE(view->progress.completed, QStringList{QStringLiteral("a")});
        QCOMPARE(view->progress.next, std::optional{QStringLiteral("b")});
        QCOMPARE(view->progress.deficit, QStringLiteral("17"));
        QCOMPARE(view->progress.displayPercent, QStringLiteral("12"));

        // MilestoneTarget text: milestone, threshold, text.
        // MilestoneActionDefinition text: action, value.
        QCOMPARE(view->targets.size(), 2);
        const auto &first = view->targets[0];
        const auto &second = view->targets[1];
        QCOMPARE(first.milestone, QStringLiteral("a"));
        QCOMPARE(first.threshold, QStringLiteral("1000"));
        QCOMPARE(first.text, QStringLiteral("Paper stars"));
        QCOMPARE(second.milestone, QStringLiteral("b"));
        QCOMPARE(second.threshold, QStringLiteral("2000.25"));
        QCOMPARE(second.text, QStringLiteral("Second landmark"));
        QCOMPARE(first.actions.size(), 1);
        QCOMPARE(first.actions[0].action, QStringLiteral("chat-a"));
        QCOMPARE(first.actions[0].value, QStringLiteral("Merci pour les étoiles !"));

        // MilestoneTargetChange text: milestone, original, revised.
        QCOMPARE(view->targetHistory.size(), 1);
        const auto &change = view->targetHistory[0];
        QCOMPARE(change.milestone, QStringLiteral("a"));
        QCOMPARE(change.original, QStringLiteral("950"));
        QCOMPARE(change.revised, QStringLiteral("1000"));
    }

    void preservesSuppliedFormatting() {
        // Leading zeros disappear even when a number round trip uses the supplied precision.
        // Authored text keeps its surrounding spaces, and progress text remains server-supplied.
        const MilestoneTrackSnapshot sample{
            {{"a",
              "01000.00",
              " Paper stars ",
              {{"chat-a", MilestoneActionKind::Chat, QStringLiteral(" Merci pour les étoiles ! "),
                MilestoneSender::Bot}}},
             {"b", "02000.250", " Second landmark ", {}}},
            {"01100.0", {"a"}, QStringLiteral("b"), "17", "12"},
            {{"a", "0950.000", "01000.000"}},
        };
        MilestoneTrackModel model;
        model.acceptSnapshot(sample);
        const auto view = model.view();
        QVERIFY(view.has_value());

        QCOMPARE(view->progress.actualScore, QStringLiteral("01100.0"));
        QCOMPARE(view->progress.deficit, QStringLiteral("17"));
        QCOMPARE(view->progress.displayPercent, QStringLiteral("12"));

        QCOMPARE(view->targets.size(), 2);
        const auto &first = view->targets[0];
        const auto &second = view->targets[1];
        QCOMPARE(first.threshold, QStringLiteral("01000.00"));
        QCOMPARE(first.text, QStringLiteral(" Paper stars "));
        QCOMPARE(second.threshold, QStringLiteral("02000.250"));
        QCOMPARE(second.text, QStringLiteral(" Second landmark "));
        QCOMPARE(first.actions.size(), 1);
        QCOMPARE(first.actions[0].value, QStringLiteral(" Merci pour les étoiles ! "));

        QCOMPARE(view->targetHistory.size(), 1);
        const auto &change = view->targetHistory[0];
        QCOMPARE(change.original, QStringLiteral("0950.000"));
        QCOMPARE(change.revised, QStringLiteral("01000.000"));
    }
};

QTEST_GUILESS_MAIN(DesktopMilestoneR11793Tests)
#include "desktop_milestone_r1179_3_tests.moc"
