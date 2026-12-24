// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Changes the target of the chosen milestone and shows what that does before it is saved.
ColumnLayout {
    id: form
    readonly property var mile: Mock.miles[Mock.mile]
    readonly property bool sound: !Mock.targetError
    readonly property int base: Mock.lowest
    readonly property int after: Math.floor(100 * (Mock.score - base) / Math.max(1, Mock.targetNumber - base))
    spacing: 12
    Field {
        label: Mock.t("New target", "Neues Ziel")
        unit: Mock.t("points", "Punkte")
        text: Mock.target
        error: Mock.targetError
        hint: Mock.t("Now %1. The targets must stay in ascending order.", "Jetzt %1. Die Ziele müssen aufsteigend bleiben.").arg(Mock.num(form.mile.target))
        onEdited: Mock.target = text
    }
    Rectangle {
        visible: form.sound && !Mock.reachesNow && form.mile.state === "next"
        Layout.fillWidth: true
        implicitHeight: change.implicitHeight + 20
        radius: Mock.corner
        color: Mock.well
        ColumnLayout {
            id: change
            x: 12
            y: 10
            width: parent.width - 24
            spacing: 4
            Txt { group: true; Layout.fillWidth: true; text: Mock.t("After saving", "Nach dem Speichern") }
            Fact { across: true; label: Mock.t("Progress", "Fortschritt"); value: Mock.pct(Mock.percent) + " → " + Mock.pct(form.after) }
            Fact { across: true; label: Mock.t("Points to go", "Noch benötigte Punkte"); value: Mock.num(form.mile.target - Mock.score) + " → " + Mock.num(Mock.targetNumber - Mock.score) }
        }
    }
    Notice {
        visible: Mock.reachesNow
        Layout.fillWidth: true
        kind: "warn"
        title: Mock.t("This milestone is then reached at once", "Dieser Meilenstein ist dann sofort erreicht")
        text: Mock.t("The score is already %1.", "Der Punktestand ist schon %1.").arg(Mock.num(Mock.score))
    }
    ActionChoice { visible: Mock.reachesNow; current: 1 }
    Notice {
        visible: form.mile.state === "done"
        Layout.fillWidth: true
        text: Mock.t("This milestone stays reached. Its actions do not run again.", "Dieser Meilenstein bleibt erreicht. Seine Aktionen laufen nicht noch einmal.")
    }
    FormKeys {
        ready: form.sound
        text: Mock.t("Save target", "Ziel speichern")
        onAccepted: Mock.view = ""
        onCancelled: Mock.view = ""
    }
}
