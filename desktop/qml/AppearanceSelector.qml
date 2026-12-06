// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The three appearance choices in AppearanceModel order: System, Light, Dark. Choosing one
// sets `appearance.appearance`, which applies immediately.
Row {
    id: selector
    property var appearance: null
    property color textColor: "black"

    readonly property var labels: [qsTrId("appearance.system"), qsTrId("appearance.light"),
                                   qsTrId("appearance.dark")]

    Retranslation {}
    spacing: 12

    Repeater {
        model: selector.labels.length
        Text {
            required property int index
            text: selector.labels[index]
            color: selector.textColor
            font.underline: selector.appearance !== null && selector.appearance.appearance === index
            TapHandler {
                onTapped: if (selector.appearance) selector.appearance.appearance = index
            }
        }
    }
}
