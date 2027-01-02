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
    property var milestoneSetup: null
    property var review: null
    property var restore: null
    property var timeSetup: null
    property var rulesSetup: null
    property var guidedSetup: null
    property var providerStatus: null
    property var overlayLinks: null
    property var twitchSetup: null
    property var elementsSetup: null
    property var timerView: desktop ? desktop.timerView : null
    property var ownerSetup: desktop ? desktop.ownerSetup : null
    property var credits: desktop?.credits ?? null
    property var rates: desktop?.rates ?? null

    readonly property bool dark: appearance !== null && appearance.dark
    readonly property color textColor: tones.ink
    readonly property real pageWidth: Math.min(941, scroll.availableWidth)
    // A restored event waits for its owner. Its page is the only one, and the pages begin anew after it.
    readonly property bool restoring: !!restore?.offered
    onRestoringChanged: picked = ""
    // The pages of the menu: what the server offers, and always Connections and Server.
    readonly property var pages: restoring ? ["restore"] : [timerView?.visible ? "timer" : "", milestoneView?.visible || milestoneSetup?.offered ? "milestones" : "",
                                  "connections", review?.offered ? "review" : "", credits?.offered ? "credits" : "", overlayLinks?.offered ? "links" : "",
                                  timeSetup?.offered ? "timeSettings" : "", rulesSetup?.offered ? "rules" : "", rates?.offered ? "rates" : "", "server"].filter(id => id)
    // The page picked in this session; until then the first one is open. When the picked one is gone, the page
    // that opens in its place counts as picked, so that no page opens by itself when it is offered again.
    property string picked: ""
    onPagesChanged: if (picked && !pages.includes(picked)) picked = pages[0]
    readonly property string page: !access.signedIn ? "" : pages.includes(picked) ? picked : pages[0]
    readonly property string statusLabel: access.statusLabel
    // What a Start without a healthy Twitch link means, for the pages Timer and Connections. Empty unless
    // current reads say how the link stands and that the event has not started. It never locks Start.
    readonly property string twitchHint: {
        const editable = timeSetup?.display?.editable
        const ahead = timerView?.visible
            ? timerView.statusId === "timer.status.ready" && (timerView.canStart || timerView.canRetry)
            : setup.valid || editable === true
        const link = ahead && !setup.started && editable !== false && twitchSetup?.copyable ? twitchSetup.linkId : ""
        return link === "twitch.unlinked" ? qsTrId("twitch.before_start")
             : link === "twitch.link_again" ? qsTrId("twitch.before_start_again") : ""
    }

    OrbitTones { id: tones; dark: window.dark }

    title: Qt.application.displayName
    color: tones.ground
    // The one palette. Apart from the names that OrbitTones lists as used directly, everything in
    // the window reads its colours from these roles:
    // alternateBase = panel, base = input, button = hovered or chosen, mid = outline of a control,
    // midlight = outline of a group, placeholderText = soft text, highlight = focus and selection,
    // link = good news, linkVisited = alert.
    palette {
        window: tones.ground
        windowText: tones.ink
        text: tones.ink
        buttonText: tones.ink
        base: tones.well
        alternateBase: tones.panel
        button: tones.lift
        light: tones.panel
        mid: tones.edge
        midlight: tones.line
        highlight: tones.accent
        dark: tones.accent
        highlightedText: tones.panel
        placeholderText: tones.soft
        link: tones.good
        linkVisited: tones.bad
        disabled {
            windowText: tones.soft
            text: tones.soft
            buttonText: tones.soft
        }
    }
    width: 1080
    height: 700
    minimumWidth: 940
    minimumHeight: 600

    // Every page starts at its top.
    onPageChanged: {
        scroll.contentItem.contentY = 0
        told = null
        if (page === "timeSettings")
            timePage.enter()
        page === "milestones" ? milestoneSetup?.enter() : milestoneSetup?.leave()
        page === "review" ? review.enter() : review?.leave()
        page === "credits" ? credits.enter() : credits?.leave()
        page === "rules" ? rulesSetup.enter() : rulesSetup?.leave()
        page === "rates" ? rates.enter() : rates?.leave()
    }

    // The Tab stop with the focus; it keeps its place while the whole window is inactive.
    property Item stop: null
    // The Tab stop that has just lost the focus to nobody.
    property Item lost: null
    // What the open page has last brought into view as new, such as an outcome or refusal.
    property Item told: null
    // The layout as last drawn: its extent, where the Tab stop stood and whether one could see it.
    // Also `read`, whether `told` was in view, and `kept`, the same just before another language.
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
    function reveal(item, hint = null) {
        const view = scroll.contentItem
        if (!within(item, view.contentItem) || !item.visible)
            return
        arrange()
        const top = item.mapToItem(view.contentItem, 0, 0).y - 24
        const bottom = top + item.height + 48
        const low = Math.min(view.contentY, top)
        view.contentY = Math.max(0, Math.min(top, Math.max(low, bottom - view.height)))
        const hides = hint ? view.contentY - hint.mapToItem(view.contentItem, 0, 0).y : 0
        view.contentY -= hides > 0 && hides <= 24 ? hides : 0 // both fit, with less room below
        // A field says itself why it was refused.
        for (let up = item; up !== view.contentItem; up = up.parent)
            told = up.problem ? up : told
    }
    // Shows what is new on the page. One that is no longer open can still have something to say.
    function tell(item) {
        if (within(item, scroll.contentItem.contentItem) && item.visible)
            told = item
        reveal(item)
    }

    // Positions everything now; a Column otherwise waits for the next frame.
    function arrange() {
        timePage.arrange()
        timePage.arrange(rulesPage)
        timePage.arrange(timer)
        timePage.arrange(trialCard)
        timePage.arrange(targetsPage)
        timePage.arrange(restorePage)
        for (const part of [access, setup, setupCard, timerCard, next, nextCard, timerLines, timerFacts, timerServices,
                            timerBeside, timerPage, targets, targetCard, milestones, milestoneCard, milestonePage, twitch, twitchCard, elements, elementsCard,
                            serviceLines, services, servicesCard, providers, providerCard, links, linkCard, reviewPage, creditsPage, rateCommands, ratesPage, panels])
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
        const top = told && within(told, view.contentItem) ? told.mapToItem(view, 0, 0).y : -1
        now.read = top >= 0 && told.visible && top + Math.min(told.height, view.height - 48) <= view.height // as reveal() shows it
        return now
    }

    // Every layout is finished once a frame is about to be drawn. What it moved comes back into
    // the window if it could be seen before: the Tab stop.
    onAfterAnimating: {
        if (drawn.kept) {
            arrange()
            if (!survey().read) // what is still in view stays where it is
                reveal(told) // before the Tab stop, so that this is in view in any case
        }
        const now = survey()
        if (drawn.seen && drawn.item === now.item
                && ["room", "top", "size"].some(part => drawn[part] !== now[part]))
            reveal(stop)
        drawn = survey()
    }
    Connections {
        target: scroll.contentItem
        // A new extent can shift the view too; only without one it is a person who scrolls.
        function onContentYChanged() {
            const now = window.survey()
            if (now.extent === window.drawn.extent && now.room === window.drawn.room)
                window.drawn = now
        }
    }

    // Without an extent, so that `drawn` holds until the texts are laid out again.
    Connections {
        target: window.language
        function onLanguageChanged() { Object.assign(window.drawn, {extent: -1, kept: window.drawn.read}) }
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
        lost = item === contentItem ? before : null
        if (stop !== before) {
            due = null
            if (stop)
                follow(stop)
        }
        drawn = survey()
    }

    // The focus of a menu entry or button that went away goes to the entry of the open page, or to
    // the sign-in once the session is over.
    function passFocus() {
        if (access.signedIn)
            menu.focusEntry(page)
        else
            access.focusSignIn()
    }

    // Whether what had the focus is gone. Who has gone on to another place meanwhile stays there.
    function stranded() {
        const at = activeFocusItem ?? stop
        return !at?.visible || at === contentItem || at === scroll
    }

    // Once the page has settled after a change of the restored event: the focus of what went away moves on, and
    // what this session has not read yet is read, once.
    function followRestore() {
        if (stranded())
            passFocus()
        if (page === "restore" && access.connected && login.signOutId !== "overlay.running" && !restore.statusId && !restore.canCheck)
            restore.enter()
    }
    Connections {
        target: window.restore
        function onChanged() { Qt.callLater(window.followRestore) }
    }

    // Before sign-in there is no menu, and the choices at its foot stand at the top instead.
    SideMenu {
        id: menu
        visible: access.signedIn
        height: parent.height
        page: window.page
        offered: window.pages
        timer: window.restoring ? null : window.timerView
        login: window.login
        warn: tones.warn
        attention: ["provider.twitch", "provider.streamelements"].some(provider =>
            ["connection.status.disconnected", "provider.setup_required"].includes(window.connectionOf(provider)))
        onChosen: page => window.picked = page
        // Later, when the open page is settled too.
        onAbandoned: Qt.callLater(window.passFocus)
        onSignedOut: Qt.callLater(access.focusSignIn)
    }

    // After sign-in the notice of a failed save stands here, above the part that scrolls: the choices
    // in the menu stay in reach on a scrolled page.
    Item {
        id: noticeBar
        visible: access.signedIn && saveNotice.wanted
        x: scroll.x + scroll.leftPadding + (scroll.availableWidth - width) / 2
        y: 14
        width: window.pageWidth
        height: saveNotice.height
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        anchors.topMargin: noticeBar.visible ? noticeBar.y + noticeBar.height + 8 : 0
        anchors.leftMargin: menu.visible ? menu.width : 0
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
                visible: !access.signedIn
                width: parent.width
                height: 42
                Label {
                    id: brand
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Subathon"
                    font.pixelSize: 25
                    font.bold: true
                }
                Grid {
                    id: choices
                    parent: access.signedIn ? menu.foot : header
                    // The move takes the focus from a choice that has it.
                    onParentChanged: {
                        const choice = window.stop ?? window.lost
                        if (window.within(choice, choices))
                            Qt.callLater(() => choice.forceActiveFocus(Qt.TabFocusReason))
                    }
                    x: access.signedIn ? 0 : header.width - width - 4
                    y: access.signedIn ? 0 : (header.height - height) / 2
                    columns: access.signedIn ? 1 : 2
                    columnSpacing: 18
                    rowSpacing: 8
                    AppearanceSelector {
                        appearance: window.appearance
                        room: access.signedIn ? menu.room : 0
                    }
                    // One of two lists that share a row. Its arrow is moved to the edge, so that the longest word fits.
                    component Choice: ComboBox {
                        id: list
                        required property var names
                        width: access.signedIn ? Math.floor((menu.room - lists.spacing) / 2) : implicitWidth
                        height: 38
                        leftPadding: -4
                        rightPadding: 22
                        indicator.x: width - 31
                        popup.width: Math.max(width, 24 + Math.ceil(Math.max(...names.map(name => metrics.advanceWidth(name)))))
                        font.pixelSize: 14
                        FontMetrics { id: metrics; font: list.font }
                        background: Rectangle {
                            implicitWidth: 120
                            radius: 6
                            color: palette.alternateBase
                            border.width: list.visualFocus ? 2 : 1
                            border.color: list.visualFocus ? palette.highlight
                                        : list.hovered ? palette.windowText : palette.mid
                        }
                        delegate: ItemDelegate {
                            id: entry
                            required property int index
                            width: ListView.view.width
                            text: list.names[index]
                            font: list.font
                            highlighted: list.highlightedIndex === index
                            background: Rectangle {
                                color: entry.highlighted ? palette.highlight : palette.alternateBase
                            }
                        }
                    }
                    Row {
                        id: lists
                        visible: !!window.language
                        spacing: 6
                        Choice {
                            objectName: "formatChoice"
                            names: [qsTrId("format.default"), qsTrId("format.us"), qsTrId("format.de")]
                            // Not the names: with them another language would go back to the first entry.
                            model: ["", "en_US", "de_DE"]
                            currentIndex: model.indexOf(window.language?.formatChoice ?? "")
                            displayText: [names[0], "1.5", "1,5"][currentIndex]
                            Accessible.name: qsTrId("format.label")
                            Accessible.description: names[currentIndex]
                            onActivated: window.language.formatChoice = model[currentIndex]
                        }
                        Choice {
                            objectName: "languageChoice"
                            names: ["English", "Deutsch"]
                            model: names
                            currentIndex: window.language?.language === "de" ? 1 : 0
                            Accessible.name: qsTrId("language.label")
                            onActivated: window.language.setLanguage(["en", "de"][currentIndex])
                        }
                    }
                }
            }
            // The place of the notice before sign-in. It stays until a later save of the same choice works.
            Item {
                id: noticeSlot
                visible: !access.signedIn && saveNotice.wanted
                width: window.pageWidth
                height: saveNotice.height
                anchors.horizontalCenter: parent.horizontalCenter
                Label {
                    id: saveNotice
                    readonly property bool wanted: !!(window.appearance?.saveFailed || window.language?.saveFailed)
                    objectName: "saveNotice"
                    parent: access.signedIn ? noticeBar : noticeSlot
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTrId("appearance.save_failed")
                    font.pixelSize: 14
                    color: palette.linkVisited
                }
            }
            // Centres a short page; a notice takes its room from here.
            Item {
                width: 1
                height: access.signedIn ? 0
                    : Math.max(0, (scroll.availableHeight - 40 - header.height - access.height) / 2 - 2 * panels.spacing
                               - (noticeSlot.visible ? noticeSlot.height + panels.spacing : 0))
            }
            Label {
                objectName: "pageTitle"
                visible: access.signedIn
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                text: menu.title
                font.pixelSize: 20
                font.bold: true
            }
            LoginView {
                id: access
                visible: whole || !connected
                width: signedIn ? window.pageWidth : parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                whole: !signedIn || window.page === "server"
                onSignedInChanged: window.picked = ""
                application: window.desktop
                connection: window.connection
                login: window.login
                ownerSetup: window.ownerSetup
                twitchOffered: false
                onShow: item => window.tell(item)
            }
            OrbitCard {
                id: setupCard
                visible: window.page === "server" && setup.offered
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                side: 24
                rim: setup.open ? 28 : 14
                GuidedSetup {
                    id: setup
                    width: parent.width
                    model: window.guidedSetup
                    timerVisible: !!window.timerView?.visible
                    canStart: !!window.timerView?.canStart
                    providerFacts: providers.hasFacts
                    timeOffered: !!window.timeSetup?.offered
                    targetsOffered: !!window.milestoneSetup?.offered
                    guide: providers.guide
                    onShowGuide: {
                        window.picked = "connections"
                        guide.begin()
                        window.arrange()
                        const view = scroll.contentItem
                        view.contentY = guide.mapToItem(view.contentItem, 0, 0).y - panels.topPadding
                    }
                }
                Column {
                    objectName: "setupBlockers"
                    visible: !setup.timerVisible && setup.blockers.length > 0
                    width: parent.width
                    spacing: 8
                    Repeater {
                        model: setup.timerVisible ? [] : setup.blockers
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
            // Until the first Start the timer's page leads to the setup.
            OrbitCard {
                visible: window.page === "timer" && setup.valid && !setup.started
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                slim: true
                Row {
                    width: parent.width
                    spacing: 14
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - openSetup.width - parent.spacing
                        wrapMode: Text.Wrap
                        text: qsTrId("page.setup_open")
                        font.pixelSize: 16
                    }
                    OrbitButton {
                        id: openSetup
                        objectName: "openSetup"
                        compact: true
                        primary: false
                        text: qsTrId("page.open_setup")
                        // As in the menu. Its `focus` counts only while the scroll view has the focus.
                        enabled: visible
                        onVisibleChanged: {
                            if (!visible && focus) {
                                focus = false
                                if (scroll.focus)
                                    Qt.callLater(window.passFocus)
                            }
                        }
                        onClicked: {
                            window.picked = "server"
                            menu.focusEntry("server")
                        }
                    }
                }
            }
            // The dial, and at its right in short what Milestones and Connections say.
            Row {
                id: timerPage
                objectName: "timerPage"
                visible: window.page === "timer"
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 12
                OrbitCard {
                    id: timerCard
                    width: parent.width - (timerBeside.wanted ? timerBeside.width + parent.spacing : 0)
                    side: 16
                    rim: 16
                    TimerView {
                        id: timer
                        width: Math.min(500, parent.width)
                        anchors.horizontalCenter: parent.horizontalCenter
                        // Small enough that the ring and its actions fit into the smallest window.
                        dialSize: Math.max(300, Math.min(460, window.height - 350, parent.width))
                        dark: window.dark
                        warn: tones.warn
                        blockerIds: setup.blockers
                        facts: setup.facts
                        twitchHint: window.twitchHint
                        model: window.timerView
                        login: window.login
                        signedIn: access.signedIn
                        onAbandoned: if (scroll.focus) Qt.callLater(window.passFocus)
                        onAnnounced: item => Qt.callLater(window.tell, item)
                    }
                }
                Column {
                    id: timerBeside
                    // Not from `visible`, which is also false while another page is open.
                    readonly property bool servicesOffered: !!window.providerStatus
                                                            && window.providerStatus.statusId !== "provider.absent"
                    readonly property bool wanted: next.offered || servicesOffered
                    objectName: "timerBeside"
                    visible: wanted
                    width: 264
                    spacing: 12
                    OrbitCard {
                        id: nextCard
                        objectName: "nextMilestone"
                        visible: next.offered
                        width: parent.width
                        side: 16
                        rim: 16
                        NextMilestone {
                            id: next
                            width: parent.width
                            track: tones.track
                            model: window.milestoneView
                        }
                    }
                    OrbitCard {
                        id: timerServices
                        objectName: "timerServices"
                        visible: timerBeside.servicesOffered
                        width: parent.width
                        side: 16
                        rim: 16
                        Column {
                            id: timerFacts
                            width: parent.width
                            spacing: 8
                            Label {
                                text: qsTrId("page.connections")
                                font.pixelSize: 13
                                font.weight: Font.Bold
                                color: palette.placeholderText
                            }
                            ServiceLines {
                                id: timerLines
                                compact: true
                                width: parent.width
                                connectionOf: window.connectionOf
                            }
                        }
                    }
                }
            }
            // The saved milestones, and once there is any the progress instead of them.
            MilestoneSetupView {
                id: targetsPage
                visible: window.page === "milestones" && !!window.milestoneSetup?.offered
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                model: window.milestoneSetup
                live: !!milestones.sample.positionId
                onAbandoned: if (scroll.focus) Qt.callLater(() => targetsPage.takeFocus() || window.passFocus())
                onAnnounced: item => Qt.callLater(window.tell, item)
            }
            // All targets, and at their right what is known of the way to the next one.
            Row {
                id: milestonePage
                objectName: "milestonePage"
                visible: window.page === "milestones" && (targetsPage.live || !window.milestoneSetup?.offered)
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 12
                OrbitCard {
                    id: targetCard
                    // Not from `visible`, as beside the dial.
                    readonly property bool wanted: targets.count > 0
                    visible: wanted
                    width: 280
                    side: 16
                    rim: 16
                    MilestoneList {
                        id: targets
                        width: parent.width
                        sample: milestones.sample
                        // A line's `focus` counts only while the scroll view has the focus.
                        onAbandoned: if (scroll.focus) Qt.callLater(window.passFocus)
                    }
                }
                OrbitCard {
                    id: milestoneCard
                    width: parent.width - (targetCard.wanted ? targetCard.width + parent.spacing : 0)
                    side: 24
                    rim: 28
                    MilestoneView {
                        id: milestones
                        width: parent.width
                        track: tones.track
                        model: window.milestoneView
                    }
                }
            }
            OrbitCard {
                id: twitchCard
                visible: window.page === "connections" && twitch.offered
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                side: 24
                rim: 28
                TwitchSetupView {
                    id: twitch
                    width: parent.width
                    model: window.twitchSetup
                    startHint: window.twitchHint
                    onAbandoned: Qt.callLater(window.passFocus)
                }
            }
            OrbitCard {
                id: elementsCard
                visible: window.page === "connections" && elements.offered
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                side: 24
                rim: 28
                ElementsView {
                    id: elements
                    width: parent.width
                    model: window.elementsSetup
                    login: window.login
                    attempt: window.twitchSetup?.attemptId === "twitch.waiting"
                    onAbandoned: Qt.callLater(window.passFocus)
                }
            }
            OrbitCard {
                id: servicesCard
                visible: window.page === "connections" && providers.hasFacts
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                side: 24
                rim: 28
                Column {
                    id: services
                    objectName: "connectionSummary"
                    width: parent.width
                    spacing: 12
                    Label {
                        text: qsTrId("guided.services")
                        font.pixelSize: 13
                        font.weight: Font.Bold
                        color: palette.placeholderText
                    }
                    ServiceLines {
                        id: serviceLines
                        width: parent.width
                        connectionOf: window.connectionOf
                    }
                    // Why StreamElements refused the connection, and the channel it named instead of
                    // the configured one. One lasting item, so that a repeated read moves nothing.
                    Label {
                        objectName: "elementsRefusal"
                        readonly property var fact: (window.providerStatus?.rows ?? []).find(row => row.refusalId)
                        readonly property string channel: fact?.reportedChannelId ?? ""
                        width: parent.width
                        visible: text.length > 0
                        text: (fact ? qsTrId(fact.refusalId) : "")
                              + (channel ? "\n" + qsTrId("provider.reported_channel").replace("{id}", () => channel) : "")
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        font.pixelSize: 14
                        Accessible.name: text
                    }
                }
            }
            OrbitCard {
                id: providerCard
                visible: window.page === "connections" && providers.offered
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                side: 24
                rim: 28
                ProviderView {
                    width: parent.width
                    id: providers
                    status: window.providerStatus
                    entersElements: elements.offered
                    linksTwitch: twitch.offered
                }
            }
            OrbitCard {
                id: linkCard
                visible: window.page === "links"
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                side: 24
                rim: 28
                OverlayLinksView {
                    id: links
                    width: parent.width
                    links: window.overlayLinks
                }
            }
            TimeSetupView {
                id: timePage
                visible: window.page === "timeSettings"
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                model: window.timeSetup
                // As for a line of the milestones.
                onAbandoned: if (scroll.focus) Qt.callLater(window.passFocus)
                onAnnounced: item => Qt.callLater(window.tell, item)
            }
            RulesSetupView {
                id: rulesPage
                visible: window.page === "rules"
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                model: window.rulesSetup
                onAbandoned: if (scroll.focus) Qt.callLater(() => window.stranded() && (rulesPage.takeFocus() || window.passFocus()))
                onAnnounced: item => Qt.callLater(window.tell, item)
            }
            RulesSetupView.Trial {
                id: trialCard
                visible: window.page === "rules" && offered
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                panel: rulesPage
            }
            ReviewView {
                id: reviewPage
                visible: window.page === "review"
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                model: window.review
                stop: window.stop
                onAbandoned: if (scroll.focus) Qt.callLater(window.passFocus)
                onTurned: scroll.contentItem.contentY = 0
            }
            CreditsView {
                id: creditsPage
                visible: window.page === "credits"
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                model: window.credits
                onAbandoned: if (scroll.focus) Qt.callLater(window.passFocus)
                onTurned: scroll.contentItem.contentY = 0
            }
            RatesView.Commands {
                id: rateCommands
                visible: window.page === "rates"
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                model: window.rates
                onAbandoned: if (scroll.focus) Qt.callLater(window.passFocus)
            }
            RatesView {
                id: ratesPage
                visible: window.page === "rates"
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                model: window.rates
                onTurned: scroll.contentItem.contentY = 0
            }
            RestoreView {
                id: restorePage
                visible: window.page === "restore" && (news.length > 0 || !!facts.restored)
                width: window.pageWidth
                anchors.horizontalCenter: parent.horizontalCenter
                model: window.restore
                onSaidChanged: scroll.contentItem.contentY = 0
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
