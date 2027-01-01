// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T

// The menu at the side: one entry for each page, below them the time left and the choices that
// the window puts into `foot`. The window decides which pages there are and which one is open.
Rectangle {
    id: menu
    required property string page
    // The ids of the pages that have an entry now.
    required property var offered
    required property var timer
    required property var login
    required property color warn
    // A service needs the owner: marks Connections.
    required property bool attention
    readonly property alias foot: foot
    readonly property real room: width - 25
    signal chosen(string page)
    // An entry went away and had the focus, or "Sign out" did because the server no longer offers it.
    signal abandoned()
    // "Sign out" went away and had the focus: the session is over.
    signal signedOut()

    readonly property var titles: ({restore: qsTrId("restore.title"), timer: qsTrId("page.timer"), milestones: qsTrId("milestone.title"),
                                    connections: qsTrId("page.connections"), review: qsTrId("review.title"), credits: qsTrId("credit.title"), links: qsTrId("page.links"),
                                    timeSettings: qsTrId("page.time"), rules: qsTrId("guided.rules"), rates: qsTrId("rates.title"), server: qsTrId("page.server")})
    readonly property string title: titles[page] ?? ""

    function focusEntry(page) {
        entries.itemAt(entries.model.indexOf(page)).forceActiveFocus(Qt.TabFocusReason)
    }

    width: 224
    color: palette.alternateBase

    // A small line drawing on a grid of 24.
    component Sign: Canvas {
        required property string shape
        readonly property color ink: palette.windowText
        width: 18
        height: 18
        Accessible.ignored: true
        renderTarget: Canvas.Image
        onInkChanged: requestPaint()
        onPaint: {
            const c = getContext("2d")
            const ring = (x, y, r) => { c.moveTo(x + r, y); c.arc(x, y, r, 0, 2 * Math.PI) }
            const path = (...points) => points.forEach(([x, y], i) => i ? c.lineTo(x, y) : c.moveTo(x, y))
            c.reset()
            c.scale(width / 24, height / 24)
            c.strokeStyle = ink
            c.lineWidth = 1.7
            c.lineCap = c.lineJoin = "round"
            c.beginPath()
            if (shape === "timer") {
                ring(12, 13, 8)
                path([12, 13], [12, 8.5])
                path([9.5, 2.5], [14.5, 2.5])
            } else if (shape === "milestones") {
                path([6, 21], [6, 3.5], [18, 3.5], [15, 8], [18, 12.5], [6, 12.5])
            } else if (shape === "connections") {
                ring(6, 12, 3.4)
                ring(18, 12, 3.4)
                path([9.5, 12], [14.5, 12])
            } else if (shape === "review") {
                c.rect(4.5, 3.5, 15, 17)
                path([8, 8.5], [16, 8.5])
                path([8, 12.5], [16, 12.5])
                path([8, 16.5], [12, 16.5])
            } else if (shape === "credits") {
                ring(12, 12, 8.5)
                path([8, 12.5], [11, 15.5], [16, 9])
            } else if (shape === "restore") {
                path([4.8, 4], [4.8, 9.6], [10.4, 9.6])
                c.moveTo(4.8, 9.6)
                c.arc(12, 13, 8, 1.14 * Math.PI, 2.8 * Math.PI)
            } else if (shape === "links") {
                c.rect(3, 4.5, 18, 12.5)
                path([8.5, 21], [15.5, 21])
                path([9.5, 8], [14.5, 10.8], [9.5, 13.5])
            } else if (shape === "timeSettings" || shape === "rates") {
                path([4, 7.5], [12.5, 7.5])
                ring(15.5, 7.5, 2.8)
                path([20, 16.5], [11.5, 16.5])
                ring(8.5, 16.5, 2.8)
            } else if (shape === "rules") {
                [6, 12, 18].forEach(y => { path([4, y], [4.5, y]); path([9, y], [20, y]) })
            } else {
                c.rect(4, 3.5, 16, 7)
                c.rect(4, 13.5, 16, 7)
                path([7.5, 7], [8.5, 7])
                path([7.5, 17], [8.5, 17])
            }
            c.stroke()
        }
    }

    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: palette.midlight }
    Label { x: 22; y: 16; text: "Subathon"; font.pixelSize: 15; font.bold: true }
    Column {
        x: 12
        y: 50
        spacing: 2
        Accessible.role: Accessible.PageTabList
        Accessible.name: qsTrId("page.menu")
        Repeater {
            id: entries
            model: ["restore", "timer", "milestones", "connections", "review", "credits", "links", "timeSettings", "rules", "rates", "server"]
            T.AbstractButton {
                id: entry
                required property string modelData
                readonly property bool open: menu.page === modelData
                readonly property bool marked: menu.attention && modelData === "connections"
                objectName: "menu" + modelData[0].toUpperCase() + modelData.slice(1)
                visible: menu.offered.includes(modelData)
                // Hiding alone leaves it the focus and the keys. `focus` also tells of a focus that
                // waits for the window to become active.
                enabled: visible
                onVisibleChanged: {
                    if (!visible && focus) {
                        focus = false
                        menu.abandoned()
                    }
                }
                width: menu.room
                // All ten leave room for the longest texts below them in the smallest window.
                height: menu.offered.length > 9 ? 21 : menu.offered.length > 8 ? 24 : menu.offered.length > 7 ? 26 : menu.offered.length > 6 ? 30 : 34
                text: menu.titles[modelData]
                Accessible.role: Accessible.PageTab
                Accessible.name: text
                Accessible.description: marked ? qsTrId("page.attention") : ""
                Accessible.selectable: true
                Accessible.selected: open
                onClicked: menu.chosen(modelData)
                background: Rectangle {
                    radius: 6
                    color: entry.open || entry.hovered ? palette.button : "transparent"
                    border.width: entry.visualFocus ? 2 : 0
                    border.color: palette.highlight
                    Rectangle { visible: entry.open; y: entry.height > 26 ? 8 : (entry.height - 18) / 2; width: 3; height: 18; radius: 1.5; color: palette.highlight }
                }
                contentItem: Item {
                    Sign { x: 12; anchors.verticalCenter: parent.verticalCenter; shape: entry.modelData }
                    Label {
                        x: 40
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - x - (entry.marked ? 24 : 6)
                        text: entry.text
                        font.pixelSize: 14
                        font.weight: entry.open ? Font.Bold : Font.Normal
                    }
                    Rectangle {
                        objectName: entry.marked ? "menuAttention" : ""
                        visible: entry.marked
                        anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                        width: 7
                        height: 7
                        radius: 3.5
                        color: palette.linkVisited
                    }
                }
            }
        }
    }
    Column {
        anchors { left: parent.left; leftMargin: 12; bottom: parent.bottom; bottomMargin: 14 }
        width: menu.room
        spacing: 10
        // The dial's own words, on every page but its own.
        Column {
            visible: !!menu.timer?.visible && menu.page !== "timer"
            x: 10
            width: parent.width - 20
            Label {
                objectName: "menuTime"
                visible: text.length > 0
                text: menu.timer?.countdownText ?? ""
                font.pixelSize: 20
                font.bold: true
            }
            Label {
                readonly property string stateId: menu.timer?.statusId ?? ""
                objectName: "menuTimeState"
                width: parent.width
                wrapMode: Text.Wrap
                text: stateId ? qsTrId(stateId) : qsTrId("page.time_unknown")
                font.pixelSize: 13
                font.weight: Font.Bold
                color: stateId === "timer.status.running" ? palette.link
                     : stateId === "timer.status.paused" ? menu.warn
                     : stateId ? palette.windowText : palette.placeholderText
            }
        }
        Rectangle { width: parent.width; height: 1; color: palette.midlight }
        OrbitButton {
            objectName: "signOut"
            compact: true
            primary: false
            width: parent.width
            text: qsTrId("login.action.sign_out")
            visible: menu.login?.offered ?? false
            // As for an entry. A press while one runs or without a connection only shows the text.
            enabled: visible
            onVisibleChanged: {
                if (!visible && focus) {
                    focus = false
                    menu.visible ? menu.abandoned() : menu.signedOut()
                }
            }
            onClicked: menu.login.signOut()
        }
        Label {
            readonly property string messageId: menu.login?.signOutId ?? ""
            objectName: "signOutMessage"
            visible: messageId.length > 0 && menu.login.offered
            width: parent.width
            wrapMode: Text.Wrap
            text: messageId ? qsTrId(messageId) : ""
            font.pixelSize: 13
            color: messageId === "overlay.running" ? palette.windowText : palette.linkVisited
        }
        Item { id: foot; width: parent.width; height: childrenRect.height }
    }
}
