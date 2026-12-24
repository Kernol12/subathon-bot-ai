// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts

// One group of timer settings: "limits", "end" or "breaks".
ColumnLayout {
    id: form
    required property string group
    readonly property var parts: ({limits: limits, end: end, breaks: breaks})
    spacing: 18
    Loader {
        Layout.fillWidth: true
        sourceComponent: form.parts[form.group]
    }

    Component {
        id: limits
        ColumnLayout {
            spacing: 18
            Toggle {
                id: capped
                on: true
                label: Mock.t("Maximum time left", "Maximale Restzeit")
                hint: Mock.t("Support adds no time above this value.", "Unterstützung fügt darüber hinaus keine Zeit hinzu.")
            }
            Field {
                visible: capped.on
                label: Mock.t("Hours and minutes", "Stunden und Minuten")
                text: Mock.cap
                error: Mock.capWrong ? Mock.t("Enter hours and minutes, such as 12:00.", "Gib Stunden und Minuten ein, zum Beispiel 12:00.") : ""
                onEdited: Mock.cap = text
            }
            Notice {
                visible: capped.on && Mock.capLowered
                Layout.fillWidth: true
                kind: "warn"
                title: Mock.t("%1 is less than the time left now", "%1 ist weniger als die jetzige Restzeit").arg(Mock.cap)
                text: Mock.t("The timer shows %1. Choose what should happen.", "Der Timer zeigt %1. Wähle, was geschehen soll.").arg(Mock.clock)
            }
            Choices {
                visible: capped.on && Mock.capLowered
                choices: [
                    {name: Mock.t("Keep the time", "Zeit behalten"), note: Mock.t("The time left stays. Support adds nothing until it is below the new maximum.", "Die Restzeit bleibt. Unterstützung fügt erst wieder Zeit hinzu, wenn sie unter dem neuen Maximum liegt.")},
                    {name: Mock.t("Reduce the time", "Zeit verringern"), note: Mock.t("The time left drops to %1 at once.", "Die Restzeit sinkt sofort auf %1.").arg(Mock.cap)},
                    {name: Mock.t("Change nothing", "Nichts ändern"), note: Mock.t("The old maximum of 12:00 stays.", "Das alte Maximum von 12:00 bleibt.")}
                ]
            }
            Hairline {}
            Toggle {
                id: hard
                on: true
                label: Mock.t("Latest end", "Spätestes Ende")
                hint: Mock.t("The subathon ends then, even during a pause.", "Dann endet der Subathon, auch während einer Pause.")
            }
            RowLayout {
                visible: hard.on
                spacing: 12
                Field { label: Mock.t("Date", "Datum"); text: Mock.t("15 Mar 2027", "15.03.2027") }
                Field { label: Mock.t("Time", "Uhrzeit"); text: "20:00" }
            }
            Hairline {}
            Toggle {
                id: planned
                on: true
                label: Mock.t("Planned pauses", "Geplante Pausen")
                hint: Mock.t("Next: tonight, 01:00 to 08:00", "Nächste: heute Nacht, 01:00 bis 08:00 Uhr")
            }
            RowLayout {
                visible: planned.on
                spacing: 12
                Field { label: Mock.t("Every day from", "Täglich von"); text: "01:00" }
                Field { label: Mock.t("to", "bis"); text: "08:00" }
            }
            Pick {
                visible: planned.on
                label: Mock.t("Time zone", "Zeitzone")
                choices: ["Europe/Berlin", "Europe/London", "UTC"]
            }
        }
    }
    Component {
        id: end
        ColumnLayout {
            spacing: 18
            Choices {
                current: 1
                label: Mock.t("When the time reaches zero", "Wenn die Zeit abgelaufen ist")
                choices: [
                    {name: Mock.t("Finish at once", "Sofort beenden")},
                    {name: Mock.t("Grace period first", "Zuerst eine Nachfrist"), note: Mock.t("Support during it continues the countdown.", "Unterstützung in dieser Zeit setzt den Countdown fort.")},
                    {name: Mock.t("Wait for confirmation", "Auf Bestätigung warten")}
                ]
            }
            Field { label: Mock.t("Length of the grace period", "Dauer der Nachfrist"); text: "02:00"; unit: "min" }
            Pick {
                label: Mock.t("The next time", "Beim nächsten Mal")
                choices: [Mock.t("A full grace period again", "Wieder die volle Nachfrist"), Mock.t("Only what is left of it", "Nur der Rest der Nachfrist")]
            }
            Hairline {}
            Pick {
                label: Mock.t("A refund takes more than the time left", "Eine Rückzahlung nimmt mehr als die Restzeit")
                current: 2
                choices: [Mock.t("Stop at zero", "Bei null anhalten"), Mock.t("Keep as time debt", "Als Zeitschuld merken"), Mock.t("Ask me", "Mich fragen")]
            }
            Hairline {}
            Toggle {
                label: Mock.t("Count support after the end", "Unterstützung nach dem Ende zählen")
                hint: Mock.t("It is always recorded. This lets it move the milestones too.", "Sie wird immer aufgezeichnet. So zählt sie auch für die Meilensteine.")
            }
        }
    }
    Component {
        id: breaks
        ColumnLayout {
            spacing: 18
            Toggle {
                id: offline
                on: true
                label: Mock.t("Pause when the stream is offline", "Pausieren, wenn der Stream offline ist")
            }
            Field { visible: offline.on; label: Mock.t("After", "Nach"); text: "30"; unit: Mock.t("seconds", "Sekunden") }
            Hairline {}
            Toggle {
                id: client
                label: Mock.t("Pause when the streaming computer disconnects", "Pausieren, wenn der Streaming-Rechner die Verbindung verliert")
            }
            Field { visible: client.on; label: Mock.t("After", "Nach"); text: "30"; unit: Mock.t("seconds", "Sekunden") }
            Hairline {}
            Toggle {
                label: Mock.t("Pause when the stream status is unknown", "Pausieren, wenn der Streamstatus unbekannt ist")
                hint: Mock.t("Otherwise you only see a notice.", "Sonst siehst du nur einen Hinweis.")
            }
            Hairline {}
            Choices {
                label: Mock.t("If the server was off", "Wenn der Server aus war")
                choices: [
                    {name: Mock.t("Keep the time as it was", "Die Zeit bleibt stehen")},
                    {name: Mock.t("Subtract the missed time", "Die verpasste Zeit abziehen")},
                    {name: Mock.t("Pause and ask me", "Pausieren und mich fragen")}
                ]
            }
        }
    }
}
