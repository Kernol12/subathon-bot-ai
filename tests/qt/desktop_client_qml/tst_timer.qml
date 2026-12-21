// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtTest
import Subathon.Desktop

TestCase {
    name: "DesktopTimer"
    when: windowShown

    Component {
        id: shell
        ShellWindow {
            desktop: timerScenario
            ownerSetup: null
            appearance: appearanceModel
            language: languageModel
            height: 900
            visible: true
        }
    }

    function item(root, name) {
        const child = findChild(root, name)
        verify(!!child, name)
        return child
    }

    function click(root, name, text) {
        const button = item(root, name)
        verify(button.visible && button.enabled, name)
        if (text)
            compare(button.text, text)
        waitForRendering(button)
        mouseClick(button)
    }

    function label(root, name, value) {
        const field = item(root, name)
        verify(field.visible, name)
        compare(field.text, value, name)
    }

    function test_T20_timerInShell() {
        languageModel.setLanguage("en")
        appearanceModel.appearance = AppearanceModel.Light
        const win = createTemporaryObject(shell, null)
        verify(!!win)
        const root = win.contentItem
        const panel = item(root, "timerPanel")
        verify(!panel.visible)
        item(root, "username").text = "u".repeat(8)
        item(root, "password").text = "p".repeat(8)
        click(root, "signIn")
        compare(timerScenario.login.canSignIn, false)
        verify(panel.visible, "Signed-in timer panel")
        verify(timerScenario.ready())
        label(panel, "timerStatus", "Ready")
        verify(!item(panel, "timerPause").enabled && !item(panel, "timerResume").enabled)
        click(panel, "timerStart", "Start")
        verify(!item(panel, "timerStart").enabled)
        verify(timerScenario.started())
        label(panel, "timerStatus", "Running")
        label(panel, "timerCountdown", "1:00:00")
        click(panel, "timerPause", "Pause")
        verify(timerScenario.paused())
        label(panel, "timerStatus", "Paused")
        label(panel, "timerCountdown", "0:59:58")
        click(panel, "timerResume", "Resume")
        verify(timerScenario.uncertainResume())
        verify(!item(panel, "timerRetry").enabled)
        verify(timerScenario.stillPaused())
        compare(timerScenario.calls(), 7)
        label(panel, "timerMessage", "Command outcome unconfirmed.")
        label(panel, "timerRetry", "Retry")
        verify(languageModel.setLanguage("de"))
        label(panel, "timerStatus", "Pausiert")
        label(panel, "timerMessage", "Befehlsausgang unbestätigt.")
        appearanceModel.appearance = AppearanceModel.Dark
        verify(win.color.hslLightness < 0.4 && item(panel, "timerStatus").color.hslLightness > 0.6)
        click(panel, "timerRetry", "Erneut versuchen")
        compare(timerScenario.calls(), 8)
        verify(timerScenario.retried())
    }
}
