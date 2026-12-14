// Standalone screen study. Only the view switches and timer selection are interactive.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Window

Window {
    id: app
    visible: true
    title: tr2("Layout editor", "Layout-Editor") + "  /  Orbit"
    readonly property bool capture: Qt.application.arguments.includes("render-stills")
    width: capture ? 1440 : Math.min(1440, Screen.width * 0.9, Screen.height * 1.4)
    height: width * 0.625
    color: base
    property int page: 0
    property bool german: false
    property bool dark: true
    readonly property bool selected: page === 1
    readonly property bool preview: page === 2
    function tr2(en, de) { return german ? de : en }
    Shortcut { sequence: "1"; onActivated: app.page = 0 }
    Shortcut { sequence: "2"; onActivated: app.page = 1 }
    Shortcut { sequence: "3"; onActivated: app.page = 2 }
    Shortcut { sequence: "Escape"; onActivated: app.page = 0 }
    Shortcut { sequence: "L"; onActivated: app.german = !app.german }
    Shortcut { sequence: "D"; onActivated: app.dark = !app.dark }

    // Optional local stills for the comparison index.
    Timer {
        id: still
        interval: 450
        running: app.capture
        onTriggered: sheet.grabToImage(function(frame) {
            const name = ["editor", "selection", "preview"][app.page] + ".png"
            if (!frame.saveToFile(Qt.resolvedUrl(name))) {
                console.error("Could not write " + name)
                Qt.exit(1)
                return
            }
            if (app.page === 2) {
                Qt.quit()
                return
            }
            app.page++
            app.german = app.selected
            app.dark = !app.selected
            still.restart()
        })
    }

    component Label: Text {
        color: app.ink
        font.family: "Noto Sans"
        font.pixelSize: 15
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
    }

    component Hit: MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
    }

    component Glyph: Canvas {
        required property string symbol
        property color tint: app.ink
        width: 20
        height: width
        onTintChanged: requestPaint()
        onSymbolChanged: requestPaint()
        onPaint: {
            const c = getContext("2d")
            c.reset()
            c.scale(width / 24, height / 24)
            c.strokeStyle = tint
            c.fillStyle = tint
            c.lineWidth = 1.8
            c.lineCap = "round"
            c.lineJoin = "round"
            function line(...p) {
                c.beginPath()
                c.moveTo(p[0], p[1])
                for (let i = 2; i < p.length; i += 2) c.lineTo(p[i], p[i+1])
                c.stroke()
            }
            function circle(x,y,r) {
                c.beginPath()
                c.arc(x,y,r,0,Math.PI*2)
                c.stroke()
            }
            switch (symbol) {
            case "stack": line(2,7,12,2,22,7,12,12,2,7); line(2,12,12,17,22,12); line(2,17,12,22,22,17); break
            case "clock": circle(12,12,9); line(12,6,12,12,16,14); break
            case "bar": c.strokeRect(2,8,20,8); c.fillRect(5,11,9,2); break
            case "text": line(5,7,5,4,19,4,19,7); line(12,4,12,20); line(9,20,15,20); break
            case "art": c.strokeRect(3,4,18,16); circle(8,9,1.5); line(3,18,9,13,12,16,17,10,21,15); break
            case "lock": c.strokeRect(5,10,14,11); c.beginPath(); c.arc(12,9,4.5,Math.PI,2*Math.PI); c.stroke(); break
            case "eye": c.beginPath(); c.moveTo(2,12); c.bezierCurveTo(7,2,17,2,22,12); c.bezierCurveTo(17,22,7,22,2,12); c.stroke(); circle(12,12,3); break
            case "add": line(5,12,19,12); line(12,5,12,19); break
            case "undo": line(8,4,3,9,8,14); c.beginPath(); c.moveTo(4,9); c.lineTo(15,9); c.bezierCurveTo(23,9,23,20,15,20); c.lineTo(12,20); c.stroke(); break
            case "frame": c.strokeRect(2,5,20,14); break
            case "left": line(4,3,4,21); c.fillRect(7,6,14,4); c.fillRect(7,14,9,4); break
            case "middle": line(12,2,12,22); c.fillRect(3,6,18,4); c.fillRect(6,14,12,4); break
            case "right": line(20,3,20,21); c.fillRect(3,6,14,4); c.fillRect(8,14,9,4); break
            case "pointer": line(4,3,20,13,13,14,10,21,4,3); break
            case "down": line(6,9,12,15,18,9); break
            case "back": line(10,5,3,12,10,19); line(4,12,21,12); break
            case "sun": circle(12,12,5); for(let i=0;i<8;++i){c.translate(12,12); c.rotate(Math.PI/4); c.translate(-12,-12); line(12,2,12,3.5)} break
            case "moon": c.beginPath(); c.moveTo(11,3); c.bezierCurveTo(-4,6,4,28,18,19); c.lineTo(21,15); c.bezierCurveTo(12,19,7,10,11,3); c.stroke(); break
            case "snap": line(3,3,3,13); c.beginPath(); c.arc(12,13,9,0,Math.PI); c.stroke(); line(21,13,21,3,15,3,15,13); c.beginPath(); c.arc(12,13,3,0,Math.PI); c.stroke(); line(9,13,9,3,3,3); line(3,8,9,8); line(15,8,21,8); break
            }
        }
    }

    readonly property color base: dark ? "#191a21" : "#e9ebf1"
    readonly property color panel: dark ? "#23242e" : "#ffffff"
    readonly property color well: dark ? "#30313d" : "#f1f2f7"
    readonly property color ink: dark ? "#f1f1fa" : "#202132"
    readonly property color soft: dark ? "#acafc0" : "#62657b"
    readonly property color rule: dark ? "#383945" : "#d9dce6"
    readonly property color accent: dark ? "#b7a2ff" : "#6644c5"
    readonly property color wash: dark ? "#42385f" : "#eee9ff"
    readonly property color handle: "#91eeff"
    readonly property var box: [440, 338, 1040, 280]
    readonly property var layers: [tr2("Main timer","Haupttimer"), tr2("Progress","Fortschritt"), tr2("Caption","Beschriftung"), tr2("Peaks","Gipfel")]

    component Tool: Rectangle {
        property string icon: ""
        property string caption: ""
        property bool hot: false
        property bool active: false
        height: 38
        radius: 7
        width: caption ? body.width + 28 : 38
        color: hot ? "#7753d6" : active ? app.wash : "transparent"
        Row {
            id: body
            anchors.centerIn: parent
            spacing: 9
            Glyph {
                visible: parent.parent.icon !== ""
                symbol: parent.parent.icon
                tint: words.color
                anchors.verticalCenter: parent.verticalCenter
            }
            Label {
                id: words
                text: parent.parent.caption
                visible: text.length > 0
                color: parent.parent.hot ? "white" : parent.parent.active ? app.accent : app.ink
                font.weight: Font.DemiBold
                font.pixelSize: 14
            }
        }
    }
    component Divider: Rectangle { width: parent.width; height: 1; color: app.rule }
    component Minor: Label { color: app.soft; font.pixelSize: 14 }
    component Field: Rectangle {
        property string name: ""
        required property string value
        height: 40
        width: 118
        radius: 6
        color: app.well
        Minor { x: 12; height: parent.height; text: parent.name }
        Label { x: parent.name ? 43 : 12; height: parent.height; text: parent.value }
    }

    component Scene: Item {
        height: width * 9 / 16
        Item {
            width: 1920
            height: 1080
            scale: parent.width / width
            transformOrigin: Item.TopLeft
            // The painted backdrop represents a single locked image layer.
            Canvas {
                anchors.fill: parent
                onPaint: {
                    const c = getContext("2d")
                    c.reset()
                    function disk(x,y,r,col) {
                        c.fillStyle = col
                        c.beginPath()
                        c.arc(x,y,r,0,Math.PI*2)
                        c.fill()
                    }
                    function poly(col,...p) {
                        c.fillStyle = col
                        c.beginPath()
                        c.moveTo(p[0],p[1])
                        for (let i=2; i<p.length; i+=2) c.lineTo(p[i],p[i+1])
                        c.closePath()
                        c.fill()
                    }
                    const sky = c.createLinearGradient(0,0,0,950)
                    sky.addColorStop(0,"#161344")
                    sky.addColorStop(.48,"#624ea6")
                    sky.addColorStop(.77,"#fb8b9c")
                    sky.addColorStop(1,"#ffcf8d")
                    c.fillStyle = sky
                    c.fillRect(0,0,1920,1080)
                    let seed = 414
                    function rnd() { seed = seed*16807 % 2147483647; return seed/2147483647 }
                    for(let i=0;i<290;i++) {
                        let x = rnd()*1920, y = rnd()*650
                        const r = rnd()*2+.7
                        if (x>420 && x<1500 && y>190 && y<640) continue
                        disk(x,y,r,"#dbd2ff")
                        if (i%22===0) poly("#fff6ed",x-12,y,x-2,y-2,x,y-14,x+2,y-2,x+12,y,x+2,y+2,x,y+14,x-2,y+2)
                    }
                    const glow = c.createRadialGradient(960,946,0,960,946,520)
                    glow.addColorStop(0,"#ffedbd")
                    glow.addColorStop(1,"rgba(255,147,132,0)")
                    c.fillStyle = glow
                    c.fillRect(0,400,1920,680)
                    disk(960,985,210,"#fff2bf")
                    // Fractured ridgelines and the sunlit faces of the nearest peaks.
                    function ridge(col,points,rough) {
                        let p = [0,1080]
                        for(let i=2;i<points.length;i+=2) {
                            for(let j=0;j<12;j++) {
                                const t=j/12
                                p.push(points[i-2]*(1-t)+points[i]*t,points[i-1]*(1-t)+points[i+1]*t+rnd()*rough)
                            }
                        }
                        poly(col,...p,1920,points[points.length-1],1920,1080)
                    }
                    ridge("#a55889",[0,512,270,653,370,610,620,810,702,765,955,918,1220,778,1310,819,1550,602,1680,666,1920,460],21)
                    ridge("#623878",[0,434,142,566,226,547,402,732,462,694,646,831,744,835,906,928,1158,930,1390,780,1490,799,1774,509,1920,615],19)
                    poly("#bb6792",226,553,302,695,282,639,395,739,306,623)
                    poly("#b66191",1774,514,1706,632,1640,668,1678,641,1557,745)
                    ridge("#382662",[0,562,260,784,319,737,500,890,678,908,945,988,1180,963,1471,832,1540,852,1760,699,1920,663],14)
                    ridge("#201944",[0,725,400,939,615,950,878,1030,1204,996,1680,871,1920,735],13)
                    for(let i=0;i<340;i++){
                        const x = rnd()*1920, k = Math.abs(x-960)/960
                        const y = 1112-k*k*310, h = 20+rnd()*155*k*k
                        for(let j=0;j<4;j++){
                            const w = h*(.09+.023*j), b = y-h*(.57-.22*j)
                            poly("#121230",x-w,b,x,b-h*.45,x+w,b)
                        }
                    }
                    ridge("#121230",[0,794,270,941,620,1060,940,1080,1400,1020,1800,879,1920,800],7)
                }
            }
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                y: 218
                text: app.tr2("TIME REMAINING","VERBLEIBENDE ZEIT")
                color: "#f1e8ff"; font.pixelSize: 44; font.letterSpacing: 12; font.bold: true
            }
            Rectangle {
                x: 510; y: 686; width: 900; height: 31; radius: 16
                color: "#5e417b"
                Rectangle { width: parent.width * .65; height: parent.height; radius: 16; color: "#ffde9d" }
            }
            Hit { onClicked: if (!app.preview) app.page = 0; cursorShape: Qt.ArrowCursor }
            Item {
                x: app.box[0]; y: app.box[1]; width: app.box[2]; height: app.box[3]
                Label {
                    anchors.centerIn: parent
                    text: "04:26:18"
                    font.pixelSize: 228; font.bold: true; color: "#ffffff"
                }
                Hit { enabled: !app.preview; onClicked: app.page = 1 }
                Rectangle {
                    visible: app.selected
                    anchors.fill: parent
                    color: "transparent"
                    border.color: app.handle
                    border.width: 4
                    Repeater {
                        model: [0,1,2,3,5,6,7,8]
                        Rectangle {
                            required property int modelData
                            width: 21; height: 21
                            x: (modelData % 3) * parent.width / 2 - width / 2
                            y: Math.floor(modelData / 3) * parent.height / 2 - height / 2
                            color: "white"
                            border.width: 4
                            border.color: app.handle
                        }
                    }
                }
            }
        }
    }
    Item {
        id: sheet
        anchors.centerIn: parent
        width: 1440; height: 900
        scale: Math.min(app.width / width, app.height / height)
        Rectangle { anchors.fill: parent; color: app.base }

        Rectangle {
            width: parent.width; height: 74; color: app.panel
            Rectangle {
                x: 22; y: 17; width: 40; height: 40; radius: 11; color: app.wash
                Glyph { anchors.centerIn: parent; symbol: "stack"; tint: app.accent; width: 24 }
            }
            Row {
                x: 78; height: parent.height; spacing: 17
                Label { height: parent.height; text: app.tr2("Layout editor","Layout-Editor"); color: app.soft }
                Minor { height: parent.height; text: "/" }
                Label { height: parent.height; text: app.tr2("Afterglow","Abendrot"); font.pixelSize: 19; font.bold: true }
                Rectangle {
                    width: badge.width + 20; height: 26; radius: 13; color: app.well
                    anchors.verticalCenter: parent.verticalCenter
                    Minor { id: badge; anchors.centerIn: parent; text: app.tr2("Draft","Entwurf"); font.pixelSize: 13 }
                }
            }
            Row {
                anchors.right: parent.right; anchors.rightMargin: 22; y: 18; spacing: 10
                Tool { caption: app.tr2("EN","DE"); Hit { onClicked: app.german = !app.german } }
                Tool { icon: app.dark ? "sun" : "moon"; Hit { onClicked: app.dark = !app.dark } }
                Tool {
                    icon: app.preview ? "back" : "eye"; hot: true
                    caption: app.preview ? app.tr2("Back to editor","Zum Editor") : app.tr2("Preview","Vorschau")
                    Hit { onClicked: app.page = app.preview ? 0 : 2 }
                }
            }
            Divider { y: 73 }
        }
        Item {
            visible: !app.preview
            y: 74; width: parent.width; height: 826
            Rectangle {
                width: 244; height: parent.height; color: app.panel
                Label { x: 22; y: 24; text: app.tr2("Layers","Ebenen"); font.bold: true; font.pixelSize: 17 }
                Minor { x: 207; y: 27; text: "4" }
                Column {
                    x: 12; y: 70; spacing: 4
                    Repeater {
                        model: 4
                        Rectangle {
                            required property int index
                            width: 220; height: 50; radius: 7
                            color: !index && app.selected ? app.wash : "transparent"
                            Glyph { x: 11; y: 15; symbol: ["clock","bar","text","art"][parent.index]; tint: layer.color }
                            Label {
                                id: layer
                                x: 43; height: 50; text: app.layers[parent.index]
                                color: !parent.index && app.selected ? app.accent : app.ink
                                font.weight: !parent.index && app.selected ? Font.Bold : Font.Medium
                            }
                            Glyph { visible: parent.index === 3; x: 163; y: 17; width: 16; symbol: "lock"; tint: app.soft }
                            Glyph { x: 190; y: 16; width: 18; symbol: "eye"; tint: app.soft }
                            Hit { enabled: !parent.index; onClicked: app.page = 1 }
                        }
                    }
                }
                Divider { y: 307 }
                Tool { x: 10; y: 320; icon: "add"; caption: app.tr2("Add element","Element hinzufügen") }
            }
            Item {
                x: 245; width: 905; height: parent.height
                Hit { cursorShape: Qt.ArrowCursor; onClicked: app.page = 0 }
                Rectangle {
                    width: parent.width; height: 64; color: app.panel
                    Row {
                        x: 16; y: 13; spacing: 7
                        Tool { icon: "undo" }
                        Tool { icon: "undo"; opacity: .42; transform: Scale { origin.x: 19; xScale: -1 } }
                        Rectangle { y: 6; height: 26; width: 1; color: app.rule }
                        Tool { icon: "pointer"; active: true }
                        Tool { icon: "text" }
                        Tool { icon: "art" }
                        Rectangle { y: 6; height: 26; width: 1; color: app.rule }
                        Repeater {
                            model: ["left","middle","right"]
                            Tool { required property string modelData; icon: modelData; opacity: app.selected ? 1 : .42 }
                        }
                    }
                    Tool { anchors.right: parent.right; anchors.rightMargin: 16; y: 13; icon: "snap"; active: true; caption: app.tr2("Snap","Einrasten") }
                }
                Canvas {
                    y: 65; width: parent.width; height: 761
                    property color dot: app.dark ? "#393944" : "#c9ccd9"
                    onDotChanged: requestPaint()
                    onPaint: {
                        const c = getContext("2d")
                        c.fillStyle = dot
                        for(let i=12;i<width;i+=22) for(let j=12;j<height;j+=22) c.fillRect(i,j,2,2)
                    }
                }
                Minor { x: 40; y: 166; text: app.tr2("Canvas","Leinwand") + "   ·   1920 × 1080" }
                Minor { anchors.right: parent.right; anchors.rightMargin: 40; y: 166; text: "16:9" }
                Rectangle { x: 37; y: 209; width: 832; height: 467; color: "#22000000"; radius: 3 }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter; y: 750
                    width: 178; height: 44; radius: 9; color: app.panel
                    Row {
                        anchors.centerIn: parent; spacing: 18
                        Label { text: "−"; font.pixelSize: 18 }
                        Label { text: "43 %"; height: 24 }
                        Label { text: "+"; font.pixelSize: 18 }
                        Glyph { y: 2; symbol: "frame" }
                    }
                }
            }
            Rectangle {
                x: 1151; width: 289; height: parent.height; color: app.panel
                Label { x: 22; y: 24; text: app.tr2("Properties","Eigenschaften"); font.bold: true; font.pixelSize: 17 }
                Divider { y: 68 }
                Row {
                    x: 22; y: 96; spacing: 12
                    Glyph { symbol: app.selected ? "clock" : "frame"; tint: app.accent; width: 24 }
                    Label { text: app.selected ? app.layers[0] : app.tr2("Canvas","Leinwand"); font.pixelSize: 17; font.weight: Font.DemiBold }
                }
                Column {
                    x: 22; y: 154; spacing: 14
                    Minor { text: app.selected ? app.tr2("Position & size","Position & Größe") : app.tr2("Size in pixels","Größe in Pixeln") }
                    Row {
                        spacing: 9; visible: app.selected
                        Field { name: "X"; value: app.box[0] }
                        Field { name: "Y"; value: app.box[1] }
                    }
                    Row {
                        spacing: 9
                        Field { name: app.tr2("W","B"); value: app.selected ? app.box[2] : "1920" }
                        Field { name: "H"; value: app.selected ? app.box[3] : "1080" }
                    }
                    Item { height: 6; width: 1 }
                    Divider { width: 245 }
                    Item { height: 2; width: 1 }
                    Minor { text: app.selected ? app.tr2("Data source","Datenquelle") : app.tr2("Scaling","Skalierung") }
                    Field {
                        width: 245
                        value: app.selected ? app.tr2("Main timer","Haupttimer") : app.tr2("Fit to frame","Einpassen")
                        Glyph { x: 209; y: 10; symbol: "down"; tint: app.soft }
                    }
                    Minor { text: app.selected ? app.tr2("Format","Format") : app.tr2("Frame rate","Bildrate") }
                    Field { width: 245; value: app.selected ? "hh:mm:ss" : "60 FPS" }
                    Item { height: 6; width: 1 }
                    Divider { width: 245 }
                    Minor { text: app.selected ? app.tr2("Typography","Schrift") : app.tr2("Aspect ratio","Seitenverhältnis") }
                    Field { width: 245; value: app.selected ? "Noto Sans" : "16:9" }
                    Row {
                        visible: app.selected; spacing: 9
                        Field { value: app.tr2("Bold","Fett") }
                        Field { value: "228 px" }
                    }
                    Field {
                        visible: app.selected; width: 245; name: " "; value: "#FFFFFF"
                        Rectangle { x: 12; y: 10; width: 20; height: 20; radius: 4; color: "white"; border.color: app.rule }
                    }
                }
            }
        }
        Scene { x: app.preview ? 40 : 285; y: app.preview ? 104 : 276; width: app.preview ? 1360 : 825 }
    }
}
