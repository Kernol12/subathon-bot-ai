// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// The window of a mock-up: the design above, a slim strip to look through the screens below.
// The strip is not part of the design.
Window {
    id: frame
    default property alias content: stage.data
    readonly property bool typing: activeFocusItem instanceof TextInput
    readonly property var words: Application.arguments
    readonly property string folder: (words.find(w => w.startsWith("shots=")) ?? "").slice(6)
    // For the screenshots: "screen:en|de:light|dark"
    readonly property var wanted: words.filter(w => /^[a-z-]+:(en|de):(light|dark)$/.test(w))
    readonly property var room: ((words.find(w => /^size=\d+x\d+$/.test(w)) ?? "size=1080x700").slice(5)).split("x").map(Number)

    visible: true
    width: room[0]
    height: room[1] + strip.height
    minimumWidth: 940
    minimumHeight: 600 + strip.height
    color: Mock.ground

    Rectangle {
        id: stage
        width: parent.width
        height: parent.height - strip.height
        color: Mock.ground
        clip: true
    }

    Rectangle {
        id: strip
        anchors.bottom: parent.bottom
        width: parent.width
        height: 44
        color: "#0e0f11"
        component Word: Text { color: "#b5b8be"; font.pixelSize: 13; textFormat: Text.PlainText; anchors.verticalCenter: parent?.verticalCenter }
        component Key: AbstractButton {
            id: key
            property bool on: false
            anchors.verticalCenter: parent?.verticalCenter
            focusPolicy: Qt.NoFocus
            padding: 6
            leftPadding: 10
            rightPadding: 10
            contentItem: Text { text: key.text; textFormat: Text.PlainText; font.pixelSize: 13; color: key.on ? "#0e0f11" : "#e4e6ea" }
            background: Rectangle { radius: 6; color: key.on ? "#e4e6ea" : key.hovered ? "#3a3d43" : "#26282c" }
        }
        Row {
            x: 14
            height: parent.height
            spacing: 8
            Word { text: Mock.t("Preview", "Vorschau") }
            Key { text: "‹"; onClicked: Mock.show(Mock.scene - 1) }
            Key { text: "›"; onClicked: Mock.show(Mock.scene + 1) }
            Word { text: (Mock.scene + 1) + " / " + Mock.scenes.length + "   " + (Mock.german ? Mock.scenes[Mock.scene].de : Mock.scenes[Mock.scene].en) }
        }
        Row {
            anchors { right: parent.right; rightMargin: 14 }
            height: parent.height
            spacing: 8
            Key { text: Mock.t("Server lost", "Server weg"); on: !Mock.server; onClicked: Mock.server = !Mock.server }
            Key { text: Mock.t("As observer", "Als Beobachter"); on: Mock.observer; onClicked: Mock.observer = !Mock.observer }
            Key { text: Mock.german ? "English" : "Deutsch"; onClicked: Mock.german = !Mock.german }
            Key { text: Mock.dark ? Mock.t("Light", "Hell") : Mock.t("Dark", "Dunkel"); onClicked: Mock.appearance = Mock.dark ? 1 : 2 }
        }
    }

    Shortcut { sequence: "Right"; enabled: !frame.typing; onActivated: Mock.show(Mock.scene + 1) }
    Shortcut { sequence: "Left"; enabled: !frame.typing; onActivated: Mock.show(Mock.scene - 1) }
    Shortcut { sequence: "Home"; enabled: !frame.typing; onActivated: Mock.show(0) }
    Shortcut { sequence: "End"; enabled: !frame.typing; onActivated: Mock.show(-1) }
    Shortcut { sequence: "L"; enabled: !frame.typing; onActivated: Mock.german = !Mock.german }
    Shortcut { sequence: "T"; enabled: !frame.typing; onActivated: Mock.appearance = Mock.dark ? 1 : 2 }
    Shortcut { sequence: "S"; enabled: !frame.typing; onActivated: Mock.server = !Mock.server }

    // Screenshots: set a screen, wait until it is painted, save it, go on.
    property int shot: -1
    function nextShot() {
        if (++shot >= wanted.length)
            return Qt.quit()
        const [id, language, theme] = wanted[shot].split(":")
        Mock.german = language === "de"
        Mock.appearance = theme === "dark" ? 2 : 1
        Mock.showId(id)
        settle.start()
    }
    Timer {
        id: settle
        interval: 350
        onTriggered: stage.grabToImage(image => {
            image.saveToFile(frame.folder + "/" + frame.wanted[frame.shot].replace(/:/g, "-") + ".png")
            frame.nextShot()
        })
    }
    Component.onCompleted: {
        Mock.showId("timer-running")
        if (folder)
            nextShot()
    }
}
