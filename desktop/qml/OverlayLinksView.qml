// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The links for OBS, one row for each overlay. Replace and Revoke ask first, in place of the
// row's buttons. A new link stays covered until Show, and nothing here keeps it after that.
// Leaving the page covers it again and closes an open question.
Column {
    id: panel
    objectName: "overlayPanel"
    required property var links
    readonly property bool offered: !!links?.offered
    // The open question: the overlay, "replace" or "revoke", and the revision it was asked for.
    property string asked: ""
    property string action: "replace"
    property string revision: ""
    visible: offered
    onVisibleChanged: { asked = revision = ""; action = "replace" }
    spacing: 14

    component Line: Label {
        width: parent.width
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        font.pixelSize: 16
    }
    component Note: Label { font.pixelSize: 14; color: palette.placeholderText }
    // The buttons of one row, named after the overlay and what they do.
    component Choices: Flow {
        property var owner
        width: parent.width
        spacing: 10
    }
    component Choice: OrbitButton {
        property string part
        objectName: parent ? parent.owner.modelData + "-" + part : ""
        Accessible.description: parent?.owner.title ?? ""
        compact: true
        primary: false
    }

    Line { text: qsTrId("overlay.title"); font.pixelSize: 20; font.bold: true }
    Line {
        visible: text.length > 0
        text: panel.links?.statusId ? qsTrId(panel.links.statusId) : ""
    }
    Repeater {
        model: ["timer", "progress"]
        Column {
            id: row
            required property string modelData
            readonly property var fact: panel.links?.rows.find(entry => entry.overlay === modelData) ?? ({})
            readonly property string title: modelData === "timer" ? qsTrId("overlay.timer") : qsTrId("overlay.progress")
            readonly property var actions: fact.actions ?? []
            readonly property bool held: !!fact.held
            readonly property bool busy: !!panel.links?.busy
            readonly property bool asking: panel.asked === modelData
            readonly property bool ready: !!panel.links?.ready && !panel.asked
            property bool open: false
            // After a command from this row: where its pressed button left the focus.
            property Item parked: null
            width: panel.width
            spacing: 10

            function cover() {
                open = false
                field.wipe()
                field.text = "•".repeat(24)
            }
            function ask(action) {
                panel.action = action
                panel.revision = fact.revision
                panel.asked = modelData
                cancel.forceActiveFocus(Qt.TabFocusReason)
            }
            function send(action, revision) {
                panel.asked = ""
                if (action === "revoke")
                    panel.links.revoke(modelData, revision)
                else
                    panel.links.issue(modelData, revision)
                parked = busy ? row.Window.activeFocusItem : null
            }
            // The first usable button takes the focus, unless it has gone elsewhere since.
            function resume() {
                const at = row.Window.activeFocusItem, from = parked
                if (busy || !from)
                    return
                parked = null
                if (at === from || !at?.visible)
                    Array.from(shelf.children).concat(Array.from(bar.children))
                        .find(item => item.part && item.visible && item.enabled)?.forceActiveFocus(Qt.TabFocusReason)
            }
            // Gives the focus back to the button that asked, if the question had it.
            function dismiss() {
                const focused = confirm.activeFocus || cancel.activeFocus
                panel.asked = ""
                if (focused)
                    rest()
            }
            function rest() {
                const next = asking ? cancel : verbs.itemAt(actions.includes("make") ? 0 : panel.action === "revoke" ? 2 : 1)
                if (next.visible && next.enabled)
                    next.forceActiveFocus(Qt.TabFocusReason)
            }

            Component.onCompleted: cover()
            onHeldChanged: cover()
            onVisibleChanged: cover()
            onBusyChanged: busy ? cover() : Qt.callLater(resume)
            onFactChanged: if (asking && fact.revision !== panel.revision) dismiss()

            Rectangle { width: parent.width; height: 1; color: palette.midlight }
            Line { text: row.title; font.bold: true }
            Line { visible: text.length > 0; text: row.fact.stateId ? qsTrId(row.fact.stateId) : "" }
            Row {
                visible: !!row.fact.stateId && row.fact.stateId !== "overlay.none"
                spacing: 8
                Note { text: qsTrId("overlay.changed") }
                Note { text: row.fact.changed || qsTrId("provider.unknown") }
            }
            Line {
                visible: text.length > 0
                text: row.fact.messageId ? qsTrId(row.fact.messageId) : ""
                color: row.fact.messageId === "overlay.running" ? palette.windowText : palette.linkVisited
            }
            Line { visible: row.held; text: qsTrId("overlay.ready") }
            OrbitField {
                id: field
                visible: row.held
                width: parent.width
                name: row.modelData + "-link"
                label: row.title
                readOnly: true
            }
            // While a question is open, a link on the screen can only be covered or closed.
            Choices {
                id: shelf
                visible: row.held
                owner: row
                Choice {
                    part: "show"
                    enabled: !row.busy && (row.open || !panel.asked)
                    text: row.open ? qsTrId("overlay.hide") : qsTrId("overlay.show")
                    onClicked: {
                        const show = !row.open
                        row.cover()
                        if (show) {
                            field.text = panel.links.link(row.modelData)
                            field.showStart()
                        }
                        row.open = show
                        if (!enabled)
                            row.rest()
                    }
                }
                Choice {
                    part: "copy"
                    enabled: !row.busy && !panel.asked
                    text: qsTrId("overlay.copy")
                    onClicked: OrbitClipboard.copy([panel.links.link(row.modelData)])
                }
                Choice {
                    part: "close"
                    enabled: !row.busy
                    text: qsTrId("common.action.close")
                    onClicked: {
                        panel.links.closeLink(row.modelData)
                        row.rest()
                    }
                }
            }
            Note { visible: row.held; width: parent.width; wrapMode: Text.Wrap; text: qsTrId("overlay.copy_note") }
            Line {
                objectName: row.modelData + "-question"
                visible: row.asking
                text: qsTrId("overlay.ask_" + panel.action)
            }
            Choices {
                id: bar
                owner: row
                // The confirming button stands far from the one that asked, so that a second
                // press at the same point never confirms.
                layoutDirection: row.asking ? Qt.RightToLeft : Qt.LeftToRight
                Keys.onEscapePressed: row.dismiss()
                Choice {
                    id: confirm
                    part: "confirm"
                    visible: row.asking
                    primary: true
                    text: qsTrId("overlay." + panel.action)
                    onClicked: row.send(panel.action, panel.revision)
                }
                Choice { id: cancel; part: "cancel"; visible: row.asking; text: qsTrId("common.action.cancel"); onClicked: row.dismiss() }
                Repeater {
                    id: verbs
                    model: ["make", "replace", "revoke"]
                    Choice {
                        required property string modelData
                        part: modelData
                        visible: !row.asking && row.actions.includes(part)
                        enabled: row.ready
                        primary: part === "make"
                        text: qsTrId("overlay." + part)
                        onClicked: part === "make" ? row.send(part, row.fact.revision) : row.ask(part)
                    }
                }
            }
        }
    }
}
