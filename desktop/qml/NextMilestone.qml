// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The next milestone in short, beside the dial. The page Milestones has the details, and the reason
// when nothing is known.
Column {
    id: panel
    required property var model
    required property color track
    readonly property bool offered: !!model && model.visible
    readonly property var sample: model?.display ?? ({})
    spacing: 8

    component Line: Label {
        width: panel.width
        wrapMode: Text.Wrap
        font.pixelSize: 14
    }

    Line {
        text: qsTrId("milestone.upcoming")
        font.pixelSize: 13
        font.weight: Font.DemiBold
        color: palette.placeholderText
    }
    Line {
        visible: text.length > 0
        // The name of the server file, or the number of the milestone.
        text: !panel.sample.next ? "" : panel.sample.names?.[panel.sample.reached]
                                        || qsTrId("rules.milestone_ref") + " " + (panel.sample.reached + 1)
        textFormat: Text.PlainText
    }
    MilestoneBar {
        width: panel.width
        barName: "nextBar"
        sample: panel.sample
        track: panel.track
        size: 14
    }
    Line {
        // The placeholders are named like the fields of the display.
        text: panel.sample.next ? qsTrId("milestone.progress").replace(/\{(\w+)\}/g, (all, field) => panel.sample[field])
                                : qsTrId(panel.sample.positionId ?? "provider.unknown")
    }
}
