// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// Every target of the read, each as reached, next or later. Only the server's count says which; no
// target is compared with the score here. The list is one Tab stop, and the arrow keys, Home and
// End go from line to line.
Column {
    id: list
    objectName: "milestoneList"
    // MilestoneViewModel's display.
    required property var sample
    readonly property int count: sample.targets?.length ?? 0
    readonly property int reached: sample.reached ?? 0
    // The line that had the focus last stays the Tab stop. Before that it is the next target, or
    // the last one when all are reached.
    property int held: -1
    readonly property int stop: held < 0 ? Math.min(reached, count - 1) : held
    // The lines are gone, and one of them was the last item with the focus on the page.
    signal abandoned()
    Accessible.role: Accessible.List
    Accessible.name: heading.text

    function hold(index) {
        held = Math.max(0, Math.min(index, count - 1))
        lines.itemAt(held).forceActiveFocus(Qt.TabFocusReason)
    }

    Label {
        id: heading
        width: list.width
        bottomPadding: 6
        text: qsTrId("guided.targets")
        font.pixelSize: 13
        font.weight: Font.DemiBold
        color: palette.placeholderText
        Accessible.ignored: true
    }
    Repeater {
        id: lines
        // The number alone, so that a new read of as many targets keeps the lines.
        model: list.count
        onItemRemoved: (index, line) => {
            list.held = -1
            if (line.focus)
                list.abandoned()
        }
        Item {
            id: line
            required property int index
            readonly property string target: list.sample.targets?.[index] ?? ""
            readonly property bool done: index < list.reached
            readonly property bool next: index === list.reached
            objectName: "milestoneTarget" + index
            width: list.width
            height: Math.max(36, amount.height + 12)
            // Qt takes the Tab stop only from a line that has lost the focus.
            activeFocusOnTab: index === list.stop || activeFocus
            onActiveFocusChanged: if (activeFocus) list.held = index
            Accessible.role: Accessible.ListItem
            Accessible.name: word.text + ": " + target
            Keys.onPressed: event => {
                const to = {[Qt.Key_Up]: index - 1, [Qt.Key_Down]: index + 1,
                            [Qt.Key_Home]: 0, [Qt.Key_End]: list.count - 1}[event.key]
                event.accepted = to !== undefined
                if (event.accepted)
                    list.hold(to)
            }

            Rectangle {
                z: -1
                anchors { fill: parent; leftMargin: -5; rightMargin: -5 }
                radius: 6
                color: "transparent"
                border.width: line.activeFocus ? 2 : 0
                border.color: palette.highlight
            }
            Rectangle {
                id: mark
                anchors.verticalCenter: parent.verticalCenter
                width: 18
                height: 18
                radius: 9
                color: "transparent"
                border.width: line.next ? 5 : 1
                border.color: line.done ? palette.link : line.next ? palette.highlight : palette.mid
                Accessible.ignored: true
                // The check: the right and the lower edge of a small box, turned.
                Item {
                    visible: line.done
                    x: 6.5
                    y: 3.5
                    width: 5
                    height: 9
                    rotation: 45
                    Rectangle { x: 3.5; width: 1.5; height: 9; antialiasing: true; color: palette.link }
                    Rectangle { y: 7.5; width: 5; height: 1.5; antialiasing: true; color: palette.link }
                }
            }
            Label {
                id: word
                anchors { left: mark.right; leftMargin: 10; verticalCenter: parent.verticalCenter }
                text: qsTrId(line.done ? "milestone.mark.reached" : line.next ? "milestone.mark.next" : "milestone.mark.later")
                font.pixelSize: 14
                Accessible.ignored: true
            }
            Label {
                id: amount
                anchors { left: word.right; leftMargin: 10; right: parent.right; verticalCenter: parent.verticalCenter }
                text: line.target
                horizontalAlignment: Text.AlignRight
                wrapMode: Text.Wrap
                font.pixelSize: 14
                font.weight: Font.DemiBold
                Accessible.ignored: true
            }
        }
    }
}
