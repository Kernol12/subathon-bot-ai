// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Opaque rounded panel over the backdrop; its content is stacked and may grow. A slim card
// holds one line of state.
Rectangle {
    id: card
    default property alias content: column.data
    property bool slim: false
    property real side: slim ? 22 : Math.min(43, width * 0.08)
    property real rim: 36

    implicitHeight: column.implicitHeight + 2 * column.y
    radius: Math.min(35, height / 2)
    color: palette.alternateBase
    border.color: palette.mid

    function forceLayout() { column.forceLayout() }

    Column {
        id: column
        x: card.side
        y: card.slim ? 14 : card.rim
        width: card.width - 2 * x
        spacing: 14
    }
}
