// SPDX-License-Identifier: GPL-3.0-or-later
// #2069: the line about the time debt that is left, on the page Timer of the shipped window. Rows Q1-Q3 are in
// the examples table of its pull request. OrbitCase.qml holds what the files for the main window share.
import QtQuick
import QtTest
import "../desktop_client_qml_main"

OrbitCase {
    name: "OrbitTimeDebt"
    readonly property var corrects: everything.concat("api.timer-adjustment.v1")
    readonly property var offers: corrects.concat("api.timer-debt.v1")
    readonly property var words: ({
        en: {amount: "Outstanding time debt: %1.", first: " New time repays a time debt first.", unknown: "Time debt is unknown on this server."},
        de: {amount: "Offene Zeitschuld: %1.", first: " Neue Zeit tilgt zuerst die Zeitschuld.", unknown: "Die Zeitschuld ist auf diesem Server unbekannt."}})
    SignalSpy { id: news; signalName: "textChanged" }

    // The server says this from now on. Waits until one more read is answered.
    function told(state, debt) {
        const before = orbit.timerAnswers()
        orbit.timerDebt(debt)
        orbit.timer(state)
        tryVerify(() => orbit.timerAnswers() > before)
        settle()
    }
    // This alone is shown and read out about a debt, in both languages. Empty: nothing is.
    function says(expected, themes = [false]) {
        for (const [language, w] of Object.entries(words)) {
            for (const darkTheme of themes) {
                choose(language, darkTheme)
                const text = expected(w), said = texts(shown("timerPanel")).filter(line => /time debt|zeitschuld/i.test(line))
                compare(said, text ? [text] : [])
                const line = findChild(win.contentItem, "timerDebt")
                compare([line?.visible ?? false, line ? orbit.nameOf(line) : ""], [text !== "", text])
                if (themes.length > 1)
                    whole(language, darkTheme, text)
            }
        }
        choose("en", false)
    }
    // Dots in the amounts, whatever the machine writes.
    function withDots(run) {
        orbit.fixLocale(true)
        try { run() } finally { orbit.fixLocale(false) }
    }
    // Wrapped, in reach by scrolling and apart from all else, also with the text below the dial half as large again.
    function whole(language, darkTheme, text) {
        const line = item("timerDebt"), panel = shown("timerPanel"), end = at(shown("timerDial")).bottom
        const below = labels(panel).filter(label => at(label).y >= end), sizes = below.map(label => label.font.pixelSize)
        for (const scale of [1, 1.5]) {
            below.forEach((label, i) => label.font.pixelSize = Math.round(sizes[i] * scale))
            compare(look(text, panel), "")
            verify(line.lineCount > 1 && line.contentWidth <= line.width + 1 && line.contentHeight <= line.height + 1, "wrapped")
            compare(view().contentWidth, view().width, "no scrolling sideways")
            const own = at(line)
            for (const other of labels(panel).concat(actions.slice(0, 3).map(shown)).filter(other => other !== line))
                verify(at(other).bottom <= own.y + 1 || at(other).y >= own.bottom - 1, "apart from: " + other.text)
            frame("debt-" + scale * 100, line, language, darkTheme)
        }
        below.forEach((label, i) => label.font.pixelSize = sizes[i])
    }

    function test_Q1_largest() {
        withDots(() => {
            enter({capabilities: offers})
            told("running", "9223372036854775807")
            says(w => w.amount.replace("%1", "2562047788015:12:55.807") + w.first, [false, true])
        })
    }

    function test_Q2_changes() {
        const room = () => at(shown("timerStart")).y - at(shown("timerDial")).bottom
        withDots(() => {
            enter({capabilities: offers})
            const without = room()
            told("paused", "50")
            says(w => w.amount.replace("%1", "0:00:00.050") + w.first)
            verify(room() > without, "the line takes its room")
            item("timerResume").forceActiveFocus(Qt.TabFocusReason)
            const line = news.target = shown("timerDebt"), place = view().contentY
            news.clear()
            told("paused", "50")
            compare([news.count, item("timerResume").activeFocus, view().contentY, line.visible], [0, true, place, true])
            news.target = null
            told("finished", "50")
            says(w => w.amount.replace("%1", "0:00:00.050"))
            orbit.close()
            enter({capabilities: offers})
            told("paused", "0")
            says(w => "")
            compare(room(), without, "no gap")
        })
    }

    function test_Q3_older() {
        for (const capabilities of [everything, corrects]) {
            enter({capabilities, timer: "ready"})
            says(w => "")
            told("running", "50")
            says(w => w.unknown)
            compare(hidden("timerCorrection"), capabilities === everything, "with and without the form")
            orbit.close()
        }
    }
}
