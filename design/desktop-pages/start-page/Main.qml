// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../shared"

// Version 3: the timer is the start page, with a button for every other page beside it. A page
// shows one narrow column and one step at a time; the way back always stands at the top left.
Frame {
    id: frame
    title: "Subathon · " + Mock.t("start page", "Startseite")

    readonly property bool inside: Mock.entry === ""
    readonly property bool home: Mock.page === "timer"
    readonly property bool deep: Mock.view !== "" && Mock.allowed(Mock.page)
    function back() {
        if (deep) {
            Mock.view = Mock.view === "invited" ? "" : Mock.view === "rule" ? "rules" : ""
            Mock.ask = ""
        } else {
            Mock.go("timer")
        }
    }
    // The step inside a page, as the heading of its column.
    readonly property string step: ({
        mile: Mock.miles[Mock.mile].name, target: Mock.t("Change target", "Ziel ändern"), complete: Mock.t("Complete by hand", "Von Hand abschließen"),
        twitch: Mock.t("Connect Twitch", "Twitch verbinden"), elements: Mock.t("Connect StreamElements", "StreamElements verbinden"),
        limits: Mock.t("Time limits", "Zeitgrenzen"), end: Mock.t("At zero", "Bei null"), breaks: Mock.t("Interruptions", "Unterbrechungen"),
        rules: Mock.t("Rules", "Regeln"), rule: Mock.rules[Mock.rule].name, manual: Mock.t("Manual rate for USD", "Eigener Kurs für USD"),
        person: Mock.people[Mock.person].name, invite: Mock.t("Invite someone", "Jemanden einladen"), invited: Mock.t("Invitation is ready", "Einladung ist bereit"),
        sessions: Mock.t("Signed-in sessions", "Angemeldete Sitzungen"), changes: Mock.t("Who changed what", "Wer was geändert hat")
    })[Mock.view] ?? ""
    // The step before this one.
    readonly property string before: Mock.view === "rule" ? Mock.t("Rules", "Regeln") : Mock.pageName

    // What each button says about its page.
    function told(id) {
        if (!Mock.allowed(id))
            return Mock.t("Not allowed for you", "Für dich nicht erlaubt")
        return ({
            milestones: Mock.t("%1 at %2", "%1 bei %2").arg(Mock.miles[2].name).arg(Mock.pct(Mock.percent)),
            connections: !Mock.server ? Mock.t("Unknown", "Unbekannt") : Mock.alert("connections") ? Mock.t("Needs your attention", "Braucht deine Aufmerksamkeit") : Mock.t("Both connected", "Beide verbunden"),
            links: Mock.t("2 links active", "2 Links aktiv"),
            settings: Mock.t("4 of 5 rules are on", "4 von 5 Regeln sind an"),
            rates: Mock.ratesOk ? Mock.t("From 12 Mar 2027", "Vom 12.03.2027") : Mock.t("Request failed", "Abruf fehlgeschlagen"),
            users: Mock.t("3 of 5 signed in", "3 von 5 angemeldet")
        })[id]
    }

    // A line that leads one step deeper.
    component Way: Rectangle {
        id: way
        property string name
        property string note
        property string word
        property string kind: "idle" // "" for a word without a state
        default property alias mark: front.data
        signal opened()
        Layout.fillWidth: true
        implicitHeight: inside.implicitHeight + 20
        radius: Mock.corner + 2
        color: over.hovered ? Mock.lift : Mock.panel
        border.width: activeFocus ? 2 : 1
        border.color: activeFocus ? Mock.accent : Mock.line
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: name
        Keys.onSpacePressed: opened()
        HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: way.opened() }
        RowLayout {
            id: inside
            x: 16
            width: parent.width - 28
            anchors.verticalCenter: parent.verticalCenter
            spacing: 12
            Row { id: front; visible: children.length > 0 }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1
                Txt { Layout.fillWidth: true; strong: true; text: way.name }
                Txt { visible: text.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: way.note }
            }
            Dot { visible: way.word.length > 0 && way.kind.length > 0; kind: way.kind || "idle"; text: way.word }
            Txt { visible: way.word.length > 0 && !way.kind; size: 13; soft: true; text: way.word }
            Glyph { implicitWidth: 14; implicitHeight: 14; shape: "next"; ink: Mock.soft }
        }
    }
    component Heading: RowLayout {
        id: heading
        property string text
        property string kind
        property string word
        Layout.fillWidth: true
        Txt { Layout.fillWidth: true; size: 16; bold: true; text: heading.text }
        Dot { kind: heading.kind; text: heading.word }
    }

    // --- Start page ------------------------------------------------------------------------------
    Scroll {
        anchors { fill: parent; topMargin: 48 }
        visible: frame.home && frame.inside
        side: Math.max(20, (width - 1040) / 2)
        Lost { Layout.topMargin: 16 }
        Watching { Layout.topMargin: 16 }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Mock.canEdit ? 48 : 12
            spacing: 20
            component Side: ColumnLayout {
                id: side
                property var ways
                Layout.preferredWidth: 10
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 40
                spacing: 12
                Repeater {
                    model: side.ways
                    Rectangle {
                        id: tile
                        required property string modelData
                        readonly property bool free: Mock.allowed(modelData)
                        readonly property bool alarm: free && Mock.alert(modelData)
                        Layout.fillWidth: true
                        implicitHeight: facts.implicitHeight + 32
                        radius: Mock.corner + 2
                        color: over.hovered ? Mock.lift : Mock.panel
                        border.width: activeFocus ? 2 : 1
                        border.color: activeFocus ? Mock.accent : Mock.line
                        activeFocusOnTab: true
                        Accessible.role: Accessible.Button
                        Accessible.name: Mock.pages.find(p => p.id === modelData).name
                        Keys.onSpacePressed: Mock.go(modelData)
                        HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: Mock.go(tile.modelData) }
                        ColumnLayout {
                            id: facts
                            x: 16
                            y: 16
                            width: parent.width - 32
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 10
                                Glyph { shape: tile.modelData; ink: tile.free ? Mock.ink : Mock.soft }
                                Txt { Layout.fillWidth: true; size: 15; strong: true; soft: !tile.free; text: Mock.pages.find(p => p.id === tile.modelData).name }
                                Glyph { visible: !tile.free; implicitWidth: 13; implicitHeight: 13; shape: "lock"; ink: Mock.soft }
                            }
                            Txt { Layout.fillWidth: true; size: 13; color: tile.alarm ? Mock.bad : Mock.soft; text: frame.told(tile.modelData) }
                        }
                    }
                }
            }
            Side { ways: ["milestones", "connections", "links"] }
            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: 380
                Layout.maximumWidth: 380
                spacing: 18
                Dial { Layout.alignment: Qt.AlignHCenter; implicitWidth: 330 }
                TimerKeys { Layout.alignment: Qt.AlignHCenter }
                Txt { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; soft: true; text: Mock.timerNote }
            }
            Side { ways: ["settings", "rates", "users"] }
        }
    }

    // --- A page ------------------------------------------------------------------------------------
    Scroll {
        anchors { fill: parent; topMargin: 48 }
        visible: !frame.home && frame.inside
        side: (width - 640) / 2
        ColumnLayout {
            Layout.fillWidth: true
            Layout.topMargin: 20
            spacing: 2
            Txt { visible: frame.deep; Layout.fillWidth: true; soft: true; text: Mock.pageName }
            Txt { Layout.fillWidth: true; size: 20; bold: true; text: frame.deep ? frame.step : Mock.pageName }
        }
        Lost {}
        Watching {}
        Loader {
            Layout.fillWidth: true
            active: !frame.home && frame.inside
            sourceComponent: !Mock.allowed(Mock.page) ? denied
                : ({milestones: milestones, connections: connections, links: links, settings: settings, rates: rates, users: users})[Mock.page]
        }
    }

    Item {
        anchors { fill: parent; topMargin: 48 }
        visible: !frame.inside
        EntryForm { anchors.centerIn: parent }
    }

    // --- The top line ---------------------------------------------------------------------------------
    Rectangle {
        width: parent.width
        height: 48
        color: Mock.panel
        Rectangle { y: parent.height - 1; width: parent.width; height: 1; color: Mock.line }
        Brand { visible: frame.home || !frame.inside; x: 20; anchors.verticalCenter: parent.verticalCenter }
        Btn {
            visible: !frame.home && frame.inside
            x: 20
            anchors.verticalCenter: parent.verticalCenter
            small: true
            mark: "back"
            text: frame.deep ? frame.before : "Timer"
            Accessible.name: Mock.t("Back", "Zurück")
            onClicked: frame.back()
        }
        // The time stays in sight, and is a way home from any depth.
        AbstractButton {
            id: mini
            visible: !frame.home && frame.inside
            anchors.centerIn: parent
            height: 32
            leftPadding: 12
            rightPadding: 12
            Accessible.name: Mock.t("To the timer", "Zum Timer")
            onClicked: Mock.go("timer")
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            background: Rectangle { radius: Mock.corner; color: mini.hovered ? Mock.lift : "transparent"; border.width: mini.visualFocus ? 2 : 0; border.color: Mock.accent }
            contentItem: Item {
                implicitWidth: time.implicitWidth
                MiniTime { id: time; anchors.centerIn: parent }
            }
        }
        Account { anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter } }
    }
    Shortcut { sequence: "Escape"; enabled: !frame.home && frame.inside; onActivated: frame.back() }

    Component { id: denied; Denied { Layout.fillWidth: true } }

    Component {
        id: milestones
        ColumnLayout {
            id: page
            readonly property var it: Mock.miles[Mock.mile]
            spacing: 12
            // The next milestone stands out, the others are short lines before and after it.
            Repeater {
                model: Mock.view === "" ? Mock.miles : []
                ColumnLayout {
                    id: mile
                    required property var modelData
                    required property int index
                    readonly property bool next: modelData.state === "next"
                    Layout.fillWidth: true
                    Way {
                        visible: !mile.next
                        name: mile.modelData.name
                        note: Mock.t("%1 points", "%1 Punkte").arg(Mock.num(mile.modelData.target)) + (mile.modelData.when ? " · " + mile.modelData.when : "")
                        kind: ""
                        word: Mock.mileWord(mile.modelData)
                        onOpened: { Mock.mile = mile.index; Mock.view = "mile" }
                        MileMark { state0: mile.modelData.state }
                    }
                    Panel {
                        visible: mile.next
                        Layout.fillWidth: true
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12
                            MileMark { state0: "next" }
                            Txt { Layout.fillWidth: true; size: 16; bold: true; text: mile.modelData.name }
                            Txt { size: 13; strong: true; text: Mock.mileWord(mile.modelData) }
                        }
                        Bar {}
                        Txt { Layout.fillWidth: true; soft: true; text: Mock.mileNote }
                        Flow {
                            visible: !Mock.observer
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 8
                            Btn { edits: true; text: Mock.t("Change target", "Ziel ändern"); onClicked: Mock.editTarget(mile.index) }
                            Btn { edits: true; text: Mock.t("Complete by hand", "Von Hand abschließen"); onClicked: { Mock.mile = mile.index; Mock.view = "complete" } }
                        }
                    }
                }
            }
            Panel {
                visible: Mock.view === "mile"
                Layout.fillWidth: true
                RowLayout {
                    spacing: 12
                    Fact { Layout.preferredWidth: 10; label: Mock.t("Target", "Ziel"); value: Mock.num(page.it.target) }
                    Fact { Layout.preferredWidth: 10; label: Mock.t("State", "Stand"); value: Mock.mileWord(page.it) }
                    Fact { Layout.preferredWidth: 10; label: page.it.when ? Mock.t("Reached on", "Erreicht am") : Mock.t("Points to go", "Noch benötigt"); value: page.it.when || Mock.num(page.it.target - Mock.score) }
                }
                Hairline {}
                Txt { group: true; Layout.fillWidth: true; text: Mock.t("Actions when reached", "Aktionen beim Erreichen") }
                MileActions { Layout.fillWidth: true; mile: page.it }
                Btn { visible: !Mock.observer; Layout.topMargin: 8; edits: true; text: Mock.t("Change target", "Ziel ändern"); onClicked: Mock.editTarget(Mock.mile) }
            }
            Panel {
                visible: Mock.view === "target" || Mock.view === "complete"
                Layout.fillWidth: true
                Txt { Layout.fillWidth: true; size: 16; bold: true; text: page.it.name }
                TargetForm { visible: Mock.view === "target"; Layout.fillWidth: true }
                CompleteForm { visible: Mock.view === "complete"; Layout.fillWidth: true }
            }
        }
    }

    Component {
        id: connections
        ColumnLayout {
            spacing: 12
            Repeater {
                model: Mock.view === "" ? Mock.services : []
                Panel {
                    id: service
                    required property var modelData
                    Layout.fillWidth: true
                    Heading { text: service.modelData.name; kind: Mock.serviceKind(service.modelData.state); word: Mock.serviceWord(service.modelData.state) }
                    Txt { Layout.fillWidth: true; color: service.modelData.state === "failed" ? Mock.bad : Mock.ink; text: Mock.serviceNote(service.modelData.state) }
                    Txt { Layout.fillWidth: true; soft: true; text: service.modelData.gives + ". " + service.modelData.limit }
                    Btn {
                        Layout.topMargin: 6
                        edits: true
                        kind: ["off", "failed"].includes(service.modelData.state) ? "main" : "plain"
                        text: service.modelData.state === "off" ? Mock.t("Connect", "Verbinden")
                            : service.modelData.state === "failed" ? Mock.t("Enter a new token", "Neues Token eingeben") : Mock.t("Change access data", "Zugangsdaten ändern")
                        onClicked: Mock.view = service.modelData.id
                    }
                }
            }
            Panel {
                visible: Mock.view !== ""
                Layout.fillWidth: true
                Loader {
                    Layout.fillWidth: true
                    active: Mock.view !== ""
                    sourceComponent: ConnectForm { service: Mock.view === "elements" ? "elements" : "twitch" }
                }
            }
        }
    }

    Component {
        id: links
        ColumnLayout {
            spacing: 12
            Repeater {
                model: Mock.links
                Panel {
                    id: link
                    required property var modelData
                    Layout.fillWidth: true
                                        Heading { text: link.modelData.name; kind: Mock.linkKind(link.modelData.state); word: Mock.linkWord(link.modelData.state) }
                    Txt { Layout.fillWidth: true; text: link.modelData.shows }
                    LinkBody { Layout.fillWidth: true; link: link.modelData }
                }
            }
        }
    }

    Component {
        id: settings
        ColumnLayout {
            id: page
            spacing: 12
            readonly property bool index0: Mock.view === ""
            Txt { visible: page.index0; group: true; Layout.fillWidth: true; text: "Timer" }
            Way { visible: page.index0; name: Mock.t("Time limits", "Zeitgrenzen"); note: Mock.t("At most 12:00 left, end on 15 Mar at 20:00", "Höchstens 12:00 übrig, Ende am 15.03. um 20:00 Uhr"); onOpened: Mock.view = "limits" }
            Way { visible: page.index0; name: Mock.t("At zero", "Bei null"); note: Mock.t("Grace period of 2 minutes, then finish", "2 Minuten Nachfrist, dann Ende"); onOpened: Mock.view = "end" }
            Way { visible: page.index0; name: Mock.t("Interruptions", "Unterbrechungen"); note: Mock.t("Pause when the stream is offline for 30 seconds", "Pause, wenn der Stream 30 Sekunden offline ist"); onOpened: Mock.view = "breaks" }
            Txt { visible: page.index0; group: true; Layout.fillWidth: true; Layout.topMargin: 12; text: Mock.t("Support", "Unterstützung") }
            Way { visible: page.index0; name: Mock.t("Rules", "Regeln"); note: Mock.t("What support adds: 4 of 5 rules are on", "Was Unterstützung bringt: 4 von 5 Regeln sind an"); onOpened: Mock.view = "rules" }
            Repeater {
                model: Mock.view === "rules" ? Mock.rules : []
                Way {
                    required property var modelData
                    required property int index
                    name: modelData.name
                    note: modelData.trigger + " · " + modelData.condition + "\n" + modelData.effect
                    kind: modelData.on ? "good" : "idle"
                    word: modelData.on ? Mock.t("On", "Ein") : Mock.t("Off", "Aus")
                    onOpened: { Mock.rule = index; Mock.view = "rule" }
                }
            }
            Panel {
                visible: ["limits", "end", "breaks", "rule"].includes(Mock.view)
                Layout.fillWidth: true
                gap: 16
                Loader { Layout.fillWidth: true; sourceComponent: Mock.view === "rule" ? ruleForm : timerForm }
                Btn { kind: "main"; edits: true; text: Mock.t("Save changes", "Änderungen speichern"); onClicked: frame.back() }
            }
            Component { id: ruleForm; RuleForm {} }
            Component { id: timerForm; SettingsForm { group: ["limits", "end", "breaks"].includes(Mock.view) ? Mock.view : "limits" } }
        }
    }

    Component {
        id: rates
        ColumnLayout {
            spacing: 12
            RateTrouble {}
            Panel { visible: Mock.view === ""; Layout.fillWidth: true; RateFacts { Layout.fillWidth: true } }
            Panel { visible: Mock.view === ""; Layout.fillWidth: true; Txt { group: true; Layout.fillWidth: true; text: Mock.t("Rates in use", "Verwendete Kurse") } RateTable { Layout.fillWidth: true } }
            Panel { visible: Mock.view === "manual"; Layout.fillWidth: true; ManualRateForm { Layout.fillWidth: true } }
        }
    }

    Component {
        id: users
        ColumnLayout {
            id: page
            spacing: 12
            readonly property bool index0: Mock.view === ""
            Repeater {
                model: page.index0 ? Mock.people : []
                Way {
                    id: person
                    required property var modelData
                    required property int index
                    name: modelData.name
                    note: modelData.seen
                    kind: ""
                    word: modelData.role
                    onOpened: { Mock.person = index; Mock.view = "person" }
                }
            }
            Btn { visible: page.index0; kind: "main"; edits: true; text: Mock.t("Invite someone", "Jemanden einladen"); onClicked: Mock.view = "invite" }
            Way { visible: page.index0; Layout.topMargin: 12; name: Mock.t("Signed-in sessions", "Angemeldete Sitzungen"); note: Mock.t("3 people are signed in now", "3 Personen sind jetzt angemeldet"); onOpened: Mock.view = "sessions" }
            Way { visible: page.index0; name: Mock.t("Who changed what", "Wer was geändert hat"); note: Mock.t("Latest: timer resumed today at 14:30", "Zuletzt: Timer fortgesetzt, heute um 14:30 Uhr"); onOpened: Mock.view = "changes" }
            Panel {
                visible: !page.index0
                Layout.fillWidth: true
                PersonBody { visible: Mock.view === "person"; Layout.fillWidth: true }
                InviteForm { visible: Mock.view === "invite" || Mock.view === "invited"; Layout.fillWidth: true }
                Sessions { visible: Mock.view === "sessions"; Layout.fillWidth: true }
                Changes { visible: Mock.view === "changes"; Layout.fillWidth: true }
            }
        }
    }
}
