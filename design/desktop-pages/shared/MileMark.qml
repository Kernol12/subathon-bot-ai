// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Where a milestone stands: reached, next or later.
Rectangle {
    id: mark
    property string state0 // done, next, later
    implicitWidth: 18
    implicitHeight: 18
    radius: 9
    color: Mock.panel
    border.width: state0 === "next" ? 5 : 1
    border.color: state0 === "done" ? Mock.good : state0 === "next" ? Mock.accent : Mock.edge
    Glyph { visible: mark.state0 === "done"; anchors.centerIn: parent; width: 12; height: 12; shape: "check"; ink: Mock.good }
}
