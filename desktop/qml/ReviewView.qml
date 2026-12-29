// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// One page of the held support, a card for each contribution. It only shows: names are plain text
// of their own, apart from the words of this program.
Column {
    id: panel
    objectName: "reviewPanel"
    required property var model
    // A button went away or is locked and had the focus.
    signal abandoned()
    // Another page is shown, or none.
    signal turned()
    spacing: 14

    Connections {
        target: panel.model
        enabled: panel.visible
        function onChanged() { panel.turned() }
    }
    component Line: Label {
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 16
        Accessible.name: text
    }
    component Choice: OrbitButton {
        compact: true
        primary: false
        onEnabledChanged: {
            if (!enabled && focus) {
                focus = false
                panel.abandoned()
            }
        }
    }

    Row {
        spacing: 10
        Choice {
            objectName: "reviewRefresh"
            text: qsTrId("review.refresh")
            enabled: !!panel.model?.canRefresh
            onClicked: panel.model.refresh()
        }
        Choice {
            objectName: "reviewNext"
            text: qsTrId("review.next")
            visible: !!panel.model?.canNext
            enabled: visible
            onClicked: panel.model.next()
        }
    }
    Line {
        width: parent.width
        visible: text.length > 0
        text: panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
    }
    Repeater {
        model: panel.model?.rows ?? []
        OrbitCard {
            id: card
            required property var modelData
            width: panel.width
            slim: true
            Repeater {
                model: card.modelData
                Row {
                    id: line
                    required property var modelData
                    width: parent.width
                    spacing: 12
                    Line {
                        id: caption
                        visible: text.length > 0
                        width: parent.width * 0.35
                        text: line.modelData.caption ? qsTrId(line.modelData.caption) : ""
                        color: palette.placeholderText
                    }
                    Line {
                        width: parent.width - (caption.visible ? caption.width + parent.spacing : 0)
                        text: line.modelData.word ? qsTrId(line.modelData.word) : line.modelData.text
                    }
                }
            }
        }
    }
}
