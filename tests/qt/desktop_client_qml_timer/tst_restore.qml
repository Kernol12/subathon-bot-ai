// SPDX-License-Identifier: GPL-3.0-or-later
// The page of a restored event (#1878): rows B1-B4 of its brief. orbit.restoreAnswer() names the answers of the server.
import QtQuick
import QtTest
import Subathon.Desktop
import "../desktop_client_qml_pages"

PageCase {
    name: "Restore"

    readonly property var offer: ["api.login.v1", "api.restore-review.v1"]
    readonly property var at: ({restored: "1 January 1970, 05:45:02 (UTC+5:45)", saved: "1 January 1970, 05:45:01 (UTC+5:45)", end: "1 January 1970, 05:46 (UTC+5:45)"})
    readonly property var words: ({
        en: {title: "Restored event", restored: "Restored at", saved: "Clock saved at", pauses: "Saved pauses", gap: "We don’t know how much time has passed since the clock was saved. The wait here doesn’t count. Any hard end still applies. After you continue, anyone with permission can correct the time by hand.",
             access: "The server is waiting for you to continue. Accounts, roles and passwords are back to their settings in the backup. Everyone must sign in again. A link you replaced may work again.",
             support: "The server is disconnected from Twitch and StreamElements. Support during the wait isn’t recorded. Add any support missed since the backup by hand. After restart, the server credits pending support from the backup once under the usual rules. Old messages, alerts and automatic actions stay on hold and won’t be repeated.",
             go: "Continue from the saved clock", ask: "Continue with the restored event? The server will restart.", check: "Check server", confirm: "Continue", cancel: "Cancel", wait: "Please wait…", done: "The server has recorded the decision to continue.", changed: "The event has changed. Check the latest details before continuing.", unreadable: "The restored event could not be read.",
             denied: "Only the signed-in owner can see and change this.", unsure: "Command outcome unconfirmed.", offline: ["Disconnected", "Retry"], before: "The timer has not started yet.",
             active: "Active", phase: "Phase", main: "Main time", grace: "Grace period", mainLeft: "Main time left", graceLeft: "Grace left", settled: "Not awaiting confirmation", both: "Manual pause\nScheduled pause", none: "None", end: "Hard end (local time)", endless: "No hard end", reached: "Hard end reached", yes: "Yes", no: "No"},
        de: {title: "Wiederherstellung", restored: "Wiederhergestellt am", saved: "Timer gespeichert am", pauses: "Gespeicherte Pausen", gap: "Wie viel Zeit seit dem Speichern des Timers vergangen ist, ist unbekannt. Die Wartezeit hier zählt nicht. Ein festes Ende gilt weiterhin. Wer die nötige Berechtigung hat, kann die Zeit nach dem Fortfahren von Hand korrigieren.",
             access: "Der Server wartet auf Ihre Bestätigung. Konten, Rollen und Passwörter entsprechen wieder dem Stand der Sicherung. Alle müssen sich neu anmelden. Ein ersetzter Link kann wieder funktionieren.",
             support: "Der Server ist von Twitch und StreamElements getrennt. Während der Wartezeit erfasst er keine Unterstützung. Tragen Sie seit der Sicherung verpasste Unterstützung von Hand nach. Nach dem Neustart wird gespeicherte, noch offene Unterstützung nach den üblichen Regeln einmal gutgeschrieben. Alte Nachrichten, Benachrichtigungen und automatische Aktionen bleiben gesperrt und werden nicht wiederholt.",
             go: "Mit dem gespeicherten Timerstand fortfahren", ask: "Mit dem wiederhergestellten Event fortfahren? Der Server startet neu.", check: "Server prüfen", confirm: "Weiter", cancel: "Abbrechen", wait: "Bitte warten…", done: "Der Server hat die Entscheidung zum Fortfahren gespeichert.", changed: "Das Event hat sich geändert. Prüfen Sie vor dem Fortfahren die aktuellen Angaben.", unreadable: "Das wiederhergestellte Event konnte nicht gelesen werden.",
             denied: "Nur der angemeldete Inhaber kann das sehen und ändern.", unsure: "Befehlsausgang unbestätigt.", offline: ["Nicht verbunden", "Erneut versuchen"], before: "Der Timer wurde noch nicht gestartet.",
             active: "Aktiv", phase: "Phase", main: "Hauptzeit", grace: "Nachfrist", mainLeft: "Restzeit", graceLeft: "Restliche Nachfrist", settled: "Wartet nicht auf Bestätigung", both: "Manuelle Pause\nGeplante Pause", none: "Keine", end: "Festes Ende (Ortszeit)", endless: "Kein festes Ende", reached: "Festes Ende erreicht", yes: "Ja", no: "Nein"}})
    // How far to the right every other button of the page reached, for each language.
    property var reach: ({en: 0, de: 0})
    property string machine
    function initTestCase() { machine = orbit.fixLocale(true) }
    function cleanupTestCase() { compare(orbit.fixLocale(false), machine, "the locale is back") }

    // What the page says of M, of the same event in its grace period and of one before its Start.
    function clock(w, reached = w.no) {
        return [w.restored, at.restored, w.saved, at.saved, w.active, w.phase, w.main, w.mainLeft, "0:01:30", w.graceLeft, "0:02:00", w.settled,
                w.pauses, w.both, w.end, at.end, w.reached, reached, w.gap, w.access, w.support]
    }
    function grace(w) {
        return [w.restored, at.restored, w.saved, at.saved, w.active, w.phase, w.grace, w.mainLeft, "0:00:00", w.graceLeft, "0:00:01.250", w.settled,
                w.pauses, w.none, w.endless, w.gap, w.access, w.support]
    }
    function before(w) { return [w.restored, at.restored, w.before, w.access, w.support] }

    function open() {
        enter({capabilities: offer})
        orbit.timeZone(false)
        shown("menuRestore")
        sent("1 waits")
    }
    // The reads, the revision of every Continue and whether one of them waits; each came alone and from the session.
    function sent(expected) { compare(orbit.restoreSent(), expected) }
    function answer(name) {
        verify(orbit.restoreAnswer(name), "one request waits")
        settle()
    }
    function key(code, stop) {
        keyClick(code)
        settle()
        compare([win.activeFocusItem?.objectName, orbit.inView(win.activeFocusItem)], [stop, true])
    }
    function edges(name) { return shown(name).mapToItem(win.contentItem, 0, 0, item(name).width, 1) }

    // The window says exactly this in both languages: the title, the line of a lost connection and the page, whose
    // entry is the only one and open. All of it can be read on the way down by the page keys, and `stop` has the focus.
    function check(picture, said, stop = "menuRestore", offline = false) {
        for (const [language, dark, ink] of [["en", false, "#0b6685"], ["de", true, "#52bfe0"]]) {
            choose(language, dark)
            const w = words[language], tab = shown("menuRestore"), target = shown(stop), flick = view(), parts = labels(flick.contentItem), page = said(w)
            const expected = [w.title].concat(offline ? w.offline : [], page)
            const misnamed = parts.slice(parts.length - page.length).filter(part => orbit.nameOf(part.parent.contentItem === part ? part.parent : part) !== part.text)
            compare([parts.map(part => part.text), misnamed, win.activeFocusItem?.objectName, orbit.nameOf(tab), orbit.tabOf(tab)], [expected, [], stop, w.title, "chosen"])
            verify(hidden(...["Timer", "Milestones", "Connections", "Review", "Links", "TimeSettings", "Rules", "Server", "Time", "TimeState"].map(name => "menu" + name)), "no other entry and no dial")
            verify(orbit.inView(target) && orbit.framePixels(target, ink) > 2 * target.width, "focus mark")
            const from = flick.contentY, spots = parts.map(part => part.mapToItem(flick.contentItem, 0, 0, part.width, part.height))
            verify(spots.every((a, i) => spots.slice(i + 1).every(b => a.bottom <= b.y || b.bottom <= a.y || a.right <= b.x || b.right <= a.x)), "no text over another")
            reach[language] = Math.max(reach[language], ...["restoreGo", "restoreCheck", "restoreCancel"].filter(name => !hidden(name)).map(name => edges(name).right))
            if (!hidden("restoreConfirm")) {
                verify(reach[language] > 0 && edges("restoreConfirm").x > reach[language], "a place of its own")
                compare(["restoreCancel", "restoreConfirm"].map(name => orbit.describe(item(name))), [w.ask, w.ask])
            }
            let drawn = []
            flick.contentY = 0
            settle()
            for (let y = -1; flick.contentY > y; keyClick(Qt.Key_PageDown), settle()) {
                y = flick.contentY
                const seen = orbit.survey(win.contentItem)
                compare([seen.problems, orbit.captureRestore(["restore", picture, language, y.toFixed()].join("-"))], ["", true])
                drawn = drawn.concat(seen.drawn)
            }
            compare(expected.filter(text => !drawn.includes(text)), [], "every text was drawn")
            verify(flick.contentWidth <= flick.width + 0.5, "nothing sideways")
            flick.contentY = from
            settle()
        }
    }

    // The end passes between the read and the Continue, all by keyboard.
    function test_B1_keyboard() {
        const walk = ["menuRestore", "signOut", "appearanceSystem", "appearanceLight", "appearanceDark", "formatChoice", "languageChoice", "restoreGo", "restoreCheck"]
        open()
        check("reading", w => [w.wait])
        answer("M")
        check("first", w => [...clock(w), w.go, w.check])
        for (const name of walk.slice(1).concat(walk[0]))
            key(Qt.Key_Tab, name)
        for (const name of walk.slice(1).reverse())
            key(Qt.Key_Backtab, name)
        press("menuRestore")
        tabTo("restoreGo")
        key(Qt.Key_Space, "restoreCancel")
        check("ask", w => [...clock(w), w.ask, w.cancel, w.confirm], "restoreCancel")
        // Another format of the dates (#501), and back, is no news of the page.
        keyClick(Qt.Key_PageDown)
        settle()
        const place = () => [view().contentY, win.activeFocusItem.objectName, hidden("restoreConfirm")], before = place()
        verify(before[0] > 0)
        for (const format of ["de_DE", ""]) {
            orbit.languageModel().formatChoice = format
            settle()
            compare(place(), before)
        }
        key(Qt.Key_Escape, "restoreGo")
        check("kept", w => [...clock(w), w.go, w.check], "restoreGo")
        sent("1")
        key(Qt.Key_Space, "restoreCancel")
        key(Qt.Key_Tab, "restoreConfirm")
        check("confirm", w => [...clock(w), w.ask, w.cancel, w.confirm], "restoreConfirm")
        key(Qt.Key_Space, "menuRestore")
        sent("1 0 waits")
        answer("conflict")
        check("changed-reading", w => [w.changed, w.wait])
        sent("2 0 waits")
        answer("M reached")
        check("changed", w => [w.changed, ...clock(w, w.yes), w.go, w.check])
        sent("2 0")
        tabTo("restoreGo")
        key(Qt.Key_Space, "restoreCancel")
        key(Qt.Key_Tab, "restoreConfirm")
        key(Qt.Key_Space, "menuRestore")
        sent("2 0 a waits")
        orbit.script("negotiate", 0)
        answer("continued")
        check("done-offline", w => [w.done], "menuRestore", true)
        orbit.serve(offer)
        orbit.nextAttempt()
        settle()
        check("done", w => [w.done, w.check])
        orbit.serve(["api.login.v1"])
        press("restoreCheck")
        verify(hidden("menuRestore"))
        compare([entries(), orbit.tabOf(item("menuConnections")), shown("pageTitle").text, win.activeFocusItem?.objectName],
                [["Connections", "Server"], "chosen", "Verbindungen", "menuConnections"])
        sent("2 0 a")
    }

    // A server that was open comes back as a restored copy. Its owner signs in anew, after another account.
    function test_B2_replaced() {
        enter({capabilities: ["api.login.v1", "api.timer-lifecycle.v1"], timer: "hold"})
        orbit.timeZone(false)
        go("Server")
        orbit.loseServer()
        settle()
        sent("0")
        orbit.serve(offer)
        press("retry")
        check("replaced", w => [w.wait])
        sent("1 waits")
        answer("401")
        compare([hidden("menuRestore"), win.activeFocusItem?.objectName], [true, "username"])
        orbit.account(1)
        signIn()
        sent("2 waits")
        answer("403")
        check("denied", w => [w.denied, w.check])
        signOut(200)
        compare(item("message").text, signOutWords.de[1])
        orbit.account(0)
        signIn()
        sent("3 waits")
        answer("before")
        check("before", w => [...before(w), w.confirm, w.check])
        tabTo("restoreGo")
        key(Qt.Key_Space, "restoreCancel")
        check("before-ask", w => [...before(w), w.ask, w.cancel, w.confirm], "restoreCancel")
        orbit.script("negotiate", 0)
        signOut(0)
        check("sign-out-lost", () => [], "signOut", true)
        orbit.serve(offer)
        press("retry")
        sent("4 waits")
        answer("before")
        check("sign-out-unsure", w => [...before(w), w.check])
        compare(shown("signOutMessage").text, signOutWords.de[2])
        signOut(401)
        compare([item("message").text, texts().includes(at.restored)], [signOutWords.de[1], false])
        verify(hidden("menuRestore", "restoreGo", "restoreCheck"))
        sent("4")
    }

    // Clicks twice at one point near the left edge of this button.
    function twice(name) {
        shown(name).forceActiveFocus(Qt.TabFocusReason)
        settle()
        const spot = edges(name)
        for (let i = 0; i < 2; ++i) {
            mouseClick(win.contentItem, spot.x + 8, spot.y + 8)
            settle()
        }
    }

    // The connection is lost during the first read and during the Continue, by mouse.
    function test_B3_lost() {
        open()
        orbit.script("negotiate", 0)
        answer("lost")
        check("lost", () => [], "menuRestore", true)
        orbit.serve(offer)
        press("retry")
        sent("2 waits")
        answer("M")
        twice("restoreGo")
        verify(shown("restoreConfirm").enabled)
        sent("2")
        twice("restoreConfirm")
        sent("2 0 waits")
        orbit.script("negotiate", 0)
        answer("lost")
        check("unsure-offline", w => [w.unsure], "menuRestore", true)
        orbit.serve(offer)
        orbit.nextAttempt()
        settle()
        check("unsure-reading", w => [w.unsure, w.wait])
        sent("3 0 waits")
        answer("503")
        check("unsure-unreadable", w => [w.unsure, w.unreadable, w.check])
        press("restoreCheck")
        sent("4 0 waits")
        answer("grace")
        check("grace", w => [...grace(w), w.go, w.check])
        press("restoreGo")
        verify(shown("restoreConfirm").enabled)
        sent("4 0")
    }

    // Every press on "Check server" reads once, also after a read that failed.
    function test_B4_check() {
        open()
        answer("M")
        compare(orbit.posts("negotiate"), 1)
        for (const [reads, status] of [[2, "503"], [3, "lost"]]) {
            press("restoreCheck")
            check("check-" + reads, w => [w.wait])
            sent(reads + " waits")
            answer(status)
            check("unreadable-" + reads, w => [w.unreadable, w.check])
            sent("" + reads)
            compare(orbit.posts("negotiate"), 2 * reads - 1)
        }
        press("restoreCheck")
        sent("4 waits")
        answer("M")
        check("again", w => [...clock(w), w.go, w.check])
        sent("4")
        compare(orbit.posts("negotiate"), 6)
    }
}
