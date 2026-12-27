// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: guide
    spacing: 20

    function step(id, command = "", expected = "", help = "") {
        return {instruction: id + ".instruction", command,
                expected: expected || id + ".expected", help: help || id + ".help"}
    }

    // Only IDs and literal lines belong here. Polling never rebuilds the selection.
    readonly property var steps: [
        // Shared setup
        step("provider.guide.before"),
        step("provider.guide.shared1", "sudo cat /etc/subathon/server/server.json"),
        step("provider.guide.shared2", "sudo systemctl stop subathon.target"),
        step("provider.guide.shared3", "systemctl is-active subathon-edge.service subathon-server.service"),
        step("provider.guide.shared4", "sudoedit /etc/subathon/server/server.json"),
        step("provider.guide.shared5", "\"twitch\": { \"installation_callback_url\": \"https://YOUR-SERVER/twitch-return\" }"),
        step("provider.guide.shared6", "\"streamelements\": { \"channel_id\": \"YOUR-ACCOUNT-ID\", \"settlement_policy\": \"accept_provider_settlement\" }"),
        step("provider.guide.shared7"),
        step("provider.guide.shared8", "sudo systemctl start subathon.target"),
        step("provider.guide.shared9", "sudo journalctl -u subathon-server.service -n 20 --no-pager"),
        step("provider.guide.shared10"),
        step("provider.guide.shared11", "sudo -u subathon-server /bin/bash"),
        step("provider.guide.shared12", "id -un"),
        step("provider.guide.shared13", "export LD_LIBRARY_PATH=/opt/subathon/lib:/opt/subathon/qt", "provider.guide.shared7.expected"),
        step("provider.guide.shared14", "export QT_PLUGIN_PATH=/opt/subathon/plugins", "provider.guide.shared7.expected", "provider.guide.shared13.help"),
        step("provider.guide.shared15"),
        step("provider.guide.failure"),
        // Twitch
        step("provider.guide.twitch1", "/opt/subathon/bin/subathon-server twitch-status --runtime-directory /run/subathon-server"),
        step("provider.guide.twitch2"),
        step("provider.guide.twitch3"),
        step("provider.guide.twitch4"),
        step("provider.guide.twitch5"),
        step("provider.guide.twitch6", "/opt/subathon/bin/subathon-server twitch-application --runtime-directory /run/subathon-server"),
        step("provider.guide.twitch7", "/opt/subathon/bin/subathon-server twitch-link --runtime-directory /run/subathon-server"),
        step("provider.guide.twitch8"),
        step("provider.guide.twitch9"),
        step("provider.guide.twitch10", "/opt/subathon/bin/subathon-server twitch-complete --runtime-directory /run/subathon-server"),
        step("provider.guide.twitch11", "/opt/subathon/bin/subathon-server twitch-status --runtime-directory /run/subathon-server"),
        // StreamElements
        step("provider.guide.elements1"),
        step("provider.guide.elements2"),
        step("provider.guide.elements3", "/opt/subathon/bin/subathon-server streamelements-jwt --runtime-directory /run/subathon-server"),
        step("provider.guide.elements4"),
        // Closing step
        step("provider.guide.finish", "exit")
    ]

    // Puts the keyboard at the first instruction. It is no Tab stop; Tab goes on to its command.
    function begin() { entries.itemAt(0).lead.forceActiveFocus(Qt.TabFocusReason) }

    component FocusMark: Rectangle {
        z: -1
        anchors.fill: parent
        radius: 6
        color: "transparent"
        border.width: parent.activeFocus ? 2 : 0
        border.color: palette.highlight
    }
    component Paragraph: Label {
        width: guide.width
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        font.pixelSize: 14
    }

    Repeater {
        id: entries
        model: guide.steps
        delegate: Column {
            id: entry
            required property var modelData
            readonly property alias lead: lead
            width: guide.width
            spacing: 6
            Paragraph {
                id: lead
                font.bold: true
                font.pixelSize: 16
                text: qsTrId(entry.modelData.instruction)
                Keys.onTabPressed: nextItemInFocusChain().forceActiveFocus(Qt.TabFocusReason)
                Keys.onBacktabPressed: nextItemInFocusChain(false).forceActiveFocus(Qt.BacktabFocusReason)
                FocusMark { anchors.margins: -5 }
            }
            TextEdit {
                width: guide.width
                visible: text.length > 0
                text: entry.modelData.command
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                readOnly: true
                selectByMouse: true
                selectByKeyboard: true
                activeFocusOnTab: true
                padding: 10
                color: palette.text
                selectionColor: palette.highlight
                selectedTextColor: palette.highlightedText
                // Windows has no font named monospace.
                font.family: Qt.platform.os === "windows" ? "Consolas" : "monospace"
                font.pixelSize: 16
                Accessible.name: qsTrId(entry.modelData.instruction)
                FocusMark {
                    color: palette.base
                    border.width: parent.activeFocus ? 2 : 1
                    border.color: parent.activeFocus ? palette.highlight : palette.midlight
                }
            }
            Paragraph { text: qsTrId(entry.modelData.expected) }
            Paragraph {
                text: qsTrId("provider.help")
                font.italic: true
            }
            Paragraph { text: qsTrId(entry.modelData.help) }
        }
    }
}
