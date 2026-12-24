// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../shared"

// Version 3: the timer is the start page and the other pages circle it as planets. A page shows
// one narrow column and one step at a time; the way back always stands at the top left.
Frame {
    id: frame
    title: "Subathon · " + Mock.t("start page", "Startseite")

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

    // What each planet says about its page.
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
        property string kind: "idle"
        default property alias mark: front.data
        signal opened()
        Layout.fillWidth: true
        implicitHeight: Math.max(68, inside.implicitHeight + 26)
        radius: 24
        color: over.hovered ? Mock.lift : Mock.panel
        border.width: activeFocus ? 2 : 1
        border.color: activeFocus || over.hovered ? Mock.accent : Mock.line
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: name
        Keys.onSpacePressed: opened()
        HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: way.opened() }
        RowLayout {
            id: inside
            x: 20
            width: parent.width - 40
            anchors.verticalCenter: parent.verticalCenter
            spacing: 16
            Row { id: front; visible: children.length > 0 }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1
                Txt { Layout.fillWidth: true; size: 16; strong: true; text: way.name }
                Txt { visible: text.length > 0; Layout.fillWidth: true; size: 14; soft: true; text: way.note }
            }
            Dot { visible: way.word.length > 0 && way.kind.length > 0; kind: way.kind || "idle"; text: way.word }
            Txt { visible: way.word.length > 0 && !way.kind; size: 14; strong: true; soft: true; text: way.word }
            Glyph { implicitWidth: 18; implicitHeight: 18; shape: "next"; ink: Mock.soft }
        }
    }

    Sky {
        anchors.fill: parent
        centerX: width / 2
        centerY: frame.home ? start.middle : 120
        orbits: frame.home ? [262, start.reach, start.reach + 190] : [430, 560, 690]
        sparkles: frame.home ? [[width / 2 - 250, 118, 14], [width / 2 + 262, 560, 12]] : [[90, 200, 12], [width - 100, 470, 16]]
        planets: frame.home ? [] : [[width - 86, 210, 26, "#ffd3b5", "#e25fb0"], [104, height - 150, 18, "#83f3ec", "#8a6cf0"]]
    }

    // --- Start page ------------------------------------------------------------------------------
    Item {
        id: start
        anchors.fill: parent
        visible: frame.home
        // In a low window the ring and the orbits shrink, so the message below always fits.
        readonly property real ring: Math.min(470, height - 207 - message.implicitHeight)
        readonly property real middle: ring / 2 + 105
        readonly property real step: Math.min(200, ring * 0.43) // from one planet to the next
        readonly property real reach: Math.min(430, width / 2 - 228) // the orbit of the pages

        Dial {
            id: dial
            width: start.ring
            height: start.ring
            x: (parent.width - width) / 2
            y: start.middle - height / 2
            moons: false
        }
        // Three planets on each side; the middle one stands further out, on the same orbit.
        Repeater {
            model: ["milestones", "links", "rates", "connections", "settings", "users"]
            AbstractButton {
                id: world
                required property string modelData
                required property int index
                readonly property bool west: index < 3
                readonly property int row: index % 3
                readonly property real turn: Math.asin((row - 1) * start.step / start.reach)
                readonly property real planetX: start.width / 2 + (west ? -1 : 1) * start.reach * Math.cos(turn)
                readonly property real planetY: start.middle + (row - 1) * start.step
                readonly property bool free: Mock.allowed(modelData)
                width: 236
                height: 76
                x: west ? planetX + 32 - width : planetX - 32
                y: planetY - height / 2
                Accessible.name: Mock.pages.find(p => p.id === modelData).name
                onClicked: Mock.go(modelData)
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                background: Rectangle {
                    radius: 38
                    color: world.hovered ? Mock.lift : Mock.panel
                    border.width: world.visualFocus ? 2 : 1
                    border.color: world.hovered || world.visualFocus ? Mock.accent : Mock.line
                }
                contentItem: Item {
                    Planet {
                        id: globe
                        x: world.west ? parent.width - width - 6 : 6
                        anchors.verticalCenter: parent.verticalCenter
                        width: 58
                        height: 58
                        page: world.modelData
                        shape: world.free ? world.modelData : "lock"
                        faded: !world.free
                        Rectangle {
                            visible: world.free && Mock.alert(world.modelData)
                            x: world.west ? 0 : parent.width - width
                            width: 18
                            height: 18
                            radius: 9
                            color: Mock.bad
                            border.width: 3
                            border.color: Mock.panel
                        }
                    }
                    Column {
                        x: world.west ? 22 : 76
                        width: parent.width - 98
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 1
                        Txt { width: parent.width; size: 16; bold: true; horizontalAlignment: world.west ? Text.AlignRight : Text.AlignLeft; text: Mock.pages.find(p => p.id === world.modelData).name }
                        Txt { width: parent.width; size: 13; horizontalAlignment: world.west ? Text.AlignRight : Text.AlignLeft; soft: true
                              color: world.free && Mock.alert(world.modelData) ? Mock.bad : Mock.soft; text: frame.told(world.modelData) }
                    }
                }
            }
        }
        TimerKeys { id: keys; anchors.horizontalCenter: parent.horizontalCenter; y: start.middle + start.ring / 2 + 16; each: 156 }
        ColumnLayout {
            id: message
            anchors.horizontalCenter: parent.horizontalCenter
            y: keys.y + keys.height + 18
            width: 680
            Txt { visible: Mock.server && !Mock.observer; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; size: 16; soft: true; text: Mock.timerNote }
            Lost {}
            Watching {}
        }
    }

    // --- A page ------------------------------------------------------------------------------------
    Scroll {
        id: sheet
        anchors { fill: parent; topMargin: 84 }
        visible: !frame.home
        side: (width - 720) / 2
        gap: 14
        ColumnLayout {
            Layout.fillWidth: true
            Layout.topMargin: 18
            Layout.bottomMargin: 8
            spacing: 4
            Txt { visible: frame.deep; Layout.fillWidth: true; caps: true; text: Mock.pageName }
            Txt { Layout.fillWidth: true; size: 32; bold: true; text: frame.deep ? frame.step : Mock.pageName }
            Txt { visible: !frame.deep; Layout.fillWidth: true; soft: true; size: 16; text: Mock.pageHint }
        }
        Lost {}
        Watching {}
        Loader {
            Layout.fillWidth: true
            active: !frame.home
            sourceComponent: !Mock.allowed(Mock.page) ? denied
                : ({milestones: milestones, connections: connections, links: links, settings: settings, rates: rates, users: users})[Mock.page]
        }
    }

    // --- The top line ---------------------------------------------------------------------------------
    Item {
        width: parent.width
        height: 84
        Brand { visible: frame.home; x: 30; anchors.verticalCenter: parent.verticalCenter }
        AbstractButton {
            id: way
            visible: !frame.home
            x: 26
            anchors.verticalCenter: parent.verticalCenter
            height: 52
            leftPadding: 12
            rightPadding: 24
            Accessible.name: Mock.t("Back", "Zurück")
            onClicked: frame.back()
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            background: Rectangle { radius: 26; color: way.hovered ? Mock.lift : Mock.panel; border.width: way.visualFocus ? 2 : 1; border.color: way.hovered || way.visualFocus ? Mock.accent : Mock.line }
            contentItem: Row {
                spacing: 12
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 32
                    height: 32
                    radius: 16
                    color: Mock.accent
                    Glyph { anchors.centerIn: parent; anchors.horizontalCenterOffset: -1; width: 18; height: 18; shape: "back"; ink: Mock.accentInk }
                }
                Txt { anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.NoWrap; strong: true; size: 16; text: frame.deep ? frame.before : "Timer" }
            }
        }
        // The timer stays in sight, and is a way home from any depth.
        AbstractButton {
            id: mini
            visible: !frame.home
            anchors.centerIn: parent
            height: 52
            leftPadding: 24
            rightPadding: 24
            Accessible.name: Mock.t("To the timer", "Zum Timer")
            onClicked: Mock.go("timer")
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            background: Rectangle { radius: 26; color: mini.hovered ? Mock.lift : Mock.panel; border.width: mini.visualFocus ? 2 : 1; border.color: mini.hovered || mini.visualFocus ? Mock.accent : Mock.line }
            contentItem: Row {
                spacing: 14
                Txt { anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.NoWrap; size: 21; bold: true; text: Mock.clock; color: Mock.server ? Mock.ink : Mock.soft }
                Txt { anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.NoWrap; size: 14; strong: true; color: Mock.timerTone; text: Mock.timerWord }
            }
        }
        Row {
            anchors { right: parent.right; rightMargin: 26; verticalCenter: parent.verticalCenter }
            spacing: 12
            Txt { anchors.verticalCenter: parent.verticalCenter; size: 14; soft: true; text: Mock.me }
            AbstractButton {
                id: account
                width: 44
                height: 44
                Accessible.name: Mock.t("Language and appearance", "Sprache und Darstellung")
                onClicked: mine.visible ? mine.close() : mine.open()
                contentItem: Item { Glyph { anchors.centerIn: parent; width: 22; height: 22; shape: "users" } }
                background: Rectangle { radius: 22; color: Mock.panel; border.width: account.visualFocus || account.hovered ? 2 : 1; border.color: account.hovered || account.visualFocus ? Mock.accent : Mock.line }
                Popup {
                    id: mine
                    x: account.width - width
                    y: account.height + 8
                    width: 268
                    padding: 18
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                    background: Rectangle { radius: 22; color: Mock.panel; border.color: Mock.line }
                    contentItem: ColumnLayout {
                        spacing: 12
                        Fact { label: Mock.myRole; value: Mock.me }
                        Hairline {}
                        Prefs { Layout.fillWidth: true }
                    }
                }
            }
        }
    }
    Shortcut { sequence: "Escape"; enabled: !frame.home; onActivated: frame.back() }

    Component { id: denied; Denied { Layout.fillWidth: true } }

    Component {
        id: milestones
        ColumnLayout {
            id: page
            readonly property var it: Mock.miles[Mock.mile]
            spacing: 14
            // The path upwards through the targets
            Repeater {
                model: Mock.view === "" ? Mock.miles : []
                RowLayout {
                    id: mile
                    required property var modelData
                    required property int index
                    readonly property bool next: modelData.state === "next"
                    Layout.fillWidth: true
                    spacing: 18
                    Item {
                        implicitWidth: 40
                        Layout.fillHeight: true
                        Rectangle {
                            x: 18
                            width: 4
                            y: mile.index === 0 ? parent.height / 2 : -7
                            height: mile.index === 0 || mile.index === Mock.miles.length - 1 ? parent.height / 2 + 7 : parent.height + 14
                            color: mile.modelData.state === "done" ? Mock.good : Mock.track
                        }
                        Rectangle {
                            anchors.centerIn: parent
                            width: mile.next ? 40 : 30
                            height: width
                            radius: width / 2
                            color: mile.modelData.state === "done" ? Mock.good : Mock.panel
                            border.width: mile.modelData.state === "done" ? 0 : 3
                            border.color: mile.next ? Mock.rose : Mock.line
                            Glyph { visible: mile.modelData.state === "done"; anchors.centerIn: parent; width: 17; height: 17; shape: "check"; ink: Mock.panel }
                            Rectangle { visible: mile.next; anchors.centerIn: parent; width: 14; height: 14; radius: 7; color: Mock.rose }
                        }
                    }
                    Way {
                        visible: !mile.next
                        name: mile.modelData.name
                        note: Mock.t("%1 points", "%1 Punkte").arg(Mock.num(mile.modelData.target)) + (mile.modelData.when ? " · " + mile.modelData.when : "")
                        kind: mile.modelData.state === "done" ? "good" : "idle"
                        word: Mock.mileWord(mile.modelData)
                        onOpened: { Mock.mile = mile.index; Mock.view = "mile" }
                    }
                    Panel {
                        visible: mile.next
                        Layout.fillWidth: true
                        border.color: Mock.rose
                        border.width: 2
                        gap: 12
                        RowLayout {
                            Layout.fillWidth: true
                            Txt { Layout.fillWidth: true; size: 24; bold: true; text: mile.modelData.name }
                            Txt { size: 24; bold: true; color: Mock.rose; text: Mock.pct(Mock.percent) }
                        }
                        Bar {}
                        Txt { Layout.fillWidth: true; soft: true; text: Mock.t("%1 of %2 points, %3 to go", "%1 von %2 Punkten, noch %3").arg(Mock.num(Mock.score)).arg(Mock.num(mile.modelData.target)).arg(Mock.num(mile.modelData.target - Mock.score)) }
                        Flow {
                            visible: !Mock.observer
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 10
                            Btn { edits: true; small: true; text: Mock.t("Change target", "Ziel ändern"); onClicked: Mock.editTarget(mile.index) }
                            Btn { edits: true; small: true; text: Mock.t("Complete by hand", "Von Hand abschließen"); onClicked: { Mock.mile = mile.index; Mock.view = "complete" } }
                        }
                    }
                }
            }
            Panel {
                visible: Mock.view === "mile"
                Layout.fillWidth: true
                pad: 32
                RowLayout {
                    spacing: 20
                    Fact { Layout.preferredWidth: 10; label: Mock.t("Target", "Ziel"); value: Mock.num(page.it.target) }
                    Fact { Layout.preferredWidth: 10; label: Mock.t("State", "Stand"); value: Mock.mileWord(page.it) }
                    Fact { Layout.preferredWidth: 10; label: page.it.when ? Mock.t("Reached on", "Erreicht am") : Mock.t("Points to go", "Noch benötigt"); value: page.it.when || Mock.num(page.it.target - Mock.score) }
                }
                Hairline {}
                Txt { caps: true; Layout.fillWidth: true; text: Mock.t("Actions when reached", "Aktionen beim Erreichen") }
                MileActions { Layout.fillWidth: true; mile: page.it }
                Btn { visible: !Mock.observer; Layout.topMargin: 8; edits: true; text: Mock.t("Change target", "Ziel ändern"); onClicked: Mock.editTarget(Mock.mile) }
            }
            Panel {
                visible: Mock.view === "target" || Mock.view === "complete"
                Layout.fillWidth: true
                pad: 32
                Txt { Layout.fillWidth: true; size: 22; bold: true; text: page.it.name }
                TargetForm { visible: Mock.view === "target"; Layout.fillWidth: true }
                CompleteForm { visible: Mock.view === "complete"; Layout.fillWidth: true }
            }
        }
    }

    Component {
        id: connections
        ColumnLayout {
            spacing: 14
            Repeater {
                model: Mock.view === "" ? Mock.services : []
                Panel {
                    id: service
                    required property var modelData
                    Layout.fillWidth: true
                    pad: 30
                    gap: 10
                    RowLayout {
                        Layout.fillWidth: true
                        Txt { Layout.fillWidth: true; size: 22; bold: true; text: service.modelData.name }
                        Dot { kind: Mock.serviceKind(service.modelData.state); text: Mock.serviceWord(service.modelData.state) }
                    }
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
                pad: 32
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
            spacing: 14
            Repeater {
                model: Mock.links
                Panel {
                    id: link
                    required property var modelData
                    Layout.fillWidth: true
                    pad: 30
                    gap: 12
                    RowLayout {
                        Layout.fillWidth: true
                        Txt { Layout.fillWidth: true; size: 22; bold: true; text: link.modelData.name }
                        Dot { kind: Mock.linkKind(link.modelData.state); text: Mock.linkWord(link.modelData.state) }
                    }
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
            spacing: 14
            readonly property bool index0: Mock.view === ""
            Txt { visible: page.index0; caps: true; Layout.fillWidth: true; text: "Timer" }
            Way { visible: page.index0; name: Mock.t("Time limits", "Zeitgrenzen"); note: Mock.t("At most 12:00 left, end on 15 Mar at 20:00", "Höchstens 12:00 übrig, Ende am 15.03. um 20:00 Uhr"); onOpened: Mock.view = "limits" }
            Way { visible: page.index0; name: Mock.t("At zero", "Bei null"); note: Mock.t("Grace period of 2 minutes, then finish", "2 Minuten Nachfrist, dann Ende"); onOpened: Mock.view = "end" }
            Way { visible: page.index0; name: Mock.t("Interruptions", "Unterbrechungen"); note: Mock.t("Pause when the stream is offline for 30 seconds", "Pause, wenn der Stream 30 Sekunden offline ist"); onOpened: Mock.view = "breaks" }
            Txt { visible: page.index0; caps: true; Layout.fillWidth: true; Layout.topMargin: 12; text: Mock.t("Support", "Unterstützung") }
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
                pad: 32
                gap: 22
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
            spacing: 14
            RateTrouble {}
            Panel { visible: Mock.view === ""; Layout.fillWidth: true; pad: 30; RateFacts { Layout.fillWidth: true } }
            Panel { visible: Mock.view === ""; Layout.fillWidth: true; pad: 30; Txt { caps: true; Layout.fillWidth: true; text: Mock.t("Rates in use", "Verwendete Kurse") } RateTable { Layout.fillWidth: true } }
            Panel { visible: Mock.view === "manual"; Layout.fillWidth: true; pad: 32; ManualRateForm { Layout.fillWidth: true } }
        }
    }

    Component {
        id: users
        ColumnLayout {
            id: page
            spacing: 14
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
                pad: 30
                PersonBody { visible: Mock.view === "person"; Layout.fillWidth: true }
                InviteForm { visible: Mock.view === "invite" || Mock.view === "invited"; Layout.fillWidth: true }
                Sessions { visible: Mock.view === "sessions"; Layout.fillWidth: true }
                Changes { visible: Mock.view === "changes"; Layout.fillWidth: true }
            }
        }
    }
}
