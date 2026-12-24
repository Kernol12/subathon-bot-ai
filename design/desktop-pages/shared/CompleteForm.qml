// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// Completes the next milestone by hand.
ColumnLayout {
    id: form
    readonly property var mile: Mock.miles[Mock.mile]
    spacing: 12
    Txt {
        Layout.fillWidth: true
        soft: true
        text: Mock.t("The score stays at %1. The milestone counts as reached and shows a deficit of %2 points.",
                     "Der Punktestand bleibt bei %1. Der Meilenstein gilt als erreicht und zeigt einen Fehlbetrag von %2 Punkten.")
              .arg(Mock.num(Mock.score)).arg(Mock.num(form.mile.target - Mock.score))
    }
    ActionChoice { }
    Field {
        label: Mock.t("Reason", "Grund")
        text: Mock.t("Played early because the guest had to leave", "Vorgezogen, weil der Gast früher gehen musste")
        hint: Mock.t("Saved with your name in the list of changes.", "Wird mit deinem Namen in den Änderungen gespeichert.")
    }
    FormKeys {
        text: Mock.t("Complete milestone", "Meilenstein abschließen")
        onAccepted: Mock.view = ""
        onCancelled: Mock.view = ""
    }
}
