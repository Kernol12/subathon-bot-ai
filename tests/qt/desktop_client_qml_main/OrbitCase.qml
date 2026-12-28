// SPDX-License-Identifier: GPL-3.0-or-later
// #1905: what tst_orbit_main.qml and desktop_client_qml_timer/tst_orbit_timer.qml share. No function here
// has a name that begins with test_: both files would run it.
import QtQuick
import QtTest
import Subathon.Desktop

TestCase {
    when: windowShown

    property var win
    // What the server says now; null leaves the read open.
    property var now: ({setup: null, progress: null, services: null})
    property int turn: 0

    readonly property string origin: "http://127.0.0.1"
    readonly property var everything: ["api.login.v1", "api.timer-lifecycle.v1", "api.milestone-progress.v1",
        "api.provider-status.v1", "api.setup-status.v1", "api.setup-trial.v1"]
    readonly property var known: ["connected", "setup_required"]
    readonly property var dark: ({page: "#1c1b1e", panel: "#232226", input: "#19181b", dial: "#232226", track: "#55545b",
                                  accent: "#52bfe0", good: "#74d1a0", alert: "#ff9f9f", warn: "#e8ba6c",
                                  cyan: "#22aad0", cyanDim: "#123d47", purpleDim: "#3f2142"})
    readonly property var light: ({page: "#e9e9eb", panel: "#f7f7f8", input: "#ffffff", dial: "#f7f7f8", track: "#b4b6bc",
                                   accent: "#0b6685", ink: "#1c1b1f", soft: "#50505a", good: "#176543", alert: "#ab2329", warn: "#7a4d00",
                                   cyan: "#0c86aa", cyanDim: "#cfeaf2", purpleDim: "#ecd6ee"})
    readonly property var pages: ["Timer", "Milestones", "Connections", "Server"]
    readonly property var actions: ["timerStart", "timerPause", "timerResume", "timerRetry"]
    // The room for text inside the ring as a share of the dial's half width.
    readonly property real face: 0.78
    readonly property SignalSpy paints: SignalSpy { signalName: "painted" }

    function cleanup() {
        win = null
        paints.target = null
        orbit.close()
    }

    function without(...ids) { return everything.filter(id => !ids.includes(id)) }

    // A signed-in window whose first reads are answered, never smaller than a user can make it.
    function enter(options = {}) {
        const o = Object.assign({capabilities: everything, width: 940, height: 600, language: "en", darkTheme: false,
                                 page: "Timer", timer: "paused", setup: 1, progress: 2, services: known, twitch: null, address: origin}, options)
        now = {setup: null, progress: null, services: null}
        win = orbit.launch(o.capabilities)
        verify(!!win && win.visible && o.width >= 940 && o.height >= 600)
        win.width = o.width
        win.height = o.height
        orbit.timer(o.timer)
        choose(o.language, o.darkTheme)
        win.requestActivate()
        tryVerify(() => win.active)
        item("address").text = o.address
        press("connectButton")
        item("username").text = "u".repeat(8)
        item("password").text = "p".repeat(8)
        press("signIn")
        now = {setup: o.setup, progress: o.progress, services: o.services, twitch: o.twitch}
        settle()
        if (o.page !== "Timer")
            go(o.page)
    }

    function go(page) { press("menu" + page) }

    // The texts of all pages together; afterwards the same page is open.
    function everywhere() {
        const offered = pages.filter(page => !hidden("menu" + page))
        const open = offered.find(page => orbit.tabOf(item("menu" + page)) === "chosen")
        const found = offered.reduce((sum, page) => { go(page); return sum.concat(texts(view().contentItem)) }, [])
        go(open)
        return found
    }

    function feed() {
        if (now.setup !== null && orbit.setupPending())
            orbit.setupReply(now.setup)
        if (now.progress !== null && orbit.pending())
            orbit.answer(now.progress)
        if (now.services !== null && orbit.providersPending())
            orbit.serviceReply(...now.services)
        if (now.twitch && orbit.twitchPending())
            orbit.twitchRead(now.twitch)
    }

    // Runs due polls, answers them and lets the layout finish.
    function settle() {
        wait(0)
        feed()
        verify(waitForPolish(win))
    }

    function take(answered) {
        verify(answered)
        settle()
    }

    // Waits for the next read of each part and gives it the new answer.
    function tell(changes) {
        const asked = {setup: () => orbit.setupPending(), progress: () => orbit.pending(), services: () => orbit.providersPending(), twitch: orbit.twitchPending}
        for (const part in changes)
            tryVerify(asked[part])
        now = Object.assign({}, now, changes)
        settle()
    }

    function choose(language, darkTheme) {
        verify(orbit.languageModel().setLanguage(language))
        orbit.appearanceModel().appearance = darkTheme ? AppearanceModel.Dark : AppearanceModel.Light
        settle()
    }

    function item(name) {
        const found = findChild(win.contentItem, name)
        verify(!!found, "missing: " + name)
        return found
    }

    function shown(name) {
        const found = item(name)
        verify(found.visible, "not shown: " + name)
        return found
    }

    function hidden(...names) { return names.every(name => !findChild(win.contentItem, name)?.visible) }

    function press(name, key = Qt.Key_Space) {
        verify(shown(name).enabled, "disabled: " + name)
        item(name).forceActiveFocus(Qt.TabFocusReason)
        keyClick(key)
        settle()
    }

    function click(name) {
        verify(shown(name).enabled, "disabled: " + name)
        scrollTo(item(name), 200)
        mouseClick(item(name))
        settle()
    }

    // Visible texts in order: labels, button captions and commands.
    function labels(root) {
        if (!root || !root.visible)
            return []
        return Array.from(root.children).reduce((found, child) => found.concat(labels(child)),
            (root instanceof Text || root instanceof TextEdit) && root.text ? [root] : [])
    }
    function texts(root = win.contentItem) { return labels(root).map(label => label.text) }
    function commands() { return labels(item("consoleGuide")).filter(label => label instanceof TextEdit) }
    function names(controls) { return controls.map(name => orbit.nameOf(shown(name))) }
    function sent() { return Array.from(orbit.commands()) }
    function usable() { return actions.filter(name => item(name).visible && item(name).enabled) }

    // How often each of these texts shows on all pages together.
    function once(...expected) {
        const all = everywhere()
        for (const text of expected)
            compare(all.filter(other => other === text).length, 1, text)
    }

    function view() {
        let up = item("guidedSetup")
        while (up && up.contentY === undefined)
            up = up.parent
        verify(!!up, "scroll view")
        return up
    }

    function scrollTo(target, margin = 20) {
        const flick = view(), top = target.mapToItem(flick.contentItem, 0, 0).y - margin
        flick.contentY = Math.max(0, Math.min(top, flick.contentHeight - flick.height))
        settle()
    }

    function at(target) {
        const corner = target.mapToItem(win.contentItem, 0, 0)
        return {x: corner.x, y: corner.y, right: corner.x + target.width, bottom: corner.y + target.height}
    }

    // Scrolls to a text and tells why it cannot be read there; empty when it can. A poll may
    // replace rows, so the text is looked up again after scrolling.
    function look(text, root = win.contentItem) {
        const find = () => {
            const found = labels(root).find(label => label.text === text)
            verify(!!found, "text not shown: " + text)
            return found
        }
        settle()
        scrollTo(find(), 100)
        return orbit.look(find())
    }

    function legible(root, ...expected) {
        for (const text of expected)
            compare(look(text, root), "", text)
    }

    // The rounded section that holds an item.
    function card(target) {
        while (target && !(target.radius > 0))
            target = target.parent
        verify(!!target, "a rounded section")
        return target
    }

    function pill(name) {
        const button = shown(name)
        verify(button.height >= 38 && button.background.radius === 6, "button: " + name)
        verify(button.text.length > 0 && orbit.nameOf(button) === button.text, "name: " + name)
    }

    // A pixel on the ring's line, clockwise from the right; the line runs from 135 to 405 degrees.
    function ringPixel(dial, degrees) {
        const middle = dial.width / 2, turn = degrees * Math.PI / 180
        return orbit.pixel(dial, middle + (middle - 9) * Math.cos(turn), middle + (middle - 9) * Math.sin(turn))
    }

    // The drawn text, corners included, stays inside the ring.
    function onFace(dial, label) {
        const box = at(label), ring = at(dial), middle = (box.x + box.right) / 2
        fuzzyCompare(middle, (ring.x + ring.right) / 2, 1.5, "centred: " + label.text)
        const across = label.contentWidth / 2, center = (ring.y + ring.bottom) / 2
        const down = Math.max(Math.abs(box.y - center), Math.abs(box.bottom - center))
        verify(Math.hypot(across, down) <= face * dial.width / 2, "inside the ring: " + label.text)
    }

    // The focus mark, compared at one place: with and without the focus, nothing scrolled.
    function marked(target) {
        const accent = win.dark ? dark.accent : light.accent, flick = view()
        const on = orbit.framePixels(target, accent), place = flick.contentY
        target.focus = false
        settle()
        verify(!target.activeFocus)
        const off = orbit.framePixels(target, accent)
        compare(flick.contentY, place, "compared at one place")
        target.forceActiveFocus(Qt.TabFocusReason)
        settle()
        return on > off
    }

    // One checked picture, alternating languages and themes unless told otherwise.
    function frame(name, subject, language = turn % 2 ? "de" : "en", darkTheme = turn % 4 > 1) {
        ++turn
        const before = [orbit.languageModel().language, win.dark]
        choose(language, darkTheme)
        if (subject)
            scrollTo(subject)
        compare(orbit.survey(win.contentItem).problems, "", name)
        verify(orbit.captureMain([name, win.width + "x" + win.height, language, darkTheme ? "dark" : "light"].join("-")),
               "picture " + name)
        choose(...before)
    }

    // Scrolls through the open page: all of it is legible and drawn.
    function readAll(page) {
        const flick = view(), drawn = new Set()
        go(page)
        for (let y = 0, end = false; !end; y += flick.height - 40) {
            end = y >= flick.contentHeight - flick.height
            flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
            settle()
            const seen = orbit.survey(win.contentItem)
            compare(seen.problems, "", page + " at " + y)
            seen.drawn.forEach(text => drawn.add(text))
        }
        compare(texts().filter(text => !drawn.has(text)), [], page + ": every text was drawn")
    }

    function serviceRows() {
        return [
            {tag: "known", services: known, health: ["Connected", "Not set up"], guide: true},
            {tag: "unknown", services: ["unknown"], health: ["Unknown", "Unknown"], guide: true},
            {tag: "changing", services: ["connecting", "disconnected"], health: ["Connecting", "Disconnected"], guide: true},
            {tag: "both", services: ["disconnected", "connected"], health: ["Disconnected", "Connected"], guide: true},
            {tag: "loading", services: null, notice: "Loading provider status…"},
            {tag: "absent", capabilities: without("api.provider-status.v1"), notice: "Provider status is unavailable. This server does not offer it."},
            {tag: "denied", services: ["403"], notice: "Only the signed-in owner can view provider status."},
            {tag: "invalid", services: ["400"], notice: "The server sent an invalid provider status."},
            {tag: "unavailable", services: ["503"], notice: "Provider status is temporarily unavailable."}
        ].map(row => Object.assign({capabilities: everything, services: known, guide: false, notice: "", health: []}, row))
    }

    function services() { return texts(findChild(win.contentItem, "connectionSummary")) }

    function walk(order) {
        const here = () => win.activeFocusItem.objectName || win.activeFocusItem.text
        item(order[0]).forceActiveFocus(Qt.TabFocusReason)
        settle()
        for (const expected of order) {
            const target = win.activeFocusItem
            compare(here(), expected)
            verify(orbit.inView(target), "in view: " + expected)
            verify(orbit.nameOf(target).length > 0, "named: " + expected)
            verify(marked(target), "focus mark: " + expected)
            compare(orbit.survey(target).problems, "")
            if (expected !== order[order.length - 1])
                keyClick(Qt.Key_Tab)
            settle()
        }
        for (const expected of order.slice(0, -1).reverse()) {
            keyClick(Qt.Key_Backtab, Qt.ShiftModifier)
            settle()
            compare(here(), expected, "backwards")
        }
    }

    function inWindow(target, when) {
        const box = at(target)
        verify(target.visible && box.x >= 0 && box.right <= win.width + 1 && box.y >= -1 && box.bottom <= win.height + 1,
               [when, target.objectName || target.text, "stands at", Math.round(box.y), "to", Math.round(box.bottom)].join(" "))
    }

    // The list at the left edge of the page, today's card at the right one, and 12 between them.
    function twoCards() {
        const page = at(shown("milestonePage")), left = at(card(shown("milestoneList"))), right = at(card(shown("milestonePanel")))
        compare([left.x, left.right - left.x, right.x - left.right, right.right, right.y], [page.x, 280, 12, page.right, left.y],
                win.width + ": two cards, tops level")
        return page
    }
}
