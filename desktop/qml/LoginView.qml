// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Inert controls for the tests-first build. No credentials are sent.
Column {
    property var application: null
    property var connection: null
    property var login: null

    Text { objectName: "addressLabel" }
    TextInput { objectName: "address"; width: 240 }
    Text { objectName: "connectButton"; width: 120; height: 24 }
    Text { objectName: "addressError" }
    Text { objectName: "title" }
    Text { objectName: "usernameLabel" }
    TextInput { objectName: "username"; width: 240 }
    Text { objectName: "passwordLabel" }
    TextInput { objectName: "password"; width: 240; echoMode: TextInput.Password }
    Text { objectName: "signIn"; enabled: false; width: 120; height: 24 }
    Text { objectName: "twitch"; width: 160; height: 24 }
    Text { objectName: "message" }
    Text { objectName: "twitchMessage" }
    Text { objectName: "retry"; width: 120; height: 24 }
}
