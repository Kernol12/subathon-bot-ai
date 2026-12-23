// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtTest
import Subathon.Desktop

Item {
    id: scene
    width: 640
    height: 500

    Component { id: form; LoginView {} }
    Component { id: status; ConnectionStatus {} }

    TestCase {
        name: "DesktopLogin"
        when: windowShown

        function init() {
            languageModel.setLanguage("en")
        }

        function openForm(scenario) {
            loginFixture.prepare(scenario)
            const view = createTemporaryObject(form, scene, {
                application: loginFixture.desktop,
                connection: loginFixture.connection,
                login: loginFixture.login
            })
            verify(view)
            return view
        }

        function control(view, name) {
            const item = findChild(view, name)
            verify(item !== null, name)
            return item
        }

        function label(view, name, expected) {
            const item = control(view, name)
            verify(item.visible, name)
            compare(item.text, expected, name)
        }

        function submit(view) {
            control(view, "username").text = "u".repeat(8)
            const field = control(view, "password")
            compare(field.echoMode, TextInput.Password)
            field.text = "a".repeat(8)
            verify(field.text.length === 8)
            mouseClick(control(view, "signIn"))
        }

        function blocked(view, expected) {
            const indicator = createTemporaryObject(status, scene, {
                connectionState: loginFixture.connection.state
            })
            compare(indicator.label, expected)
            verify(!control(view, "signIn").enabled)
            return indicator
        }

        function test_D25_incompatible_data() {
            return [{tag: "409"}, {tag: "422"}]
        }

        function test_D25_incompatible(data) {
            const view = openForm(data.tag)
            const indicator = blocked(view, "Incompatible server")
            compare(indicator.guidance, "Use a client and server release that support each other.")
            loginFixture.login.signIn("u".repeat(8), "a".repeat(8))
            compare(loginFixture.calls(), 1)
        }

        function test_D26_offline() {
            const view = openForm("offline")
            blocked(view, "Disconnected")
            const retry = control(view, "retry")
            verify(retry.visible && retry.enabled)
            compare(loginFixture.calls(), 3)
        }

        function test_D27_reconnecting() {
            blocked(openForm("reconnecting"), "Reconnecting")
        }

        function test_D28_connecting() {
            blocked(openForm("connecting"), "Connecting")
            compare(loginFixture.calls(), 0)
        }

        function test_D38_noMessageWithoutConnection_data() {
            return [{tag: "connecting"}, {tag: "offline"}, {tag: "reconnecting"}, {tag: "409"}]
        }

        function test_D38_noMessageWithoutConnection(data) {
            const view = openForm(data.tag)
            verify(control(view, "twitch").visible)
            compare(control(view, "message").visible, false)
        }

        // D33 also checks the visible address error in each language.
        function test_D29_invalidOrigin() {
            for (const address of ["ftp://127.0.0.1", "http://example.invalid",
                                   "http://127.0.0.1.example.invalid", "https://",
                                   "https://example.invalid?", "https://example.invalid#part",
                                   "https://example.invalid/path", "https://u@example.invalid"]) {
                loginFixture.prepare("connecting")
                verify(!loginFixture.desktop.connectToServer(address))
                compare(loginFixture.calls(), 0)
            }
        }

        function test_D30_twitchUnavailable_data() {
            return [
                {tag: "en", text: "Twitch sign-in is not available yet."},
                {tag: "de", text: "Die Anmeldung mit Twitch ist noch nicht verfügbar."}
            ]
        }

        function test_D30_twitchUnavailable(data) {
            languageModel.setLanguage(data.tag)
            const view = openForm("success")
            mouseClick(control(view, "twitch"))
            label(view, "twitchMessage", data.text)
            compare(loginFixture.calls(), 1)
        }

        function test_D33_labels_data() {
            return [
                {tag: "en", address: "Server address", connect: "Connect", retry: "Retry",
                 invalid: "Enter a valid server address. Use HTTPS for remote servers.",
                 title: "Local sign-in", userLabel: "Username", secretLabel: "Password",
                 action: "Sign in", twitch: "Sign in with Twitch", success: "Signed in",
                 refused: "Sign-in refused. Check the username and password.",
                 unavailable: "Sign-in is not available on this server right now.",
                 failed: "Sign-in did not complete. Try again."},
                {tag: "de", address: "Serveradresse", connect: "Verbinden", retry: "Erneut versuchen",
                 invalid: "Bitte eine gültige Serveradresse eingeben. Für entfernte Server HTTPS verwenden.",
                 title: "Lokale Anmeldung", userLabel: "Benutzername", secretLabel: "Passwort",
                 action: "Anmelden", twitch: "Mit Twitch anmelden", success: "Angemeldet",
                 refused: "Anmeldung abgelehnt. Bitte Benutzernamen und Passwort prüfen.",
                 unavailable: "Die Anmeldung ist auf diesem Server derzeit nicht verfügbar.",
                 failed: "Die Anmeldung wurde nicht abgeschlossen. Bitte erneut versuchen."}
            ]
        }

        function test_D33_labels(data) {
            languageModel.setLanguage(data.tag)
            let view = openForm("connecting")
            label(view, "addressLabel", data.address)
            label(view, "connectButton", data.connect)
            control(view, "address").text = "http://example.invalid"
            mouseClick(control(view, "connectButton"))
            label(view, "addressError", data.invalid)
            compare(loginFixture.calls(), 0)
            view.visible = false
            view = openForm("offline")
            label(view, "retry", data.retry)
            view.visible = false
            view = openForm("absent")
            verify(!control(view, "signIn").visible && !control(view, "signIn").enabled)
            label(view, "message", data.unavailable)
            view.visible = false
            for (const kind of ["refused", "unavailable", "failed", "success"]) {
                view = openForm(kind)
                label(view, "title", data.title)
                label(view, "usernameLabel", data.userLabel)
                label(view, "passwordLabel", data.secretLabel)
                label(view, "signIn", data.action)
                label(view, "twitch", data.twitch)
                verify(control(view, "signIn").enabled)
                submit(view)
                label(view, "message", data[kind])
                compare(loginFixture.calls(), 2)
                view.visible = false
            }
        }

        function test_D35_clearPassword_data() {
            return [{tag: "success"}, {tag: "refused"}]
        }

        function test_D35_clearPassword(data) {
            const view = openForm(data.tag)
            submit(view)
            verify(control(view, "password").text.length === 0)
            compare(loginFixture.calls(), 2)
        }

        function test_D36_retranslateRefusal() {
            const view = openForm("refused")
            submit(view)
            compare(loginFixture.login.labelId, "login.refused")
            const state = loginFixture.login.state
            label(view, "message", "Sign-in refused. Check the username and password.")
            verify(languageModel.setLanguage("de"))
            label(view, "message", "Anmeldung abgelehnt. Bitte Benutzernamen und Passwort prüfen.")
            compare(loginFixture.login.state, state)
            compare(loginFixture.calls(), 2)
        }
    }
}
