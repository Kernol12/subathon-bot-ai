// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The exchange rates of the server (#2108), with the lines of the page Held support. It only reads.
Column {
    id: panel
    objectName: "ratesPanel"
    required property var model
    signal abandoned() // The button is locked or went away and had the focus.
    signal turned() // Something else is shown, or nothing.
    spacing: 14

    Connections {
        target: panel.model
        enabled: panel.visible
        function onChanged() { panel.turned() }
    }
    Flow {
        width: parent.width
        spacing: 10
        OrbitButton {
            objectName: "ratesCheck"
            compact: true
            primary: false
            enabled: visible && !!panel.model?.canCheck
            text: qsTrId("rates.check")
            onEnabledChanged: {
                if (!enabled && focus) {
                    focus = false
                    panel.abandoned()
                }
            }
            onClicked: panel.model.check()
        }
    }
    ReviewView.Line {
        width: parent.width
        visible: text.length > 0
        text: panel.model?.statusId ? qsTrId(panel.model.statusId) : ""
    }
    OrbitCard {
        width: panel.width
        visible: panel.model?.rows.length > 0
        slim: true
        Repeater {
            // A value and what it means stand side by side.
            model: (panel.model?.rows ?? []).map(line => line.text && line.word ? {caption: line.caption, word: "", text: line.text + " · " + qsTrId(line.word)} : line)
            delegate: ReviewView.Fact {}
        }
    }
}
