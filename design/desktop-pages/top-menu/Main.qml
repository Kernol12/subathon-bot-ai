// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../shared"

// Version 2: the menu runs along the top on an orbit. Every page shows everything at once in
// wide bands and columns; a form slides in from the right.
Frame {
    id: frame
    title: "Subathon · " + Mock.t("top menu", "Menü oben")

    minimumWidth: 1180 // the German menu with its locks needs it
    readonly property bool formOpen: Mock.allowed(Mock.page) && (["target", "complete", "twitch", "elements", "manual", "invite", "invited"].includes(Mock.view))
    readonly property real gutter: 36

    component Head: RowLayout {
        id: head
        property string text
        property string kind: "good"
        property string word
        Layout.fillWidth: true
        spacing: 12
        Txt { Layout.fillWidth: true; size: 20; bold: true; text: head.text }
        Dot { visible: head.word.length > 0; kind: head.kind; text: head.word }
    }
    // Cards side by side, equally wide and equally tall.
    component Columns: RowLayout { Layout.fillWidth: true; spacing: 20; uniformCellSizes: true }

    Sky {
        anchors.fill: parent
        centerX: width / 2
        centerY: Mock.page === "timer" ? 560 : height + 260
        orbits: Mock.page === "timer" ? [500, 560, 640] : [620, 760, 900]
        planets: Mock.page === "timer" ? [[118, 236, 34, "#ffd3b5", "#e25fb0"], [width - 132, 330, 22, "#83f3ec", "#8a6cf0"]] : []
        sparkles: Mock.page === "timer" ? [[206, 330, 14], [width - 210, 208, 18]] : [[width - 60, 120, 10]]
    }

    // The menu: names above an orbit line, a planet marks the open page.
    Rectangle {
        id: menu
        z: 1
        width: parent.width
        height: 72
        color: Mock.panel
        Brand { x: frame.gutter - 6; anchors.verticalCenter: parent.verticalCenter; size: 21 }
        Rectangle { y: parent.height - 1; width: parent.width; height: 1; color: Mock.line }
        Planet {
            page: "milestones"
            shape: ""
            readonly property Item at: { tabs.count; return tabs.itemAt(Mock.pages.findIndex(p => p.id === Mock.page)) }
            x: at ? names.x + at.x + at.width / 2 - width / 2 : 0
            y: parent.height - height / 2 - 1
            width: 18
            height: 18
            Behavior on x { enabled: !frame.folder; NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
        }
        Row {
            id: names
            x: 184 + (parent.width - 184 - 66 - width) / 2
            height: parent.height
            Repeater {
                id: tabs
                model: Mock.pages
                Item {
                    id: way
                    required property var modelData
                    readonly property bool on: Mock.page === modelData.id
                    readonly property bool free: Mock.allowed(modelData.id)
                    width: label.implicitWidth + 32
                    height: parent.height
                    activeFocusOnTab: true
                    Accessible.role: Accessible.PageTab
                    Accessible.name: modelData.name
                    Keys.onSpacePressed: Mock.go(modelData.id)
                    HoverHandler { id: over; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: Mock.go(way.modelData.id) }
                    Rectangle { anchors.centerIn: parent; width: parent.width - 6; height: 38; radius: 19; color: over.hovered ? Mock.lift : "transparent"; border.width: way.activeFocus ? 2 : 0; border.color: Mock.accent }
                    Row {
                        id: label
                        anchors.centerIn: parent
                        spacing: 7
                        Txt { size: 15; strong: true; text: way.modelData.name; color: way.on ? Mock.accent : way.free ? Mock.ink : Mock.soft }
                        Glyph { visible: !way.free; anchors.verticalCenter: parent.verticalCenter; width: 13; height: 13; shape: "lock"; ink: Mock.soft }
                        Rectangle { visible: way.free && Mock.alert(way.modelData.id); anchors.verticalCenter: parent.verticalCenter; width: 8; height: 8; radius: 4; color: Mock.bad }
                    }
                }
            }
        }
        AbstractButton {
            id: account
            x: parent.width - width - frame.gutter + 4
            anchors.verticalCenter: parent.verticalCenter
            width: 40
            height: 40
            Accessible.name: Mock.me
            onClicked: mine.visible ? mine.close() : mine.open()
            contentItem: Item { Glyph { anchors.centerIn: parent; width: 21; height: 21; shape: "users" } }
            background: Rectangle { radius: 20; color: Mock.well; border.width: account.visualFocus || account.hovered ? 2 : 1; border.color: account.hovered || account.visualFocus ? Mock.accent : Mock.line }
            Popup {
                id: mine
                x: account.width - width
                y: account.height + 10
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

    Scroll {
        id: sheet
        anchors { left: parent.left; right: parent.right; top: menu.bottom; bottom: parent.bottom }
        side: frame.gutter
        gap: 20
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 26
            visible: Mock.page !== "timer"
            spacing: 20
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Txt { Layout.fillWidth: true; size: 30; bold: true; text: Mock.pageName }
                Txt { Layout.fillWidth: true; soft: true; text: Mock.pageHint }
            }
            Rectangle {
                implicitWidth: mini.implicitWidth + 40
                implicitHeight: 48
                radius: 24
                color: Mock.panel
                border.color: Mock.line
                Row {
                    id: mini
                    anchors.centerIn: parent
                    spacing: 14
                    Txt { anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.NoWrap; size: 20; bold: true; text: Mock.clock; color: Mock.server ? Mock.ink : Mock.soft }
                    Txt { anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.NoWrap; size: 14; strong: true; color: Mock.timerTone; text: Mock.timerWord }
                }
            }
        }
        Lost { Layout.topMargin: Mock.page === "timer" ? 20 : 0 }
        Watching { Layout.topMargin: Mock.page === "timer" ? 20 : 0 }
        Loader {
            Layout.fillWidth: true
            sourceComponent: !Mock.allowed(Mock.page) ? denied
                : ({timer: timer, milestones: milestones, connections: connections, links: links, settings: settings, rates: rates, users: users})[Mock.page]
        }
    }

    // The form in front of the page
    Rectangle {
        anchors { left: parent.left; right: parent.right; top: menu.bottom; bottom: parent.bottom }
        visible: frame.formOpen
        color: Mock.tone("#99070513", "#38362a5e")
        TapHandler { onTapped: Mock.view = "" }
        HoverHandler {}
    }
    Rectangle {
        id: drawer
        z: 2
        anchors { top: menu.bottom; bottom: parent.bottom; topMargin: 16; bottomMargin: 16 }
        x: frame.formOpen ? parent.width - width - 16 : parent.width + 10
        Behavior on x { enabled: !frame.folder; NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
        width: 500
        radius: 28
        color: Mock.panel
        border.color: Mock.line
        TapHandler {}
        Txt {
            id: name
            x: 30
            y: 26
            width: parent.width - 110
            size: 23
            bold: true
            text: ({target: Mock.t("Change target", "Ziel ändern"), complete: Mock.t("Complete by hand", "Von Hand abschließen"),
                    twitch: Mock.t("Connect Twitch", "Twitch verbinden"), elements: Mock.t("Connect StreamElements", "StreamElements verbinden"),
                    manual: Mock.t("Manual rate for USD", "Eigener Kurs für USD"), invite: Mock.t("Invite someone", "Jemanden einladen"),
                    invited: Mock.t("Invitation is ready", "Einladung ist bereit")})[Mock.view] ?? ""
        }
        AbstractButton {
            id: shut
            x: parent.width - width - 20
            y: 20
            width: 42
            height: 42
            Accessible.name: Mock.t("Close", "Schließen")
            onClicked: Mock.view = ""
            contentItem: Item { Glyph { anchors.centerIn: parent; width: 18; height: 18; shape: "close" } }
            background: Rectangle { radius: 21; color: shut.hovered ? Mock.lift : "transparent"; border.width: shut.visualFocus ? 2 : 0; border.color: Mock.accent }
        }
        Scroll {
            anchors { fill: parent; topMargin: name.y + name.height + 14; bottomMargin: 20; leftMargin: 4; rightMargin: 4 }
            side: 26
            foot: 0
            Txt { visible: ["target", "complete"].includes(Mock.view); Layout.fillWidth: true; caps: true; text: Mock.miles[Mock.mile].name }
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

    Component {
        id: denied
        Item { implicitHeight: box.implicitHeight + 60; Denied { id: box; y: 30; x: (parent.width - width) / 2; width: 520 } }
    }

    // The dial rises like a planet over the horizon of the three cards.
    Component {
        id: timer
        ColumnLayout {
            spacing: 20
            Item {
                id: rise
                Layout.fillWidth: true
                Layout.topMargin: Mock.server && !Mock.observer ? 24 : 0
                implicitHeight: Math.max(336, Math.min(396, sheet.height - 316))
                z: -1 // the cards stand in front of the dial
                Dial {
                    id: dial
                    x: (parent.width - width) / 2
                    y: -6
                    width: 700
                    height: 700
                    moons: false
                    clockSize: 0
                    Rectangle { // covers the small words of the dial, the large ones follow below
                        anchors.centerIn: parent
                        width: 440
                        height: 160
                        color: Mock.tone("#211942", "#faf7ff")
                    }
                }
                Column {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: Math.min(96, rise.height - 78 - height)
                    width: 480
                    spacing: 4
                    Txt { width: parent.width; caps: true; horizontalAlignment: Text.AlignHCenter; text: Mock.server ? Mock.t("Time left", "Restzeit") : Mock.t("Last known time", "Letzte bekannte Zeit") }
                    Txt { width: parent.width; wrapMode: Text.NoWrap; horizontalAlignment: Text.AlignHCenter; size: rise.height < 360 ? 76 : 104; bold: true; font.letterSpacing: -3; lineHeight: 0.95; text: Mock.clock; color: Mock.server ? Mock.ink : Mock.soft }
                    Txt { width: parent.width; horizontalAlignment: Text.AlignHCenter; size: 20; strong: true; text: Mock.timerWord; color: Mock.timerTone }
                }
                TimerKeys { anchors.horizontalCenter: parent.horizontalCenter; y: parent.height - height - 22; each: 152 }
            }
            Columns {
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Txt { caps: true; Layout.fillWidth: true; text: Mock.t("Next milestone", "Nächster Meilenstein") }
                    Txt { Layout.fillWidth: true; size: 20; bold: true; text: Mock.miles[2].name }
                    Bar {}
                    Fact { across: true; label: Mock.num(Mock.score) + " / " + Mock.num(2000); value: Mock.pct(Mock.percent); tint: Mock.rose }
                }
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Txt { caps: true; Layout.fillWidth: true; text: Mock.t("What happens next", "Wie es weitergeht") }
                    Txt { Layout.fillWidth: true; size: 16; text: Mock.timerNote }
                }
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    gap: 12
                    Txt { caps: true; Layout.fillWidth: true; text: Mock.t("Connections", "Verbindungen") }
                    Repeater {
                        model: Mock.services
                        RowLayout {
                            id: line
                            required property var modelData
                            Layout.fillWidth: true
                            Txt { Layout.fillWidth: true; text: line.modelData.name }
                            Dot { kind: Mock.serviceKind(line.modelData.state); text: Mock.serviceWord(line.modelData.state) }
                        }
                    }
                }
            }
        }
    }

    // The whole track as one orbit with its planets, a card for each below.
    Component {
        id: milestones
        ColumnLayout {
            spacing: 20
            Panel {
                Layout.fillWidth: true
                gap: 18
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 32
                    Fact { Layout.preferredWidth: 10; label: Mock.t("Score", "Punktestand"); value: Mock.num(Mock.score) }
                    Fact { Layout.preferredWidth: 10; label: Mock.t("Next milestone", "Nächster Meilenstein"); value: Mock.miles[2].name }
                    Fact { Layout.preferredWidth: 10; label: Mock.t("Points to go", "Noch benötigte Punkte"); value: Mock.num(260) }
                    Fact { Layout.preferredWidth: 10; label: Mock.t("Progress to the next", "Fortschritt zum nächsten"); value: Mock.pct(Mock.percent); tint: Mock.rose }
                }
                Item {
                    id: path
                    Layout.fillWidth: true
                    implicitHeight: 64
                    readonly property real cell: width / Mock.miles.length
                    function at(i) { return cell * (i + 0.5) }
                    readonly property real now: at(1) + (at(2) - at(1)) * Mock.percent / 100
                    Rectangle { y: 29; x: 0; width: parent.width; height: 6; radius: 3; color: Mock.track }
                    Rectangle {
                        y: 29
                        width: path.now
                        height: 6
                        radius: 3
                        gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: Mock.accent } GradientStop { position: 1; color: Mock.rose } }
                    }
                    Repeater {
                        model: Mock.miles
                        Rectangle {
                            id: spot
                            required property var modelData
                            required property int index
                            readonly property bool done: modelData.state === "done"
                            width: modelData.state === "next" ? 52 : 38
                            height: width
                            radius: width / 2
                            x: path.at(index) - width / 2
                            y: 32 - height / 2
                            color: done ? Mock.good : Mock.panel
                            border.width: done ? 0 : 3
                            border.color: modelData.state === "next" ? Mock.rose : Mock.line
                            Glyph { visible: spot.done; anchors.centerIn: parent; width: 21; height: 21; shape: "check"; ink: Mock.panel }
                            Txt { visible: !spot.done; anchors.centerIn: parent; size: 16; bold: true; text: spot.index + 1; color: spot.modelData.state === "next" ? Mock.rose : Mock.soft }
                        }
                    }
                    Rectangle { x: path.now - 7; y: 25; width: 14; height: 14; radius: 7; color: Mock.panel; border.width: 4; border.color: Mock.rose }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 14
                uniformCellSizes: true
                Repeater {
                    model: Mock.miles
                    Rectangle {
                        id: card
                        required property var modelData
                        required property int index
                        readonly property bool next: modelData.state === "next"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        implicitWidth: 100
                        implicitHeight: words.implicitHeight + 40
                        radius: 24
                        color: Mock.panel
                        border.width: next ? 2 : 1
                        border.color: next ? Mock.rose : Mock.line
                        ColumnLayout {
                            id: words
                            anchors { fill: parent; margins: 18; topMargin: 20; bottomMargin: 20 }
                            spacing: 6
                            Dot { kind: card.modelData.state === "done" ? "good" : card.next ? "warn" : "idle"; text: Mock.mileWord(card.modelData); size: 13 }
                            Txt { Layout.fillWidth: true; size: 17; bold: true; text: card.modelData.name }
                            Txt { Layout.fillWidth: true; strong: true; text: Mock.t("%1 points", "%1 Punkte").arg(Mock.num(card.modelData.target)) }
                            Txt { visible: text.length > 0; Layout.fillWidth: true; size: 13; soft: true; text: card.modelData.when }
                            Hairline { Layout.topMargin: 6; Layout.bottomMargin: 6 }
                            Repeater {
                                model: card.modelData.actions
                                Txt { required property string modelData; Layout.fillWidth: true; size: 14; soft: true; text: modelData }
                            }
                            Item { Layout.fillHeight: true; Layout.minimumHeight: 10 }
                            Btn { visible: card.next && !Mock.observer; Layout.fillWidth: true; small: true; leftPadding: 8; rightPadding: 8; edits: true; text: Mock.t("Complete by hand", "Von Hand abschließen"); onClicked: { Mock.mile = card.index; Mock.view = "complete" } }
                            Btn { visible: !Mock.observer; Layout.fillWidth: true; small: true; leftPadding: 8; rightPadding: 8; edits: true; text: Mock.t("Change target", "Ziel ändern"); onClicked: Mock.editTarget(card.index) }
                        }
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
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    pad: 32
                    gap: 16
                    Head { text: service.modelData.name; kind: Mock.serviceKind(service.modelData.state); word: Mock.serviceWord(service.modelData.state) }
                    Txt { Layout.fillWidth: true; color: service.modelData.state === "failed" ? Mock.bad : Mock.ink; text: Mock.serviceNote(service.modelData.state) }
                    Hairline {}
                    Txt { caps: true; Layout.fillWidth: true; text: Mock.t("What it reports", "Was gemeldet wird") }
                    Txt { Layout.fillWidth: true; text: service.modelData.gives }
                    Txt { Layout.fillWidth: true; soft: true; size: 14; text: service.modelData.limit }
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
                    pad: 32
                    gap: 16
                    // A small picture of what the link shows
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 96
                        radius: 20
                        color: Mock.well
                        border.color: Mock.line
                        Txt { visible: link.modelData.id === "timer"; anchors.centerIn: parent; size: 44; bold: true; text: Mock.clock; color: link.modelData.state === "hidden" || link.modelData.state === "fresh" ? Mock.ink : Mock.soft }
                        Bar { visible: link.modelData.id === "progress"; anchors.centerIn: parent; width: parent.width - 80; opacity: link.modelData.state === "hidden" || link.modelData.state === "fresh" ? 1 : 0.4 }
                    }
                    Head { text: link.modelData.name; kind: Mock.linkKind(link.modelData.state); word: Mock.linkWord(link.modelData.state) }
                    Txt { Layout.fillWidth: true; text: link.modelData.shows }
                    LinkBody { Layout.fillWidth: true; link: link.modelData }
                    Item { Layout.fillHeight: true }
                }
            }
        }
    }

    Component {
        id: settings
        ColumnLayout {
            id: page
            readonly property bool ruling: Mock.view === "rules"
            spacing: 20
            RowLayout {
                Layout.fillWidth: true
                Segments { size: 15; choices: ["Timer", Mock.t("Rules", "Regeln")]; current: page.ruling ? 1 : 0; onChosen: index => Mock.view = index ? "rules" : "" }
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
                        gap: 20
                        Head { text: ({limits: Mock.t("Time limits", "Zeitgrenzen"), end: Mock.t("At zero", "Bei null"), breaks: Mock.t("Interruptions", "Unterbrechungen")})[part.modelData] }
                        SettingsForm { Layout.fillWidth: true; group: part.modelData }
                        Item { Layout.fillHeight: true }
                    }
                }
            }
            RowLayout {
                visible: page.ruling
                Layout.fillWidth: true
                spacing: 20
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    pad: 16
                    gap: 4
                    Repeater {
                        model: Mock.rules
                        Rectangle {
                            id: rule
                            required property var modelData
                            required property int index
                            readonly property bool on: Mock.rule === index
                            Layout.fillWidth: true
                            implicitHeight: sentence.implicitHeight + 28
                            radius: 18
                            color: on ? Mock.lift : near.hovered ? Mock.well : "transparent"
                            border.width: on || activeFocus ? 1 : 0
                            border.color: Mock.accent
                            activeFocusOnTab: true
                            Keys.onSpacePressed: Mock.rule = index
                            HoverHandler { id: near; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: Mock.rule = rule.index }
                            RowLayout {
                                id: sentence
                                x: 18
                                y: 14
                                width: parent.width - 36
                                spacing: 18
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.preferredWidth: 11
                                    spacing: 1
                                    Txt { Layout.fillWidth: true; strong: true; text: rule.modelData.name }
                                    Txt { Layout.fillWidth: true; size: 13; soft: true; text: rule.modelData.trigger + " · " + rule.modelData.condition }
                                }
                                Txt { Layout.fillWidth: true; Layout.preferredWidth: 8; size: 14; strong: true; color: rule.modelData.on ? Mock.good : Mock.soft; text: rule.modelData.effect }
                                Dot { kind: rule.modelData.on ? "good" : "idle"; text: rule.modelData.on ? Mock.t("On", "Ein") : Mock.t("Off", "Aus"); size: 13 }
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                }
                Panel {
                    Layout.preferredWidth: 440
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
            spacing: 20
            RateTrouble {}
            Panel {
                Layout.fillWidth: true
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 28
                    Pick { Layout.preferredWidth: 13; label: Mock.t("Source", "Quelle"); choices: ["Frankfurter", "ExchangeRate-API", "Open Exchange Rates"] }
                    Fact { Layout.preferredWidth: 10; label: Mock.t("Rates from", "Kurse vom"); value: Mock.published }
                    Fact { Layout.preferredWidth: 12; label: Mock.t("Last fetched", "Zuletzt abgerufen"); value: Mock.fetched; tint: Mock.ratesOk ? Mock.ink : Mock.bad }
                    Fact { Layout.preferredWidth: 12; label: Mock.t("Next fetch", "Nächster Abruf"); value: Mock.nextFetch }
                    Btn { edits: true; text: Mock.t("Fetch now", "Jetzt abrufen"); onClicked: Mock.ratesOk = true }
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 20
                rowSpacing: 20
                uniformCellWidths: true
                Repeater {
                    model: Mock.rates
                    Panel {
                        id: rate
                        required property var modelData
                        Layout.fillWidth: true
                        gap: 6
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 14
                            Txt { Layout.fillWidth: true; caps: true; text: rate.modelData.name }
                            Dot { visible: rate.modelData.manual; kind: "warn"; text: Mock.t("Manual", "Eigener Kurs") }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 14
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Txt { Layout.fillWidth: true; size: 25; bold: true; text: Mock.dec(rate.modelData.rate) + " " + rate.modelData.code }
                                Txt { Layout.fillWidth: true; size: 14; soft: true; text: Mock.t("for 1 EUR", "für 1 EUR") + " · 1 " + rate.modelData.code + " = " + Mock.dec(rate.modelData.back) + " EUR" }
                            }
                            Btn {
                                small: true
                                edits: true
                                text: rate.modelData.manual ? Mock.t("Remove", "Entfernen") : Mock.t("Change", "Ändern")
                                onClicked: {
                                    if (rate.modelData.manual) Mock.manualRate = false
                                    else Mock.view = "manual"
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: users
        ColumnLayout {
            id: page
            readonly property int tab: Mock.view === "sessions" ? 1 : Mock.view === "changes" ? 2 : 0
            spacing: 20
            RowLayout {
                Layout.fillWidth: true
                Segments {
                    size: 15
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
                spacing: 20
                Panel {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    pad: 16
                    gap: 4
                    Repeater {
                        model: Mock.people
                        Rectangle {
                            id: person
                            required property var modelData
                            required property int index
                            readonly property bool on: Mock.person === index
                            Layout.fillWidth: true
                            implicitHeight: 64
                            radius: 18
                            color: on ? Mock.lift : near.hovered ? Mock.well : "transparent"
                            border.width: on || activeFocus ? 1 : 0
                            border.color: Mock.accent
                            activeFocusOnTab: true
                            Keys.onSpacePressed: Mock.person = index
                            HoverHandler { id: near; cursorShape: Qt.PointingHandCursor }
                            TapHandler { onTapped: Mock.person = person.index }
                            RowLayout {
                                anchors { fill: parent; leftMargin: 16; rightMargin: 18 }
                                spacing: 16
                                Rectangle {
                                    implicitWidth: 36
                                    implicitHeight: 36
                                    radius: 18
                                    color: Mock.well
                                    border.color: Mock.line
                                    Glyph { anchors.centerIn: parent; width: 19; height: 19; shape: "users"; ink: person.modelData.kind ? Mock.rose : Mock.accent }
                                }
                                Txt { Layout.fillWidth: true; Layout.preferredWidth: 10; strong: true; text: person.modelData.name }
                                Txt { Layout.fillWidth: true; Layout.preferredWidth: 8; text: person.modelData.role }
                                Txt { Layout.fillWidth: true; Layout.preferredWidth: 11; size: 14; soft: true; horizontalAlignment: Text.AlignRight; text: person.modelData.seen }
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                }
                Panel {
                    Layout.preferredWidth: 400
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
