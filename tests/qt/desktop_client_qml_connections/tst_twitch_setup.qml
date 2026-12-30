// SPDX-License-Identifier: GPL-3.0-or-later
// #1698: the card for the Twitch application in the shipped window. Cases Q1-Q4 are the examples of
// the pull request, Q5 is the link (#1707), Q6-Q10 are linking (#1702) and Q11 is what both cards say
// together (#1712). Every server answer is scripted, every ID, secret and address made up. No browser
// is opened.
import QtQuick
import QtTest
import Subathon.Desktop

TestCase {
    name: "TwitchSetup"
    when: windowShown

    property var win
    // What the next reads answer: a state, a status or nothing.
    property string now: ""
    // What the next reads of both services answer, as serviceReply takes it; the known example if empty.
    property var services: []
    readonly property string clientId: "i".repeat(32)
    readonly property string secret: "x".repeat(64)
    readonly property string address: "https://timer.example/twitch"
    readonly property string attempt: "https://id.twitch.tv/oauth2/authorize?client_id=example&state=example"
    readonly property string pasted: "https://timer.example/twitch?code=example&state=example"
    readonly property var served: ["api.login.v1", "api.provider-status.v1", "api.twitch-setup.v1"]
    // English and German.
    readonly property var words: ({
        missing: ["The server has no return address for Twitch. Before the first Start, enter it in the server file. After that, leave the file unchanged and ask the administrator.", "Der Server hat keine Rücksprungadresse für Twitch. Tragen Sie sie vor dem ersten Start in die Serverdatei ein. Danach lassen Sie die Datei unverändert und fragen den Administrator."],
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
        question: [["For this your last sign-in must be less than five minutes old. Enter your password. You stay signed in.", "Password", "Continue", "Cancel"],
                   ["Dafür muss Ihre Anmeldung weniger als fünf Minuten zurückliegen. Geben Sie Ihr Passwort ein. Sie bleiben angemeldet.", "Passwort", "Weiter", "Abbrechen"]],
        conflict: ["This entry was not saved. The server state may have changed. Check it and try again if needed.", "Diese Eingabe wurde nicht gespeichert. Der Serverstand kann sich geändert haben. Prüfen Sie ihn und wiederholen Sie die Eingabe bei Bedarf."],
        unsure: ["The server did not confirm the input. It is not certain yet whether it was accepted. If this message stays, enter it again.", "Der Server hat die Eingabe nicht bestätigt. Noch ist nicht sicher, ob sie angenommen wurde. Bleibt diese Meldung stehen, geben Sie sie erneut ein."],
        open: ["The state shown does not tell what became of your input. If you are unsure, enter it again.", "Der angezeigte Stand sagt nicht, was aus Ihrer Eingabe wurde. Geben Sie sie im Zweifel erneut ein."],
        unread: ["The server did not confirm the input, and its state cannot be read right now. The program checks again whenever it is connected.", "Der Server hat die Eingabe nicht bestätigt, und sein Stand ist gerade nicht lesbar. Das Programm fragt erneut nach, sobald es verbunden ist."],
        cancel: ["Cancel", "Abbrechen"],
        waiting: ["Waiting for completion. If you sign out, start linking again.", "Die Verknüpfung steht noch aus. Nach einer Abmeldung müssen Sie erneut beginnen."],
        expired: ["The link attempt expired.", "Der Verknüpfungsversuch ist abgelaufen."],
        other: ["This attempt is unavailable in this session. Start linking again.", "Dieser Versuch ist in dieser Sitzung nicht verfügbar. Beginnen Sie die Verknüpfung erneut."],
        start: ["Link Twitch", "Twitch verknüpfen"],
        restart: ["Start again", "Erneut beginnen"],
        earlier: ["A new attempt invalidates the previous address.", "Bei einem neuen Versuch wird die vorige Adresse ungültig."],
        browser: ["Open in browser", "Im Browser öffnen"],
        browser_failed: ["Could not open the browser. You can copy the address.", "Der Browser ließ sich nicht öffnen. Sie können die Adresse kopieren."],
        help: ["Check the channel and application at Twitch. Then paste here the full address that the browser shows, even if the page fails to load. Keep both addresses private. If the subathon is already running, StreamElements can reconnect once after the link. A tip sent in that moment may not count.", "Prüfen Sie Kanal und Anwendung bei Twitch. Fügen Sie dann hier die ganze Adresse ein, die der Browser zeigt, auch wenn die Seite nicht lädt. Halten Sie beide Adressen geheim. Läuft der Subathon schon, kann sich StreamElements nach der Verknüpfung einmal neu verbinden. Ein Tip in diesem Moment zählt möglicherweise nicht."],
        copy_note: ["A copied link may remain in clipboard history.", "Ein kopierter Link kann im Verlauf der Zwischenablage bleiben."],
        paste_action: ["Enter the address from the browser", "Adresse aus dem Browser eingeben"],
        paste: ["Address that the browser shows after you approve", "Adresse, die der Browser nach der Zustimmung zeigt"],
        finish: ["Finish linking", "Verknüpfung abschließen"],
        invalid_address: ["Paste the full address including ? (up to 2,048 bytes). Only the server console can finish the link with a longer one. Nothing was sent.", "Fügen Sie die ganze Adresse mit ? ein (bis 2.048 Byte). Mit einer längeren lässt sich die Verknüpfung nur in der Serverkonsole abschließen. Es wurde nichts gesendet."],
        account: ["The account differed from the linked account.", "Das Konto wich vom verknüpften Konto ab."],
        replace: ["Start again and allow the account you approve at Twitch to replace the linked broadcaster account?", "Erneut beginnen und das verknüpfte Kanalkonto durch das Konto ersetzen lassen, dem Sie bei Twitch zustimmen?"],
        confirm: ["Allow replacement and start again", "Ersetzen erlauben und erneut beginnen"],
        link_refused: ["The server refused this request.", "Der Server hat diese Anfrage abgelehnt."],
        link_open: ["The current state does not show how your request ended.", "Der aktuelle Stand zeigt nicht, wie Ihre Anfrage ausging."],
        link_unsure: ["The server did not confirm this request. Its outcome is still unclear.", "Der Server hat diese Anfrage nicht bestätigt. Ihr Ergebnis ist noch unklar."],
        provider: ["The result from Twitch could not be verified.", "Das Ergebnis von Twitch ließ sich nicht prüfen."]})
    readonly property var en: wordsIn(0)

    function wordsIn(language) {
        const said = {}
        for (const id in words)
            said[id] = words[id][language]
        return said
    }
    // The card below its heading: the state, the link, the messages, then what can be done with it.
    // `block` is how linking stands; with an `editor` in it the application cannot be changed.
    function card(say, state, messages = [], form = false, link = [say.unlinked], block = [say.start], editor = false) {
        const said = messages.map(id => say[id])
        if (["missing", "403", "404", "503"].includes(state))
            return [say[state]].concat(said)
        const lines = [say[state]].concat(link, said)
        lines.push(say.callback, address, say.copy)
        if (state === "none" || form)
            lines.push(say.hint)
        if (form)
            return lines.concat(state === "ready" ? say.warning : [], say.form)
        return lines.concat(state === "none" ? say.enter : state === "ready" && !editor ? say.change : [], state === "ready" ? block : [])
    }
    // #1723: the question for the password stands in the place of the form and of linking.
    function asks(say, messages) { return card(say, "ready", messages, false, undefined, say.question, true) }
    // An own waiting attempt: its lines, then the way on from it.
    function waits(say, rest = [say.paste_action, say.earlier, say.restart], failed = []) {
        return [say.waiting, say.help, say.copy_note].concat(failed, say.browser, say.copy, rest)
    }

    function cleanup() {
        win = null
        services = []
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
            verify(services.length ? orbit.serviceReply(...services) : orbit.answerProviders(true))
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

    function fill(text = pasted) {
        press("twitchPaste")
        verify(focused() === "twitchAddress", "ready to type")
        shown("twitchAddress").text = text
    }
    // Presses a command of the link; `answer` settles it, and the next reads say `then`.
    function command(button, answer, then) {
        now = ""
        press(button)
        verify(orbit.twitchAnswer(answer), "not sent")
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
        for (const [name, answer, then, ...messages] of [["again", "403 not_authorized 1", "ready 7", "refused"],
                                                         ["open", "503", "ready 8", "open"],
                                                         ["unsure", "503", "ready 8", "unsure"],
                                                         ["conflict", "409", "ready 8", "conflict"],
                                                         ["checked", "accepted 9", "ready 9 application done", "checked"],
                                                         ["pair", "accepted 10", "ready 10 application client_mismatch", "refused", "pair"],
                                                         ["transport", "accepted 11", "ready 11 application transport", "refused", "transport"],
                                                         ["store", "accepted 12", "ready 12 application store_failed", "store"]].slice(0, row.whole ? 8 : 2)) {
            send(answer, then)
            if (name !== "again") {
                look(name, card(say, "ready", messages))
                continue
            }
            look(name, asks(say, messages))
            shown("twitchPassword").text = "q".repeat(24)
            press("twitchPasswordContinue")
            until(() => focused() === "twitchId")
            press("twitchCancel")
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
    // in its own line alone, and an attempt's address nowhere. The card is taller than the window:
    // the first look is at its top, the second at its bottom.
    function test_Q1_longAddress() {
        const long = "https://timer.example/" + "a".repeat(300)
        enter("ready 7")
        now = ""
        tryVerify(() => orbit.twitchPending())
        verify(orbit.twitchReadLinked(long))
        settle()
        compare(texts().filter(text => text.startsWith("Check the channel")), [en.help])
        verify(says([en.ready, en.link_again, en.application_changed, en.login, "example_login", en.callback, long, en.copy, en.change].concat(waits(en))))
        const seen = orbit.survey(shown("twitchPanel"))
        compare([seen.problems, texts().slice(0, 10).filter(text => !seen.drawn.includes(text))], ["", []])
        win.reveal(shown("twitchStart"))
        settle()
        const below = orbit.survey(shown("twitchPanel"))
        compare([below.problems, waits(en).filter(text => !below.drawn.includes(text))], ["", []])
        verify(["twitchAttemptCopy", "twitchStart"].every(name => orbit.inView(shown(name))), "in view")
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
        now = ""
        tryVerify(() => orbit.twitchPending())
        now = "missing"
        settle()
        compare(texts(), ["Twitch", en.missing])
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
        // Neither service, Twitch alone, StreamElements alone. Only Twitch has another way.
        const notes = {
            en: ["Linking Twitch is unavailable here. Use the server console for it. StreamElements is optional. This server does not offer its setup here.",
                 "Linking Twitch is unavailable here. Use the server console.",
                 "StreamElements is optional. This server does not offer its setup here."],
            de: ["Hier können Sie Twitch nicht verknüpfen. Verwenden Sie dafür die Serverkonsole. StreamElements ist optional. Dieser Server bietet die Einrichtung hier nicht an.",
                 "Hier können Sie Twitch nicht verknüpfen. Verwenden Sie die Serverkonsole.",
                 "StreamElements ist optional. Dieser Server bietet die Einrichtung hier nicht an."]}
        for (const language in notes) {
            choose(language, false)
            const said = texts(shown("providerPanel"))
            compare(notes[language].map(note => said.includes(note)),
                    [!row.twitch && !row.elements, !row.twitch && !!row.elements, !!row.twitch && !row.elements])
            win.reveal(shown("providerPanel"))
            settle()
            verify(orbit.capture(["twitch-note", row.tag.toLowerCase(), language].join("-")), "picture")
        }
    }
    // The page is left before the read after the answer; the next visit shows the outcome, and the
    // one after it no longer.
    function test_Q4_outcome_data() {
        return [{tag: "again", answer: "403 not_authorized 1", then: "ready 7", messages: ["refused"], asks: true},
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
        until(() => says(row.asks ? asks(en, row.messages) : card(en, "ready", row.messages)))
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

    // Q6 (#1702). Every way that linking stands: exact words, legible, nothing cut off. The card is
    // looked at from its top and from its bottom, and every text is whole in one of the two.
    function labels(root = shown("twitchPanel")) {
        return !root.visible ? [] : Array.from(root.children).reduce((found, child) => found.concat(labels(child)),
                                                                     root instanceof Text && root.text ? [root] : [])
    }
    function test_Q6_look_data() { return [{tag: "en-light"}, {tag: "de-dark"}] }
    function test_Q6_look(row) {
        const say = wordsIn(row.tag === "de-dark" ? 1 : 0)
        const look = (name, lines) => {
            until(() => says(lines))
            const last = ["twitchStart", "twitchAddressCancel", "twitchReplaceCancel"].find(button => !hidden(button))
            let missing = labels()
            for (const [place, part] of [["top", "twitchPanel"], ["bottom", last]]) {
                win.reveal(shown(part))
                settle()
                const seen = orbit.survey(shown("twitchPanel"))
                compare(seen.problems, "", name + " " + place)
                missing = missing.filter(label => !seen.drawn.includes(label.text) || !orbit.inView(label))
                verify(orbit.capture(["twitch-linking", name, place, row.tag].join("-")), "picture")
            }
            compare(missing.map(label => label.text), [], name)
        }
        const linking = (block, messages = [], editor = false, link = [say.unlinked]) => card(say, "ready", messages, false, link, block, editor)
        const controls = (names, spoken) => {
            compare(names.map(name => orbit.nameOf(shown(name))), spoken)
            compare(names.map(name => orbit.roleOf(shown(name))), names.map(name => name === "twitchAddress" ? Accessible.EditableText : Accessible.Button))
        }
        enter("ready 7")
        choose(row.tag.slice(0, 2), row.tag === "de-dark")
        look("start", linking([say.start]))
        now = "ready 7 try other"
        look("other", linking([say.other, say.earlier, say.restart]))
        now = "ready 7 try expired"
        look("expired", linking([say.expired, say.start]))
        now = "ready 7 try own"
        look("waiting", linking(waits(say)))
        controls(["twitchAttemptOpen", "twitchAttemptCopy", "twitchPaste", "twitchStart"], [say.browser, say.copy, say.paste_action, say.restart])
        compare(orbit.describe(shown("twitchAttemptCopy")), say.copy_note)
        win.width = 1300
        win.height = 800
        settle()
        win.reveal(shown("twitchPanel"))
        settle()
        verify(orbit.capture("twitch-linking-waiting-1300x800-" + row.tag), "picture")
        win.width = 940
        win.height = 600
        press("twitchPaste")
        look("paste", linking(waits(say, [say.paste, say.finish, say.cancel]), [], true))
        controls(["twitchAddress", "twitchFinish", "twitchAddressCancel"], [say.paste, say.finish, say.cancel])
        press("twitchFinish")
        look("unusable", linking(waits(say, [say.paste, say.finish, say.cancel]), ["invalid_address"], true))
        press("twitchAddressCancel")
        orbit.breakBrowser()
        press("twitchAttemptOpen")
        look("failed", linking(waits(say, undefined, [say.browser_failed])))
        fill()
        command("twitchFinish", "accepted 8", "ready 8 complete account_changed with linked - example_login")
        look("question", linking([say.replace, say.login, "example_login", say.confirm, say.cancel], ["link_refused", "account"], true, [say.linked, say.login, "example_login"]))
        controls(["twitchReplace", "twitchReplaceCancel"], [say.confirm, say.cancel])
        press("twitchReplaceCancel")
        command("twitchStart", "accepted 9", "ready 9 start provider_unclassified")
        look("refused", linking([say.start], ["link_refused", "provider"]))
        command("twitchStart", "503", "ready 10")
        look("open", linking([say.start], ["link_open"]))
        command("twitchStart", "503", "ready 10")
        look("unsure", linking([say.start], ["link_unsure"]))
    }

    // Q7. The whole way by keyboard. Each command is sent once, the focus comes back to the button
    // that opened the form or started, and it is taken from nobody.
    function test_Q7_flow() {
        const tab = names => names.forEach(name => {
            keyClick(Qt.Key_Tab)
            compare(focused(), name)
            verify(orbit.inView(shown(name)), "out of view: " + name)
        })
        enter("ready 7")
        shown("twitchCopy").forceActiveFocus(Qt.TabFocusReason)
        tab(["twitchEnter", "twitchStart"])
        now = ""
        for (const key of [Qt.Key_Space, Qt.Key_Space, Qt.Key_Return])
            keyClick(key)
        verify(orbit.twitchAnswer("accepted 8"), "not sent")
        now = "ready 8 start done try own"
        until(() => focused() === "twitchStart")
        verify(says(card(en, "ready", [], false, undefined, waits(en))))
        shown("twitchCopy").forceActiveFocus(Qt.TabFocusReason)
        tab(["twitchEnter", "twitchAttemptOpen"])
        keyClick(Qt.Key_Space)
        compare(orbit.twitchOpened(), 1)
        tab(["twitchAttemptCopy", "twitchPaste", "twitchStart"])
        orbit.setClipboard(pasted)
        for (const end of ["escape", "refused", "done"]) {
            shown("twitchPaste").forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Space)
            settle()
            compare(focused(), "twitchAddress")
            keyClick(Qt.Key_V, Qt.ControlModifier)
            verify(shown("twitchAddress").text === pasted, "pasted")
            tab(["twitchFinish", "twitchAddressCancel"])
            if (end === "escape") {
                keyClick(Qt.Key_Escape)
                tryVerify(() => focused() === "twitchPaste")
                continue
            }
            shown("twitchAddress").forceActiveFocus(Qt.TabFocusReason)
            now = ""
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Return)
            settle()
            if (end === "done")
                shown("languageChoice").forceActiveFocus(Qt.TabFocusReason)
            verify(orbit.twitchAnswer(end === "done" ? "accepted 10" : "accepted 9"), "not sent")
            now = end === "done" ? "ready 10 complete done with linked - example_login" : "ready 9 complete unknown_state try own"
            until(() => end === "done" ? says(card(en, "ready", [], false, [en.linked, en.login, "example_login"])) : focused() === "twitchPaste")
        }
        wait(50)
        compare(focused(), "languageChoice")
        compare(orbit.twitchLinks(), ["start 7", "finish 8", "finish 9"])
        verify(orbit.capture("twitch-linking-linked"), "picture")
    }

    // Q8. Twitch's address is opened and copied only by a press, and never while an own command runs.
    function test_Q8_use_data() { return [{tag: "opens", fails: false}, {tag: "fails", fails: true}] }
    function test_Q8_use(row) {
        orbit.setClipboard("before")
        enter("ready 7 try own")
        if (row.fails)
            orbit.breakBrowser()
        const open = shown("twitchAttemptOpen"), copy = shown("twitchAttemptCopy")
        const used = () => [orbit.twitchOpened(), orbit.copiedLine() === attempt, orbit.copiedLine() === "before"]
        const dead = () => {
            for (const button of [open, copy]) {
                win.reveal(button)
                mouseClick(button)
                button.clicked()
            }
            return !open.enabled && !copy.enabled
        }
        compare(used(), [0, false, true])
        press("twitchAttemptOpen")
        compare(used(), [1, false, true])
        compare(texts().includes(en.browser_failed), row.fails)
        press("twitchAttemptCopy")
        compare(used(), [1, true, false])
        orbit.setClipboard("before")
        now = ""
        press("twitchStart")
        verify(dead(), "off with the command")
        verify(orbit.twitchAnswer("accepted 8"))
        verify(dead(), "off with the read after it")
        compare(used(), [1, false, true])
        now = "ready 8 start done try own"
        until(() => open.enabled && copy.enabled)
        press("twitchAttemptCopy")
        press("twitchAttemptOpen")
        compare(used(), [2, true, false])
        orbit.setClipboard("before")
        now = ""
        tryVerify(() => hidden("twitchAttemptOpen", "twitchAttemptCopy"))
        open.clicked()
        copy.clicked()
        compare(used(), [2, false, true])
    }

    // Q9. Only the button that says so lets another account replace the linked one.
    function test_Q9_question_data() { return [{tag: "with a login", login: "example_login"}, {tag: "without", login: ""}] }
    function test_Q9_question(row) {
        const login = row.login ? [en.login, row.login] : []
        enter("ready 7 try own")
        for (const [revision, key] of [[7, Qt.Key_Space], [8, Qt.Key_Escape], [9, 0]]) {
            now = "ready " + revision + " try own"
            until(() => !hidden("twitchPaste") && shown("twitchPaste").enabled)
            fill()
            command("twitchFinish", "accepted " + (revision + 1), "ready " + (revision + 1) + " complete account_changed with linked - " + (row.login || "-"))
            until(() => focused() === "twitchReplaceCancel")
            verify(says(card(en, "ready", ["link_refused", "account"], false, [en.linked].concat(login), [en.replace].concat(login, en.confirm, en.cancel), true)))
            if (!key)
                break
            keyClick(key)
            settle()
            verify(hidden("twitchReplace", "twitchReplaceCancel"))
            tryVerify(() => focused() === "twitchStart")
        }
        compare(orbit.twitchLinks(), ["finish 7", "finish 8", "finish 9"])
        keyClick(Qt.Key_Tab, Qt.ShiftModifier)
        compare(focused(), "twitchReplace")
        now = ""
        keyClick(Qt.Key_Space)
        keyClick(Qt.Key_Space)
        compare(orbit.twitchLinks(), ["finish 7", "finish 8", "finish 9", "replace 10"])
    }

    // Q10. Whatever closes the form leaves no trace of the pasted address, and Twitch's stands nowhere.
    function test_Q10_wiped_data() {
        return ["finish", "unusable", "cancel", "escape", "page", "loss", "session", "moved"].map(tag => ({tag}))
    }
    function test_Q10_wiped(row) {
        const traces = () => orbit.linkTraces("code=example").concat(orbit.linkTraces("id.twitch.tv"))
        enter("ready 7 try own")
        fill(row.tag === "unusable" ? pasted.repeat(50) : pasted)
        const field = shown("twitchAddress")
        verify(orbit.linkTraces("code=example").includes("twitchAddress") && orbit.linkTraces("id.twitch.tv").length === 0)
        verify(field.displayText !== field.text && hidden("codeToggle"), "covered")
        const acts = {finish: () => press("twitchFinish"), unusable: () => press("twitchFinish"), cancel: () => press("twitchAddressCancel"),
                      escape: () => keyClick(Qt.Key_Escape), page: () => press("menuServer"), loss: () => orbit.loseServer(),
                      session: () => orbit.expireSession(), moved: () => { now = "ready 8 try own"; until(() => hidden("twitchAddress")) }}
        now = ""
        acts[row.tag]()
        compare(traces(), [])
        settle()
        compare(hidden("twitchAddress"), row.tag !== "unusable")
        compare(orbit.twitchLinks(), row.tag === "finish" ? ["finish 7"] : [])
        if (["cancel", "escape", "moved"].includes(row.tag))
            press("twitchPaste")
        field.forceActiveFocus()
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        compare(traces(), [])
    }
    function test_Q10_teardown() {
        enter("ready 7 try own")
        fill()
        win = null
        compare(orbit.closeFilled(["twitchAddress"]), [])
    }

    // Q11 (#1712). The two cards of one page never contradict each other: the upper one speaks of the
    // stored application, the lower one of the return address, whether it comes from the server file or
    // from the server itself. a: no application yet; b: one with a linked channel; c: no return address;
    // d: no answer about the application; e: not the owner.
    function test_Q11_cards_data() {
        const rows = [
            {tag: "a", state: "none", answer: "none 7", services: ["setup_required", "setup_required"],
             twitch: [["Yes", "No", "Setup required"], ["Ja", "Nein", "Einrichtung erforderlich"]], elements: [["Yes", "No"], ["Ja", "Nein"]]},
            {tag: "b", state: "ready", answer: "ready 7 with linked - example_login", services: ["connected", "setup_required"],
             twitch: [["Yes", "Yes", "Connected"], ["Ja", "Ja", "Verbunden"]], elements: [["Yes", "No"], ["Ja", "Nein"]]},
            {tag: "c", state: "missing", answer: "missing", services: ["unknown"],
             twitch: [["No", "Unknown", "Unknown"], ["Nein", "Unbekannt", "Unbekannt"]], elements: [["No", "Unknown"], ["Nein", "Unbekannt"]]},
            {tag: "d", state: "503", answer: "503 unavailable", services: ["address"],
             twitch: [["Yes", "Unknown", "Unknown"], ["Ja", "Unbekannt", "Unbekannt"]], elements: [["No", "Unknown"], ["Nein", "Unbekannt"]]},
            {tag: "e", state: "403", answer: "403 not_authorized", services: ["403"]}]
        return rows.reduce((all, row) => all.concat([0, 1].map(language => Object.assign({}, row, {tag: row.tag + ["-en-light", "-de-dark"][language], language}))), [])
    }
    function test_Q11_cards(row) {
        const say = wordsIn(row.language), pick = pair => pair[row.language]
        // One part of the page as a person reads it: every line of it drawn, legible and whole.
        const look = (part, root, lines) => {
            win.reveal(root)
            settle()
            const seen = orbit.survey(root)
            compare([seen.problems, lines.filter(line => !seen.drawn.includes(line))], ["", []], part)
            verify(orbit.captureCards(row.tag + "-" + part), "picture")
        }
        services = row.services
        enter(row.answer)
        choose(["en", "de"][row.language], row.language === 1)
        const link = row.state === "ready" ? [say.linked, say.login, "example_login"] : undefined
        until(() => says(card(say, row.state, [], false, link)))
        const upper = texts(), panel = shown("providerPanel"), lower = texts(panel)
        compare(upper, ["Twitch"].concat(card(say, row.state, [], false, link)))
        if (!row.twitch) {
            compare(lower, [pick(["Only the signed-in owner can view provider status.", "Nur der angemeldete Inhaber kann den Anbieterstatus sehen."])])
            verify(hidden("connectionSummary") && !panel.guide, "no facts and no steps")
        } else {
            const [address, linked, health] = pick(row.twitch), [entered, stored] = pick(row.elements)
            compare(lower.slice(0, 7), ["Twitch", pick(["Return address set", "Rücksprungadresse vorhanden"]), address,
                                        pick(["Broadcaster linked", "Kanal verknüpft"]), linked, pick(["Connection", "Verbindung"]), health])
            const from = lower.indexOf("StreamElements"), old = pick(["Configured", "Konfiguriert"])
            verify(from > 0 && !lower.slice(0, from).includes(old), "Twitch says it otherwise")
            compare(lower.slice(from, from + 5), ["StreamElements", old, entered, pick(["Token stored", "Token gespeichert"]), stored])
        }
        look("upper", shown("twitchPanel"), upper)
        look("lower", panel, lower.slice(0, 7))
        if (row.state !== "none")
            return
        // The two steps of the guide that name the lower card's line.
        const leads = root => root.lead ? [root] : Array.from(root.children).reduce((found, child) => found.concat(leads(child)), [])
        for (const step of [1, 10]) {
            const entry = leads(panel.guide).find(entry => entry.lead.text.startsWith(step + ". "))
            look("step-" + step, entry, texts(entry))
        }
    }
}
