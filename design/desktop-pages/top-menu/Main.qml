// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../shared"

// Version 2: the menu runs along the top. Every page shows everything at once in wide bands and
// columns; a form slides in from the right.
Frame {
    id: frame
    title: "Subathon · " + Mock.t("top menu", "Menü oben")

    minimumWidth: 1040 // the German menu with its locks needs it
    readonly property bool inside: Mock.entry === ""
    readonly property bool formOpen: inside && Mock.allowed(Mock.page) && ["target", "complete", "twitch", "elements", "manual", "invite", "invited"].includes(Mock.view)

    component Head: RowLayout {
        id: head
        property string text
        property string kind: "good"
        property string word
        Layout.fillWidth: true
        spacing: 12
        Txt { Layout.fillWidth: true; size: 16; bold: true; text: head.text }
        Dot { visible: head.word.length > 0; kind: head.kind; text: head.word }
    }
    // Groups side by side, equally wide and equally tall.
    component Columns: RowLayout { Layout.fillWidth: true; spacing: 12; uniformCellSizes: true }
    // One line of a table that can be chosen.
    component Entry: Rectangle {
        id: entry
        property bool chosen: false
        default property alias content: row.data
        signal picked()
        Layout.fillWidth: true
        implicitHeight: row.implicitHeight + 14
        radius: Mock.corner
        color: chosen || near.hovered ? Mock.lift : "transparent"
        border.width: activeFocus ? 2 : 0
        border.color: Mock.accent
        activeFocusOnTab: true
        Accessible.role: Accessible.ListItem
        Keys.onSpacePressed: picked()
        HoverHandler { id: near; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: entry.picked() }
        RowLayout { id: row; x: 10; y: 7; width: parent.width - 20; spacing: 14 }
    }

    // The menu: a thin line marks the open page.
    Rectangle {
        id: menu
        z: 1
        width: parent.width
        height: 48
        color: Mock.panel
        Rectangle { y: parent.height - 1; width: parent.width; height: 1; color: Mock.line }
        Brand { x: 20; anchors.verticalCenter: parent.verticalCenter }
        Row {
            x: 112
            height: parent.height
            Repeater {
                model: frame.inside ? Mock.pages : []
                Item {
                    id: way
                    required property var modelData
                    readonly property bool on: Mock.page === modelData.id
                    readonly property bool free: Mock.allowed(modelData.id)
                    width: label.implicitWidth + 22
                    height: parent.height
                    activeFocusOnTab: true
                    Accessible.role: Accessible.PageTab
                    Accessible.name: modelData.name
                    Keys.onSpacePressed: Mock.go(modelData.id)
                    HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: Mock.go(way.modelData.id) }
                    Rectangle { anchors.centerIn: parent; width: parent.width - 4; height: 30; radius: Mock.corner; color: over.hovered ? Mock.lift : "transparent"; border.width: way.activeFocus ? 2 : 0; border.color: Mock.accent }
                    Rectangle { visible: way.on; anchors.bottom: parent.bottom; x: 11; width: parent.width - 22; height: 3; radius: 1.5; color: Mock.accent }
                    Row {
                        id: label
                        anchors.centerIn: parent
                        spacing: 6
                        Txt { strong: way.on; soft: !way.free; text: way.modelData.name }
                        Glyph { visible: !way.free; anchors.verticalCenter: parent.verticalCenter; width: 12; height: 12; shape: "lock"; ink: Mock.soft }
                        Rectangle { visible: way.free && Mock.alert(way.modelData.id); anchors.verticalCenter: parent.verticalCenter; width: 7; height: 7; radius: 3.5; color: Mock.bad }
                    }
                }
            }
        }
        Account { anchors { right: parent.right; rightMargin: 20; verticalCenter: parent.verticalCenter } }
    }

    Item {
        anchors { left: parent.left; right: parent.right; top: menu.bottom; bottom: parent.bottom }
        visible: !frame.inside
        EntryForm { anchors.centerIn: parent }
    }

    Scroll {
        anchors { left: parent.left; right: parent.right; top: menu.bottom; bottom: parent.bottom }
        visible: frame.inside
        side: 20
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 16
            Txt { Layout.fillWidth: true; size: 20; bold: true; text: Mock.pageName }
            MiniTime { visible: Mock.page !== "timer" }
        }
        Lost {}
        Watching {}
        Loader {
            Layout.fillWidth: true
            active: frame.inside
            sourceComponent: !Mock.allowed(Mock.page) ? denied
                : ({timer: timer, milestones: milestones, connections: connections, links: links, settings: settings, rates: rates, users: users})[Mock.page]
        }
    }

    // The form in front of the page. The dimmed text behind it keeps a contrast of 4.5:1.
    Rectangle {
        anchors { left: parent.left; right: parent.right; top: menu.bottom; bottom: parent.bottom }
        visible: frame.formOpen
        color: Mock.tone("#33000000", "#1f1c1b1f")
        TapHandler { onTapped: Mock.view = "" }
        HoverHandler {}
    }
    Rectangle {
        id: drawer
        z: 2
        anchors { top: menu.bottom; bottom: parent.bottom }
        x: frame.formOpen ? parent.width - width : parent.width + 10
        Behavior on x { enabled: !frame.folder; NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
        width: 440
        color: Mock.panel
        TapHandler {}
        Rectangle { width: 1; height: parent.height; color: Mock.line }
        ColumnLayout {
            id: name
            x: 20
            y: 16
            width: parent.width - 80
            spacing: 2
            Txt {
                Layout.fillWidth: true
                size: 17
                bold: true
                text: ({target: Mock.t("Change target", "Ziel ändern"), complete: Mock.t("Complete by hand", "Von Hand abschließen"),
                        twitch: Mock.t("Connect Twitch", "Twitch verbinden"), elements: Mock.t("Connect StreamElements", "StreamElements verbinden"),
                        manual: Mock.t("Manual rate for USD", "Eigener Kurs für USD"), invite: Mock.t("Invite someone", "Jemanden einladen"),
                        invited: Mock.t("Invitation is ready", "Einladung ist bereit")})[Mock.view] ?? ""
            }
            Txt { visible: ["target", "complete"].includes(Mock.view); Layout.fillWidth: true; soft: true; text: Mock.miles[Mock.mile].name }
        }
        AbstractButton {
            id: shut
            x: parent.width - width - 14
            y: 12
            width: 30
            height: 30
            Accessible.name: Mock.t("Close", "Schließen")
            onClicked: Mock.view = ""
            contentItem: Item { Glyph { anchors.centerIn: parent; width: 16; height: 16; shape: "close" } }
            background: Rectangle { radius: Mock.corner; color: shut.hovered ? Mock.lift : "transparent"; border.width: shut.visualFocus ? 2 : 0; border.color: Mock.accent }
        }
        Scroll {
            anchors { fill: parent; topMargin: name.y + name.height + 14; leftMargin: 1 }
            side: 19
            Loader {
                Layout.fillWidth: true
                active: frame.formOpen
                sourceComponent: ({target: targetForm, complete: completeForm, twitch: twitchForm, elements: elementsForm, manual: manualForm, invite: inviteForm, invited: inviteForm})[Mock.view]
            }
        }
    }
    Component { id: targetForm; TargetForm {} }
    Component { id: completeForm; CompleteForm {} }
    Component { id: twitchForm; ConnectForm { service: "twitch" } }
    Component { id: elementsForm; ConnectForm { service: "elements" } }
    Component { id: manualForm; ManualRateForm {} }
    Component { id: inviteForm; InviteForm {} }
    Shortcut { sequence: "Escape"; enabled: frame.formOpen; onActivated: Mock.view = "" }

    Component { id: denied; Item { implicitHeight: box.implicitHeight; Denied { id: box } } }

    // Two rings of the same size: the time left and the way to the next milestone.
    Component {
        id: timer
        ColumnLayout {
            spacing: 12
            Columns {
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    pad: 20
                    gap: 14
                    Dial { Layout.alignment: Qt.AlignHCenter; implicitWidth: 280 }
                    TimerKeys { Layout.alignment: Qt.AlignHCenter }
                    Txt { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; soft: true; text: Mock.timerNote }
                }
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    pad: 20
                    gap: 14
                    Ring {
                        Layout.alignment: Qt.AlignHCenter
                        implicitWidth: 280
                        part: Mock.percent / 100
                        Column {
                            anchors { horizontalCenter: parent.horizontalCenter; verticalCenter: parent.top; verticalCenterOffset: parent.width / 2 }
                            width: parent.width * 0.8
                            spacing: 2
                            Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; group: true; text: Mock.t("Next milestone", "Nächster Meilenstein") }
                            Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; size: 49; bold: true; text: Mock.pct(Mock.percent) }
                            Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; strong: true; text: Mock.miles[2].name }
                            Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; size: 13; soft: true; text: Mock.t("%1 points", "%1 Punkte").arg(Mock.num(2000)) }
                        }
                    }
                    Btn { Layout.alignment: Qt.AlignHCenter; text: Mock.t("All milestones", "Alle Meilensteine"); onClicked: Mock.go("milestones") }
                    Txt { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; soft: true; text: Mock.mileNote }
                }
            }
            Columns {
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    gap: 6
                    Txt { group: true; Layout.fillWidth: true; Layout.bottomMargin: 4; text: Mock.t("Limits", "Grenzen") }
                    Fact { across: true; label: Mock.t("Latest end", "Spätestes Ende"); value: Mock.day("15 Mar", "15.03.", "20:00") }
                    Fact { across: true; label: Mock.t("At zero", "Bei null"); value: Mock.t("2 min grace", "2 min Nachfrist") }
                }
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    gap: 6
                    Txt { group: true; Layout.fillWidth: true; Layout.bottomMargin: 4; text: Mock.t("Connections", "Verbindungen") }
                    ServiceLines {}
                }
            }
        }
    }

    // One bar over all targets, a group for each milestone below.
    Component {
        id: milestones
        ColumnLayout {
            spacing: 12
            Panel {
                Layout.fillWidth: true
                RowLayout {
                    Layout.fillWidth: true
                    Txt { Layout.fillWidth: true; size: 16; bold: true; text: Mock.t("Next: %1", "Als Nächstes: %1").arg(Mock.miles[2].name) }
                    Txt { soft: true; text: Mock.mileNote }
                }
                Bar {}
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                uniformCellSizes: true
                Repeater {
                    model: Mock.miles
                    Panel {
                        id: card
                        required property var modelData
                        required property int index
                        readonly property bool next: modelData.state === "next"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        implicitWidth: 100
                        pad: 12
                        gap: 6
                        stretch: true
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            MileMark { state0: card.modelData.state }
                            Txt { Layout.fillWidth: true; size: 13; strong: true; soft: !card.next; text: Mock.mileWord(card.modelData) }
                        }
                        Txt { Layout.fillWidth: true; size: 15; bold: true; text: card.modelData.name }
                        Txt { Layout.fillWidth: true; text: Mock.t("%1 points", "%1 Punkte").arg(Mock.num(card.modelData.target)) }
                        Txt { visible: text.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: card.modelData.when }
                        Hairline { Layout.topMargin: 4; Layout.bottomMargin: 4 }
                        Repeater {
                            model: card.modelData.actions
                            Txt { required property string modelData; Layout.fillWidth: true; size: 13; soft: true; text: modelData }
                        }
                        Item { Layout.fillHeight: true; Layout.minimumHeight: 6 }
                        Btn { visible: card.next && !Mock.observer; Layout.fillWidth: true; small: true; horizontalPadding: 4; edits: true; text: Mock.t("Complete by hand", "Von Hand abschließen"); onClicked: { Mock.mile = card.index; Mock.view = "complete" } }
                        Btn { visible: !Mock.observer; Layout.fillWidth: true; small: true; horizontalPadding: 4; edits: true; text: Mock.t("Change target", "Ziel ändern"); onClicked: Mock.editTarget(card.index) }
                    }
                }
            }
        }
    }

    Component {
        id: connections
        Columns {
            Repeater {
                model: Mock.services
                Panel {
                    id: service
                    required property var modelData
                    stretch: true
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    gap: 12
                    Head { text: service.modelData.name; kind: Mock.serviceKind(service.modelData.state); word: Mock.serviceWord(service.modelData.state) }
                    Txt { Layout.fillWidth: true; color: service.modelData.state === "failed" ? Mock.bad : Mock.ink; text: Mock.serviceNote(service.modelData.state) }
                    Hairline {}
                    Txt { group: true; Layout.fillWidth: true; text: Mock.t("What it reports", "Was gemeldet wird") }
                    Txt { Layout.fillWidth: true; text: service.modelData.gives }
                    Txt { Layout.fillWidth: true; soft: true; size: 13; text: service.modelData.limit }
                    Item { Layout.fillHeight: true; Layout.minimumHeight: 8 }
                    Btn {
                        edits: true
                        kind: ["off", "failed"].includes(service.modelData.state) ? "main" : "plain"
                        text: service.modelData.state === "off" ? Mock.t("Connect", "Verbinden")
                            : service.modelData.state === "failed" ? Mock.t("Enter a new token", "Neues Token eingeben") : Mock.t("Change access data", "Zugangsdaten ändern")
                        onClicked: Mock.view = service.modelData.id
                    }
                }
            }
        }
    }

    Component {
        id: links
        Columns {
            Repeater {
                model: Mock.links
                Panel {
                    id: link
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    gap: 12
                    Head { text: link.modelData.name; kind: Mock.linkKind(link.modelData.state); word: Mock.linkWord(link.modelData.state) }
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
            readonly property bool ruling: Mock.view === "rules"
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                Segments { choices: ["Timer", Mock.t("Rules", "Regeln")]; current: page.ruling ? 1 : 0; onChosen: index => Mock.view = index ? "rules" : "" }
                Item { Layout.fillWidth: true }
                Btn { kind: "main"; edits: true; text: Mock.t("Save changes", "Änderungen speichern") }
            }
            Columns {
                visible: !page.ruling
                Repeater {
                    model: ["limits", "end", "breaks"]
                    Panel {
                        id: part
                        required property string modelData
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        gap: 12
                        Head { text: ({limits: Mock.t("Time limits", "Zeitgrenzen"), end: Mock.t("At zero", "Bei null"), breaks: Mock.t("Interruptions", "Unterbrechungen")})[part.modelData] }
                        SettingsForm { Layout.fillWidth: true; group: part.modelData }
                    }
                }
            }
            RowLayout {
                visible: page.ruling
                Layout.fillWidth: true
                spacing: 12
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    pad: 8
                    gap: 2
                    Repeater {
                        model: Mock.rules
                        Entry {
                            id: rule
                            required property var modelData
                            required property int index
                            chosen: Mock.rule === index
                            onPicked: Mock.rule = index
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Txt { Layout.fillWidth: true; strong: true; text: rule.modelData.name + ": " + rule.modelData.effect }
                                Txt { Layout.fillWidth: true; size: 13; soft: true; text: rule.modelData.trigger + " · " + rule.modelData.condition }
                            }
                            Dot { kind: rule.modelData.on ? "good" : "idle"; text: rule.modelData.on ? Mock.t("On", "Ein") : Mock.t("Off", "Aus") }
                        }
                    }
                }
                Panel {
                    Layout.preferredWidth: 380
                    Layout.alignment: Qt.AlignTop
                    Head { text: Mock.rules[Mock.rule].name }
                    RuleForm { Layout.fillWidth: true }
                }
            }
        }
    }

    Component {
        id: rates
        ColumnLayout {
            spacing: 12
            RateTrouble {}
            Panel {
                Layout.fillWidth: true
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 20
                    Pick { Layout.preferredWidth: 13; label: Mock.t("Source", "Quelle"); choices: ["Frankfurter", "ExchangeRate-API", "Open Exchange Rates"] }
                    Fact { Layout.preferredWidth: 10; label: Mock.t("Rates from", "Kurse vom"); value: Mock.published }
                    Fact { Layout.preferredWidth: 12; label: Mock.t("Last fetched", "Zuletzt abgerufen"); value: Mock.fetched; tint: Mock.ratesOk ? Mock.ink : Mock.bad }
                    Fact { Layout.preferredWidth: 12; label: Mock.t("Next fetch", "Nächster Abruf"); value: Mock.nextFetch }
                    Btn { edits: true; text: Mock.t("Fetch now", "Jetzt abrufen"); onClicked: Mock.ratesOk = true }
                }
            }
            Panel {
                Layout.fillWidth: true
                Head { text: Mock.t("Rates in use", "Verwendete Kurse"); kind: Mock.ratesOk ? "good" : "bad"; word: Mock.ratesOk ? Mock.t("Up to date", "Aktuell") : Mock.t("14 hours old", "14 Stunden alt") }
                RateTable { Layout.fillWidth: true }
            }
        }
    }

    Component {
        id: users
        ColumnLayout {
            id: page
            readonly property int tab: Mock.view === "sessions" ? 1 : Mock.view === "changes" ? 2 : 0
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                Segments {
                    choices: [Mock.t("People", "Personen"), Mock.t("Sessions", "Sitzungen"), Mock.t("Changes", "Änderungen")]
                    current: page.tab
                    onChosen: index => Mock.view = ["", "sessions", "changes"][index]
                }
                Item { Layout.fillWidth: true }
                Btn { visible: page.tab === 0; kind: "main"; edits: true; text: Mock.t("Invite someone", "Jemanden einladen"); onClicked: Mock.view = "invite" }
            }
            RowLayout {
                visible: page.tab === 0
                Layout.fillWidth: true
                spacing: 12
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    pad: 8
                    gap: 2
                    Repeater {
                        model: Mock.people
                        Entry {
                            id: person
                            required property var modelData
                            required property int index
                            chosen: Mock.person === index
                            onPicked: Mock.person = index
                            Txt { Layout.fillWidth: true; Layout.preferredWidth: 10; strong: true; text: person.modelData.name }
                            Txt { Layout.fillWidth: true; Layout.preferredWidth: 8; text: person.modelData.role }
                            Txt { Layout.fillWidth: true; Layout.preferredWidth: 11; size: 13; soft: true; horizontalAlignment: Text.AlignRight; text: person.modelData.seen }
                        }
                    }
                }
                Panel {
                    Layout.preferredWidth: 380
                    Layout.alignment: Qt.AlignTop
                    Head { text: Mock.people[Mock.person].name }
                    PersonBody { Layout.fillWidth: true }
                }
            }
            Panel { visible: page.tab === 1; Layout.fillWidth: true; Sessions { Layout.fillWidth: true } }
            Panel { visible: page.tab === 2; Layout.fillWidth: true; Changes { Layout.fillWidth: true } }
        }
    }
}
