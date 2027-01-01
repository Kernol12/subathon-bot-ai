// SPDX-License-Identifier: GPL-3.0-or-later
// #1654, #1663: the card with the links for OBS in the shipped window. Rows U01-U04 are the examples
// table of the pull request. Every server answer is scripted and every link synthetic.
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import QtTest
import Subathon.Desktop

TestCase {
    name: "OverlayLinks"
    when: windowShown

    property var win
    // The timer link as the server has it, or a status; empty leaves the read open.
    property string now: ""
    readonly property var served: ["api.login.v1", "api.provider-status.v1", "api.overlay-links.v1"]
    readonly property var progressButtons: ["progress-replace", "progress-revoke"]

    function cleanup() {
        win = null
        orbit.close()
    }

    function enter(link, capabilities = served) {
        now = ""
        win = orbit.openLinks(capabilities)
        verify(!!win && win.visible)
        resize(940, 600)
        choose("en", false)
        win.requestActivate()
        tryVerify(() => win.active)
        verify(orbit.signIn() && orbit.answerProviders(true))
        now = link
        settle()
        if (capabilities.includes("api.overlay-links.v1"))
            press("menuLinks")
    }

    function settle() {
        wait(0)
        if (now && orbit.linksPending())
            verify(orbit.linksRead(now))
        verify(waitForPolish(win))
    }
    // The next read is due within a second.
    function until(condition) { tryVerify(() => { settle(); return condition() }) }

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

    function press(name) {
        verify(shown(name).enabled, "disabled: " + name)
        item(name).forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Space)
        settle()
    }

    function parts(root, fits) {
        return !root.visible ? [] : Array.from(root.children).reduce(
            (found, child) => found.concat(parts(child, fits)), fits(root) ? [root] : [])
    }
    function texts() { return parts(item("overlayPanel"), part => part instanceof Text && part.text).map(part => part.text) }
    function says(...lines) { return lines.every(line => texts().includes(line)) }
    // The buttons of the card that can be pressed.
    function buttons() {
        return parts(item("overlayPanel"), part => part instanceof T.AbstractButton && part.enabled)
            .map(part => part.objectName).sort()
    }
    function covered() { return /^•{8,}$/.test(shown("timer-link").text) && item("timer-show").text === "Show" }

    function make() {
        press("timer-make")
        verify(orbit.linkIssued(1))
        now = "active 1"
        settle()
    }

    // U01. The card stands after the provider card and offers only what fits the state.
    function test_U01_card() {
        enter("none")
        press("menuConnections")
        const provider = shown("providerPanel").parent.parent
        press("menuLinks")
        const card = shown("overlayPanel").parent.parent
        const cards = Array.from(card.parent.children)
        compare(cards.indexOf(card), cards.indexOf(provider) + 1)
        compare([card.x, card.width], [provider.x, provider.width])
        resize(1300, 600)
        verify(card.width <= 942, "1300: at most 941")
        resize(940, 600)
        verify(says("Links for OBS", "Timer link", "No link yet", "Make link", "Progress bar link", "Active", "Last change"))
        compare(buttons(), progressButtons.concat("timer-make"))
        compare(["timer-make", "progress-revoke"].map(name => orbit.describe(item(name))), ["Timer link", "Progress bar link"])
        press("timer-make")
        compare(orbit.linkCommands(), ["issue 0"])
        compare(buttons(), [])
        verify(says("No link yet", "Please wait…"))
        verify(orbit.linkIssued(1))
        now = "active 1"
        settle()
        compare(buttons(), progressButtons.concat("timer-close", "timer-copy", "timer-replace", "timer-revoke", "timer-show"))
        // The focus comes back to the row with its buttons, but not from where it has gone since.
        tryVerify(() => win.activeFocusItem.objectName === "timer-show")
        press("timer-show")
        press("timer-replace")
        press("timer-confirm")
        compare(orbit.linkCommands(), ["issue 0", "issue 1"])
        compare(buttons(), [])
        verify(covered(), "covered while a command runs")
        item("languageChoice").forceActiveFocus()
        verify(orbit.linkIssued(0))
        settle()
        wait(0)
        compare(win.activeFocusItem.objectName, "languageChoice")
        verify(says("The server did not confirm the change. So far the state is unchanged."))
        now = "403"
        until(() => says("Only the signed-in owner can manage these links."))
        compare(buttons(), [])
        verify(hidden("timer-link") && !says("Active"))
        cleanup()
        enter("", served.slice(0, 2))
        shown("providerPanel")
        verify(hidden("overlayPanel", "menuLinks"))
    }

    // U02. By keyboard alone: the new link is covered, shown and copied only on request, then gone.
    function test_U02_cover_data() { return [{tag: "close"}, {tag: "session"}, {tag: "connection"}] }
    function test_U02_cover(row) {
        enter("none")
        orbit.setClipboard("untouched")
        make()
        const link = orbit.madeLink(), field = shown("timer-link")
        verify(covered() && field.readOnly)
        compare(orbit.linkTraces(), [])
        verify(says("The new link is shown only here and only once. Before you close it, copy it into a browser source in OBS with a width of 1920 and a height of 1080.",
                    "A copied link may remain in clipboard history."))
        press("timer-show")
        verify(field.text === link, "Show gives the whole link")
        verify(item("timer-show").text === "Hide", "the button now hides it")
        verify(field.positionToRectangle(0).x >= -1, "the start of the link is in the field")
        verify(orbit.linkTraces().includes("timer-link"))
        press("timer-show")
        verify(covered())
        compare(orbit.linkTraces(), [])
        verify(orbit.copiedLine() === "untouched", "Show and Hide copy nothing")
        press("timer-copy")
        verify(orbit.copiedLine() === link, "Copy gives the whole link")
        verify(covered())
        press("timer-show")
        verify(field.text === link, "shown again")
        if (row.tag === "close")
            press("timer-close")
        else if (row.tag === "session")
            orbit.expireSession()
        else
            orbit.loseServer()
        settle()
        verify(hidden("timer-link", "timer-show", "timer-copy", "timer-close"))
        compare(orbit.linkTraces(), [])
        verify(orbit.copiedLine() === link, "the copy stays in the clipboard")
        compare(orbit.linkCommands(), ["issue 0"])
    }

    // U03. Replace and Revoke ask first. Only the confirmed question for the present state counts.
    function test_U03_ask_data() {
        return [{tag: "replace-en", labels: ["Replace link", "Cancel"],
                 text: "Replace this link? The present link stops working at once. OBS shows nothing until you put in the new link."},
                {tag: "replace-de", labels: ["Link ersetzen", "Abbrechen"],
                 text: "Diesen Link ersetzen? Der bisherige Link funktioniert sofort nicht mehr. OBS zeigt nichts an, bis Sie dort den neuen Link eintragen."},
                {tag: "revoke-en", labels: ["Revoke link", "Cancel"],
                 text: "Revoke this link? It stops working at once. OBS shows nothing until you make a new link and put it in."},
                {tag: "revoke-de", labels: ["Link widerrufen", "Abbrechen"],
                 text: "Diesen Link widerrufen? Er funktioniert sofort nicht mehr. OBS zeigt nichts an, bis Sie einen neuen Link erstellen und dort eintragen."}]
    }
    function test_U03_ask(row) {
        const [action, language] = row.tag.split("-"), name = "timer-" + action
        enter("active 4")
        choose(language, false)
        const ask = () => {
            press(name)
            compare(["question", "confirm", "cancel"].map(part => shown("timer-" + part).text), [row.text, ...row.labels])
            compare(win.activeFocusItem.objectName, "timer-cancel")
            compare(buttons(), ["timer-cancel", "timer-confirm"])
        }
        const closed = () => hidden("timer-question", "timer-confirm", "timer-cancel")
        for (const key of [Qt.Key_Space, Qt.Key_Escape]) {
            ask()
            keyClick(key)
            settle()
            verify(closed())
            compare(win.activeFocusItem.objectName, name)
        }
        ask()
        now = "active 6"
        until(closed)
        ask()
        orbit.loseServer()
        settle()
        verify(closed())
        orbit.serve(served)
        orbit.nextAttempt()
        until(() => buttons().length === 4)
        verify(closed())
        compare(orbit.linkCommands(), [])
        ask()
        press("timer-confirm")
        verify(closed())
        compare(orbit.linkCommands(), [(action === "replace" ? "issue" : "revoke") + " 6"])
    }

    // U03. A link that is shown can still be covered while the question is open.
    function test_U03_hideWhileAsked() {
        enter("none")
        make()
        press("timer-show")
        press("timer-replace")
        compare(buttons(), ["timer-cancel", "timer-close", "timer-confirm", "timer-show"])
        press("timer-show")
        verify(covered() && says("Replace this link? The present link stops working at once. OBS shows nothing until you put in the new link."))
        compare(buttons(), ["timer-cancel", "timer-close", "timer-confirm"])
    }

    readonly property var sizes: [[940, 600], [1100, 650]]
    function resize(width, height) {
        win.width = width
        win.height = height
        wait(20)
        settle()
    }

    // P1. A second press at the same point, as a double press or a later one, never confirms.
    function test_P1_samePoint_data() {
        return [{tag: "replace double", delay: 10}, {tag: "replace twice", delay: -1},
                {tag: "revoke double", delay: 10}, {tag: "revoke twice", delay: -1}]
    }
    function test_P1_samePoint(row) {
        for (const [width, height] of sizes) {
            enter("active 4")
            resize(width, height)
            const button = shown("timer-" + row.tag.split(" ")[0])
            win.reveal(button)
            settle()
            const at = button.mapToItem(win.contentItem, button.width / 2, button.height - 3)
            const click = () => {
                mouseClick(win.contentItem, at.x, at.y, Qt.LeftButton, Qt.NoModifier, row.delay)
                settle()
            }
            click()
            shown("timer-question")
            click()
            compare(orbit.linkCommands(), [], "second press at width " + width)
            cleanup()
        }
    }

    // P2. The confirming button stands beside the places of both buttons that can ask.
    function test_P2_places_data() { return [{tag: "en"}, {tag: "de"}] }
    function test_P2_places(row) {
        enter("active 4")
        choose(row.tag, false)
        const range = name => {
            const left = shown(name).mapToItem(win.contentItem, 0, 0).x
            return [left, left + item(name).width]
        }
        for (const [width, height] of sizes) {
            resize(width, height)
            for (const overlay of ["timer-", "progress-"]) {
                const before = ["replace", "revoke"].map(part => range(overlay + part))
                for (const part of ["replace", "revoke"]) {
                    press(overlay + part)
                    const [left, right] = range(overlay + "confirm")
                    verify(before.every(old => right <= old[0] || left >= old[1]), overlay + part + " at width " + width)
                    compare(item(overlay + "cancel").y, item(overlay + "confirm").y)
                    keyClick(Qt.Key_Escape)
                    settle()
                }
            }
        }
    }

    // U04. Every state in both languages and themes: legible and nothing cut off.
    function test_U04_look_data() {
        const rows = []
        for (const state of ["none", "covered", "question", "shown"])
            for (const language of ["en", "de"])
                for (const darkTheme of [false, true])
                    rows.push({tag: ["overlay", state, language, darkTheme ? "dark" : "light"].join("-"), state, language, darkTheme})
        return rows
    }
    function test_U04_look(row) {
        enter(row.state === "question" ? "active 4" : "none")
        if (["covered", "shown"].includes(row.state))
            make()
        if (row.state === "shown")
            press("timer-show")
        if (row.state === "question")
            press("timer-replace")
        choose(row.language, row.darkTheme)
        const held = progressButtons.concat("timer-close", "timer-copy", "timer-replace", "timer-revoke", "timer-show")
        const expected = {none: progressButtons.concat("timer-make"), covered: held, shown: held,
                          question: ["timer-cancel", "timer-confirm"]}[row.state]
        compare(buttons(), expected)
        for (const button of expected) {
            item(button).forceActiveFocus(Qt.TabFocusReason)
            settle()
            verify(orbit.inView(item(button)), "out of view: " + button)
            compare(orbit.problems(win.contentItem), "")
        }
        win.reveal(item("overlayPanel"))
        settle()
        verify(orbit.capture(row.tag), "picture")
    }
}
