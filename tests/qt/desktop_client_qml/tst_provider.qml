// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import QtTest
import Subathon.Desktop

TestCase {
    name: "DesktopProviders"
    when: windowShown
    property var win
    property var panel

    function init() {
        win = milestoneScenario.openProviders()
        verify(!!win && win.visible)
        win.width = win.minimumWidth
        verify(milestoneScenario.languageModel().setLanguage("en"))
        milestoneScenario.appearanceModel().appearance = AppearanceModel.Light
        verify(milestoneScenario.signIn())
    }

    function cleanup() {
        panel = null
        win = null
        milestoneScenario.close()
    }

    // The controls of the program derive from the template, not from the type of Controls.
    function isButton(item) { return item instanceof T.AbstractButton }

    function inspect(item, lines, commands) {
        if (!item.visible)
            return
        verify(!isButton(item) && !(item instanceof TextInput))
        if (item instanceof TextEdit || item instanceof Text) {
            if (!item.text)
                return
            if (item instanceof TextEdit) {
                verify(item.readOnly && item.selectByMouse)
                commands.push(item)
            } else {
                verify(!item.truncated)
            }
            lines.push(item.text)
            verify(item.width > 0 && item.height > 0 && item.contentWidth <= item.width + 1, item.text)
            const x = item.mapToItem(win.contentItem, 0, 0).x
            verify(x >= 0 && x + item.width <= win.width + 1, item.text)
            verify(win.dark ? item.color.hslLightness > 0.6 : item.color.hslLightness < 0.4, item.text)
        }
        for (const child of item.children)
            inspect(child, lines, commands)
    }

    function read(commands = []) {
        wait(30)
        const lines = []
        inspect(panel, lines, commands)
        return lines.join("\n")
    }

    function known(commands = []) {
        panel = findChild(win.contentItem, "providerPanel")
        verify(!!panel && panel.visible, "Provider panel after sign-in")
        verify(milestoneScenario.answerProviders(true))
        return read(commands)
    }

    function ordered(text, parts) {
        let position = 0
        for (const part of parts) {
            const found = text.indexOf(part, position)
            verify(found >= position, part)
            position = found + part.length
        }
    }

    function test_I_status() {
        const coverage = ["Linked does not mean connected. Twitch support can count only once Twitch is connected. If Twitch joins a running subathon, StreamElements can reconnect once, and a tip sent in that moment may not count. Reconnecting does not restore missed events. This list shows up to 16 recent gaps. Some losses have no interval. Restarting the server clears earlier entries. Linking Twitch can clear them too.",
                          "Verknüpft heißt noch nicht verbunden. Unterstützung über Twitch zählt frühestens ab der Verbindung. Kommt Twitch zu einem laufenden Subathon hinzu, kann sich StreamElements einmal neu verbinden, und ein Tip in diesem Moment zählt möglicherweise nicht. Eine erneute Verbindung stellt verpasste Ereignisse nicht wieder her. Diese Liste zeigt bis zu 16 der letzten Lücken. Für manche Verluste gibt es kein Zeitintervall. Ein Serverneustart löscht frühere Einträge. Auch eine Verknüpfung mit Twitch kann sie löschen."]
        const entry = findChild(win.contentItem, "menuConnections")
        verify(entry.visible && isButton(entry), "a button is found where there is one")
        const en = known()
        compare(en.split("\n").filter(line => line.includes("16 ")), [coverage[0]])
        ordered(en, ["Twitch", "Return address set\nYes", "Broadcaster linked\nYes", "Connection\nConnected",
                     "Missing permissions\nNone missing", "History\nUnknown", "Gap replay\nUnsupported",
                     "Refunds\nUnknown", "Application registration\nSupported", "API key setup\nUnknown",
                     "Webhook setup\nUnknown", "Browser link\nSupported", "Public client setup\nUnsupported",
                     "Send chat\nUnknown", "Coverage gaps\nUnrecoverable", "Total gaps\n1",
                     "Restart\nClosed", "Start (UTC ms)\nUnknown", "End (UTC ms)\n1000",
                     "StreamElements", "Configured\nYes", "Token stored\nNo", "Connection\nNot set up",
                     "Missing permissions\nUnknown", "Coverage gaps\nUnknown", "Total gaps\nUnknown",
                     coverage[0],
                     "Linking Twitch is unavailable here. Use the server console for it. StreamElements is optional. This server does not offer its setup here.",
                     "Removal and recovery reset are unavailable. This server offers neither action to the desktop.",
                     "Source selection, catch-up and import settings are unavailable. This server does not share or edit them here.",
                     "Event fields and payment evidence are unknown. This server does not report them."])
        verify(milestoneScenario.languageModel().setLanguage("de"))
        milestoneScenario.appearanceModel().appearance = AppearanceModel.Dark
        verify(win.dark)
        ordered(read(), ["Rücksprungadresse vorhanden\nJa", "Verbindung\nVerbunden", "Neustart", "Konfiguriert\nJa", "Token gespeichert\nNein",
                         "Verbindung\nNicht eingerichtet", coverage[1], "Bevor Sie beginnen", "Twitch 1.", "StreamElements 1."])
        tryVerify(() => milestoneScenario.providersPending())
        verify(milestoneScenario.answerProviders(false))
        const de = read()
        ordered(de, ["Rücksprungadresse vorhanden\nNein", "Verbindung\nUnbekannt", "StreamElements", "Konfiguriert\nNein",
                     "Token gespeichert\nUnbekannt", "Bevor Sie beginnen"])
        verify(!de.includes("1000"))
    }

    function test_J_consoleSteps() {
        const commands = []
        const text = known(commands)
        // Steps 1 and Twitch 3 as whole lines.
        const guide = all => {
            const lines = all.split("\n"), first = lines.indexOf("sudo cat /etc/subathon/server/server.json"), third = lines.findIndex(line => line.startsWith("Twitch 3."))
            return [lines[first + 1], lines[first + 3], lines[third + 1]]
        }
        compare(guide(text), ['Look for "revision": 2 and a providers section. If the Twitch entry of step 5 is already correct or “Return address set” shows “Yes” under Twitch, leave the server running and go to step 11.',
                              "The server can supply the return address without a Twitch entry. If the address is in this file, tips do not count before the first Twitch link either. After the first Start, leave every byte unchanged. A change can prevent startup. If the return address is still missing then, stop and ask the administrator.",
                              "Under OAuth Redirect URLs enter the exact return address shown in Connections or confirmed by the administrator. Choose Add, complete the human check and choose Create. Look for the app under Developer Applications."])
        ordered(text, ["Before you begin", "1. In a terminal on the server", '"revision": 2', "If the Twitch entry of step 5 is already correct",
                       "2. Only before the first timer Start", "3. Check that both services have stopped.",
                       "4. Open the server file", "5. For Twitch", "6. For StreamElements, leave the existing entry and its settlement_policy alone.",
                       "Keep tokens and other secrets out of this file.",
                       "7. Check that a comma", "8. Go through the checks", "9. Only if the start failed",
                       "configuration.changed-after-start", "10. Sign in", "Under Twitch, look for “Yes” next to “Return address set”. Leave the server running.",
                       "For “No”, check the entry of step 5. If the line is missing, stop and ask the administrator.", "11. Open a private terminal",
                       "12. Check the account.", "13. Set the library path", "14. Set the plugin path",
                       "15. Learn how to paste", "Ctrl+Shift+V", "Ctrl+Shift+C", "wait silently",
                       "\nIf a command fails, stop before entering anything else.", "Never repeat a write just to check.",
                       "Twitch 1. Check the installation.", "application: absent", "Twitch 2. As the installation owner",
                       "Twitch 3. Choose Applications", "OAuth Redirect URLs", "Twitch 4. Choose Manage",
                       "Twitch 5. Choose New Secret once.", "Twitch 6. Run the command.", "paste the client secret",
                       "Allow about 30 seconds, up to 60.", "Without validated, run the command of step 1.",
                       "Twitch 7. Ask for a broadcaster link.", "within ten minutes", "Twitch 8. Open only",
                       "bits:read and channel:read:subscriptions", "Twitch 9. Allow the access.",
                       "Twitch 10. Run the command.", "Allow about 30 seconds, up to 60.",
                       "If the reply is unclear or unavailable, use step 11.", "Twitch 11. Check the result.",
                       "With broadcaster: absent, linking did not finish: go back to step 7 for a new link.",
                       "When you are finished"])
        const expected = ["sudo cat /etc/subathon/server/server.json", "sudo systemctl stop subathon.target",
            "systemctl is-active subathon-edge.service subathon-server.service", "sudoedit /etc/subathon/server/server.json",
            '"twitch": { "installation_callback_url": "https://YOUR-SERVER/twitch-return" }',
            "sudo systemctl start subathon.target", "sudo journalctl -u subathon-server.service -n 20 --no-pager",
            "sudo -u subathon-server /bin/bash", "id -un", "export LD_LIBRARY_PATH=/opt/subathon/lib:/opt/subathon/qt",
            "export QT_PLUGIN_PATH=/opt/subathon/plugins",
            "/opt/subathon/bin/subathon-server twitch-status --runtime-directory /run/subathon-server",
            "/opt/subathon/bin/subathon-server twitch-application --runtime-directory /run/subathon-server",
            "/opt/subathon/bin/subathon-server twitch-link --runtime-directory /run/subathon-server",
            "/opt/subathon/bin/subathon-server twitch-complete --runtime-directory /run/subathon-server",
            "/opt/subathon/bin/subathon-server twitch-status --runtime-directory /run/subathon-server", "exit"]
        compare([commands.length, expected.length], [17, 17])
        commands.forEach((item, i) => {
            item.selectAll()
            item.copy()
            compare(milestoneScenario.copiedLine(), expected[i])
        })
        verify(milestoneScenario.languageModel().setLanguage("de"))
        const de = read()
        ordered(de, ["10. ", "Achten Sie bei Twitch auf „Ja“ neben „Rücksprungadresse vorhanden“. Lassen Sie den Server laufen.",
                     "Prüfen Sie bei „Nein“ den Eintrag aus Schritt 5. Fehlt die Zeile, halten Sie an und fragen Sie den Administrator.", "11. "])
        compare(guide(de), ['Suchen Sie nach "revision": 2 und einem Abschnitt providers. Stimmt der Twitch-Eintrag aus Schritt 5 bereits oder steht bei Twitch neben „Rücksprungadresse vorhanden“ ein „Ja“, lassen Sie den Server laufen und gehen Sie zu Schritt 11.',
                                "Der Server kann die Rücksprungadresse auch ohne Twitch-Eintrag bereitstellen. Steht sie in dieser Datei, zählen vor der ersten Verknüpfung mit Twitch auch keine Tips. Ändern Sie nach dem ersten Start kein einziges Byte. Sonst startet der Server womöglich nicht mehr. Fehlt die Rücksprungadresse dann noch, halten Sie an und fragen Sie den Administrator.",
                                "Tragen Sie unter OAuth Redirect URLs die genaue Rücksprungadresse aus „Verbindungen“ oder die vom Administrator bestätigte Adresse ein. Wählen Sie Add, bestätigen Sie, dass Sie ein Mensch sind, und wählen Sie Create. Suchen Sie die App unter Developer Applications."])
    }

    // K. StreamElements is optional: steps without a command, and nobody looks for or enters an ID.
    function test_K_tokenSteps() {
        const commands = []
        const en = known(commands)
        ordered(en, ["StreamElements 1. This service is optional. If you do not use it, skip these steps.",
            "If Connection shows “Connected”, keep the setup as it is.",
            "If a token is already stored, go to step 4 first. Entry can replace existing access.",
            "StreamElements 2. In the StreamElements dashboard",
            "click your avatar at the top right, select your channel name, choose the correct channel and copy the JWT.",
            "Keep it private.", "Take the JWT, not the overlay token.",
            "StreamElements 3. If this page offers “Enter token” or “Replace token”, choose it.",
            "Paste only the JWT into the field and choose Save.",
            "Expect “The token was saved.” This confirms the server saved the token. StreamElements may still refuse it.",
            "If the page asks about the channel first, agree only if it is the right one.",
            "On any other message or no clear reply, stop.", "StreamElements 4. Watch this panel update.",
            "Check Connection separately for “Connected”.", "“Unknown” means the server cannot confirm the value yet.",
            "If Token stored still shows “No” after a failed entry, check the JWT and enter it once more. If it fails again, stop.",
            "When you are finished", "exit"])
        verify(milestoneScenario.languageModel().setLanguage("de"))
        const de = read()
        ordered(de, ["StreamElements 1. Dieser Dienst ist optional.", "StreamElements 2. Klicken Sie im StreamElements-Dashboard",
            "das JWT und nicht das Overlay-Token", "StreamElements 3. Bietet diese Seite „Token eingeben“ oder „Token ersetzen“ an",
            "stimmen Sie nur zu, wenn es der richtige ist", "StreamElements 4.", "Zum Abschluss", "exit"])
        for (const old of ["YOUR-ACCOUNT-ID", "streamelements-jwt", "channel_id", "Account ID", "Konto-ID"])
            verify(!en.includes(old) && !de.includes(old), old)
        const part = en.slice(en.indexOf("StreamElements 1."), en.indexOf("When you are finished"))
        compare(commands.map(item => item.text).filter(command => part.includes(command)), [])
    }
}
