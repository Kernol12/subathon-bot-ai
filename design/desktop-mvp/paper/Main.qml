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
    title: "Paper  /  Subathon  ·  " + names[scene]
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
                readonly property int page: app.sheet ? [10, 6, 7, 11][index] : app.scene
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

                color: dark ? "#28221f" : "#fff8e6"
                readonly property string sans: "sans-serif"
                readonly property string mono: "monospace"
                readonly property string serif: "Liberation Serif"
                readonly property color ink: dark ? "#fff1d5" : "#32271e"
                readonly property color muted: dark ? "#d2c1af" : "#685849"
                readonly property color line: ink
                readonly property color input: dark ? "#39302c" : "#fffdf4"
                readonly property color good: dark ? "#b9de9e" : "#3b652f"
                readonly property color alert: dark ? "#ff997b" : "#ab3322"
                readonly property color accent: dark ? "#ff936d" : "#fc805c"
                readonly property color buttonInk: "#2b1a11"
                readonly property color sun: "#ffc251"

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
                    opacity: enabled ? 1 : 0.57
                    scale: mouse.pressed && enabled ? 0.98 : 1
                    Rectangle { visible: key.enabled; x: 3; y: 3; width: parent.width; height: parent.height; radius: 5; color: ui.ink }
                    Rectangle {
                        anchors.fill: parent
                        radius: 5
                        color: key.primary ? ui.accent : ui.color
                        border.width: 1.6
                        border.color: ui.line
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
                    width: 494; height: 50
                    Repeater {
                        model: 3
                        Press {
                            required property int index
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
                    spacing: 12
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
                        radius: 4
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
                    spacing: 13
                    Title {
                        text: ui.heading; width: parent.width
                        font.pixelSize: 38; wrapMode: Text.WordWrap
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
                        radius: 4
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

                component Title: Label {
                    font.family: ui.serif
                    font.pixelSize: 41
                    font.bold: true
                }

                component Seaside: Canvas {
                    width: 400; height: 326
                    property color stroke: ui.ink
                    property bool rest: ui.page === 11 || ui.lost
                    onRestChanged: requestPaint()
                    onStrokeChanged: requestPaint()
                    onPaint: {
                        const c = getContext("2d")
                        c.reset(); c.scale(width/400, height/326)
                        c.lineWidth = 2.3; c.lineCap = "round"; c.strokeStyle = stroke
                        function dot(x,y,r,fill) {
                            c.fillStyle = fill
                            c.beginPath(); c.arc(x,y,r,0,Math.PI*2); c.fill()
                        }
                        function line(x,y,xx,yy) {
                            c.beginPath(); c.moveTo(x,y); c.lineTo(xx,yy); c.stroke()
                        }
                        c.save(); c.translate(205,145)
                        for (let i=0; i<36; ++i) {
                            line(0,105,0,i%2 ? 118 : 136)
                            c.rotate(Math.PI/18)
                        }
                        dot(0,0,94,ui.sun)
                        c.stroke()
                        c.strokeStyle = "#352416"
                        for (const x of [-27,18]) {
                            if (rest) {
                                c.beginPath(); c.arc(x,-12,9,0,Math.PI); c.stroke()
                            } else {
                                c.fillStyle = "#352416"; c.beginPath(); c.ellipse(x-4,-24,9,25); c.fill()
                            }
                        }
                        c.beginPath(); c.arc(-4,1,35,0.45,Math.PI-0.45); c.stroke()
                        dot(-55,11,9,"#f17c56"); dot(46,11,9,"#f17c56")
                        c.restore()
                        function bird(x,y,s) {
                            c.beginPath(); c.moveTo(x-19*s,y-8*s)
                            c.quadraticCurveTo(x-2*s,y-7*s,x,y+5*s)
                            c.quadraticCurveTo(x+3*s,y-7*s,x+17*s,y-12*s)
                            c.stroke()
                        }
                        bird(49,122,0.8); bird(65,77,0.6); bird(367,170,1)
                        for (let i=0; i<5; ++i) {
                            c.beginPath()
                            const a = i*22, b=400-a, y=210+i*20
                            for(let x=a; x<=b; x+=2) {
                                const cy = y+7*Math.sin((x+i*9)*0.058)
                                if(x===a) c.moveTo(x,cy); else c.lineTo(x,cy)
                            }
                            if (i === 0) {
                                c.lineTo(b,326); c.lineTo(a,326)
                                c.fillStyle = ui.color; c.fill()
                                c.beginPath()
                                c.moveTo(0,y)
                                for (let x=2; x<=400; x+=2) c.lineTo(x,y+7*Math.sin(x*0.058))
                            }
                            c.stroke()
                        }
                    }
                }

                Title {
                    x: 58; y: 24
                    text: "Subathon"
                    font.italic: true; font.letterSpacing: -1.5
                }
                Row {
                    anchors.right: parent.right; anchors.rightMargin: 58
                    y: 43; spacing: 10
                    Rectangle {
                        visible: ui.main
                        width: 10; height: 10; radius: 5
                        color: ui.lost ? ui.alert : ui.good
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Label {
                        font.pixelSize: 17; font.family: ui.serif; font.italic: true
                        text: ui.main ? ui.server : ui.context
                        color: ui.lost ? ui.alert : ui.ink
                    }
                }
                Rectangle { x: 58; y: 87; height: 3; width: 984; color: ui.ink }
                Rectangle { x: 58; y: 94; height: 1; width: 984; color: ui.ink }
                Rectangle { x: 58; y: 606; height: 2; width: 984; color: ui.ink }

                Item {
                    anchors.fill: parent
                    visible: ui.main
                    Kicker { x: 59; y: 146; text: ui.tr("Time left", "Restzeit"); color: ui.ink }
                    Label {
                        x: 196; y: 137; font.family: ui.serif; font.italic: true
                        text: "—  " + ui.status; color: ui.alert; font.pixelSize: 25
                    }
                    Title {
                        x: 52; y: 172; height: 139
                        text: ui.time
                        font.pixelSize: 127; font.letterSpacing: -5
                    }
                    Transport { x: 58; y: 337 }
                    Seaside { x: 628; y: 119 }
                    Rectangle { x: 58; y: 440; width: 984; height: 1; color: ui.ink }
                    Rectangle { x: 607; y: 440; width: 1; height: 166; color: ui.ink }
                    Kicker { x: 58; y: 465; text: ui.milestone }
                    Title { x: 58; y: 495; text: ui.goal; font.pixelSize: 31 }
                    Label {
                        anchors.right: parent.right; anchors.rightMargin: 542; y: 501
                        font.family: ui.serif; font.pixelSize: 22; text: ui.score
                    }
                    Rectangle {
                        x: 58; y: 551; width: 500; height: 19; radius: 10
                        border.color: ui.ink; border.width: 2; color: "transparent"
                        Rectangle {
                            visible: !ui.lost
                            x: 4; y: 4; width: (parent.width - 8) * 0.74
                            height: 11; radius: 6; color: ui.accent
                        }
                    }
                    Kicker { x: 653; y: 465; text: ui.tr("Connections", "Verbindungen") }
                    Links { x: 653; y: 497; width: 389 }
                }

                Item {
                    anchors.fill: parent
                    visible: !ui.main
                    Form { x: 60; width: 473; anchors.verticalCenter: parent.verticalCenter; anchors.verticalCenterOffset: 25 }
                    Rectangle { x: 585; y: 95; width: 1; height: 511; color: ui.ink }
                    Seaside { x: 626; y: ui.setup ? 166 : 195; width: 380; height: 312 }
                    Label {
                        x: 599; y: 499; width: 434
                        horizontalAlignment: Text.AlignHCenter
                        font.family: ui.serif; font.italic: true; font.pixelSize: 24
                        visible: ui.setup
                        text: ui.tr("Step ", "Schritt ") + ui.step + ui.tr(" of 3", " von 3")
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
                text: app.german ? "VORSCHAU   /   PAPER" : "PREVIEW   /   PAPER"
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
