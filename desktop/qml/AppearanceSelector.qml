// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The three appearance choices in AppearanceModel order: System, Light, Dark. Choosing one
// sets `appearance.appearance`, which applies immediately.
Row {
    id: selector
    property var appearance: null

    readonly property var labels: [qsTrId("appearance.system"), qsTrId("appearance.light"),
                                   qsTrId("appearance.dark")]

    Retranslation {}
    spacing: 10

    Repeater {
        model: ["appearanceSystem", "appearanceLight", "appearanceDark"]
        OrbitButton {
            required property int index
            required property string modelData
            objectName: modelData
            compact: true
            checkable: true
            autoExclusive: true
            checked: selector.appearance?.appearance === index
            Accessible.role: Accessible.RadioButton
            text: selector.labels[index]
            onClicked: if (selector.appearance) selector.appearance.appearance = index
        }
    }
}
