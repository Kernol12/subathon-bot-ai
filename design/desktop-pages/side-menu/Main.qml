// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts
import "../shared"

// Version 1: the menu always stands at the side. Every page is a list with its details beside it.
Frame {
    id: frame
    title: "Subathon · " + Mock.t("side menu", "Menü an der Seite")

    // One line of a list that chooses what the right side shows.
    component Entry: Rectangle {
        id: entry
        property bool chosen: false
        default property alias content: row.data
        signal picked()
        Layout.fillWidth: true
        implicitHeight: row.implicitHeight + 20
        radius: 18
        color: chosen ? Mock.lift : over.hovered ? Mock.well : "transparent"
        border.width: activeFocus ? 2 : chosen ? 1 : 0
        border.color: Mock.accent
        activeFocusOnTab: true
        Accessible.role: Accessible.ListItem
        Keys.onSpacePressed: picked()
        HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: entry.picked() }
        RowLayout {
            id: row
            x: 14
            y: 10
            width: parent.width - 28
            spacing: 14
        }
    }
    component Lines: ColumnLayout {
        id: lines
        property string first
        property string second
        Layout.fillWidth: true
        spacing: 1
        Txt { Layout.fillWidth: true; strong: true; text: lines.first }
        Txt { visible: text.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: lines.second }
    }
    // List on the left, details on the right, each as tall as it needs. Each side scrolls by itself.
    component Split: Item {
        id: split
        property alias list: left.data
        property alias detail: right.content
        property alias footer: below.data // stays in sight below the details
        readonly property real foot: below.children.length ? 76 : 0
        readonly property real most: height - 28
        implicitWidth: 800
        implicitHeight: 400
        Rectangle {
            id: board
            width: 344
            height: Math.min(split.most, left.implicitHeight + 24)
            radius: 26
            color: Mock.panel
            border.color: Mock.line
            Scroll {
                anchors { fill: parent; margins: 12; rightMargin: 1 }
                foot: 0
                lane: 11
                ColumnLayout { id: left; Layout.fillWidth: true; spacing: 4 }
            }
        }
        Rectangle {
            x: board.width + 20
            width: split.width - x
            height: Math.min(split.most, Math.max(300, right.contentHeight + 42 + split.foot))
            radius: 26
            color: Mock.panel
            border.color: Mock.line
            Scroll {
                id: right
                anchors { fill: parent; topMargin: 28; bottomMargin: 14 + split.foot; leftMargin: 4; rightMargin: 4 }
                side: 26
                foot: 14
                gap: 18
            }
            Rectangle { visible: split.foot > 0; x: 1; y: parent.height - split.foot; width: parent.width - 2; height: 1; color: Mock.line }
            Item { id: below; x: 30; y: parent.height - split.foot + 16; width: parent.width - 60; height: 44 }
        }
    }
    component Heading: RowLayout {
        id: heading
        property string text
        property string kind
        property string word
        Layout.fillWidth: true
        spacing: 16
        Txt { Layout.fillWidth: true; size: 24; bold: true; text: heading.text }
        Dot { visible: heading.word.length > 0; kind: heading.kind || "good"; text: heading.word }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // The menu
        Rectangle {
            Layout.preferredWidth: 246
            Layout.fillHeight: true
            color: Mock.panel
            Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Mock.line }
            ColumnLayout {
                anchors { fill: parent; margins: 16; topMargin: 24; bottomMargin: 18 }
                spacing: 4
                Brand { Layout.leftMargin: 8; Layout.bottomMargin: 20 }
                Repeater {
                    model: Mock.pages
                    Rectangle {
                        id: way
                        required property var modelData
                        readonly property bool on: Mock.page === modelData.id
                        readonly property bool free: Mock.allowed(modelData.id)
                        Layout.fillWidth: true
                        implicitHeight: 44
                        radius: 22
                        color: on ? Mock.accent : over.hovered ? Mock.lift : "transparent"
                        border.width: activeFocus ? 2 : 0
                        border.color: Mock.rose
                        activeFocusOnTab: true
                        Accessible.role: Accessible.PageTab
                        Accessible.name: modelData.name
                        Keys.onSpacePressed: Mock.go(modelData.id)
                        HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: Mock.go(way.modelData.id) }
                        RowLayout {
                            anchors { fill: parent; leftMargin: 14; rightMargin: 14 }
                            spacing: 13
                            Glyph { shape: way.modelData.id; ink: way.on ? Mock.accentInk : way.free ? Mock.ink : Mock.soft }
                            Txt { Layout.fillWidth: true; strong: true; text: way.modelData.name; color: way.on ? Mock.accentInk : way.free ? Mock.ink : Mock.soft }
                            Glyph { visible: !way.free; implicitWidth: 15; implicitHeight: 15; shape: "lock"; ink: way.on ? Mock.accentInk : Mock.soft }
                            Rectangle { visible: way.free && Mock.alert(way.modelData.id); implicitWidth: 9; implicitHeight: 9; radius: 5; color: way.on ? Mock.accentInk : Mock.bad }
                        }
                    }
                }
                Item { Layout.fillHeight: true }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.bottomMargin: 12
                    visible: Mock.page !== "timer"
                    implicitHeight: small.implicitHeight + 24
                    radius: 20
                    color: Mock.well
                    border.color: Mock.line
                    ColumnLayout {
                        id: small
                        x: 16
                        y: 12
                        width: parent.width - 32
                        spacing: 2
                        Txt { size: 25; bold: true; text: Mock.clock; color: Mock.server ? Mock.ink : Mock.soft }
                        Txt { Layout.fillWidth: true; size: 13; strong: true; color: Mock.timerTone; text: Mock.timerWord }
                    }
                }
                Prefs { Layout.fillWidth: true }
                Txt { Layout.leftMargin: 8; Layout.topMargin: 10; Layout.fillWidth: true; size: 13; soft: true; text: Mock.me + " · " + Mock.myRole }
            }
        }

        // The page
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Sky {
                anchors.fill: parent
                // On the timer page the orbits run around the dial.
                readonly property real ring: Math.max(200, Math.min(480, stand.width - 372, stand.height - 104))
                centerX: Mock.page === "timer" ? 32 + (stand.width - 372) / 2 : width * 0.62
                centerY: Mock.page === "timer" ? 26 + stand.y + ring / 2 : height * 0.5
                orbits: Mock.page === "timer" ? [ring * 0.57, ring * 0.72, ring * 1.02, ring * 1.08] : [380, 470, 498]
                planets: Mock.page === "timer" ? [[width - 60, 70, 20, "#ffc98f", "#ff8f7d"]] : [[width - 70, 52, 17, "#ffd3b5", "#e25fb0"]]
                sparkles: [[width - 128, 40, 11]]
            }
            ColumnLayout {
                anchors { fill: parent; leftMargin: 32; rightMargin: 32; topMargin: 26 }
                spacing: 18
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.rightMargin: 120
                    spacing: 3
                    Txt { Layout.fillWidth: true; size: 30; bold: true; text: Mock.pageName }
                    Txt { Layout.fillWidth: true; soft: true; text: Mock.pageHint }
                }
                Lost {}
                Watching {}
                Loader {
                    id: stand
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    sourceComponent: !Mock.allowed(Mock.page) ? denied
                        : ({timer: timer, milestones: milestones, connections: connections, links: links, settings: settings, rates: rates, users: users})[Mock.page]
                }
            }
        }
    }

    Component { id: denied; Item { Denied { anchors.centerIn: parent } } }

    Component {
        id: timer
        Item {
            id: page
            Item {
                id: middle
                width: parent.width - 372
                height: parent.height
                Dial {
                    id: dial
                    x: (parent.width - width) / 2
                    width: Math.min(480, parent.width, parent.height - 104)
                    height: width
                }
                TimerKeys { x: (parent.width - width) / 2; y: dial.height + 18; each: Math.min(158, (parent.width - 24) / 3) }
            }
            Scroll {
                anchors.right: parent.right
                width: 344
                height: parent.height
                Panel {
                    Layout.fillWidth: true
                    Txt { caps: true; Layout.fillWidth: true; text: Mock.t("Now", "Jetzt") }
                    Txt { Layout.fillWidth: true; size: 16; text: Mock.timerNote }
                }
                Panel {
                    Layout.fillWidth: true
                    Txt { caps: true; Layout.fillWidth: true; text: Mock.t("Next milestone", "Nächster Meilenstein") }
                    Txt { Layout.fillWidth: true; size: 22; bold: true; text: Mock.miles[2].name }
                    Bar {}
                    Fact { across: true; label: Mock.num(Mock.score) + " / " + Mock.num(2000); value: Mock.pct(Mock.percent); tint: Mock.rose }
                }
                Panel {
                    Layout.fillWidth: true
                    gap: 10
                    Txt { caps: true; Layout.fillWidth: true; text: Mock.t("Limits", "Grenzen") }
                    Fact { across: true; label: Mock.t("Maximum", "Maximum"); value: "12:00" }
                    Fact { across: true; label: Mock.t("Latest end", "Spätestes Ende"); value: Mock.day("15 Mar", "15.03.", "20:00") }
                    Fact { across: true; label: Mock.t("At zero", "Bei null"); value: Mock.t("2 min grace", "2 min Nachfrist") }
                }
            }
        }
    }

    Component {
        id: milestones
        Split {
            list: Repeater {
                model: Mock.miles
                Entry {
                    id: mile
                    required property var modelData
                    required property int index
                    chosen: Mock.mile === index
                    onPicked: { Mock.view = ""; Mock.mile = index }
                    Rectangle {
                        implicitWidth: 30
                        implicitHeight: 30
                        radius: 15
                        color: mile.modelData.state === "done" ? Mock.good : "transparent"
                        border.width: mile.modelData.state === "done" ? 0 : 2
                        border.color: mile.modelData.state === "next" ? Mock.rose : Mock.line
                        Glyph { visible: mile.modelData.state === "done"; anchors.centerIn: parent; width: 17; height: 17; shape: "check"; ink: Mock.panel }
                        Rectangle { visible: mile.modelData.state === "next"; anchors.centerIn: parent; width: 12; height: 12; radius: 6; color: Mock.rose }
                    }
                    Lines { first: mile.modelData.name; second: Mock.mileWord(mile.modelData) + (mile.modelData.when ? " · " + mile.modelData.when : "") }
                    Txt { strong: true; text: Mock.num(mile.modelData.target) }
                }
            }
            detail: [
                Heading {
                    readonly property var it: Mock.miles[Mock.mile]
                    text: Mock.view === "target" ? Mock.t("Change target: %1", "Ziel ändern: %1").arg(it.name)
                        : Mock.view === "complete" ? Mock.t("Complete by hand: %1", "Von Hand abschließen: %1").arg(it.name) : it.name
                    word: Mock.view ? "" : Mock.mileWord(it)
                    kind: it.state === "done" ? "good" : it.state === "next" ? "warn" : "idle"
                },
                ColumnLayout {
                    id: mileFacts
                    readonly property var it: Mock.miles[Mock.mile]
                    visible: Mock.view === ""
                    Layout.fillWidth: true
                    spacing: 18
                    ColumnLayout {
                        visible: mileFacts.it.state === "next"
                        Layout.fillWidth: true
                        spacing: 8
                        Bar {}
                        Fact { across: true; label: Mock.t("%1 of %2 points", "%1 von %2 Punkten").arg(Mock.num(Mock.score)).arg(Mock.num(mileFacts.it.target)); value: Mock.pct(Mock.percent); tint: Mock.rose }
                    }
                    RowLayout {
                        spacing: 20
                        Fact { Layout.preferredWidth: 10; label: Mock.t("Target", "Ziel"); value: Mock.num(mileFacts.it.target) }
                        Fact { Layout.preferredWidth: 10; label: Mock.t("Score", "Punktestand"); value: Mock.num(Mock.score) }
                        Fact {
                            Layout.preferredWidth: 10
                            label: mileFacts.it.state === "done" ? Mock.t("Reached", "Erreicht") : Mock.t("Points to go", "Noch benötigt")
                            value: mileFacts.it.state === "done" ? mileFacts.it.when : Mock.num(mileFacts.it.target - Mock.score)
                        }
                    }
                    Hairline {}
                    Txt { caps: true; Layout.fillWidth: true; text: Mock.t("Actions when reached", "Aktionen beim Erreichen") }
                    MileActions { Layout.fillWidth: true; mile: mileFacts.it }
                    Flow {
                        visible: !Mock.observer
                        Layout.fillWidth: true
                        Layout.topMargin: 8
                        spacing: 10
                        Btn { edits: true; kind: mileFacts.it.state === "next" ? "main" : "plain"; text: Mock.t("Change target", "Ziel ändern"); onClicked: Mock.editTarget(Mock.mile) }
                        Btn { visible: mileFacts.it.state === "next"; edits: true; text: Mock.t("Complete by hand", "Von Hand abschließen"); onClicked: Mock.view = "complete" }
                    }
                },
                TargetForm { visible: Mock.view === "target"; Layout.fillWidth: true; Layout.maximumWidth: 520 },
                CompleteForm { visible: Mock.view === "complete"; Layout.fillWidth: true; Layout.maximumWidth: 520 }
            ]
        }
    }

    Component {
        id: connections
        Split {
            id: page
            property int chosen: Mock.view === "elements" || Mock.view === "" && Mock.elements === "failed" ? 1 : 0
            readonly property var it: Mock.services[chosen]
            list: Repeater {
                model: Mock.services
                Entry {
                    id: service
                    required property var modelData
                    required property int index
                    chosen: page.chosen === index
                    onPicked: { Mock.view = ""; page.chosen = index }
                    Lines { first: service.modelData.name; second: Mock.serviceNote(service.modelData.state) }
                    Dot { kind: Mock.serviceKind(service.modelData.state); text: ""; spacing: 0 }
                }
            }
            detail: [
                Heading {
                    text: Mock.view ? Mock.t("Connect %1", "%1 verbinden").arg(page.it.name) : page.it.name
                    kind: Mock.serviceKind(page.it.state)
                    word: Mock.serviceWord(page.it.state)
                },
                ColumnLayout {
                    visible: Mock.view === ""
                    Layout.fillWidth: true
                    spacing: 18
                    Txt { Layout.fillWidth: true; text: Mock.serviceNote(page.it.state); soft: page.it.state !== "failed"; color: page.it.state === "failed" ? Mock.bad : Mock.soft }
                    Btn {
                        visible: page.it.state === "off" || page.it.state === "failed"
                        edits: true
                        kind: "main"
                        text: page.it.state === "off" ? Mock.t("Connect", "Verbinden") : Mock.t("Enter a new token", "Neues Token eingeben")
                        onClicked: Mock.view = page.it.id
                    }
                    Hairline {}
                    Txt { caps: true; Layout.fillWidth: true; text: Mock.t("What it reports", "Was gemeldet wird") }
                    Txt { Layout.fillWidth: true; text: page.it.gives }
                    Txt { caps: true; Layout.fillWidth: true; Layout.topMargin: 4; text: Mock.t("Good to know", "Gut zu wissen") }
                    Txt { Layout.fillWidth: true; soft: true; text: page.it.limit }
                    Btn {
                        visible: page.it.state === "connected" || page.it.state === "unknown"
                        Layout.topMargin: 6
                        edits: true
                        text: Mock.t("Change access data", "Zugangsdaten ändern")
                        onClicked: Mock.view = page.it.id
                    }
                },
                Loader {
                    active: Mock.view !== ""
                    visible: active
                    Layout.fillWidth: true
                    Layout.maximumWidth: 520
                    sourceComponent: ConnectForm { service: page.it.id }
                }
            ]
        }
    }

    Component {
        id: links
        Split {
            id: page
            property int chosen: Mock.progressLink === "fresh" ? 1 : 0
            list: Repeater {
                model: Mock.links
                Entry {
                    id: link
                    required property var modelData
                    required property int index
                    chosen: page.chosen === index
                    onPicked: { Mock.ask = ""; page.chosen = index }
                    Lines { first: link.modelData.name; second: Mock.linkWord(link.modelData.state) }
                    Dot { kind: Mock.linkKind(link.modelData.state); text: ""; spacing: 0 }
                }
            }
            detail: [
                Heading { text: Mock.links[page.chosen].name; kind: Mock.linkKind(Mock.links[page.chosen].state); word: Mock.linkWord(Mock.links[page.chosen].state) },
                Txt { Layout.fillWidth: true; text: Mock.links[page.chosen].shows },
                LinkBody { Layout.fillWidth: true; Layout.maximumWidth: 600; link: Mock.links[page.chosen] }
            ]
        }
    }

    Component {
        id: settings
        Split {
            id: page
            readonly property string group: Mock.view || "limits"
            readonly property var groups: [
                {id: "limits", name: Mock.t("Time limits", "Zeitgrenzen"), note: Mock.t("Maximum, latest end, planned pauses", "Maximum, spätestes Ende, geplante Pausen")},
                {id: "end", name: Mock.t("At zero", "Bei null"), note: Mock.t("Grace period, refunds, afterwards", "Nachfrist, Rückzahlungen, danach")},
                {id: "breaks", name: Mock.t("Interruptions", "Unterbrechungen"), note: Mock.t("Stream offline, server off", "Stream offline, Server aus")}
            ]
            list: [
                Txt { caps: true; Layout.fillWidth: true; Layout.margins: 14; Layout.bottomMargin: 4; text: "Timer" },
                Repeater {
                    model: page.groups
                    Entry {
                        id: part
                        required property var modelData
                        chosen: page.group === modelData.id
                        onPicked: Mock.view = modelData.id
                        Lines { first: part.modelData.name; second: part.modelData.note }
                    }
                },
                Txt { caps: true; Layout.fillWidth: true; Layout.margins: 14; Layout.bottomMargin: 4; text: Mock.t("Rules", "Regeln") },
                Repeater {
                    model: Mock.rules
                    Entry {
                        id: rule
                        required property var modelData
                        required property int index
                        chosen: page.group === "rules" && Mock.rule === index
                        onPicked: { Mock.view = "rules"; Mock.rule = index }
                        Lines { first: rule.modelData.name; second: rule.modelData.effect }
                        Dot { visible: !rule.modelData.on; kind: "idle"; text: Mock.t("Off", "Aus"); size: 13 }
                    }
                }
            ]
            detail: [
                Heading { text: page.group === "rules" ? Mock.t("Rule: %1", "Regel: %1").arg(Mock.rules[Mock.rule].name) : page.groups.find(g => g.id === page.group).name },
                Loader {
                    Layout.fillWidth: true
                    Layout.maximumWidth: 540
                    sourceComponent: page.group === "rules" ? ruleForm : timerForm
                }
            ]
            footer: Btn { kind: "main"; edits: true; text: Mock.t("Save changes", "Änderungen speichern") }
            Component { id: ruleForm; RuleForm {} }
            Component { id: timerForm; SettingsForm { group: page.group } }
        }
    }

    Component {
        id: rates
        ColumnLayout {
            spacing: 18
            RateTrouble {}
            Split {
                Layout.fillWidth: true
                Layout.fillHeight: true
                list: ColumnLayout {
                    Layout.fillWidth: true
                    Layout.margins: 12
                    spacing: 16
                    Txt { caps: true; Layout.fillWidth: true; text: Mock.t("Source and age", "Quelle und Alter") }
                    RateFacts { Layout.fillWidth: true }
                }
                detail: [
                    Heading {
                        text: Mock.view === "manual" ? Mock.t("Manual rate for USD", "Eigener Kurs für USD") : Mock.t("Rates in use", "Verwendete Kurse")
                        kind: Mock.ratesOk ? "good" : "bad"
                        word: Mock.view === "manual" ? "" : Mock.ratesOk ? Mock.t("Up to date", "Aktuell") : Mock.t("14 hours old", "14 Stunden alt")
                    },
                    RateTable { visible: Mock.view === ""; Layout.fillWidth: true },
                    ManualRateForm { visible: Mock.view === "manual"; Layout.fillWidth: true; Layout.maximumWidth: 520 }
                ]
            }
        }
    }

    Component {
        id: users
        Split {
            id: page
            readonly property bool whole: Mock.view === "sessions" || Mock.view === "changes"
            list: [
                Repeater {
                    model: Mock.people
                    Entry {
                        id: person
                        required property var modelData
                        required property int index
                        chosen: Mock.view === "" && Mock.person === index
                        onPicked: { Mock.view = ""; Mock.person = index }
                        Lines { first: person.modelData.name; second: person.modelData.role + " · " + person.modelData.seen }
                    }
                },
                Btn { Layout.margins: 12; edits: true; text: Mock.t("Invite someone", "Jemanden einladen"); onClicked: Mock.view = "invite" },
                Hairline { Layout.margins: 12 },
                Entry {
                    chosen: Mock.view === "sessions"
                    onPicked: Mock.view = "sessions"
                    Lines { first: Mock.t("All sessions", "Alle Sitzungen"); second: Mock.t("3 signed in now", "3 jetzt angemeldet") }
                },
                Entry {
                    chosen: Mock.view === "changes"
                    onPicked: Mock.view = "changes"
                    Lines { first: Mock.t("Changes", "Änderungen"); second: Mock.t("Latest today at 14:30", "Zuletzt heute um 14:30 Uhr") }
                }
            ]
            detail: [
                Heading {
                    text: ({invite: Mock.t("Invite someone", "Jemanden einladen"), invited: Mock.t("Invitation is ready", "Einladung ist bereit"),
                            sessions: Mock.t("Signed-in sessions", "Angemeldete Sitzungen"), changes: Mock.t("Who changed what", "Wer was geändert hat")})[Mock.view]
                        ?? Mock.people[Mock.person].name
                },
                PersonBody { visible: Mock.view === ""; Layout.fillWidth: true; Layout.maximumWidth: 540 },
                InviteForm { visible: Mock.view === "invite" || Mock.view === "invited"; Layout.fillWidth: true; Layout.maximumWidth: 540 },
                Sessions { visible: Mock.view === "sessions"; Layout.fillWidth: true },
                Changes { visible: Mock.view === "changes"; Layout.fillWidth: true }
            ]
        }
    }
}
