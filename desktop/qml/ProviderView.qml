// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: panel
    objectName: "providerPanel"
    readonly property Item guide: steps.active ? steps.item : null
    required property var status
    // What this window offers itself; the rest is left for the console.
    property bool entersElements: false
    property bool linksTwitch: false
    readonly property string consoleNote: entersElements ? linksTwitch ? "" : "provider.console_twitch"
                                                         : linksTwitch ? "provider.console_elements" : "provider.console"
    readonly property bool hasFacts: (status?.rows.length ?? 0) > 0
    readonly property bool offered: hasFacts || !!status?.statusId || !!status?.showSteps
    visible: offered
    spacing: 8

    component Caption: Label {
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 14
    }

    Caption {
        width: panel.width
        visible: !!panel.status?.statusId
        font.pixelSize: 16
        text: visible ? qsTrId(panel.status.statusId) : ""
    }
    Repeater {
        model: panel.status?.rows ?? []
        delegate: Row {
            id: fact
            required property var modelData
            readonly property bool heading: !modelData.label
            width: panel.width
            spacing: 12
            Caption {
                visible: !fact.heading
                width: (panel.width - fact.spacing) * 0.48
                text: fact.heading ? "" : qsTrId(fact.modelData.label)
            }
            Caption {
                width: fact.heading ? panel.width : (panel.width - fact.spacing) * 0.52
                font.bold: fact.heading
                font.pixelSize: fact.heading ? 20 : 14
                topPadding: fact.heading ? 12 : 0
                text: fact.modelData.literal ?? qsTrId(fact.modelData.value)
            }
        }
    }
    Repeater {
        model: panel.hasFacts ? ["provider.coverage", panel.consoleNote, "provider.removal",
                                 "provider.policies", "provider.evidence"].filter(id => id) : []
        delegate: Caption {
            required property string modelData
            width: panel.width
            text: qsTrId(modelData)
        }
    }
    Loader {
        width: panel.width
        id: steps
        objectName: "consoleGuide"
        active: !!panel.status?.showSteps
        sourceComponent: ProviderSteps {}
    }
}
