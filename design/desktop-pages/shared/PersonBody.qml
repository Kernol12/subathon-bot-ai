// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// The chosen person: role, what it allows, and sessions.
ColumnLayout {
    id: body
    readonly property var person: Mock.people[Mock.person]
    readonly property int role: Mock.roles.findIndex(r => r.name === person.role)
    readonly property var open: Mock.sessions.filter(s => s.who === person.name)
    spacing: 12
    Notice {
        visible: body.person.kind === "owner"
        Layout.fillWidth: true
        text: Mock.t("The owner has every right. This role cannot be changed here, only handed over to another person.",
                     "Der Inhaber hat alle Rechte. Diese Rolle lässt sich hier nicht ändern, nur an eine andere Person übergeben.")
    }
    Pick {
        visible: body.role >= 0
        label: Mock.t("Role", "Rolle")
        choices: Mock.roles.map(r => r.name)
        current: body.role
        hint: current >= 0 ? Mock.roles[current].can : ""
    }
    Hairline {}
    Txt { group: true; Layout.fillWidth: true; text: Mock.t("Signed-in sessions", "Angemeldete Sitzungen") }
    Txt { visible: body.open.length === 0; Layout.fillWidth: true; soft: true; text: Mock.t("This person is not signed in.", "Diese Person ist nicht angemeldet.") }
    Repeater {
        model: body.open
        RowLayout {
            id: session
            required property var modelData
            spacing: 14
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1
                Txt { Layout.fillWidth: true; strong: true; text: session.modelData.where }
                Txt { Layout.fillWidth: true; size: 13; soft: true; text: Mock.t("Since %1", "Seit %1").arg(session.modelData.since) }
            }
            Btn { small: true; edits: true; kind: "danger"; text: Mock.t("Sign out", "Abmelden") }
        }
    }
}
