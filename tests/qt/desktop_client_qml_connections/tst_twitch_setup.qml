// SPDX-License-Identifier: GPL-3.0-or-later
// #1698: the card for the Twitch application in the shipped window. Cases Q1-Q4 are the examples of
// the pull request, Q5 is the link (#1707). Every server answer is scripted, every ID and secret made up.
import QtQuick
import QtTest
import Subathon.Desktop

TestCase {
    name: "TwitchSetup"
    when: windowShown

    property var win
    // What the next reads answer: a state, a status or nothing.
    property string now: ""
    readonly property string clientId: "i".repeat(32)
    readonly property string secret: "x".repeat(64)
    readonly property string address: "https://timer.example/twitch"
    readonly property var served: ["api.login.v1", "api.provider-status.v1", "api.twitch-setup.v1"]
    // English and German.
    readonly property var words: ({
        missing: ["Set the return address in the server file first.", "Tragen Sie zuerst die Rücksprungadresse in die Serverdatei ein."],
        none: ["No Twitch application is set up.", "Es ist keine Twitch-Anwendung eingerichtet."],
        checking: ["Checking the application…", "Anwendung wird geprüft…"],
        ready: ["A Twitch application is set up.", "Eine Twitch-Anwendung ist eingerichtet."],
        unreadable: ["The server cannot read the stored credentials. Ask the administrator.", "Der Server kann die gespeicherten Zugangsdaten nicht lesen. Fragen Sie den Administrator."],
        unknown: ["The application status is unknown.", "Der Stand der Anwendung ist unbekannt."],
        403: ["Only the signed-in owner can see and change this.", "Nur der angemeldete Inhaber kann das sehen und ändern."],
        404: ["The server sent an invalid Twitch status.", "Der Server hat einen ungültigen Twitch-Stand gesendet."],
        503: ["Twitch setup status is unavailable.", "Der Stand der Twitch-Einrichtung ist nicht verfügbar."],
        unlinked: ["No channel linked.", "Kein Kanal verknüpft."],
        linked: ["Broadcaster linked", "Kanal verknüpft"],
        link_again: ["Link the channel again.", "Verknüpfen Sie den Kanal erneut."],
        unverified: ["The link is unverified.", "Die Verknüpfung ist nicht bestätigt."],
        uncertain: ["The link status is unknown.", "Der Stand der Verknüpfung ist unbekannt."],
        login: ["Stored Twitch login", "Gespeicherter Twitch-Anmeldename"],
        rejected: ["Twitch did not confirm this authorization.", "Twitch hat diese Berechtigung nicht bestätigt."],
        application_changed: ["The Twitch application was changed.", "Die Twitch-Anwendung wurde geändert."],
        refresh_uncertain: ["The renewal of the access could not be confirmed.", "Die Erneuerung des Zugriffs konnte nicht bestätigt werden."],
        callback: ["Return address", "Rücksprungadresse"],
        copy: ["Copy", "Kopieren"],
        hint: ["In the Twitch developer console, register a confidential application with this exact return address. Enter its ID and secret here.", "Registrieren Sie in der Twitch-Entwicklerkonsole eine vertrauliche Anwendung mit genau dieser Rücksprungadresse. Geben Sie hier ID und Geheimnis ein."],
        enter: ["Enter application", "Anwendung eingeben"],
        change: ["Change application", "Anwendung ändern"],
        warning: ["If you change the ID or the secret, the channel and the bot must be linked again.", "Wenn Sie die ID oder das Geheimnis ändern, müssen Kanal und Bot neu verknüpft werden."],
        form: [["Client ID", "Client secret", "Save", "Cancel"], ["Client-ID", "Client-Geheimnis", "Speichern", "Abbrechen"]],
        running: ["Please wait…", "Bitte warten…"],
        invalid: ["Enter the client ID and the client secret, each with at most 256 characters. Nothing was sent.", "Geben Sie Client-ID und Client-Geheimnis ein, jeweils höchstens 256 Zeichen. Es wurde nichts gesendet."],
        checked: ["Twitch accepted the client ID and the client secret that you entered. At the time of the check they were stored on the server.",
                  "Twitch hat die eingegebene Client-ID und das eingegebene Client-Geheimnis angenommen. Zum Zeitpunkt der Prüfung waren sie auf dem Server gespeichert."],
        refused: ["The server refused the input. Nothing was saved.", "Der Server hat die Eingabe abgelehnt. Es wurde nichts gespeichert."],
        pair: ["Twitch did not confirm the client ID and the client secret. Check both and enter them again.", "Twitch hat Client-ID und Client-Geheimnis nicht bestätigt. Prüfen Sie beide und geben Sie sie erneut ein."],
        transport: ["The server got no usable connection to Twitch. Try again later.", "Der Server hat keine brauchbare Verbindung zu Twitch bekommen. Versuchen Sie es später erneut."],
        store: ["It is not certain whether the entry was stored. Check the state. If you are unsure, enter it again.", "Es ist nicht sicher, ob die Eingabe gespeichert wurde. Prüfen Sie den Stand. Geben Sie sie im Zweifel erneut ein."],
        again: ["For this you must have signed in less than five minutes ago. Have the ID and the secret ready, sign out in the menu, sign in again and open this page once more.", "Dafür muss Ihre Anmeldung weniger als fünf Minuten zurückliegen. Halten Sie ID und Geheimnis bereit, melden Sie sich im Menü ab und wieder an und öffnen Sie diese Seite erneut."],
        conflict: ["This entry was not saved. The server state may have changed. Check it and try again if needed.", "Diese Eingabe wurde nicht gespeichert. Der Serverstand kann sich geändert haben. Prüfen Sie ihn und wiederholen Sie die Eingabe bei Bedarf."],
        unsure: ["The server did not confirm the input. It is not certain yet whether it was accepted. If this message stays, enter it again.", "Der Server hat die Eingabe nicht bestätigt. Noch ist nicht sicher, ob sie angenommen wurde. Bleibt diese Meldung stehen, geben Sie sie erneut ein."],
        open: ["The state shown does not tell what became of your input. If you are unsure, enter it again.", "Der angezeigte Stand sagt nicht, was aus Ihrer Eingabe wurde. Geben Sie sie im Zweifel erneut ein."],
        unread: ["The server did not confirm the input, and its state cannot be read right now. The program checks again whenever it is connected.", "Der Server hat die Eingabe nicht bestätigt, und sein Stand ist gerade nicht lesbar. Das Programm fragt erneut nach, sobald es verbunden ist."]})
    readonly property var en: wordsIn(0)

    function wordsIn(language) {
        const said = {}
        for (const id in words)
            said[id] = words[id][language]
        return said
    }
    // The card below its heading: the state, the link, the messages, then what can be done with it.
    function card(say, state, messages = [], form = false, link = [say.unlinked]) {
        const said = messages.map(id => say[id])
        if (["missing", "403", "404", "503"].includes(state))
            return [say[state]].concat(said)
        const lines = [say[state]].concat(link, said)
        lines.push(say.callback, address, say.copy)
        if (state === "none" || form)
            lines.push(say.hint)
        if (form)
            return lines.concat(state === "ready" ? say.warning : [], say.form)
        return lines.concat(state === "none" ? say.enter : state === "ready" ? say.change : [])
    }

    function cleanup() {
        win = null
        orbit.close()
    }
    function enter(state, capabilities = served) {
        win = orbit.openLinks(capabilities)
        verify(!!win && win.visible)
        win.width = 940
        win.height = 600
        choose("en", false)
        win.requestActivate()
        tryVerify(() => win.active)
        now = state
        verify(orbit.signIn())
        settle()
        press("menuConnections")
        if (capabilities.includes("api.twitch-setup.v1"))
            shown("twitchPanel")
    }
    function settle() {
        wait(0)
        if (orbit.providersPending())
            orbit.answerProviders(true)
        if (orbit.elementsPending())
            orbit.elementsRead("none 1")
        if (now && orbit.twitchPending())
            verify(orbit.twitchRead(now))
        verify(waitForPolish(win))
    }
    // The next read is due within a second.
    function until(condition) { tryVerify(() => { settle(); return condition() }) }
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
    function hidden(...names) { return names.every(name => !findChild(win.contentItem, name)?.visible) }
    function focused() { return win.activeFocusItem?.objectName ?? "" }
    function press(name) {
        verify(shown(name).enabled, "disabled: " + name)
        shown(name).forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Space)
        settle()
    }
    function texts(root = shown("twitchPanel")) {
        return !root.visible ? [] : Array.from(root.children).reduce((found, child) => found.concat(texts(child)),
                                                                     root instanceof Text && root.text ? [root.text] : [])
    }
    function says(lines) { return texts().join("|") === ["Twitch"].concat(lines).join("|") }
    function type(text = secret) {
        press("twitchEnter")
        verify(focused() === "twitchId", "ready to type")
        shown("twitchId").text = clientId
        shown("twitchSecret").text = text
    }
    // Sends the pair; `answer` settles it, and the next reads say `then`.
    function send(answer, then) {
        type()
        now = ""
        press("twitchSave")
        verify(orbit.twitchAnswer(answer))
        now = then
        settle()
    }

    // Q1. Every state, the form and every message: exact words, legible, nothing cut off. Every
    // word in both languages; the other two pairs show the form and one message.
    function test_Q1_look_data() {
        return ["en-light", "en-dark", "de-light", "de-dark"].map(tag => ({tag, whole: ["en-light", "de-dark"].includes(tag)}))
    }
    function test_Q1_look(row) {
        const say = wordsIn(row.tag.startsWith("de") ? 1 : 0)
        const look = (name, lines) => {
            until(() => says(lines))
            for (const [width, height] of [[1300, 800], [940, 600]]) {
                win.width = width
                win.height = height
                settle()
                win.reveal(shown("twitchPanel"))
                settle()
                const seen = orbit.survey(shown("twitchPanel"))
                compare([seen.problems, texts().filter(text => !seen.drawn.includes(text))], ["", []], name + " at " + width)
                verify(orbit.capture(["twitch", name, width + "x" + height, row.tag].join("-")), "picture")
            }
        }
        enter("ready 7")
        choose(row.tag.slice(0, 2), row.tag.endsWith("dark"))
        until(() => says(card(say, "ready")))
        press("twitchEnter")
        look("warning", card(say, "ready", [], true))
        const parts = ["twitchId", "twitchSecret", "twitchSave", "twitchCancel"].map(shown)
        compare(parts.map(part => orbit.nameOf(part)), say.form)
        compare(parts.map(part => orbit.roleOf(part)), [Accessible.EditableText, Accessible.EditableText, Accessible.Button, Accessible.Button])
        compare(orbit.nameOf(shown("twitchCopy")), say.copy)
        press("twitchCancel")
        for (const [name, answer, then, ...messages] of [["again", "403 not_authorized 1", "ready 7", "refused", "again"],
                                                         ["open", "503", "ready 8", "open"],
                                                         ["unsure", "503", "ready 8", "unsure"],
                                                         ["conflict", "409", "ready 8", "conflict"],
                                                         ["checked", "accepted 9", "ready 9 application done", "checked"],
                                                         ["pair", "accepted 10", "ready 10 application client_mismatch", "refused", "pair"],
                                                         ["transport", "accepted 11", "ready 11 application transport", "refused", "transport"],
                                                         ["store", "accepted 12", "ready 12 application store_failed", "store"]].slice(0, row.whole ? 8 : 2)) {
            send(answer, then)
            look(name, card(say, "ready", messages))
        }
        if (!row.whole)
            return
        press("menuServer")
        press("menuConnections")
        for (const [state, answer, ...messages] of [["none", "none 12"], ["checking", "checking 13 application running", "running"], ["unreadable", "unreadable 13"],
                                                    ["unknown", "unknown 13"], ["missing", "missing"], ["403", "403"], ["503", "503"], ["404", "404"]]) {
            now = answer
            look(state, card(say, state, messages))
        }
        now = "none 13"
        until(() => says(card(say, "none")))
        press("twitchEnter")
        look("form", card(say, "none", [], true))
        press("twitchSave")
        look("invalid", card(say, "none", ["invalid"], true))
    }
    // The whole return address stands there however long it is. The login stands
    // in its own line alone, and an attempt's address nowhere.
    function test_Q1_longAddress() {
        const long = "https://timer.example/" + "a".repeat(300)
        enter("ready 7")
        now = ""
        tryVerify(() => orbit.twitchPending())
        verify(orbit.twitchReadLinked(long))
        settle()
        verify(says([en.ready, en.link_again, en.application_changed, en.login, "example_login", en.callback, long, en.copy, en.change]))
        const seen = orbit.survey(shown("twitchPanel"))
        compare([seen.problems, texts().filter(text => !seen.drawn.includes(text))], ["", []])
        compare(shown("twitchLoginValue").text, "example_login")
        compare([orbit.linkTraces("example_login"), orbit.linkTraces("id.twitch.tv")], [["twitchLoginValue"], []])
        press("twitchCopy")
        verify(orbit.copiedLine() === long)
        orbit.expireSession()
        settle()
        compare([orbit.linkTraces("example_login"), orbit.linkTraces("id.twitch.tv")], [[], []])
    }

    // Q2. By keyboard alone. The address is copied only by its button, and the focus comes back but
    // is taken from nobody.
    function test_Q2_copy() {
        orbit.setClipboard("before")
        enter("none 7")
        press("twitchEnter")
        press("twitchCancel")
        compare(orbit.copiedLine(), "before")
        press("twitchCopy")
        compare(orbit.copiedLine(), address)
        now = "missing"
        until(() => says(card(en, "missing")))
        verify(hidden("twitchCopy", "twitchEnter"))
        until(() => focused() === "menuConnections")
    }
    function test_Q2_keys() {
        enter("none 7")
        shown("twitchCopy").forceActiveFocus(Qt.TabFocusReason)
        keyClick(Qt.Key_Tab)
        compare(focused(), "twitchEnter")
        for (const back of ["escape", "cancel"]) {
            keyClick(Qt.Key_Space)
            settle()
            for (const name of ["twitchId", "twitchSecret", "twitchSave", "twitchCancel"]) {
                compare(focused(), name)
                verify(orbit.inView(shown(name)), "out of view: " + name)
                if (name !== "twitchCancel")
                    keyClick(Qt.Key_Tab)
            }
            keyClick(back === "escape" ? Qt.Key_Escape : Qt.Key_Space)
            settle()
            tryVerify(() => focused() === "twitchEnter")
        }
        compare(orbit.twitchSent("", ""), [])
        press("twitchEnter")
        keyClick(Qt.Key_I)
        keyClick(Qt.Key_Return)
        compare([focused(), orbit.twitchSent("i", "")], ["twitchSecret", []])
        keyClick(Qt.Key_X)
        now = ""
        keyClick(Qt.Key_Return)
        settle()
        compare(orbit.twitchSent("i", "x"), ["7"])
        verify(says(card(en, "none", ["running"])) && !shown("twitchEnter").enabled)
        for (const key of [Qt.Key_Return, Qt.Key_Space])
            keyClick(key)
        mouseClick(shown("twitchEnter"))
        verify(orbit.twitchAnswer("accepted 8"))
        now = "checking 8 application running"
        until(() => says(card(en, "checking", ["running"])))
        now = "ready 8 application done"
        until(() => focused() === "twitchEnter")
        verify(says(card(en, "ready", ["checked"])) && orbit.inView(shown("twitchEnter")))
        type()
        now = ""
        press("twitchSave")
        shown("languageChoice").forceActiveFocus(Qt.TabFocusReason)
        verify(orbit.twitchAnswer("accepted 9"))
        now = "ready 9 application done"
        settle()
        verify(says(card(en, "ready", ["checked"])))
        wait(50)
        compare([focused(), orbit.twitchSent(clientId, secret)], ["languageChoice", ["malformed", "8"]])
    }
    // Escape closes the form from Copy too, which keeps the focus.
    function test_Q2_escapeFromCopy() {
        enter("none 7")
        type()
        keyClick(Qt.Key_Tab, Qt.ShiftModifier)
        compare(focused(), "twitchCopy")
        keyClick(Qt.Key_Escape)
        settle()
        compare([hidden("twitchId", "twitchSecret"), orbit.linkTraces(clientId), orbit.linkTraces(secret), focused()], [true, [], [], "twitchCopy"])
        compare(orbit.twitchSent(clientId, secret), [])
    }
    // From the own command to the read after it the address stays, however old, but is not copied.
    function test_Q2_copyRunning_data() { return [{tag: "command"}, {tag: "read"}] }
    function test_Q2_copyRunning(row) {
        orbit.setClipboard("before")
        enter("none 7")
        type()
        now = ""
        press("twitchSave")
        if (row.tag === "read")
            verify(orbit.twitchAnswer("accepted 8"))
        for (const age of [0, 3100]) {
            wait(age)
            settle()
            verify(says(card(en, "none", ["running"])))
            const copy = shown("twitchCopy")
            win.reveal(copy)
            mouseClick(copy)
            copy.clicked()
            compare([copy.enabled, orbit.copiedLine()], [false, "before"])
        }
        if (row.tag === "command")
            verify(orbit.twitchAnswer("accepted 8"))
        now = "ready 8 application done"
        until(() => shown("twitchCopy").enabled)
        press("twitchCopy")
        compare(orbit.copiedLine(), address)
    }
    // Without an own command it goes with the facts. A command of somebody else does not stop it.
    function test_Q2_copyExpired() {
        enter("ready 7 start running")
        press("twitchCopy")
        compare([orbit.copiedLine(), shown("twitchEnter").enabled], [address, false])
        now = ""
        tryVerify(() => hidden("twitchCopy"))
        verify(says(card(en, "503")))
        orbit.setClipboard("before")
        now = "none 8"
        until(() => !hidden("twitchCopy"))
        press("twitchCopy")
        compare(orbit.copiedLine(), address)
    }

    // Q3. Whatever closes the form leaves no trace of the pair, and it opens empty.
    function test_Q3_wiped_data() {
        return ["save", "unusable", "cancel", "escape", "page", "loss", "session", "moved"].map(tag => ({tag}))
    }
    function test_Q3_wiped(row) {
        const traces = () => orbit.linkTraces(clientId).concat(orbit.linkTraces(secret))
        enter("none 7")
        type(row.tag === "unusable" ? secret.repeat(5) : secret)
        compare([orbit.linkTraces(clientId).includes("twitchId"), orbit.linkTraces(secret).includes("twitchSecret")], [true, true])
        verify(shown("twitchSecret").displayText !== shown("twitchSecret").text && hidden("codeToggle"), "covered")
        const acts = {save: () => press("twitchSave"), unusable: () => press("twitchSave"), cancel: () => press("twitchCancel"),
                      escape: () => keyClick(Qt.Key_Escape), page: () => press("menuServer"), loss: () => orbit.loseServer(),
                      session: () => orbit.expireSession(), moved: () => { now = "none 8"; until(() => hidden("twitchId")) }}
        now = ""
        acts[row.tag]()
        compare(traces(), [])
        settle()
        compare(hidden("twitchId", "twitchSecret"), row.tag !== "unusable")
        compare(orbit.twitchSent(clientId, secret), row.tag === "save" ? ["7"] : [])
        if (["cancel", "escape", "moved"].includes(row.tag))
            press("twitchEnter")
        for (const name of ["twitchId", "twitchSecret"]) {
            findChild(win.contentItem, name).forceActiveFocus()
            keyClick(Qt.Key_Z, Qt.ControlModifier)
        }
        compare(traces(), [])
    }
    function test_Q3_teardown() {
        enter("none 7")
        type()
        win = null
        compare(orbit.closeFilled(["twitchId", "twitchSecret"]), [])
    }

    // Q4. Each card needs only its own capability, and the guide to the console stays as it is.
    function test_Q4_offer_data() {
        return [{tag: "neither"}, {tag: "Twitch", twitch: true}, {tag: "StreamElements", elements: true}, {tag: "both", twitch: true, elements: true}]
    }
    function test_Q4_offer(row) {
        enter("none 7", served.slice(0, 2).concat(row.twitch ? served[2] : [], row.elements ? "api.streamelements-setup.v1" : []))
        compare([hidden("twitchPanel"), hidden("elementsPanel")], [!row.twitch, !row.elements])
        compare(texts(shown("providerPanel")).includes("Linking Twitch is unavailable here. Use the server console."), !!row.elements)
        compare(texts(shown("providerPanel")).includes("Linking Twitch and entering a StreamElements token are unavailable here. Use the server console."), !row.elements)
    }
    // The page is left before the read after the answer; the next visit shows the outcome, and the
    // one after it no longer.
    function test_Q4_outcome_data() {
        return [{tag: "again", answer: "403 not_authorized 1", then: "ready 7", messages: ["refused", "again"]},
                {tag: "refused", answer: "403", then: "ready 7", messages: ["refused"]},
                {tag: "conflict", answer: "409", then: "ready 9", messages: ["conflict"]},
                {tag: "checked", answer: "accepted 8", then: "ready 8 application done", messages: ["checked"]},
                {tag: "pair", answer: "accepted 8", then: "ready 8 application provider_unclassified", messages: ["refused", "pair"]},
                {tag: "unsure", answer: "503", then: "ready 7", messages: ["unsure"], stays: true},
                {tag: "open", answer: "lost", then: "ready 8 application done", messages: ["open"], stays: true}]
    }
    function test_Q4_outcome(row) {
        enter("ready 7")
        type()
        now = ""
        press("twitchSave")
        verify(orbit.twitchAnswer(row.answer))
        press("menuServer")
        now = row.then
        until(() => !orbit.twitchPending())
        press("menuConnections")
        until(() => says(card(en, "ready", row.messages)))
        press("menuServer")
        press("menuConnections")
        verify(says(card(en, "ready", row.stays ? row.messages : [])))
        compare(orbit.twitchSent(clientId, secret), ["7"])
    }
    // Without a connection nobody asks, and the card does not promise it.
    function test_Q4_offline() {
        enter("none 7")
        type()
        now = ""
        press("twitchSave")
        orbit.loseServer()
        settle()
        verify(says(card(en, "503", ["unread"])))
        verify(hidden("twitchCopy", "twitchEnter", "twitchId"))
        compare(orbit.twitchSent(clientId, secret), ["7"])
    }

    // Q5 (#1707). Answers one read with this link; then the whole card is exactly this.
    function linked(say, link, lines) {
        now = ""
        tryVerify(() => orbit.twitchPending())
        now = "ready 7 with " + link
        settle()
        compare(texts().join("|"), ["Twitch"].concat(card(say, "ready", [], false, lines)).join("|"))
    }
    // A login is shown as it is, never as markup, and wraps.
    function test_Q5_states_data() { return [{tag: "en-light"}, {tag: "de-dark"}] }
    function test_Q5_states(row) {
        const say = wordsIn(row.tag === "de-dark" ? 1 : 0), markup = "<b>example</b>&amp;<br>".repeat(8)
        enter("ready 7")
        choose(row.tag.slice(0, 2), row.tag === "de-dark")
        for (const [name, link, ...lines] of [["unlinked", "none - -", say.unlinked],
                                              ["linked", "linked - " + markup, say.linked, say.login, markup],
                                              ["again", "link_again application_changed example_login", say.link_again, say.application_changed, say.login, "example_login"],
                                              ["unverified", "unverified rejected -", say.unverified, say.rejected],
                                              ["uncertain", "uncertain refresh_uncertain example_login", say.uncertain, say.refresh_uncertain, say.login, "example_login"]]) {
            linked(say, link, lines)
            win.reveal(shown("twitchPanel"))
            settle()
            const seen = orbit.survey(shown("twitchPanel"))
            compare([seen.problems, texts().filter(text => !seen.drawn.includes(text))], ["", []], name)
            verify(orbit.capture(["twitch-link", name, "940x600", row.tag].join("-")), "picture")
            if (link.endsWith(markup))
                verify(shown("twitchLoginValue").lineCount > 1, "wraps")
        }
    }
    function test_Q5_update() {
        const old = () => linked(en, "link_again application_changed example_login", [en.link_again, en.application_changed, en.login, "example_login"])
        enter("ready 7")
        old()
        compare(orbit.linkTraces("example_login"), ["twitchLoginValue"])
        linked(en, "linked - -", [en.linked])
        compare(orbit.linkTraces("example_login"), [])
        old()
        now = ""
        orbit.loseServer()
        settle()
        verify(says(card(en, "503")))
        compare(orbit.linkTraces("example_login"), [])
    }
}
