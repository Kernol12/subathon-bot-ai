// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// Every target of the read, each as reached, next or later, with its name and, if known, the local time
// it was reached. Only the server's count says which; no target is compared with the score here. The list is one Tab stop, and the arrow keys, Home and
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
    readonly property int stop: selectable ? selected : held < 0 ? Math.min(reached, count - 1) : held
    // Instead of the marks and the times one line is chosen, which is the Tab stop and has the focus.
    property bool selectable: false
    property int selected: -1
    signal chosen(int index)
    // The lines are gone, and one of them was the last item with the focus on the page.
    signal abandoned()
    Accessible.role: Accessible.List
    Accessible.name: heading.text

    function nameOf(index) {
        return index < 0 ? "" : sample.names?.[index] || qsTrId("rules.milestone_ref") + " " + (index + 1)
    }
    function hold(index) {
        held = Math.max(0, Math.min(index, count - 1))
        chosen(held)
        lines.itemAt(held).forceActiveFocus(Qt.TabFocusReason)
    }
    // A read can also move the chosen one.
    onSelectedChanged: {
        for (let i = 0; i < count; ++i)
            if (i !== selected && lines.itemAt(i)?.activeFocus)
                return lines.itemAt(selected)?.forceActiveFocus(Qt.TabFocusReason)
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
            // The name of the server file, or the number of the milestone in the list.
            readonly property string name: list.nameOf(index)
            readonly property string time: list.sample.times?.[index] ?? ""
            readonly property bool done: index < list.reached
            readonly property bool next: index === list.reached
            objectName: (list.selectable ? "savedTarget" : "milestoneTarget") + index
            width: list.width
            height: (time ? moment.y + moment.height : title.y + title.height) + 8
            // Qt takes the Tab stop only from a line that has lost the focus.
            activeFocusOnTab: index === list.stop || activeFocus
            onActiveFocusChanged: if (activeFocus) list.held = index
            Accessible.role: Accessible.ListItem
            Accessible.name: (list.selectable ? "" : word.text + ": ") + [target, name].concat(time || []).join(", ")
            Accessible.selectable: list.selectable
            Accessible.selected: list.selectable && index === list.selected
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
                color: list.selectable && line.index === list.selected ? palette.button : "transparent"
                border.width: line.activeFocus ? 2 : 0
                border.color: palette.highlight
            }
            TapHandler { enabled: list.selectable; onTapped: list.hold(line.index) }
            Rectangle {
                id: mark
                visible: !list.selectable
                anchors.verticalCenter: amount.verticalCenter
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
                visible: !list.selectable
                anchors { left: mark.right; leftMargin: 10; verticalCenter: amount.verticalCenter }
                text: qsTrId(line.done ? "milestone.mark.reached" : line.next ? "milestone.mark.next" : "milestone.mark.later")
                font.pixelSize: 14
                Accessible.ignored: true
            }
            Label {
                id: amount
                anchors { left: list.selectable ? parent.left : word.right; leftMargin: list.selectable ? 0 : 10; right: parent.right; top: parent.top; topMargin: 8 }
                text: line.target
                horizontalAlignment: list.selectable ? Text.AlignLeft : Text.AlignRight
                wrapMode: Text.Wrap
                font.pixelSize: 14
                font.weight: Font.DemiBold
                Accessible.ignored: true
            }
            // Labels of their own, so that marks for the direction in a name move nothing beside it.
            Label {
                id: title
                anchors { left: list.selectable ? parent.left : word.left; right: parent.right; top: amount.bottom; topMargin: 2 }
                text: line.name
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                font.pixelSize: 14
                Accessible.ignored: true
            }
            Label {
                id: moment
                anchors { left: word.left; right: parent.right; top: title.bottom; topMargin: 2 }
                visible: text.length > 0
                text: line.time
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                font.pixelSize: 13
                color: palette.placeholderText
                Accessible.ignored: true
            }
        }
    }
}
