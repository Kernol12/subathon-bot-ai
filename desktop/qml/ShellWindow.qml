// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

Window {
    id: window
    required property var appearance
    property var desktop: null
    property var language: null
    property var connection: desktop ? desktop.connection : null
    property var login: desktop ? desktop.login : null
    property var milestoneView: null
    property var guidedSetup: null
    property var providerStatus: null
    property var timerView: desktop ? desktop.timerView : null
    property var ownerSetup: desktop ? desktop.ownerSetup : null

    readonly property bool dark: appearance !== null && appearance.dark
    readonly property color textColor: tone("#fcf8ff", "#261d48")
    readonly property color inputColor: tone("#19152d", "#f8f5ff")
    readonly property color panelColor: tone("#251e42", "#fffcff")
    readonly property color hairline: tone("#514568", "#d5c8f5")
    readonly property color accent: tone("#c7acff", "#673ad1")
    readonly property color secondary: tone("#c4badf", "#615780")
    readonly property color rose: tone("#ffa0c6", "#b8357e")
    // Two columns, the timer beside the milestones, once both fit.
    readonly property bool wide: scroll.availableWidth >= 920
    readonly property real pageWidth: Math.min(941, scroll.availableWidth)
    readonly property string statusLabel: access.statusLabel

    function tone(night, day) { return dark ? night : day }

    title: Qt.application.displayName
    color: tone("#130f29", "#f2efff")
    // The one Orbit palette. Everything in the window reads its colours from these roles:
    // alternateBase = opaque panel, base = input, mid = hairline, placeholderText = secondary,
    // highlight = accent, link = good news, linkVisited = alert.
    palette {
        window: color
        windowText: textColor
        text: textColor
        buttonText: textColor
        base: inputColor
        alternateBase: panelColor
        button: inputColor
        light: panelColor
        mid: hairline
        midlight: hairline
        highlight: accent
        dark: accent
        highlightedText: tone("#25174a", "#ffffff")
        placeholderText: secondary
        link: tone("#74ead1", "#007062")
        linkVisited: tone("#ff9db7", "#ae1955")
        disabled {
            windowText: secondary
            text: secondary
            buttonText: secondary
        }
    }
    width: 640
    height: 600
    minimumWidth: 540
    minimumHeight: 360

    // The Tab stop with the focus; it keeps its place while the whole window is inactive.
    property Item stop: null
    // From pressing Start until the setup above the timer has folded.
    property bool starting: false
    // The layout as last drawn: its extent, where the Tab stop stood and whether one could see it.
    property var drawn: ({})
    // While a press or a release is being delivered; only then does a pointer move the focus.
    property bool pressing: false
    // A text reached by keyboard while a button was held. It is shown after the release, so
    // that nothing moves under a drag.
    property Item due: null

    function within(item, root) {
        while (item && item !== root)
            item = item.parent
        return !!item
    }

    // Scrolls just far enough to show `item` whole, or its top when it is too tall.
    function reveal(item) {
        const view = scroll.contentItem
        if (!within(item, view.contentItem) || !item.visible)
            return
        arrange()
        const top = item.mapToItem(view.contentItem, 0, 0).y - 24
        const bottom = top + item.height + 48
        const low = Math.min(view.contentY, top)
        view.contentY = Math.max(0, Math.min(top, Math.max(low, bottom - view.height)))
    }

    // Positions everything now; a Column otherwise waits for the next frame.
    function arrange() {
        for (const part of [setup, setupCard, timer, milestones, milestoneCard, dashboard, providers, providerCard, panels])
            part.forceLayout()
    }

    function inSight(item) {
        const view = scroll.contentItem, top = item.mapToItem(view, 0, 0).y
        return top < view.height && top + item.height > 0
    }

    function survey() {
        const view = scroll.contentItem, now = {extent: view.contentHeight, room: view.height, item: null}
        if (stop && stop.visible && within(stop, view.contentItem))
            Object.assign(now, {item: stop, top: stop.mapToItem(view.contentItem, 0, 0).y, size: stop.height, seen: inSight(stop)})
        return now
    }

    // Every layout is finished once a frame is about to be drawn. What it moved comes back into
    // the window if it could be seen before: the Tab stop, and the timer after the first Start.
    onAfterAnimating: {
        const now = survey()
        if (drawn.seen && drawn.item === now.item
                && ["room", "top", "size"].some(part => drawn[part] !== now[part]))
            reveal(stop)
        if (starting && !setup.open) {
            starting = false
            reveal(timer)
        }
        drawn = survey()
    }
    Connections {
        target: scroll.contentItem
        // A new extent can shift the view too; only without one it is a person who scrolls.
        function onContentYChanged() {
            const now = window.survey()
            if (now.extent !== window.drawn.extent || now.room !== window.drawn.room)
                return
            window.drawn = now
            if (!window.inSight(timer))
                window.starting = false
        }
    }

    // Page keys reach the text between the controls.
    function turn(pages) {
        const view = scroll.contentItem
        view.contentY = Math.max(0, Math.min(view.contentY + pages * (view.height - 40), view.contentHeight - view.height))
    }
    Shortcut { sequences: [StandardKey.MoveToNextPage]; onActivated: window.turn(1) }
    Shortcut { sequences: [StandardKey.MoveToPreviousPage]; onActivated: window.turn(-1) }

    // What the full provider rows say about one connection; empty without current rows.
    function connectionOf(provider) {
        const rows = providerStatus?.rows ?? []
        const from = rows.findIndex(row => !row.label && row.value === provider)
        return from < 0 ? "" : rows.slice(from).find(row => row.label === "provider.connection").value
    }

    // Follows the keyboard to a Tab stop. Only controls tell why they have the focus; a plain
    // text got it by keyboard or from the program, unless it is just being pressed.
    function follow(item) {
        if (item.focusReason === undefined) {
            if (pointer.active && !pressing)
                due = item
            else if (!pressing)
                reveal(item)
        } else if ([Qt.TabFocusReason, Qt.BacktabFocusReason].includes(item.focusReason)) {
            reveal(item)
        }
    }

    // Runs before the pressed item hears of it, `delivered` once every item has.
    function deliver() {
        pressing = true
        Qt.callLater(delivered)
    }
    function delivered() {
        pressing = false
        if (due && !pointer.active) {
            reveal(due)
            due = null
        }
    }

    // What is pressed stays under the pointer, and coming back to the window moves nothing.
    onActiveFocusItemChanged: {
        const item = activeFocusItem, before = stop
        if (!item)
            return
        stop = item.activeFocusOnTab ? item : null
        if (stop !== before) {
            due = null
            if (stop)
                follow(stop)
        }
        if (stop && !within(stop, timer))
            starting = false
        drawn = survey()
    }

    OrbitBackdrop {
        anchors.fill: parent
        dark: window.dark
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        leftPadding: 20
        rightPadding: 20
        contentWidth: availableWidth

        Column {
            width: parent.width
            id: panels
            topPadding: 20
            bottomPadding: 20
            spacing: 14

            Item {
                id: header
                readonly property bool wraps: brand.width + choices.width + 20 > width
                width: parent.width
                height: wraps ? brand.height + choices.height + 8 : Math.max(brand.height, choices.height)
                Rectangle {
                    id: brand
                    width: planet.width + brandName.width + 34
                    height: 42
                    radius: 21
                    color: window.color
                    Rectangle {
                        id: planet
                        x: 12
                        anchors.verticalCenter: parent.verticalCenter
                        width: 26
                        height: 26
                        radius: 13
                        color: palette.highlight
                        Rectangle {
                            anchors.centerIn: parent
                            width: 38
                            height: 13
                            radius: 6.5
                            rotation: -24
                            color: "transparent"
                            border.width: 2
                            border.color: window.rose
                        }
                    }
                    Label {
                        id: brandName
                        x: planet.x + planet.width + 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Subathon"
                        font.pixelSize: 25
                        font.bold: true
                    }
                }
                Row {
                    id: choices
                    x: header.wraps ? 4 : header.width - width - 4
                    y: header.wraps ? brand.height + 8 : (header.height - height) / 2
                    spacing: 18
                    AppearanceSelector { appearance: window.appearance }
                    ComboBox {
                        id: languages
                        objectName: "languageChoice"
                        readonly property var codes: ["en", "de"]
                        visible: !!window.language
                        height: 38
                        font.pixelSize: 14
                        Accessible.name: qsTrId("language.label")
                        model: ["English", "Deutsch"]
                        currentIndex: window.language?.language === "de" ? 1 : 0
                        onActivated: window.language.setLanguage(codes[currentIndex])
                        background: Rectangle {
                            implicitWidth: 120
                            radius: 19
                            color: palette.alternateBase
                            border.width: languages.visualFocus ? 2 : 1
                            border.color: languages.visualFocus ? palette.highlight
                                        : languages.hovered ? palette.windowText : palette.mid
                        }
                        delegate: ItemDelegate {
                            id: entry
                            required property string modelData
                            required property int index
                            width: ListView.view.width
                            text: modelData
                            font: languages.font
                            highlighted: languages.highlightedIndex === index
                            background: Rectangle {
                                color: entry.highlighted ? palette.highlight : palette.alternateBase
                            }
                        }
                    }
                }
            }
            // Centres a short page.
            Item {
                width: 1
                height: access.signedIn ? 0
                    : Math.max(0, (scroll.availableHeight - 40 - header.height - access.height) / 2 - 2 * panels.spacing)
            }
            LoginView {
                id: access
                width: parent.width
                application: window.desktop
                connection: window.connection
                login: window.login
                ownerSetup: window.ownerSetup
                twitchOffered: false
                onShow: item => window.reveal(item)
            }
            OrbitCard {
                id: setupCard
                visible: access.signedIn && setup.offered
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                side: 24
                rim: setup.open ? 28 : 14
                GuidedSetup {
                    id: setup
                    width: parent.width
                    model: window.guidedSetup
                    timerVisible: timer.visible
                    canStart: !!window.timerView?.canStart
                    providerFacts: providers.hasFacts
                    guide: providers.guide
                    onShowGuide: {
                        guide.begin()
                        window.arrange()
                        const view = scroll.contentItem
                        view.contentY = guide.mapToItem(view.contentItem, 0, 0).y - panels.topPadding
                    }
                }
                Column {
                    objectName: "setupBlockers"
                    visible: !timer.visible && setup.blockers.length > 0
                    width: parent.width
                    spacing: 8
                    Repeater {
                        model: timer.visible ? [] : setup.blockers
                        Label {
                            required property string modelData
                            required property int index
                            width: setup.width
                            font.bold: index === 0
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            font.pixelSize: 16
                            text: qsTrId(modelData)
                        }
                    }
                }
            }
            Grid {
                id: dashboard
                visible: access.signedIn
                anchors.horizontalCenter: parent.horizontalCenter
                columns: window.wide && timer.visible && milestoneCard.visible ? 2 : 1
                columnSpacing: 24
                rowSpacing: 14
                horizontalItemAlignment: Grid.AlignHCenter
                TimerView {
                    id: timer
                    width: Math.min(500, window.pageWidth)
                    // Small enough that the ring and its actions fit below the strips.
                    dialSize: Math.max(window.wide ? 300 : 240, Math.min(460, window.height - 350))
                    dark: window.dark
                    rose: window.rose
                    blockerIds: visible ? setup.blockers : []
                    model: window.timerView
                    onStarting: window.starting = setup.open && !setup.started
                }
                OrbitCard {
                    id: milestoneCard
                    visible: milestones.offered || providers.hasFacts
                    width: window.wide ? window.pageWidth - 524 : window.pageWidth
                    side: window.wide ? 36 : 24
                    rim: 28
                    MilestoneView {
                        id: milestones
                        width: parent.width
                        rose: window.rose
                        track: window.tone("#483963", "#ece4ff")
                        model: window.milestoneView
                    }
                    Rectangle {
                        visible: milestones.offered && providers.hasFacts
                        width: parent.width
                        height: 1
                        color: palette.mid
                    }
                    Column {
                        id: connections
                        objectName: "connectionSummary"
                        visible: providers.hasFacts
                        width: parent.width
                        spacing: 12
                        Label {
                            text: qsTrId("guided.services")
                            font.pixelSize: 13
                            font.bold: true
                            font.capitalization: Font.AllUppercase
                            font.letterSpacing: 1.6
                        }
                        Repeater {
                            model: ["provider.twitch", "provider.streamelements"]
                            Row {
                                id: service
                                required property string modelData
                                readonly property string health: window.connectionOf(modelData)
                                spacing: 10
                                Label {
                                    width: connections.width * 0.45
                                    text: qsTrId(service.modelData)
                                    font.pixelSize: 16
                                }
                                Rectangle {
                                    y: 7
                                    width: 8
                                    height: 8
                                    radius: 4
                                    color: reading.color
                                }
                                Label {
                                    id: reading
                                    width: connections.width * 0.55 - 28
                                    wrapMode: Text.Wrap
                                    text: service.health ? qsTrId(service.health) : ""
                                    font.pixelSize: 16
                                    color: service.health === "connection.status.connected" ? palette.link
                                                                                            : palette.windowText
                                }
                            }
                        }
                    }
                }
            }
            OrbitCard {
                id: providerCard
                visible: access.signedIn && providers.offered
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                side: 24
                rim: 28
                ProviderView {
                    width: parent.width
                    id: providers
                    status: window.providerStatus
                }
            }
        }
    }

    // Above everything, so that it hears of a press before the pressed item takes the focus.
    Item {
        anchors.fill: parent
        PointHandler {
            id: pointer
            readonly property int buttons: point.pressedButtons
            acceptedButtons: Qt.AllButtons
            onActiveChanged: window.deliver()
            onButtonsChanged: window.deliver()
        }
    }
}
