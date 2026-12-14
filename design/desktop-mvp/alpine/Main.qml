import QtQuick
import QtQuick.Window

// Standalone presentation. All controls select illustrated states only.
Window {
    id: app
    readonly property bool sheet: Qt.application.arguments.includes("sheet")
    property int scene: 10
    property bool german: false
    property bool night: false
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
    title: "Alpine  /  Subathon  ·  " + names[scene]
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
                readonly property int page: app.sheet ? [10, 3, 7, 11][index] : app.scene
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

                color: dark ? "#0d1526" : "#f1f5fc"
                readonly property string sans: "sans-serif"
                readonly property string mono: "monospace"
                readonly property color panel: dark ? "#172238" : "#ffffff"
                readonly property color ink: dark ? "#f2f6ff" : "#132749"
                readonly property color muted: dark ? "#afbfdb" : "#4c6080"
                readonly property color line: dark ? "#374966" : "#ccd7e9"
                readonly property color input: dark ? "#111d33" : "#f7f9fc"
                readonly property color good: dark ? "#63dfbd" : "#00765e"
                readonly property color alert: dark ? "#ff988a" : "#ae2734"
                readonly property color accent: dark ? "#90b6ff" : "#235ad7"
                readonly property color buttonInk: dark ? "#0c2142" : "white"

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
                    property bool hero: false
                    property int transport: -1
                    signal chosen()
                    width: parent.width
                    height: 48
                    opacity: enabled ? 1 : 0.70
                    scale: mouse.pressed && enabled ? 0.98 : 1

                    Rectangle {
                        anchors.fill: parent
                        radius: 10
                        color: key.hero ? (key.primary ? "white" : "#183f98") : (key.primary ? ui.accent : ui.panel)
                        border.width: key.primary ? 0 : 1
                        border.color: key.hero ? "#85afff" : ui.line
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
                                color: key.hero ? (key.primary ? "#1947b0" : "white") : (key.primary ? ui.buttonInk : ui.ink)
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
                    width: 444; height: 50
                    Repeater {
                        model: 3
                        Press {
                            required property int index
                            hero: true
                            x: index * (width + 12)
                            width: (keys.width - 24) / 3
                            height: keys.height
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
                    spacing: 20
                    Repeater {
                        model: ["Twitch", "StreamElements"]
                        Item {
                            required property string modelData
                            width: links.width
                            height: 24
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
                                    radius: 4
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
                        radius: 9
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
                    spacing: 17
                    Label {
                    width: parent.width
                    text: ui.heading
                    wrapMode: Text.WordWrap
                    font.pixelSize: 34
                    font.bold: true
                }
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
                        radius: 9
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

                component Range: Rectangle {
                    id: range
                    property bool portrait: false
                    radius: portrait ? 0 : 22
                    gradient: Gradient {
                        GradientStop { position: 0; color: ui.dark ? "#18285b" : "#2354ce" }
                        GradientStop { position: 1; color: ui.dark ? "#4060ad" : "#6297ff" }
                    }
                    Canvas {
                        anchors.fill: parent
                        property bool night: ui.dark
                        onNightChanged: requestPaint()
                        onPaint: {
                            const c = getContext("2d")
                            const w = width, h = height, p = range.portrait
                            const r = range.radius
                            c.reset()
                            c.beginPath()
                            c.moveTo(r,0); c.lineTo(w-r,0); c.arcTo(w,0,w,r,r)
                            c.lineTo(w,h-r); c.arcTo(w,h,w-r,h,r)
                            c.lineTo(r,h); c.arcTo(0,h,0,h-r,r); c.lineTo(0,r); c.arcTo(0,0,r,0,r)
                            c.closePath(); c.clip()
                            const sx = p ? w*0.70 : w*0.81, sy = p ? h*0.60 : h*0.34
                            c.fillStyle = night ? "#dcf1ff" : "#ffdb92"
                            c.beginPath(); c.arc(sx, sy, p ? 57 : 49, 0, 2*Math.PI); c.fill()
                            c.strokeStyle = "#ffffff"; c.globalAlpha = 0.18
                            for (let i = 1; i < 8; ++i) {
                                c.beginPath(); c.arc(sx, sy, 52 + i*17, 0, 2*Math.PI); c.stroke()
                            }
                            c.globalAlpha = 1
                            if (night) {
                                for (let j = 1; j < 44; ++j)
                                    c.fillRect(w * ((j * 191 % 233) / 233), (j * 97 % 197) * (p ? 1.9 : 0.7), 1.6, 1.6)
                            }
                            c.translate(p ? -w*0.12 : w*0.45, p ? h*0.48 : 0)
                            c.scale((p ? w*1.25 : w*0.55)/560, (p ? h*0.52 : h)/300)
                            function shape(fill, coords) {
                                c.fillStyle = fill; c.beginPath()
                                c.moveTo(coords[0], coords[1])
                                for (let k=2; k<coords.length; k+=2) c.lineTo(coords[k],coords[k+1])
                                c.closePath(); c.fill()
                            }
                            shape(night ? "#637ecc" : "#8ebeff", [0,295, 112,182, 153,195, 243,131, 278,159, 374,99, 464,163, 565,48, 565,310, 0,310])
                            shape(night ? "#33488e" : "#477feb", [0,310, 86,240, 161,169, 197,176, 295,73, 364,151, 402,173, 497,96, 565,126, 565,310])
                            shape("#ebf5ff", [222,150, 295,73, 364,151, 316,125, 322,143, 285,115, 269,133, 271,118])
                            shape(night ? "#1f3270" : "#1c50bc", [0,310, 163,217, 198,222, 298,161, 346,191, 484,140, 565,165, 565,310])
                            shape(night ? "#111f4b" : "#143889", [-48,310, 102,279, 235,227, 288,241, 405,203, 470,210, 565,153, 565,310])
                            for (let j=0; j<55; ++j) {
                                const x = j*11, y = 308 - x*0.18 + 8*Math.sin(j*0.28)
                                const size = 14+(j*13%19)
                                shape(night ? "#0c1638" : "#102e75", [x-11,y+9, x,y-size, x+11,y+9])
                                c.fillRect(x-7,y+4,15,140)
                            }
                        }
                    }
                }

                component Wordmark: Row {
                    spacing: 12
                    Canvas {
                        width: 38; height: 32
                        property color tint: ui.main ? ui.accent : "white"
                        onTintChanged: requestPaint()
                        onPaint: {
                            const c = getContext("2d")
                            c.reset()
                            c.fillStyle = tint
                            c.beginPath()
                            c.moveTo(0,28); c.lineTo(14,3); c.lineTo(19,12); c.lineTo(10,28)
                            c.closePath(); c.fill()
                            c.beginPath()
                            c.moveTo(14,28); c.lineTo(26,7); c.lineTo(38,28)
                            c.closePath(); c.fill()
                        }
                    }
                    Label { text: "Subathon"; font.pixelSize: 25; font.bold: true; color: ui.main ? ui.ink : "white" }
                }

                Item {
                    anchors.fill: parent
                    visible: ui.main
                    Wordmark { x: 56; y: 36 }
                    Row {
                        anchors.right: parent.right; anchors.rightMargin: 56
                        y: 44; spacing: 10
                        Rectangle { width: 9; height: 9; radius: 5; color: ui.lost ? ui.alert : ui.good; anchors.verticalCenter: parent.verticalCenter }
                        Label { text: ui.server; color: ui.lost ? ui.alert : ui.muted; font.weight: Font.DemiBold }
                    }
                    Range {
                        x: 56; y: 104; width: 988; height: 294
                        Kicker {
                            x: 42; y: 36; color: "white"
                            text: ui.tr("Time left", "Restzeit") + "   /   " + ui.status
                        }
                        Label {
                            x: 36; y: 60; height: 122
                            text: ui.time
                            font.pixelSize: 94; font.bold: true; font.letterSpacing: -3
                            color: "white"
                        }
                        Transport { x: 42; y: 205; width: 472 }
                    }
                    Rectangle {
                        x: 56; y: 422; width: 536; height: 184
                        radius: 21; color: ui.panel
                        Kicker { x: 32; y: 28; text: ui.milestone }
                        Label { x: 32; y: 63; text: ui.goal; font.bold: true; font.pixelSize: 27 }
                        Label {
                            anchors.right: parent.right; anchors.rightMargin: 32
                            y: 71; text: ui.score; color: ui.accent; font.pixelSize: 18; font.bold: true
                        }
                        Rectangle {
                            x: 32; y: 125; width: 472; height: 15; radius: 8
                            color: ui.dark ? "#32415e" : "#e5ecfa"
                            Rectangle {
                                width: ui.lost ? 0 : parent.width * 0.74
                                height: parent.height; radius: 8; color: ui.accent
                            }
                        }
                    }
                    Rectangle {
                        x: 616; y: 422; width: 428; height: 184
                        radius: 21; color: ui.panel
                        Kicker { x: 32; y: 28; text: ui.tr("Connections", "Verbindungen") }
                        Links { x: 32; y: 66; width: 364 }
                    }
                }

                Item {
                    anchors.fill: parent
                    visible: !ui.main
                    Range {
                        portrait: true
                        width: 454; height: 650
                        Wordmark { x: 48; y: 45 }
                        Kicker { x: 48; y: 178; color: "#ebf2ff"; text: "Desktop" }
                        Label { x: 46; y: 207; font.pixelSize: 40; font.bold: true; color: "white"; text: ui.context }
                        Row {
                            visible: ui.setup
                            x: 48; y: 282; spacing: 8
                            Repeater {
                                model: 3
                                Rectangle {
                                    required property int index
                                    width: 67; height: 5; radius: 3; color: "white"
                                    opacity: index < ui.step ? 1 : 0.32
                                }
                            }
                        }
                    }
                    Rectangle {
                        x: 454; width: 646; height: 650; color: ui.panel
                        Form { width: 440; anchors.centerIn: parent }
                    }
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
                text: app.german ? "VORSCHAU   /   ALPINE" : "PREVIEW   /   ALPINE"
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
