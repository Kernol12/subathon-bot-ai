// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001B (#1187): the owner-setup step in LoginView, next to local sign-in. Values are
// synthetic and built at run time.
import QtQuick
import QtTest
import Subathon.Desktop

Item {
    id: scene
    width: 640
    height: 900

    Component { id: form; LoginView {} }

    TestCase {
        name: "DesktopOwnerSetup"
        when: windowShown

        function init() {
            languageModel.setLanguage("en")
        }

        function openForm(scenario) {
            loginFixture.prepare(scenario)
            const view = createTemporaryObject(form, scene, {
                application: loginFixture.desktop,
                connection: loginFixture.connection,
                login: loginFixture.login,
                ownerSetup: loginFixture.ownerSetup
            })
            verify(view)
            return view
        }

        function control(view, name) {
            const item = findChild(view, name)
            verify(item !== null, name)
            return item
        }

        function usable(view, name) {
            const item = control(view, name)
            verify(item.visible && item.enabled, name)
            return item
        }

        // The texts of the visible recovery-code labels, in order.
        function shownCodes(view) {
            const list = control(view, "recoveryCodes")
            const texts = []
            for (let i = 0; i < list.children.length; ++i) {
                const child = list.children[i]
                if (child.objectName === "recoveryCode" && child.visible)
                    texts.push(child.text)
            }
            return list.visible ? texts : []
        }

        function submitSetup(view) {
            const code = usable(view, "setupCode")
            compare(code.echoMode, TextInput.Password)
            code.text = "0".repeat(26)
            usable(view, "setupUsername").text = "u".repeat(8)
            const secret = usable(view, "setupPassword")
            compare(secret.echoMode, TextInput.Password)
            secret.text = "p".repeat(8)
            mouseClick(usable(view, "setUp"))
        }

        // D01: hidden without the capability; the twin with it shows the step.
        function test_D01_hidden() {
            let view = openForm("setup-absent")
            verify(!control(view, "setupForm").visible)
            usable(view, "signIn")
            view.visible = false
            view = openForm("setup")
            verify(control(view, "setupForm").visible)
        }

        // D02: setup and sign-in are offered together; only the negotiation was sent.
        function test_D02_offered() {
            const view = openForm("setup")
            verify(control(view, "setupForm").visible)
            for (const name of ["setupCode", "setupUsername", "setupPassword", "setUp", "signIn"])
                usable(view, name)
            compare(loginFixture.calls(), 1)
        }

        // D04: the 8 codes are shown once; after confirming they are gone and sign-in follows.
        function test_D04_codes() {
            const view = openForm("setup")
            submitSetup(view)
            compare(loginFixture.setupCalls(), 1)
            const expected = []
            for (let digit = 0; digit < 8; ++digit)
                expected.push(String(digit).repeat(26))
            compare(shownCodes(view), expected)
            mouseClick(usable(view, "codesSaved"))
            compare(shownCodes(view), [])
            verify(!control(view, "setUp").enabled)
            usable(view, "signIn")
            compare(loginFixture.setupCalls(), 1)
        }

        // D06: every 503 shows the one merged label (OS l.141-142); sign-in stays offered.
        function test_D06_label_data() {
            return [
                {tag: "en", text: "Setup not possible: check the code, or issue a new one on the server console."},
                {tag: "de", text: "Einrichtung nicht möglich: Code prüfen oder an der Serverkonsole einen neuen ausgeben."}
            ]
        }

        function test_D06_label(data) {
            languageModel.setLanguage(data.tag)
            const view = openForm("setup-unavailable")
            submitSetup(view)
            compare(loginFixture.setupCalls(), 1)
            const message = control(view, "setupMessage")
            verify(message.visible)
            compare(message.text, data.text)
            compare(shownCodes(view), [])
            usable(view, "setUp")
            usable(view, "signIn")
        }

        // D09: the entered code and password leave the fields after each submit.
        function test_D09_fieldsCleared_data() {
            return [{tag: "setup"}, {tag: "setup-unavailable"}]
        }

        function test_D09_fieldsCleared(data) {
            const view = openForm(data.tag)
            submitSetup(view)
            compare(loginFixture.setupCalls(), 1)
            compare(control(view, "setupCode").text, "")
            compare(control(view, "setupPassword").text, "")
        }
    }
}
