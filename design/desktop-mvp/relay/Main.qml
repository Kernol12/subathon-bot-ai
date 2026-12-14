import QtQuick
import QtQuick.Window

// Standalone presentation. All controls select illustrated states only.
Window {
    id: app
    readonly property bool sheet: Qt.application.arguments.includes("sheet")
    property int scene: 10
    property bool german: false
    property bool night: true
    readonly property var names: german
        ? ["Verbinden", "Verbindungsaufbau", "Verbindungsfehler", "Einrichtungscode",
           "Ungültiger Code", "Lokales Konto", "Wiederherstellung", "Anmeldung",
           "Versionskonflikt", "Bereit", "Läuft", "Pausiert", "Server nicht erreichbar"]
        : ["Connect", "Connecting", "Connection failed", "Setup code",
           "Invalid code", "Local account", "Recovery codes", "Owner login",
           "Version mismatch", "Ready", "Running", "Paused", "Server unavailable"]
    function move(by) { scene = (scene + by + names.length) % names.length }

    // A direct visit to Connecting remains still for inspection.
    Timer {
        id: connected
        interval: 1500
        onTriggered: if (app.scene === 1) app.scene = 3
    }
    onSceneChanged: connected.stop()

    width: sheet ? 2200 : 1100
    height: sheet ? 1300 : 716
    minimumWidth: 770
    minimumHeight: 502
    visible: true
    title: "Relay  /  Subathon  ·  " + names[scene]
    color: "#181a20"

    Item {
        id: board
        width: app.sheet ? 2200 : 1100
        height: app.sheet ? 1300 : 716
        anchors.centerIn: parent
        scale: Math.min(app.width / width, app.height / height)
        focus: true
        Keys.onLeftPressed: app.move(-1)
        Keys.onRightPressed: app.move(1)
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Home) app.scene = 0
            if (event.key === Qt.Key_End) app.scene = 12
            if (event.key === Qt.Key_L) app.german = !app.german
            if (event.key === Qt.Key_T) app.night = !app.night
        }

        Repeater {
            model: app.sheet ? 4 : 1
            delegate: Rectangle {
                id: ui
                required property int index
                x: (index % 2) * width
                y: Math.floor(index / 2) * height
                width: 1100
                height: 650
                clip: true
                readonly property int page: app.sheet ? [10, 4, 7, 11][index] : app.scene
                readonly property bool dark: app.sheet ? (index === 0 || index === 2) === app.night : app.night
                readonly property bool de: app.sheet ? index === 1 || index === 3 : app.german
                function tr(en, german) { return de ? german : en }
                readonly property bool main: page >= 9
                readonly property bool lost: page === 12
                readonly property bool setup: page >= 3 && page <= 6
                readonly property bool error: page === 2 || page === 4 || page === 8
                readonly property int step: page <= 4 ? 1 : page - 3
                readonly property string status: lost ? tr("Unknown", "Unbekannt")
                    : page === 9 ? tr("Ready", "Bereit") : page === 10 ? tr("Running", "Läuft") : tr("Paused", "Pausiert")
                readonly property string time: lost ? "--:--:--" : page === 9 ? "06:00:00" : "04:28:16"
                readonly property string server: lost ? tr("Server unavailable", "Server nicht erreichbar")
                    : tr("Server connected", "Server verbunden")
                readonly property string linkState: lost ? tr("Unknown", "Unbekannt") : tr("Connected", "Verbunden")
                readonly property string milestone: tr("Next milestone", "Nächster Meilenstein")
                readonly property string goal: lost ? "—" : tr("Acoustic set", "Akustikset")
                readonly property string score: lost ? "— / —" : "740 / 1" + (de ? "." : ",") + "000"
                readonly property string context: setup ? tr("Owner setup", "Ersteinrichtung")
                    : page === 7 ? tr("Owner access", "Inhaberzugang") : "Server"
                readonly property string heading: [
                    tr("Connect to server", "Mit Server verbinden"),
                    tr("Connecting…", "Verbinde…"),
                    tr("Connection failed", "Verbindung fehlgeschlagen"),
                    tr("Enter setup code", "Code eingeben"),
                    tr("Check setup code", "Code überprüfen"),
                    tr("Create owner account", "Inhaberkonto erstellen"),
                    tr("Save recovery codes", "Codes sichern"),
                    tr("Owner login", "Als Inhaber anmelden"),
                    tr("Version mismatch", "Versionskonflikt")
                ][page] ?? ""
                readonly property string details: [
                    tr("Enter the address of your subathon server.", "Gib die Adresse deines Subathon-Servers ein."),
                    tr("Waiting for the server to respond.", "Warte auf eine Antwort des Servers."),
                    tr("The server did not respond. Check the address and try again.", "Der Server antwortet nicht. Prüfe die Adresse und versuche es erneut."),
                    tr("Use the single-use code from the server console. It expires after 15 minutes.", "Gib den Einmalcode aus der Serverkonsole ein. Er ist 15 Minuten gültig."),
                    tr("The code is incorrect or expired. Check it or generate a new one in the server console.", "Der Code ist falsch oder abgelaufen. Prüfe ihn oder erzeuge in der Serverkonsole einen neuen."),
                    tr("Choose a local username and password for this server.", "Wähle einen lokalen Benutzernamen und ein Passwort für diesen Server."),
                    tr("Keep these recovery codes somewhere safe. Each code works only once.", "Bewahre diese Wiederherstellungscodes sicher auf. Jeder Code gilt nur einmal."),
                    tr("Use your local account or sign in with a linked Twitch account.", "Melde dich lokal oder mit einem verknüpften Twitch-Konto an."),
                    tr("This app and server use incompatible versions. Update the app or server to a compatible release.", "App und Server sind nicht kompatibel. Aktualisiere die App oder den Server auf eine passende Version.")
                ][page] ?? ""
                readonly property string action: [
                    tr("Connect", "Verbinden"), tr("Connecting…", "Verbinde…"), tr("Try again", "Erneut versuchen"),
                    tr("Continue", "Weiter"), tr("Try again", "Erneut versuchen"), tr("Create account", "Konto erstellen"),
                    tr("I saved the codes", "Codes gesichert"), tr("Sign in", "Anmelden"), tr("Back to connection", "Zurück zur Verbindung")
                ][page] ?? ""

                color: dark ? "#1a1d1f" : "#e6e5e0"
                readonly property string sans: "monospace"
                readonly property string mono: "monospace"
                readonly property color panel: dark ? "#2a2e32" : "#f6f5ef"
                readonly property color ink: dark ? "#f3f3e9" : "#22292a"
                readonly property color muted: dark ? "#b5b8b7" : "#545d5d"
                readonly property color line: dark ? "#50575b" : "#adafa9"
                readonly property color input: dark ? "#121619" : "#e9eae3"
                readonly property color good: dark ? "#87eac2" : "#096047"
                readonly property color alert: dark ? "#ff9077" : "#ad2e19"
                readonly property color accent: "#ffb13e"
                readonly property color buttonInk: "#1a1d1f"
                readonly property color display: dark ? "#101315" : "#dce4ce"
                readonly property color lamp: dark ? "#ffbb59" : "#21382e"

                component Label: Text {
                    color: ui.ink
                    font.family: ui.sans
                    font.pixelSize: 16
                    verticalAlignment: Text.AlignVCenter
                }

                component Press: Item {
                    id: key
                    property string label
                    property bool primary: false
                    property int transport: -1
                    signal chosen()
                    width: parent.width
                    height: 48
                    opacity: enabled ? 1 : 0.60
                    scale: mouse.pressed && enabled ? 0.98 : 1
                    Rectangle { y: 3; width: parent.width; height: parent.height; radius: 4; color: ui.dark ? "#0f1213" : "#999a94" }
                    Rectangle {
                        anchors.fill: parent
                        radius: 4
                        color: key.primary ? ui.accent : ui.panel
                        border.width: 1
                        border.color: key.primary ? "#c88124" : ui.line
                        Rectangle {
                            anchors.fill: parent
                            radius: parent.radius
                            color: ui.dark || key.primary ? "white" : "black"
                            opacity: mouse.containsMouse && key.enabled ? 0.09 : 0
                        }
                        Row {
                            anchors.centerIn: parent
                            spacing: 10
                            Item {
                                width: 14; height: 16
                                anchors.verticalCenter: parent.verticalCenter
                                visible: key.transport >= 0
                                Canvas {
                                    anchors.fill: parent
                                    visible: key.transport !== 1
                                    property color fill: caption.color
                                    onFillChanged: requestPaint()
                                    onPaint: {
                                        const c = getContext("2d")
                                        c.clearRect(0, 0, width, height)
                                        c.fillStyle = fill
                                        c.beginPath()
                                        c.moveTo(2, 1); c.lineTo(14, 8); c.lineTo(2, 15); c.closePath()
                                        c.fill()
                                    }
                                }
                                Row {
                                    visible: key.transport === 1
                                    anchors.centerIn: parent
                                    spacing: 4
                                    Rectangle { width: 4; height: 14; radius: 1; color: caption.color }
                                    Rectangle { width: 4; height: 14; radius: 1; color: caption.color }
                                }
                            }
                            Label {
                                id: caption
                                font.pixelSize: 16
                                font.bold: true
                                text: key.label
                                color: key.primary ? ui.buttonInk : ui.ink
                            }
                        }
                    }
                    MouseArea {
                        id: mouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: key.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: key.chosen()
                    }
                }

                component Transport: Item {
                    id: keys
                    width: 204; height: 273
                    Repeater {
                        model: 3
                        Press {
                            required property int index
                            y: index * 96
                            width: keys.width; height: 79
                            transport: index
                            label: [ui.tr("Start", "Starten"), ui.tr("Pause", "Pause"), ui.tr("Resume", "Fortsetzen")][index]
                            enabled: ui.page === 9 + index
                            primary: enabled
                            onChosen: app.scene = index === 1 ? 11 : 10
                        }
                    }
                }

                component Links: Column {
                    id: links
                    spacing: 23
                    Repeater {
                        model: ["Twitch", "StreamElements"]
                        Item {
                            required property string modelData
                            width: links.width
                            height: 28
                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                text: parent.modelData
                                font.pixelSize: 16
                                font.weight: Font.Medium
                            }
                            Row {
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 8
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 8; height: 8
                                    radius: 0
                                    color: ui.lost ? ui.muted : ui.good
                                }
                                Label { text: ui.linkState; font.pixelSize: 14; color: ui.lost ? ui.muted : ui.good }
                            }
                        }
                    }
                }

                component Field: Column {
                    id: field
                    property string label
                    property string sample: ""
                    property bool invalid: false
                    width: parent.width
                    spacing: 7
                    Label { text: field.label; font.pixelSize: 14; font.weight: Font.DemiBold }
                    Rectangle {
                        height: 47
                        width: field.width
                        radius: 3
                        color: ui.input
                        border.width: 1
                        border.color: field.invalid ? ui.alert : ui.line
                        Label {
                            x: 15
                            anchors.verticalCenter: parent.verticalCenter
                            font.pixelSize: 16
                            font.family: field.sample ? ui.mono : ui.sans
                            text: field.sample
                        }
                    }
                }

                // Static field illustrations never accept or store input.
                component Form: Column {
                    spacing: 15

                    Label {
                        width: parent.width
                        text: ui.details
                        wrapMode: Text.WordWrap
                        color: ui.error ? ui.alert : ui.muted
                        font.pixelSize: 16
                        lineHeight: 1.15
                    }
                    Field {
                        visible: ui.page < 3
                        label: ui.tr("Server address", "Serveradresse")
                        sample: "DEMO-SERVER"
                        invalid: ui.page === 2
                    }
                    Field {
                        visible: ui.page === 3 || ui.page === 4
                        label: ui.tr("Setup code", "Einrichtungscode")
                        sample: "DEMO-0000-0000"
                        invalid: ui.page === 4
                    }
                    Field {
                        visible: ui.page === 5 || ui.page === 7
                        label: ui.tr("Username", "Benutzername")
                    }
                    Field {
                        visible: ui.page === 5 || ui.page === 7
                        label: ui.tr("Password", "Passwort")
                    }
                    Rectangle {
                        visible: ui.page === 6
                        width: parent.width
                        height: 114
                        color: ui.input
                        border.color: ui.line
                        radius: 3
                        Grid {
                            anchors.centerIn: parent
                            columns: 2
                            columnSpacing: 36
                            rowSpacing: 9
                            Repeater {
                                model: 6
                                Label {
                                    required property int index
                                    text: "DEMO-000" + (index + 1)
                                    font.family: ui.mono
                                    font.pixelSize: 17
                                }
                            }
                        }
                    }
                    Press {
                        visible: ui.page === 6
                        label: saved ? ui.tr("Preview only · no file saved", "Vorschau · keine Datei gespeichert")
                                     : ui.tr("Download codes", "Codes herunterladen")
                        onVisibleChanged: saved = false
                        onChosen: saved = true
                        property bool saved: false
                    }
                    Press {
                        primary: true
                        enabled: ui.page !== 1
                        label: ui.action
                        onChosen: {
                            app.scene = [1, 3, 1, 5, 3, 6, 7, 9, 0][ui.page]
                            if (app.scene === 1) connected.restart()
                        }
                    }
                    Press {
                        visible: ui.page === 7
                        label: ui.tr("Sign in with Twitch", "Mit Twitch anmelden")
                        onChosen: app.scene = 9
                    }
                }

                component Kicker: Label {
                    font.pixelSize: 13
                    font.letterSpacing: 1.6
                    font.capitalization: Font.AllUppercase
                    font.bold: true
                    color: ui.muted
                }

                component Display: Canvas {
                    property string digits: ui.time
                    property bool night: ui.dark
                    onDigitsChanged: requestPaint()
                    onNightChanged: requestPaint()
                    onPaint: {
                        const c = getContext("2d")
                        c.reset()
                        c.scale(width/618, height/150)
                        const lit = night ? "#ffb44d" : "#192f2d"
                        const unlit = night ? "#312921" : "#c7d1b9"
                        const glyphs = ["abcdef", "bc", "abdeg", "abcdg", "bcfg",
                                        "acdfg", "acdefg", "abc", "abcdefg", "abcdfg"]
                        function stroke(segments, id, x, y, angle) {
                            c.save(); c.translate(x, y); c.rotate(angle)
                            c.fillStyle = segments.includes(id) ? lit : unlit
                            c.beginPath()
                            c.moveTo(0,0); c.lineTo(8,-7); c.lineTo(52,-7)
                            c.lineTo(60,0); c.lineTo(52,7); c.lineTo(8,7); c.closePath()
                            c.fill(); c.restore()
                        }
                        for (let i=0; i<digits.length; ++i) {
                            if (digits[i] === ":") {
                                c.fillStyle = lit
                                c.fillRect(8,43,14,14); c.fillRect(8,93,14,14)
                                c.translate(40,0)
                                continue
                            }
                            const segments = digits[i] === "-" ? "g" : glyphs[Number(digits[i])]
                            stroke(segments,"a",11,9,0)
                            stroke(segments,"b",74,12,Math.PI/2)
                            stroke(segments,"c",74,78,Math.PI/2)
                            stroke(segments,"d",11,141,0)
                            stroke(segments,"e",8,78,Math.PI/2)
                            stroke(segments,"f",8,12,Math.PI/2)
                            stroke(segments,"g",11,75,0)
                            c.translate(91,0)
                        }
                    }
                }

                component Plate: Rectangle {
                    radius: 6
                    color: ui.panel
                    border.color: ui.line
                    Repeater {
                        model: 4
                        Rectangle {
                            required property int index
                            x: index % 2 ? parent.width - 18 : 10
                            y: index < 2 ? 10 : parent.height - 18
                            width: 8; height: 8; radius: 4; color: ui.line
                            Rectangle {
                                width: 6; height: 1; anchors.centerIn: parent
                                rotation: 45; color: ui.color
                            }
                        }
                    }
                }

                Row {
                    x: 40; y: 27; spacing: 18
                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 4
                        Repeater {
                            model: [16, 25, 32, 20, 12]
                            Rectangle {
                                required property int modelData
                                anchors.verticalCenter: parent.verticalCenter
                                width: 5; height: modelData; color: ui.dark ? ui.accent : "#c1590b"
                            }
                        }
                    }
                    Label { text: "SUBATHON"; font.pixelSize: 25; font.bold: true; font.letterSpacing: 2 }
                    Kicker {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "/  " + (ui.main ? ui.tr("Control desk", "Steuerpult") : ui.context)
                    }
                }
                Row {
                    anchors.right: parent.right; anchors.rightMargin: 42
                    y: 33; spacing: 12
                    visible: ui.main
                    Rectangle { width: 10; height: 10; anchors.verticalCenter: parent.verticalCenter; color: ui.lost ? ui.alert : ui.good }
                    Kicker { text: ui.server; color: ui.lost ? ui.alert : ui.ink }
                }
                Rectangle { x: 40; y: 81; width: 1020; height: 1; color: ui.line }

                Item {
                    anchors.fill: parent
                    visible: ui.main
                    Plate {
                        x: 40; y: 103; width: 752; height: 321
                        Rectangle {
                            x: 26; y: 24; width: 700; height: 273; radius: 4
                            color: ui.display; border.color: ui.line
                            Kicker { x: 40; y: 24; text: ui.tr("Time left", "Restzeit"); color: ui.lamp }
                            Kicker {
                                anchors.right: parent.right; anchors.rightMargin: 40
                                y: 24; text: "[ " + ui.status + " ]"; color: ui.lamp
                            }
                            Display { x: 41; y: 63; width: 618; height: 150 }
                            Repeater {
                                model: [ui.tr("Hours", "Stunden"), ui.tr("Minutes", "Minuten"), ui.tr("Seconds", "Sekunden")]
                                Kicker {
                                    required property int index
                                    required property string modelData
                                    x: 41 + index*222; y: 233; width: 172
                                    horizontalAlignment: Text.AlignHCenter
                                    color: ui.lamp; text: modelData
                                }
                            }
                        }
                    }
                    Plate {
                        x: 804; y: 103; width: 256; height: 321
                        Transport { x: 26; y: 24 }
                    }
                    Plate {
                        x: 40; y: 436; width: 574; height: 176
                        Kicker { x: 30; y: 23; text: ui.milestone }
                        Label { x: 30; y: 56; text: ui.goal; font.pixelSize: 23; font.bold: true }
                        Label { anchors.right: parent.right; anchors.rightMargin: 30; y: 62; text: ui.score; font.pixelSize: 17 }
                        Row {
                            x: 30; y: 108; spacing: 2
                            Repeater {
                                model: 50
                                Rectangle {
                                    required property int index
                                    width: 8.32; height: 33
                                    color: ui.lost || index >= 37 ? ui.line : ui.dark ? ui.accent : "#bc540e"
                                }
                            }
                        }
                    }
                    Plate {
                        x: 626; y: 436; width: 434; height: 176
                        Kicker { x: 32; y: 23; text: ui.tr("Connections", "Verbindungen") }
                        Links { x: 32; y: 61; width: 370 }
                        Rectangle { x: 32; y: 100; height: 1; width: 370; color: ui.line }
                    }
                }

                Plate {
                    x: 40; y: 103; width: 1020; height: 515
                    visible: !ui.main
                    Rectangle {
                        x: 24; y: 24; width: 393; height: 467; radius: 4
                        color: ui.display; border.color: ui.line
                        Kicker {
                            x: 32; y: 38
                            text: ui.setup ? ui.tr("Step ", "Schritt ") + "0" + ui.step + " / 03" : ui.context
                            color: ui.lamp
                        }
                        Row {
                            x: 32; y: 78; spacing: 5
                            Repeater {
                                model: 3
                                Rectangle {
                                    required property int index
                                    width: 106; height: 5
                                    color: ui.lamp; opacity: !ui.setup || index < ui.step ? 1 : 0.20
                                }
                            }
                        }
                        Label {
                            x: 30; y: 117; width: 333; wrapMode: Text.Wrap
                            text: ui.heading; font.pixelSize: 32; font.bold: true; color: ui.lamp
                        }
                        Row {
                            x: 32; y: 392; spacing: 5
                            Repeater {
                                model: 42
                                Rectangle {
                                    required property int index
                                    width: 3; height: index % 5 === 0 ? 32 : 14
                                    color: ui.lamp
                                }
                            }
                        }
                    }
                    Form { x: 476; width: 480; anchors.verticalCenter: parent.verticalCenter }
                }
            }
        }

        // The charcoal strip belongs to the preview, outside the app design.
        Rectangle {
            y: 650
            width: 1100
            height: 66
            visible: !app.sheet
            color: "#181a20"
            component Switcher: Rectangle {
                property string label
                signal chosen()
                width: 40
                height: 36
                radius: 6
                color: pointer.containsMouse ? "#424754" : "#2a2e38"
                Text {
                    anchors.centerIn: parent
                    text: parent.label
                    color: "white"
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                }
                MouseArea {
                    id: pointer
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: parent.chosen()
                }
            }
            Text {
                x: 28
                anchors.verticalCenter: parent.verticalCenter
                color: "#adb4c6"
                font.pixelSize: 13
                font.letterSpacing: 1.6
                font.bold: true
                text: app.german ? "VORSCHAU   /   RELAY" : "PREVIEW   /   RELAY"
            }
            Switcher { x: 294; y: 15; label: "←"; onChosen: app.move(-1) }
            Text {
                x: 350
                anchors.verticalCenter: parent.verticalCenter
                text: (app.scene + 1) + " / " + app.names.length + "     " + app.names[app.scene]
                font.pixelSize: 15
                color: "white"
            }
            Switcher { x: 625; y: 15; label: "→"; onChosen: app.move(1) }
            Switcher { x: 802; y: 15; width: 116; label: app.german ? "English" : "Deutsch"; onChosen: app.german = !app.german }
            Switcher {
                x: 930; y: 15; width: 142
                label: app.night ? (app.german ? "Hell" : "Light") : (app.german ? "Dunkel" : "Dark")
                onChosen: app.night = !app.night
            }
        }
    }

    // A contact sheet for comparing desktop layouts without the preview controls.
    Timer {
        running: app.sheet
        interval: 600
        onTriggered: board.grabToImage(result => {
            if (!result.saveToFile(Qt.resolvedUrl("preview.png"))) console.error("Could not save preview")
            Qt.quit()
        })
    }
}
