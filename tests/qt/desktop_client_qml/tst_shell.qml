// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001A (#1154): the Subathon.Desktop QML shell under Qt Quick Test, headless.
//
// Label examples table. The shell reads every label from the one shared catalog
// (localization/messages.json) with qsTrId. Connected and Offline use the committed entries
// connection.status.connected and connection.status.disconnected; the other rows are the
// catalog entries this task adds, with this text:
// | Shown for                  | Catalog id                     | en                     | de                                |
// | Connecting                 | connection.status.connecting   | Connecting             | Verbindung wird hergestellt       |
// | Connected                  | connection.status.connected    | Connected              | Verbunden                         |
// | Offline                    | connection.status.disconnected | Disconnected           | Nicht verbunden                   |
// | Reconnecting               | connection.status.reconnecting | Reconnecting           | Verbindung wird wiederhergestellt |
// | Incompatible               | connection.status.incompatible | Incompatible server    | Inkompatibler Server              |
// | Incompatible only (§6)     | connection.guidance.upgrade    | Use a client and server release that support each other. | Bitte eine Client- und Server-Version verwenden, die einander unterstützen. |
// | Appearance choices         | appearance.system/.light/.dark | System, Light, Dark    | System, Hell, Dunkel              |
//
// Themes: a light window has background lightness above 0.6 and text below 0.4; a dark window
// the reverse. System follows the system appearance live (specification §12).
import QtQuick
import QtTest
import Subathon.Desktop

TestCase {
    id: testCase
    name: "DesktopShell"

    readonly property string guidanceEn: "Use a client and server release that support each other."
    readonly property string guidanceDe: "Bitte eine Client- und Server-Version verwenden, die einander unterstützen."

    Component { id: statusComponent; ConnectionStatus {} }
    Component { id: selectorComponent; AppearanceSelector {} }
    Component {
        id: windowComponent
        ShellWindow { connection: connectionModel; appearance: appearanceModel }
    }

    function init() {
        languageModel.setLanguage("en")
        appearanceModel.appearance = AppearanceModel.System
        appearanceModel.setSystemDark(false)
    }

    function verifyTheme(window, dark) {
        if (dark) {
            verify(window.color.hslLightness < 0.4, "dark background")
            verify(window.textColor.hslLightness > 0.6, "light text on dark")
        } else {
            verify(window.color.hslLightness > 0.6, "light background")
            verify(window.textColor.hslLightness < 0.4, "dark text on light")
        }
    }

    function test_stateLabels_data() {
        return [
            { tag: "connecting-en", state: Connection.Connecting, language: "en", label: "Connecting", guidance: "" },
            { tag: "connecting-de", state: Connection.Connecting, language: "de", label: "Verbindung wird hergestellt", guidance: "" },
            { tag: "connected-en", state: Connection.Connected, language: "en", label: "Connected", guidance: "" },
            { tag: "connected-de", state: Connection.Connected, language: "de", label: "Verbunden", guidance: "" },
            { tag: "offline-en", state: Connection.Offline, language: "en", label: "Disconnected", guidance: "" },
            { tag: "offline-de", state: Connection.Offline, language: "de", label: "Nicht verbunden", guidance: "" },
            { tag: "reconnecting-en", state: Connection.Reconnecting, language: "en", label: "Reconnecting", guidance: "" },
            { tag: "reconnecting-de", state: Connection.Reconnecting, language: "de", label: "Verbindung wird wiederhergestellt", guidance: "" },
            { tag: "incompatible-en", state: Connection.Incompatible, language: "en", label: "Incompatible server", guidance: guidanceEn },
            { tag: "incompatible-de", state: Connection.Incompatible, language: "de", label: "Inkompatibler Server", guidance: guidanceDe }
        ]
    }

    function test_stateLabels(data) {
        languageModel.setLanguage(data.language)
        const status = createTemporaryObject(statusComponent, testCase, { connectionState: data.state })
        verify(status)
        compare(status.label, data.label)
        compare(status.guidance, data.guidance)
    }

    function test_languageSwitchesLive() {
        const status = createTemporaryObject(statusComponent, testCase, { connectionState: Connection.Connected })
        compare(status.label, "Connected")
        verify(languageModel.setLanguage("de"))
        compare(status.label, "Verbunden")
    }

    function test_appearanceLabels_data() {
        return [
            { tag: "appearance-labels-en", language: "en", labels: ["System", "Light", "Dark"] },
            { tag: "appearance-labels-de", language: "de", labels: ["System", "Hell", "Dunkel"] }
        ]
    }

    function test_appearanceLabels(data) {
        languageModel.setLanguage(data.language)
        const selector = createTemporaryObject(selectorComponent, testCase)
        compare(selector.labels.length, 3)
        for (let i = 0; i < 3; ++i)
            compare(selector.labels[i], data.labels[i])
    }

    function test_themes_data() {
        return [
            { tag: "theme-system-light", choice: AppearanceModel.System, systemDark: false, dark: false },
            { tag: "theme-system-dark", choice: AppearanceModel.System, systemDark: true, dark: true },
            { tag: "theme-light-under-dark-system", choice: AppearanceModel.Light, systemDark: true, dark: false },
            { tag: "theme-dark-under-light-system", choice: AppearanceModel.Dark, systemDark: false, dark: true }
        ]
    }

    function test_themes(data) {
        appearanceModel.setSystemDark(data.systemDark)
        appearanceModel.appearance = data.choice
        const window = createTemporaryObject(windowComponent, testCase)
        verify(window)
        verifyTheme(window, data.dark)
    }

    function test_systemThemeFollowsLive() {
        const window = createTemporaryObject(windowComponent, testCase)
        verifyTheme(window, false)
        appearanceModel.setSystemDark(true)
        verifyTheme(window, true)
    }

    function test_savedAppearance() {
        try {
            const first = milestoneScenario.openWithPreferences(true)
            verify(first)
            milestoneScenario.appearanceModel().appearance = AppearanceModel.Dark
            compare(milestoneScenario.preferencesFile(), "[General]\nappearance=dark\n")
            milestoneScenario.close()
            const second = milestoneScenario.openWithPreferences(false)
            verify(second)
            compare(milestoneScenario.appearanceModel().appearance, AppearanceModel.Dark)
            verifyTheme(second, true)
        } finally {
            milestoneScenario.close()
        }
    }

    function test_shellShowsNegotiatedState() {
        const window = createTemporaryObject(windowComponent, testCase)
        connectionModel.start()
        compare(window.statusLabel, "Connected")
    }
}
