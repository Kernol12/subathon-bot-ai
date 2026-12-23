// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

Window {
    id: window
    required property var appearance
    property var desktop: null
    property var language: null
    property var connection: desktop ? desktop.connection : null
    property var login: desktop ? desktop.login : null
    property var milestoneView: null
    property var providerStatus: null
    property var timerView: desktop ? desktop.timerView : null
    property var ownerSetup: desktop ? desktop.ownerSetup : null

    readonly property bool dark: appearance !== null && appearance.dark
    readonly property color textColor: dark ? "#ececec" : "#1c1c1c"
    readonly property string statusLabel: status.label

    title: Qt.application.displayName
    color: dark ? "#1e1e1e" : "#f6f6f6"
    palette.windowText: textColor
    palette.text: textColor
    palette.buttonText: textColor
    palette.base: dark ? "#292929" : "#ffffff"
    palette.button: dark ? "#404040" : "#e4e4e4"
    width: 640
    height: 600
    minimumWidth: 540
    minimumHeight: 360

    ScrollView {
        anchors.fill: parent
        anchors.margins: 20
        contentWidth: availableWidth

        Column {
            width: parent.width
            spacing: 16

            Row {
                spacing: 32
                AppearanceSelector {
                    anchors.verticalCenter: parent.verticalCenter
                    appearance: window.appearance
                    textColor: window.textColor
                }
                ComboBox {
                    visible: !!window.language
                    readonly property var languages: ["en", "de"]
                    model: languages.map(code => Qt.locale(code).nativeLanguageName)
                    currentIndex: window.language?.language === "de" ? 1 : 0
                    onActivated: window.language.setLanguage(languages[currentIndex])
                }
            }
            ConnectionStatus {
                id: status
                visible: !!window.connection
                connectionState: window.connection ? window.connection.state : Connection.Connecting
                textColor: window.textColor
            }
            LoginView {
                visible: !!window.desktop
                application: window.desktop
                connection: window.connection
                login: window.login
                ownerSetup: window.ownerSetup
            }
            TimerView {
                model: window.timerView
            }
            MilestoneView {
                width: parent.width
                model: window.milestoneView
            }
            ProviderView {
                width: parent.width
                status: window.providerStatus
            }
        }
    }
}
