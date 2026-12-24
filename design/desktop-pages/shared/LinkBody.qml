// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// One overlay link in its present state: none, just made, no longer shown, or revoked.
ColumnLayout {
    id: body
    required property var link
    readonly property string asked: Mock.ask.startsWith(link.id + ":") ? Mock.ask.split(":")[1] : ""
    property bool copied: false
    spacing: 14
    onLinkChanged: if (link.state !== "fresh") copied = false

    Rectangle {
        visible: body.link.state === "fresh" || body.link.state === "hidden"
        Layout.fillWidth: true
        implicitHeight: Math.max(48, address.implicitHeight + 26)
        radius: 16
        color: Mock.well
        border.width: body.link.state === "fresh" ? 2 : 1
        border.color: body.link.state === "fresh" ? Mock.accent : Mock.line
        Txt {
            id: address
            x: 16
            width: parent.width - 32
            anchors.verticalCenter: parent.verticalCenter
            wrapMode: Text.WrapAnywhere
            strong: body.link.state === "fresh"
            soft: body.link.state === "hidden"
            text: body.link.state === "fresh" ? body.link.text
                : Mock.t("Can no longer be shown", "Kann nicht mehr angezeigt werden")
        }
    }
    Txt {
        Layout.fillWidth: true
        soft: true
        text: ({
            none: Mock.t("Make a link and enter it in OBS as a browser source.", "Erstelle einen Link und trage ihn in OBS als Browserquelle ein."),
            fresh: Mock.t("You see this link only once. Copy it now and enter it in OBS as a browser source.",
                          "Du siehst diesen Link nur einmal. Kopiere ihn jetzt und trage ihn in OBS als Browserquelle ein."),
            hidden: Mock.t("The link works. If you have lost it, replace it with a new one.", "Der Link funktioniert. Wenn du ihn verloren hast, ersetze ihn durch einen neuen."),
            revoked: Mock.t("The old link has not worked since 12 Mar, 13:40. OBS shows nothing there until you enter a new one.",
                            "Der alte Link funktioniert seit 12.03., 13:40 Uhr nicht mehr. OBS zeigt dort nichts, bis du einen neuen einträgst.")
        })[body.link.state]
    }
    ColumnLayout {
        visible: body.link.state === "hidden"
        Layout.fillWidth: true
        spacing: 6
        Fact { across: true; label: Mock.t("Made", "Erstellt"); value: Mock.day("12 Mar 2027", "12.03.2027", "10:02") }
        Fact { across: true; label: Mock.t("Expires", "Läuft ab"); value: Mock.t("Never", "Nie") }
    }
    Flow {
        visible: !body.asked
        Layout.fillWidth: true
        spacing: 10
        Btn {
            visible: body.link.state === "none" || body.link.state === "revoked"
            kind: "main"
            edits: true
            text: Mock.t("Make link", "Link erstellen")
            onClicked: Mock.setLink(body.link.id, "fresh")
        }
        Btn {
            visible: body.link.state === "fresh"
            kind: "main"
            text: body.copied ? Mock.t("Copied", "Kopiert") : Mock.t("Copy link", "Link kopieren")
            onClicked: body.copied = true
        }
        Btn {
            visible: body.link.state === "fresh"
            text: Mock.t("Done, hide it", "Fertig, ausblenden")
            onClicked: Mock.setLink(body.link.id, "hidden")
        }
        Btn { visible: body.link.state === "hidden"; edits: true; text: Mock.t("Replace", "Ersetzen"); onClicked: Mock.ask = body.link.id + ":replace" }
        Btn { visible: body.link.state === "hidden"; edits: true; kind: "danger"; text: Mock.t("Revoke", "Widerrufen"); onClicked: Mock.ask = body.link.id + ":revoke" }
    }
    Rectangle {
        visible: body.asked.length > 0
        Layout.fillWidth: true
        implicitHeight: question.implicitHeight + 32
        radius: 18
        color: Mock.well
        border.color: Mock.rose
        ColumnLayout {
            id: question
            x: 18
            y: 16
            width: parent.width - 36
            spacing: 6
            Txt {
                Layout.fillWidth: true
                strong: true
                text: body.asked === "replace" ? Mock.t("Replace this link?", "Diesen Link ersetzen?") : Mock.t("Revoke this link?", "Diesen Link widerrufen?")
            }
            Txt {
                Layout.fillWidth: true
                size: 14
                soft: true
                text: body.asked === "replace"
                    ? Mock.t("The old link stops working at once. OBS shows nothing until you enter the new one.", "Der alte Link funktioniert sofort nicht mehr. OBS zeigt nichts, bis du den neuen einträgst.")
                    : Mock.t("The link stops working at once. You can make a new one at any time.", "Der Link funktioniert sofort nicht mehr. Du kannst jederzeit einen neuen erstellen.")
            }
            FormKeys {
                kind: body.asked === "replace" ? "main" : "danger"
                text: body.asked === "replace" ? Mock.t("Replace link", "Link ersetzen") : Mock.t("Revoke link", "Link widerrufen")
                onAccepted: Mock.setLink(body.link.id, body.asked === "replace" ? "fresh" : "revoked")
                onCancelled: Mock.ask = ""
            }
        }
    }
}
