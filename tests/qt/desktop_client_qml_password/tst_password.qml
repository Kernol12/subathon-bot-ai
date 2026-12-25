// SPDX-License-Identifier: GPL-3.0-or-later
// #1723: the question for the password on the two cards of Connections in the shipped window. Every
// server answer is scripted and every input made up. The window has the real clock, so here the
// question follows a refused save; the button that asks first is K1 and V1 of the models.
import QtQuick
import QtTest
import Subathon.Desktop

TestCase {
    name: "Password"
    when: windowShown

    property var win
    // What the next reads of the cards answer, or nothing.
    property string elementsNow
    property string twitchNow
    readonly property string password: "q".repeat(24)
    // English and German.
    readonly property var words: ({
        text: ["For this your last sign-in must be less than five minutes old. Enter your password. You stay signed in.",
               "Dafür muss Ihre Anmeldung weniger als fünf Minuten zurückliegen. Geben Sie Ihr Passwort ein. Sie bleiben angemeldet."],
        attempt: ["The Twitch link you have started ends with this. Start it again afterwards.",
                  "Die begonnene Twitch-Verknüpfung endet damit. Beginnen Sie sie danach erneut."],
        403: ["The server did not accept this password. You are still signed in.",
              "Der Server hat dieses Passwort nicht angenommen. Sie sind weiterhin angemeldet."],
        503: ["The server cannot check the password right now. You are still signed in. Please try again.",
              "Der Server kann das Passwort gerade nicht prüfen. Sie sind weiterhin angemeldet. Bitte versuchen Sie es erneut."],
        0: ["The server gave no usable answer. You are still signed in. Enter the password again.",
            "Der Server hat nicht verwertbar geantwortet. Sie sind weiterhin angemeldet. Geben Sie das Passwort erneut ein."],
        controls: [["Password", "Continue", "Cancel"], ["Passwort", "Weiter", "Abbrechen"]],
        elements: [["StreamElements", "A token is stored. That does not say whether StreamElements accepts it.", "The server refused the input. Nothing was saved."],
                   ["StreamElements", "Ein Token ist gespeichert. Ob StreamElements es annimmt, ist damit nicht gesagt.", "Der Server hat die Eingabe abgelehnt. Es wurde nichts gespeichert."]],
        twitch: [["Twitch", "A Twitch application is set up.", "No channel linked.", "The server refused the input. Nothing was saved.", "Return address", "https://timer.example/twitch", "Copy"],
                 ["Twitch", "Eine Twitch-Anwendung ist eingerichtet.", "Kein Kanal verknüpft.", "Der Server hat die Eingabe abgelehnt. Es wurde nichts gespeichert.", "Rücksprungadresse", "https://timer.example/twitch", "Kopieren"]]})

    function cleanup() {
        win = null
        orbit.close()
    }
    function open() {
        win = orbit.openLinks(["api.login.v1", "api.provider-status.v1", "api.streamelements-setup.v1", "api.twitch-setup.v1"])
        verify(!!win && win.visible)
        win.width = 940
        win.height = 600
        choose("en", false)
        win.requestActivate()
        tryVerify(() => win.active)
        elementsNow = "stored 7"
        twitchNow = "ready 7"
        verify(orbit.signIn())
        settle()
        press("menuConnections")
    }
    function settle() {
        wait(0)
        if (orbit.providersPending())
            orbit.answerProviders(true)
        if (elementsNow && orbit.elementsPending())
            verify(orbit.elementsRead(elementsNow))
        if (twitchNow && orbit.twitchPending())
            verify(orbit.twitchRead(twitchNow))
        verify(waitForPolish(win))
    }
    // The next read is due within a second.
    function until(condition, what) { tryVerify(() => { settle(); return condition() }, 3000, what) }
    function choose(language, darkTheme) {
        verify(orbit.languageModel().setLanguage(language))
        orbit.appearanceModel().appearance = darkTheme ? AppearanceModel.Dark : AppearanceModel.Light
        settle()
    }
    function shown(name) {
        const found = findChild(win.contentItem, name)
        verify(!!found && found.visible, "not shown: " + name)
        return found
    }
    function hidden(name) { return !findChild(win.contentItem, name)?.visible }
    function focused() { return win.activeFocusItem?.objectName ?? "" }
    function press(name) {
        verify(shown(name).enabled, "disabled: " + name)
        shown(name).forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Space)
        settle()
    }
    function labels(root) {
        return !root.visible ? [] : Array.from(root.children).reduce((found, child) => found.concat(labels(child)),
                                                                     root instanceof Text && root.text ? [root] : [])
    }
    // A save on this card is refused because of an old sign-in, and the question opens.
    function ask(card) {
        const elements = card === "elements", then = twitchNow
        press(card + "Enter")
        if (elements)
            shown("elementsToken").text = "x".repeat(40)
        else
            shown("twitchId").text = shown("twitchSecret").text = "x".repeat(40)
        elementsNow = twitchNow = ""
        press(card + "Save")
        verify(elements ? orbit.elementsAnswer("again") : orbit.twitchAnswer("403 not_authorized 1"))
        elementsNow = "stored 7"
        twitchNow = then
        until(() => !hidden(card + "Password"), "No question on the card " + card)
        compare(focused(), card + "Password")
    }
    function fill(card) { shown(card + "Password").text = password }
    // Sends the password; the server answers with this status, and 0 is no answer.
    function send(card, status) {
        const before = orbit.posts("login")
        orbit.script("login", status)
        fill(card)
        press(card + "PasswordContinue")
        compare(orbit.posts("login"), before + 1)
    }

    // Y1. The question and every message on both cards: exact words, legible, nothing cut off. Every
    // text is whole when the card is looked at from its top or from its bottom.
    function test_Y1_look_data() { return ["en-light", "en-dark", "de-light", "de-dark"].map(tag => ({tag})) }
    function test_Y1_look(row) {
        const say = id => words[id][row.tag.startsWith("de") ? 1 : 0]
        const look = (card, name, ...lines) => {
            const panel = shown(card + "Panel"), wanted = say(card).concat(say("text"), lines, say("controls"))
            until(() => labels(panel).map(label => label.text).join("|") === wanted.join("|"), name + " on " + card)
            for (const [width, height] of [[1300, 800], [940, 600]]) {
                win.width = width
                win.height = height
                let missing = labels(panel)
                for (const [place, part] of [["top", panel], ["bottom", shown(card + "PasswordCancel")]]) {
                    settle()
                    win.reveal(part)
                    settle()
                    const seen = orbit.survey(panel)
                    compare(seen.problems, "", name + " at " + width)
                    missing = missing.filter(label => !seen.drawn.includes(label.text) || !orbit.inView(label))
                    verify(orbit.capture([card, name, place, width + "x" + height, row.tag].join("-")), "picture")
                }
                compare(missing.map(label => label.text), [], name + " at " + width)
            }
        }
        open()
        choose(row.tag.slice(0, 2), row.tag.endsWith("dark"))
        for (const card of ["elements", "twitch"]) {
            twitchNow = "ready 7 try own"
            ask(card)
            look(card, "attempt", say("attempt"))
            twitchNow = "ready 7"
            look(card, "question")
            const parts = ["Password", "PasswordContinue", "PasswordCancel"].map(part => shown(card + part))
            compare(parts.map(part => orbit.nameOf(part)), say("controls"))
            compare(parts.map(part => orbit.roleOf(part)), [Accessible.EditableText, Accessible.Button, Accessible.Button])
            for (const status of [403, 503, 0]) {
                send(card, status)
                look(card, "answer-" + status, say(status))
            }
            press(card + "PasswordCancel")
            // The button asks again. An accepted password, so that the next card is refused as this one was.
            press(card + "Enter")
            send(card, 200)
            until(() => hidden(card + "Password") && !hidden(card + "Cancel"), "No form on the card " + card)
            press(card + "Cancel")
        }
    }

    // Y2. By keyboard alone. Enter sends once, and the focus is always where the owner goes on.
    function test_Y2_keys_data() { return [{tag: "elements", field: "elementsToken"}, {tag: "twitch", field: "twitchId"}] }
    function test_Y2_keys(row) {
        const question = row.tag + "Password"
        open()
        ask(row.tag)
        for (const name of [question, question + "Continue", question + "Cancel"]) {
            compare(focused(), name)
            verify(orbit.inView(shown(name)), "out of view: " + name)
            keyClick(Qt.Key_Tab)
        }
        shown(question).forceActiveFocus(Qt.TabFocusReason)
        for (const [status, sent] of [[403, 2], [200, 3]]) {
            orbit.script("login", status)
            keyClick(Qt.Key_Q)
            keyClick(Qt.Key_Return)
            if (status === 403)
                keyClick(Qt.Key_Return) // the field is empty by now
            until(() => focused() === (status === 403 ? question : row.field), "focus after " + status)
            compare(orbit.posts("login"), sent)
        }
        compare(shown(row.field).text, "")
        press(row.tag === "elements" ? "elementsCancel" : "twitchCancel")
        ask(row.tag)
        keyClick(Qt.Key_Escape)
        until(() => focused() === row.tag + "Enter", "focus after Escape")
        compare([hidden(question), orbit.posts("login")], [true, 3])
    }

    // Y3. Whatever becomes of the question, no trace of the password is left, and the owner stays on
    // the page unless the session ends.
    function test_Y3_wiped_data() { return ["refused", "lost", "cancel", "escape", "page", "loss", "session"].map(tag => ({tag})) }
    function test_Y3_wiped(row) {
        for (const card of ["elements", "twitch"]) {
            open()
            ask(card)
            fill(card)
            const field = shown(card + "Password"), stays = ["refused", "lost"].includes(row.tag)
            compare(orbit.linkTraces(password).includes(card + "Password"), true)
            verify(field.displayText !== field.text && hidden("codeToggle"), "covered")
            const acts = {refused: () => send(card, 403), lost: () => send(card, 0), cancel: () => press(card + "PasswordCancel"),
                          escape: () => { field.forceActiveFocus(); keyClick(Qt.Key_Escape) }, page: () => press("menuServer"),
                          loss: () => orbit.loseServer(), session: () => orbit.expireSession()}
            acts[row.tag]()
            compare(orbit.linkTraces(password), [])
            settle()
            compare([hidden(card + "Password"), hidden(card + "Panel")], [!stays, ["page", "session"].includes(row.tag)])
            field.forceActiveFocus()
            keyClick(Qt.Key_Z, Qt.ControlModifier)
            compare(orbit.linkTraces(password), [])
            cleanup()
        }
    }
    // Y4. So does the end of the program, which takes the window down with both questions open.
    function test_Y4_teardown() {
        open()
        ask("elements")
        fill("elements")
        press("twitchEnter") // The refusal counts for both cards, so this one asks at once.
        compare(focused(), "twitchPassword")
        fill("twitch")
        win = null
        compare(orbit.closeFilled(["elementsPassword", "twitchPassword"]), [])
    }
}
