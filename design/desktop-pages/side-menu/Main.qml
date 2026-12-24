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
        implicitHeight: row.implicitHeight + 12
        radius: Mock.corner
        color: chosen || over.hovered ? Mock.lift : "transparent"
        border.width: activeFocus ? 2 : 0
        border.color: Mock.accent
        activeFocusOnTab: true
        Accessible.role: Accessible.ListItem
        Keys.onSpacePressed: picked()
        HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: entry.picked() }
        RowLayout {
            id: row
            x: 10
            y: 6
            width: parent.width - 20
            spacing: 10
        }
    }
    component Lines: ColumnLayout {
        id: lines
        property string first
        property string second
        Layout.fillWidth: true
        spacing: 0
        Txt { Layout.fillWidth: true; strong: true; text: lines.first }
        Txt { visible: text.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: lines.second }
    }
    // One surface: the list on the left, the details on the right. Each side scrolls by itself.
    component Split: Rectangle {
        id: split
        property alias list: left.data
        property alias detail: right.content
        property alias footer: below.data // stays in sight below the details
        readonly property real foot: below.children.length ? 54 : 0
        readonly property real most: parent ? parent.height - y - 20 : 400
        implicitWidth: 700
        height: Math.min(most, Math.max(left.implicitHeight + 16, right.contentHeight + 32 + foot))
        radius: Mock.corner + 2
        color: Mock.panel
        border.color: Mock.line
        Scroll {
            id: index
            x: 8
            y: 8
            width: 270
            height: parent.height - 16
            foot: 0
            lane: interactive ? 10 : 0
            ColumnLayout { id: left; Layout.fillWidth: true; spacing: 2 }
        }
        Rectangle { x: 286; width: 1; height: parent.height; color: Mock.line }
        Scroll {
            id: right
            x: 287
            y: 16
            width: parent.width - x - 2
            height: parent.height - 32 - split.foot + (split.foot ? 8 : 0)
            side: 20
            foot: 0
            gap: 12
        }
        Rectangle { visible: split.foot > 0; x: 287; y: parent.height - split.foot; width: parent.width - x - 1; height: 1; color: Mock.line }
        Item { id: below; x: 307; y: parent.height - split.foot + 10; width: parent.width - x - 20; height: 34 }
    }
    component Heading: RowLayout {
        id: heading
        property string text
        property string kind
        property string word
        Layout.fillWidth: true
        spacing: 12
        Txt { Layout.fillWidth: true; size: 17; bold: true; text: heading.text }
        Dot { visible: heading.word.length > 0; kind: heading.kind || "good"; text: heading.word }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // The menu
        Rectangle {
            Layout.preferredWidth: 224
            Layout.fillHeight: true
            color: Mock.panel
            Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Mock.line }
            ColumnLayout {
                anchors { fill: parent; margins: 12; topMargin: 16; bottomMargin: 14; rightMargin: 13 }
                spacing: 2
                Brand { Layout.leftMargin: 10; Layout.bottomMargin: 12 }
                Repeater {
                    model: Mock.entry ? [] : Mock.pages
                    Rectangle {
                        id: way
                        required property var modelData
                        readonly property bool on: Mock.page === modelData.id
                        readonly property bool free: Mock.allowed(modelData.id)
                        Layout.fillWidth: true
                        implicitHeight: 34
                        radius: Mock.corner
                        color: on || over.hovered ? Mock.lift : "transparent"
                        border.width: activeFocus ? 2 : 0
                        border.color: Mock.accent
                        activeFocusOnTab: true
                        Accessible.role: Accessible.PageTab
                        Accessible.name: modelData.name
                        Keys.onSpacePressed: Mock.go(modelData.id)
                        HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: Mock.go(way.modelData.id) }
                        Rectangle { visible: way.on; y: 8; width: 3; height: 18; radius: 1.5; color: Mock.accent }
                        RowLayout {
                            anchors { fill: parent; leftMargin: 12; rightMargin: 10 }
                            spacing: 10
                            Glyph { shape: way.modelData.id; ink: way.free ? Mock.ink : Mock.soft }
                            Txt { Layout.fillWidth: true; strong: way.on; soft: !way.free; text: way.modelData.name }
                            Glyph { visible: !way.free; implicitWidth: 13; implicitHeight: 13; shape: "lock"; ink: Mock.soft }
                            Rectangle { visible: way.free && Mock.alert(way.modelData.id); implicitWidth: 7; implicitHeight: 7; radius: 3.5; color: Mock.bad }
                        }
                    }
                }
                Item { Layout.fillHeight: true }
                ColumnLayout {
                    visible: Mock.page !== "timer" && !Mock.entry
                    Layout.margins: 10
                    spacing: 0
                    Txt { size: 20; bold: true; text: Mock.clock; color: Mock.server ? Mock.ink : Mock.soft }
                    Txt { Layout.fillWidth: true; size: 13; strong: true; color: Mock.timerTone; text: Mock.timerWord }
                }
                Hairline { visible: !Mock.entry; Layout.bottomMargin: 8 }
                RowLayout {
                    visible: !Mock.entry
                    Layout.leftMargin: 10
                    Layout.bottomMargin: 8
                    spacing: 6
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Txt { Layout.fillWidth: true; size: 13; strong: true; wrapMode: Text.NoWrap; text: Mock.me }
                        Txt { Layout.fillWidth: true; size: 13; soft: true; text: Mock.myRole }
                    }
                    Btn { small: true; text: Mock.t("Sign out", "Abmelden"); onClicked: Mock.entry = "signin" }
                }
                Prefs { Layout.fillWidth: true }
            }
        }

        // The page
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            EntryForm { visible: Mock.entry !== ""; anchors.centerIn: parent }
            ColumnLayout {
                visible: !Mock.entry
                anchors { fill: parent; leftMargin: 20; rightMargin: 20; topMargin: 16 }
                spacing: 12
                Txt { Layout.fillWidth: true; size: 20; bold: true; text: Mock.pageName }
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

    Component { id: denied; Item { Denied { } } }

    Component {
        id: timer
        Scroll {
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    gap: 18
                    Dial { Layout.alignment: Qt.AlignHCenter; implicitWidth: 290 }
                    TimerKeys { Layout.alignment: Qt.AlignHCenter }
                    Txt { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; soft: true; text: Mock.timerNote }
                }
                ColumnLayout {
                    Layout.preferredWidth: 264
                    Layout.maximumWidth: 264
                    Layout.alignment: Qt.AlignTop
                    spacing: 12
                    Panel {
                        Layout.fillWidth: true
                        Txt { group: true; Layout.fillWidth: true; text: Mock.t("Next milestone", "Nächster Meilenstein") }
                        Txt { Layout.fillWidth: true; size: 16; bold: true; text: Mock.miles[2].name }
                        Bar {}
                        Txt { Layout.fillWidth: true; soft: true; text: Mock.mileNote }
                    }
                    Panel {
                        Layout.fillWidth: true
                        gap: 6
                        Txt { group: true; Layout.fillWidth: true; Layout.bottomMargin: 4; text: Mock.t("Limits", "Grenzen") }
                        Fact { across: true; label: Mock.t("Maximum", "Maximum"); value: "12:00" }
                        Fact { across: true; label: Mock.t("Latest end", "Spätestes Ende"); value: Mock.day("15 Mar", "15.03.", "20:00") }
                        Fact { across: true; label: Mock.t("At zero", "Bei null"); value: Mock.t("2 min grace", "2 min Nachfrist") }
                    }
                    Panel {
                        Layout.fillWidth: true
                        gap: 6
                        Txt { group: true; Layout.fillWidth: true; Layout.bottomMargin: 4; text: Mock.t("Connections", "Verbindungen") }
                        ServiceLines {}
                    }
                }
            }
        }
    }

    Component {
        id: milestones
        Item {
            Split {
                width: parent.width
                list: Repeater {
                    model: Mock.miles
                    Entry {
                        id: mile
                        required property var modelData
                        required property int index
                        chosen: Mock.mile === index
                        onPicked: { Mock.view = ""; Mock.mile = index }
                        MileMark { state0: mile.modelData.state }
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
                        kind: it.state === "done" ? "good" : "idle"
                    },
                    ColumnLayout {
                        id: mileFacts
                        readonly property var it: Mock.miles[Mock.mile]
                        visible: Mock.view === ""
                        Layout.fillWidth: true
                        spacing: 12
                        ColumnLayout {
                            visible: mileFacts.it.state === "next"
                            Layout.fillWidth: true
                            spacing: 6
                            Bar {}
                            Txt { Layout.fillWidth: true; soft: true; text: Mock.mileNote }
                        }
                        RowLayout {
                            visible: mileFacts.it.state !== "next"
                            spacing: 12
                            Fact { Layout.preferredWidth: 10; label: Mock.t("Target", "Ziel"); value: Mock.num(mileFacts.it.target) }
                            Fact { Layout.preferredWidth: 10; label: Mock.t("Score", "Punktestand"); value: Mock.num(Mock.score) }
                            Fact {
                                Layout.preferredWidth: 10
                                label: mileFacts.it.state === "done" ? Mock.t("Reached", "Erreicht") : Mock.t("Points to go", "Noch benötigt")
                                value: mileFacts.it.state === "done" ? mileFacts.it.when : Mock.num(mileFacts.it.target - Mock.score)
                            }
                        }
                        Hairline {}
                        Txt { group: true; Layout.fillWidth: true; text: Mock.t("Actions when reached", "Aktionen beim Erreichen") }
                        MileActions { Layout.fillWidth: true; mile: mileFacts.it }
                        Flow {
                            visible: !Mock.observer
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 8
                            Btn { edits: true; text: Mock.t("Change target", "Ziel ändern"); onClicked: Mock.editTarget(Mock.mile) }
                            Btn { visible: mileFacts.it.state === "next"; edits: true; text: Mock.t("Complete by hand", "Von Hand abschließen"); onClicked: Mock.view = "complete" }
                        }
                    },
                    TargetForm { visible: Mock.view === "target"; Layout.fillWidth: true; Layout.maximumWidth: 480 },
                    CompleteForm { visible: Mock.view === "complete"; Layout.fillWidth: true; Layout.maximumWidth: 480 }
                ]
            }
        }
    }

    Component {
        id: connections
        Item {
            Split {
                id: page
                width: parent.width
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
                        Lines { first: service.modelData.name }
                        Dot { kind: Mock.serviceKind(service.modelData.state); text: Mock.serviceWord(service.modelData.state) }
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
                        spacing: 12
                        Txt { Layout.fillWidth: true; text: Mock.serviceNote(page.it.state); color: page.it.state === "failed" ? Mock.bad : Mock.ink }
                        Hairline {}
                        Txt { group: true; Layout.fillWidth: true; text: Mock.t("What it reports", "Was gemeldet wird") }
                        Txt { Layout.fillWidth: true; text: page.it.gives }
                        Txt { Layout.fillWidth: true; size: 13; soft: true; text: page.it.limit }
                        Btn {
                            readonly property bool needed: page.it.state === "off" || page.it.state === "failed"
                            Layout.topMargin: 4
                            edits: true
                            kind: needed ? "main" : "plain"
                            text: page.it.state === "off" ? Mock.t("Connect", "Verbinden") : needed ? Mock.t("Enter a new token", "Neues Token eingeben") : Mock.t("Change access data", "Zugangsdaten ändern")
                            onClicked: Mock.view = page.it.id
                        }
                    },
                    Loader {
                        active: Mock.view !== ""
                        visible: active
                        Layout.fillWidth: true
                        Layout.maximumWidth: 480
                        sourceComponent: ConnectForm { service: page.it.id }
                    }
                ]
            }
        }
    }

    Component {
        id: links
        Item {
            Split {
                id: page
                width: parent.width
                property int chosen: Mock.progressLink === "fresh" ? 1 : 0
                list: Repeater {
                    model: Mock.links
                    Entry {
                        id: link
                        required property var modelData
                        required property int index
                        chosen: page.chosen === index
                        onPicked: { Mock.ask = ""; page.chosen = index }
                        Lines { first: link.modelData.name }
                        Dot { kind: Mock.linkKind(link.modelData.state); text: Mock.linkWord(link.modelData.state) }
                    }
                }
                detail: [
                    Heading { text: Mock.links[page.chosen].name; kind: Mock.linkKind(Mock.links[page.chosen].state); word: Mock.linkWord(Mock.links[page.chosen].state) },
                    Txt { Layout.fillWidth: true; text: Mock.links[page.chosen].shows },
                    LinkBody { Layout.fillWidth: true; Layout.maximumWidth: 540; link: Mock.links[page.chosen] }
                ]
            }
        }
    }

    Component {
        id: settings
        Item {
            Split {
                id: page
                width: parent.width
                readonly property string group: Mock.view || "limits"
                readonly property var groups: [
                    {id: "limits", name: Mock.t("Time limits", "Zeitgrenzen")},
                    {id: "end", name: Mock.t("At zero", "Bei null")},
                    {id: "breaks", name: Mock.t("Interruptions", "Unterbrechungen")}
                ]
                list: [
                    Txt { group: true; Layout.fillWidth: true; Layout.leftMargin: 10; Layout.topMargin: 6; Layout.bottomMargin: 2; text: "Timer" },
                    Repeater {
                        model: page.groups
                        Entry {
                            id: part
                            required property var modelData
                            chosen: page.group === modelData.id
                            onPicked: Mock.view = modelData.id
                            Lines { first: part.modelData.name }
                        }
                    },
                    Txt { group: true; Layout.fillWidth: true; Layout.leftMargin: 10; Layout.topMargin: 14; Layout.bottomMargin: 2; text: Mock.t("Rules", "Regeln") },
                    Repeater {
                        model: Mock.rules
                        Entry {
                            id: rule
                            required property var modelData
                            required property int index
                            chosen: page.group === "rules" && Mock.rule === index
                            onPicked: { Mock.view = "rules"; Mock.rule = index }
                            Lines { first: rule.modelData.name; second: rule.modelData.effect }
                            Dot { visible: !rule.modelData.on; kind: "idle"; text: Mock.t("Off", "Aus") }
                        }
                    }
                ]
                detail: [
                    Heading { text: page.group === "rules" ? Mock.t("Rule: %1", "Regel: %1").arg(Mock.rules[Mock.rule].name) : page.groups.find(g => g.id === page.group).name },
                    Loader {
                        Layout.fillWidth: true
                        Layout.maximumWidth: 480
                        sourceComponent: page.group === "rules" ? ruleForm : timerForm
                    }
                ]
                footer: Btn { kind: "main"; edits: true; text: Mock.t("Save changes", "Änderungen speichern") }
                Component { id: ruleForm; RuleForm {} }
                Component { id: timerForm; SettingsForm { group: page.group } }
            }
        }
    }

    Component {
        id: rates
        Item {
            RateTrouble { id: trouble; width: parent.width }
            Split {
                y: trouble.visible ? trouble.height + 12 : 0
                width: parent.width
                list: ColumnLayout {
                    Layout.fillWidth: true
                    Layout.margins: 10
                    RateFacts { Layout.fillWidth: true }
                }
                detail: [
                    Heading {
                        text: Mock.view === "manual" ? Mock.t("Manual rate for USD", "Eigener Kurs für USD") : Mock.t("Rates in use", "Verwendete Kurse")
                        kind: Mock.ratesOk ? "good" : "bad"
                        word: Mock.view === "manual" ? "" : Mock.ratesOk ? Mock.t("Up to date", "Aktuell") : Mock.t("14 hours old", "14 Stunden alt")
                    },
                    RateTable { visible: Mock.view === ""; Layout.fillWidth: true },
                    ManualRateForm { visible: Mock.view === "manual"; Layout.fillWidth: true; Layout.maximumWidth: 480 }
                ]
            }
        }
    }

    Component {
        id: users
        Item {
            Split {
                id: page
                width: parent.width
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
                    Btn { Layout.margins: 10; edits: true; text: Mock.t("Invite someone", "Jemanden einladen"); onClicked: Mock.view = "invite" },
                    Hairline {},
                    Entry {
                        Layout.topMargin: 6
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
                    PersonBody { visible: Mock.view === ""; Layout.fillWidth: true; Layout.maximumWidth: 480 },
                    InviteForm { visible: Mock.view === "invite" || Mock.view === "invited"; Layout.fillWidth: true; Layout.maximumWidth: 480 },
                    Sessions { visible: Mock.view === "sessions"; Layout.fillWidth: true },
                    Changes { visible: Mock.view === "changes"; Layout.fillWidth: true }
                ]
            }
        }
    }
}
