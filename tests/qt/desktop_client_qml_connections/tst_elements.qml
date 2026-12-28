// SPDX-License-Identifier: GPL-3.0-or-later
// #1653: the card for the StreamElements token in the shipped window. Rows E01-E08 are the examples
// table of the pull request, E09-E10 those of #1801, why StreamElements refused, E11 that of #1813, the channel it named. Every server answer is scripted and every token made up.
import QtQuick
import QtTest
import Subathon.Desktop

TestCase {
    name: "Elements"
    when: windowShown

    property var win
    // What the next reads answer: a state, a status or nothing.
    property string now: ""
    // What the next reads of the services answer, as serviceReply reads it; null: the known example.
    property var services: null
    readonly property string token: "x".repeat(64)
    readonly property var served: ["api.login.v1", "api.provider-status.v1", "api.streamelements-setup.v1"]
    // English and German.
    readonly property var words: ({
        channel: ["StreamElements is optional.", "StreamElements ist optional."],
        403: ["Only the signed-in owner can see and change this.", "Nur der angemeldete Inhaber kann das sehen und ändern."],
        503: ["The StreamElements state is temporarily unavailable.", "Der StreamElements-Stand ist vorübergehend nicht verfügbar."],
        404: ["The server sent an invalid StreamElements state.", "Der Server hat einen ungültigen StreamElements-Stand gesendet."],
        none: ["No token is stored.", "Es ist kein Token gespeichert."],
        stored: ["A token is stored. That does not say whether StreamElements accepts it.",
                 "Ein Token ist gespeichert. Ob StreamElements es annimmt, ist damit nicht gesagt."],
        unknown: ["The server cannot tell yet whether a token is stored.", "Der Server kann noch nicht sagen, ob ein Token gespeichert ist."],
        unreadable: ["The server cannot read the stored token, and it cannot be replaced here. Ask the administrator.",
                     "Der Server kann das gespeicherte Token nicht lesen, und hier lässt es sich nicht ersetzen. Fragen Sie den Administrator."],
        form: [["Copy the JWT of your channel in StreamElements, not the overlay token. It is not shown again after saving.", "StreamElements token (JWT)", "Save", "Cancel"],
               ["Kopieren Sie in StreamElements das JWT Ihres Kanals, nicht das Overlay-Token. Nach dem Speichern wird es nicht mehr angezeigt.", "StreamElements-Token (JWT)", "Speichern", "Abbrechen"]],
        enter: ["Enter token", "Token eingeben"],
        replace: ["Replace token", "Token ersetzen"],
        running: ["Please wait…", "Bitte warten…"],
        invalid: ["This token cannot be used here. It must have 1 to 2,048 characters, without spaces or umlauts. Nothing was sent.",
                  "Dieses Token ist hier nicht verwendbar. Es muss 1 bis 2.048 Zeichen haben, ohne Leerzeichen und Umlaute. Es wurde nichts gesendet."],
        saved: ["The token was saved.", "Das Token wurde gespeichert."],
        elsewhere: ["This entry was not saved. The state on the server may have changed in the meantime. Check it and enter the token again if needed.",
                    "Diese Eingabe wurde nicht gespeichert. Der Stand auf dem Server kann sich inzwischen geändert haben. Prüfen Sie ihn und geben Sie das Token bei Bedarf erneut ein."],
        refused: ["The server refused the input. Nothing was saved.", "Der Server hat die Eingabe abgelehnt. Es wurde nichts gespeichert."],
        question: [["For this your last sign-in must be less than five minutes old. Enter your password. You stay signed in.", "Password", "Continue", "Cancel"],
                   ["Dafür muss Ihre Anmeldung weniger als fünf Minuten zurückliegen. Geben Sie Ihr Passwort ein. Sie bleiben angemeldet.", "Passwort", "Weiter", "Abbrechen"]],
        unsure: ["The server did not confirm the input. It is not certain yet whether your token was saved. If this message stays, enter the token again.",
                 "Der Server hat die Eingabe nicht bestätigt. Noch ist nicht sicher, ob Ihr Token gespeichert wurde. Bleibt diese Meldung stehen, geben Sie das Token erneut ein."],
        open: ["The server did not confirm the input. The state shown does not tell whether your token was saved. If you are unsure, enter it again.",
               "Der Server hat die Eingabe nicht bestätigt. Der angezeigte Stand sagt nicht, ob Ihr Token gespeichert wurde. Geben Sie es im Zweifel erneut ein."],
        unread: ["The server did not confirm the input, and its state cannot be read right now. The program checks again whenever it is connected.",
                 "Der Server hat die Eingabe nicht bestätigt, und sein Stand ist gerade nicht lesbar. Das Programm fragt erneut nach, sobald es verbunden ist."],
        console: ["Linking Twitch is unavailable here. Use the server console.",
                  "Hier können Sie Twitch nicht verknüpfen. Verwenden Sie die Serverkonsole."],
        neither: ["Linking Twitch is unavailable here. Use the server console for it. StreamElements is optional. This server does not offer its setup here.",
                  "Hier können Sie Twitch nicht verknüpfen. Verwenden Sie dafür die Serverkonsole. StreamElements ist optional. Dieser Server bietet die Einrichtung hier nicht an."]})
    readonly property var en: wordsIn(0)

    function wordsIn(language) {
        const said = {}
        for (const id in words)
            said[id] = words[id][language]
        return said
    }

    function cleanup() {
        win = null
        services = null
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
    }
    function settle() {
        wait(0)
        if (orbit.providersPending())
            verify(services ? orbit.serviceReply(...services) : orbit.answerProviders(true))
        if (now && orbit.elementsPending())
            verify(orbit.elementsRead(now))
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
    function texts(root = shown("elementsPanel")) {
        return !root.visible ? [] : Array.from(root.children).reduce((found, child) => found.concat(texts(child)),
                                                                     root instanceof Text && root.text ? [root.text] : [])
    }
    // The whole card, from the heading down.
    function says(...lines) { return texts().join("|") === ["StreamElements"].concat(...lines).join("|") }
    function type(text = token) {
        press("elementsEnter")
        verify(focused() === "elementsToken", "ready to type")
        shown("elementsToken").text = text
    }
    // Sends the token; `answer` settles it, and the next reads say `then`.
    function send(answer, then) {
        type()
        now = ""
        keyClick(Qt.Key_Return)
        settle()
        verify(orbit.elementsAnswer(answer))
        now = then
        settle()
    }

    // #1723: answers the question for the password. The form then opens empty, with the focus in it.
    function confirm() {
        shown("elementsPassword").text = "q".repeat(24)
        press("elementsPasswordContinue")
        until(() => focused() === "elementsToken")
        compare(shown("elementsToken").text, "")
    }

    // E01. Every state, the form and every message: exact words, legible, nothing cut off.
    function test_E01_look_data() {
        return ["en-light", "en-dark", "de-light", "de-dark"].map(tag => ({tag}))
    }
    function test_E01_look(row) {
        const say = wordsIn(row.tag.startsWith("de") ? 1 : 0)
        const look = (name, ...lines) => {
            until(() => says(...lines))
            for (const [width, height] of [[1300, 800], [940, 600]]) {
                win.width = width
                win.height = height
                settle()
                win.reveal(shown("elementsPanel"))
                settle()
                const seen = orbit.survey(shown("elementsPanel"))
                compare([seen.problems, texts().filter(text => !seen.drawn.includes(text))], ["", []], name + " at " + width)
                verify(orbit.capture(["elements", name, width + "x" + height, row.tag].join("-")), "picture")
            }
        }
        enter("none 7")
        choose(row.tag.slice(0, 2), row.tag.endsWith("dark"))
        for (const [state, button] of [["none 7", "enter"], ["unknown 7", "enter"], ["stored 7", "replace"], ["unreadable 7"], ["channel"], ["403"], ["503"], ["404"]]) {
            now = state
            look(state.split(" ")[0], say[state.split(" ")[0]], button ? say[button] : [])
        }
        now = "none 7"
        until(() => says(say.none, say.enter))
        press("elementsEnter")
        look("form", say.none, say.form)
        const field = shown("elementsToken"), save = shown("elementsSave")
        compare([field, save, shown("elementsCancel")].map(part => orbit.nameOf(part)), say.form.slice(1))
        compare([field, save].map(part => orbit.roleOf(part)), [Accessible.EditableText, Accessible.Button])
        press("elementsSave")
        look("invalid", say.none, say.invalid, say.form)
        now = "stored 8"
        look("elsewhere", say.stored, say.elsewhere, say.replace)
        for (const [name, answer, then, ...lines] of [["refused", "again", "stored 8", say.stored, say.refused, say.question],
                                                      ["unsure", "503", "stored 8", say.stored, say.unsure, say.replace],
                                                      ["open", "503", "none 9", say.none, say.open, say.enter],
                                                      ["saved", "200 10", "stored 10", say.stored, say.saved, say.replace]]) {
            send(answer, then)
            look(name, ...lines)
            if (name === "refused") {
                confirm()
                press("elementsCancel")
            }
        }
        verify(texts(shown("providerPanel")).includes(say.console))
    }

    // E02. By keyboard alone. The focus comes back, but is taken from nobody.
    function test_E02_keys() {
        enter("none 7")
        press("elementsEnter")
        for (const name of ["elementsToken", "elementsSave", "elementsCancel"]) {
            compare(focused(), name)
            verify(orbit.inView(shown(name)), "out of view: " + name)
            keyClick(Qt.Key_Tab)
        }
        for (const key of [Qt.Key_Escape, Qt.Key_Space]) {
            shown(key === Qt.Key_Space ? "elementsCancel" : "elementsSave").forceActiveFocus(Qt.TabFocusReason)
            keyClick(key)
            settle()
            tryVerify(() => focused() === "elementsEnter")
            press("elementsEnter")
        }
        keyClick(Qt.Key_X)
        now = ""
        keyClick(Qt.Key_Return)
        settle()
        compare(orbit.elementsSent("x"), ["7"])
        verify(says(en.none, en.running, en.enter) && !shown("elementsEnter").enabled)
        for (const key of [Qt.Key_Return, Qt.Key_Space])
            keyClick(key)
        mouseClick(shown("elementsEnter"))
        verify(orbit.elementsAnswer("200 8"))
        now = "stored 8"
        until(() => focused() === "elementsEnter")
        verify(orbit.inView(shown("elementsEnter")))
        send("409", "unreadable 8")
        until(() => focused() === "menuConnections")
        now = "stored 9"
        until(() => !hidden("elementsEnter"))
        type()
        keyClick(Qt.Key_Return)
        shown("languageChoice").forceActiveFocus(Qt.TabFocusReason)
        verify(orbit.elementsAnswer("200 10"))
        now = "stored 10"
        until(() => says(en.stored, en.saved, en.replace))
        compare([focused(), orbit.elementsSent(token)], ["languageChoice", ["malformed", "8", "9"]])
    }

    // E03. Whatever closes the form leaves no trace of the token, and it opens empty.
    function test_E03_wiped_data() {
        return ["save", "unusable", "cancel", "escape", "page", "loss", "session", "moved"].map(tag => ({tag}))
    }
    function test_E03_wiped(row) {
        enter("none 7")
        type(row.tag === "unusable" ? token + " " + token : token)
        verify(orbit.linkTraces(token).includes("elementsToken"))
        verify(shown("elementsToken").displayText !== shown("elementsToken").text, "covered")
        const acts = {save: () => press("elementsSave"), unusable: () => press("elementsSave"), cancel: () => press("elementsCancel"),
                      escape: () => keyClick(Qt.Key_Escape), page: () => press("menuServer"), loss: () => orbit.loseServer(),
                      session: () => orbit.expireSession(), moved: () => { now = "none 8"; until(() => hidden("elementsToken")) }}
        now = ""
        acts[row.tag]()
        compare(orbit.linkTraces(token), [])
        settle()
        compare(hidden("elementsToken"), row.tag !== "unusable")
        compare(orbit.elementsSent(token), row.tag === "save" ? ["7"] : [])
        if (["cancel", "escape", "moved"].includes(row.tag))
            press("elementsEnter")
        findChild(win.contentItem, "elementsToken").forceActiveFocus()
        keyClick(Qt.Key_Z, Qt.ControlModifier)
        compare(orbit.linkTraces(token), [])
    }

    // #1698: so does the end of the program, which takes the window down with the form open.
    function test_E03_teardown() {
        enter("none 7")
        type()
        win = null
        compare(orbit.closeFilled(["elementsToken"]), [])
    }

    // E04. A refusal because of an old sign-in: the question, then an empty field and one request.
    function test_E04_tooOld() {
        enter("stored 7")
        send("again", "stored 7")
        until(() => says(en.stored, en.refused, en.question))
        compare([orbit.linkTraces(token), orbit.elementsSent(token)], [[], ["7"]])
        confirm()
        verify(says(en.stored, en.form))
        compare(orbit.elementsSent(token), ["7"])
    }

    // E06. Without a usable answer the card says only what the reads prove, also after a visit to
    // another page. What is settled goes with the page.
    function test_E06_open_data() {
        return [{tag: "B1", then: "none 7", lines: ["none", "unsure", "enter"]}, {tag: "B2", then: "stored 8", lines: ["stored", "open", "replace"]},
                {tag: "B4", then: "503", lines: ["503", "unread"]}, {tag: "B6", then: "none 7", away: true, lines: ["none", "unsure", "enter"]},
                {tag: "B6 saved", answer: "200 8", then: "stored 8", away: true, lines: ["stored", "saved", "replace"], after: ["stored", "replace"]}]
    }
    function test_E06_open(row) {
        const say = lines => says(...lines.map(line => en[line]))
        enter("none 7")
        type()
        press("elementsSave")
        if (row.away)
            press("menuServer")
        now = row.then
        verify(orbit.elementsAnswer(row.answer ?? "503"))
        settle()
        if (row.away)
            press("menuConnections")
        until(() => say(row.lines))
        press("menuServer")
        press("menuConnections")
        until(() => say(row.after ?? row.lines))
        compare(orbit.elementsSent(token), ["7"])
    }

    // The page is left after a refusal and before the read that follows it.
    function test_E06_unseen() {
        enter("stored 7")
        type()
        now = ""
        press("elementsSave")
        verify(orbit.elementsAnswer("again"))
        press("menuServer")
        verify(orbit.elementsRead("stored 7"))
        now = "stored 7"
        press("menuConnections")
        until(() => [en.refused, en.question[0]].every(message => texts().includes(message)))
        verify(says(en.stored, en.refused, en.question))
        compare(orbit.elementsSent(token), ["7"])
    }

    // E07. Without the capability there is no card, and the note names no other way to enter a token.
    function test_E07_offer_data() { return [{tag: "without"}, {tag: "with"}] }
    function test_E07_offer(row) {
        const offered = row.tag === "with"
        enter("none 7", offered ? served : served.slice(0, 2))
        for (const [i, language] of ["en", "de"].entries()) {
            choose(language, false)
            const say = wordsIn(i), notes = texts(shown("providerPanel"))
            compare([!hidden("elementsPanel"), notes.includes(say.console)], [offered, offered])
            compare(notes.includes(say.neither), !offered)
        }
    }

    // E08. Where no token can be entered there is no button for it.
    function test_E08_noButton_data() { return [{tag: "channel", state: "channel"}, {tag: "unreadable", state: "unreadable 7"}] }
    function test_E08_noButton(row) {
        enter(row.state)
        verify(says(en[row.tag]) && hidden("elementsEnter", "elementsToken", "elementsSave"))
    }

    // Delivers one read of the services with this answer.
    function served1801(...answer) {
        services = answer
        tryVerify(() => orbit.providersPending())
        settle()
        verify(!orbit.providersPending(), "delivered")
    }
    // The texts on the page that speak of a refusal.
    function refusals() { return texts(win.contentItem).filter(text => /^StreamElements (denied|refused|named|hat )/.test(text)) }

    // E09. A long reason: whole, legible and read out as it stands.
    function test_E09_refusal_data() { return test_E01_look_data() }
    function test_E09_refusal(row) {
        const [start, length] = row.tag.startsWith("de") ? ["StreamElements hat den Zugriff verweigert.", 219]
                                                         : ["StreamElements denied access.", 174]
        services = ["connected", "disconnected", "unauthorized"]
        enter("stored 7")
        choose(row.tag.slice(0, 2), row.tag.endsWith("dark"))
        const label = shown("elementsRefusal")
        win.reveal(label)
        settle()
        compare([label.text.startsWith(start), label.text.length, refusals()], [true, length, [label.text]])
        compare([orbit.nameOf(label), label.lineCount > 1, orbit.look(label)], [label.text, true, ""])
    }

    // E10. A repeated read touches nothing, also while the owner types; every other one replaces or
    // clears the reason.
    function test_E10_polls() {
        const refused = word => served1801("connected", "disconnected", word)
        const gone = () => { compare([hidden("elementsRefusal"), refusals()], [true, []]) }
        services = ["connected", "disconnected", "unauthorized"]
        enter("stored 7")
        type()
        const label = shown("elementsRefusal"), first = label.text
        verify(first.startsWith("StreamElements denied access."))
        let changes = 0
        for (const signal of [label.textChanged, label.visibleChanged, label.Accessible.nameChanged])
            signal.connect(() => ++changes)
        for (let i = 0; i < 2; ++i) {
            refused("unauthorized")
            compare([shown("elementsRefusal") === label, label.text, changes, refusals(), focused()],
                    [true, first, 0, [first], "elementsToken"])
        }
        refused("other")
        verify(label.text.startsWith("StreamElements refused the connection. The reason is unclear."))
        compare([label.text.length, orbit.nameOf(label), refusals()], [173, label.text, [label.text]])
        served1801("connected", "connecting")
        gone()
        refused("unauthorized")
        compare(refusals(), [first])
        served1801("connected", "connected")
        gone()
        refused("unauthorized")
        compare(refusals(), [first])
        refused("future")
        gone()
        verify(texts(win.contentItem).includes("The server sent an invalid provider status."))
    }

    // E11. Another channel: the longest text, with the ID on a line of its own as plain data.
    function test_E11_channel_data() { return test_E01_look_data() }
    function test_E11_channel(row) {
        const [text, line] = row.tag.startsWith("de")
            ? ["StreamElements hat eine andere Kanal-ID genannt als die des verwendeten Kanals. Es werden keine Tips gezählt. Prüfen Sie, ob das JWT zum richtigen Kanal gehört. Der Server versucht es nicht von selbst erneut. Speichern Sie dafür das JWT noch einmal oder starten Sie den Server neu. Der Kanal lässt sich nur vor dem ersten Start ändern.", "Kanal-ID von StreamElements: "]
            : ["StreamElements named a different channel ID than that of the channel in use. No tips are counted. Check that the JWT is from the right channel. The server does not try again by itself. To try again, save the JWT again or restart the server. The channel can be changed only before the first Start.", "Channel ID from StreamElements: "]
        const id = "a".repeat(64), mismatch = ["connected", "disconnected", "channel_mismatch"]
        services = [...mismatch, id]
        enter("stored 7")
        choose(row.tag.slice(0, 2), row.tag.endsWith("dark"))
        const label = shown("elementsRefusal"), whole = text + "\n" + line + id
        win.reveal(label)
        settle()
        compare([label.text, orbit.nameOf(label), refusals()], [whole, whole, [whole]])
        compare([label.textFormat, label.lineCount > 2, orbit.look(label)], [Text.PlainText, true, ""])
        type()
        let changes = 0
        for (const signal of [label.textChanged, label.visibleChanged, label.Accessible.nameChanged])
            signal.connect(() => ++changes)
        served1801(...mismatch, id)
        compare([label.text, changes, focused()], [whole, 0, "elementsToken"])
        served1801(...mismatch)
        compare([label.text, orbit.nameOf(label), refusals()], [text, text, [text]])
        served1801(...mismatch, id)
        compare(label.text, whole)
        served1801("connected", "connecting")
        compare([hidden("elementsRefusal"), label.text, orbit.nameOf(label), refusals()], [true, "", "", []])
        compare(orbit.linkTraces(id), [])
    }
}
