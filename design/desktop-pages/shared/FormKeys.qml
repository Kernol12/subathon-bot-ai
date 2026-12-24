// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// The end of a form: the step itself and the way out.
Flow {
    id: keys
    property string text
    property bool ready: true
    property bool leaves: true // has a Cancel button
    property string kind: "main"
    signal accepted()
    signal cancelled()
    Layout.fillWidth: true
    Layout.topMargin: 6
    spacing: 10
    Btn { kind: keys.kind; edits: true; enabled: Mock.canEdit && keys.ready; text: keys.text; onClicked: keys.accepted() }
    Btn { visible: keys.leaves; text: Mock.t("Cancel", "Abbrechen"); onClicked: keys.cancelled() }
}
