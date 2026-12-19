// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

Column {
    id: form
    property var application: null
    property var connection: null
    property var login: null
    property var ownerSetup: null

    readonly property bool offline: !!connection && connection.state === Connection.Offline
    readonly property bool canConnect: !!application && (!application.connection
        || application.connection.state === Connection.Offline
        || application.connection.state === Connection.Incompatible)
    readonly property bool connected: !!connection && connection.state === Connection.Connected
    readonly property bool available: connected && connection.capabilities.includes("api.login.v1")
    readonly property bool setupAvailable: connected && !!ownerSetup
        && connection.capabilities.includes("api.owner-setup.v1")
    // A completed setup is not offered again; sign-in follows.
    readonly property bool setupCompleted: !!ownerSetup
        && ["owner_setup.codes", "owner_setup.completed"].includes(ownerSetup.labelId)
    property bool invalidAddress: false
    property string server: ""

    width: 460
    spacing: 8
    Retranslation {}

    function connectServer() {
        if (!application || !canConnect)
            return
        const previous = server
        server = address.text
        invalidAddress = !application.connectToServer(server)
        if (invalidAddress)
            server = previous
    }

    function submit() {
        if (signIn.enabled) {
            login.signIn(username.text, password.text)
            password.clear()
            if (login && !login.canSignIn)
                username.clear()
        }
    }

    // The code and password leave the fields with every submit; the username stays for sign-in.
    // The outcome changes which sections show, so they are positioned at once (Column
    // otherwise waits for the next frame and input could hit the old positions).
    function submitSetup() {
        if (setUp.enabled) {
            ownerSetup.submit(setupCode.text, setupUsername.text, setupPassword.text)
            setupCode.clear()
            setupPassword.clear()
            forceLayout()
        }
    }

    function acknowledgeCodes() {
        ownerSetup.acknowledgeCodes()
        forceLayout()
    }

    // An automatic retry always negotiates the previously accepted origin.
    onCanConnectChanged: {
        if (!canConnect && server.length) {
            address.text = server
            invalidAddress = false
        }
    }
    onLoginChanged: {
        username?.clear()
        password?.clear()
    }
    onOwnerSetupChanged: {
        setupCode?.clear()
        setupUsername?.clear()
        setupPassword?.clear()
    }

    Label { objectName: "addressLabel"; text: qsTrId("server.address") }
    Row {
        spacing: 8
        TextField {
            id: address
            objectName: "address"
            width: form.width - connectButton.width - parent.spacing
            readOnly: !form.canConnect
            onTextEdited: form.invalidAddress = false
            onAccepted: form.connectServer()
        }
        Button {
            id: connectButton
            objectName: "connectButton"
            text: qsTrId("connection.action.connect")
            enabled: form.canConnect
            onClicked: form.connectServer()
        }
    }
    Label {
        objectName: "addressError"
        visible: form.invalidAddress
        width: parent.width
        wrapMode: Text.WordWrap
        text: qsTrId("server.address.invalid")
    }
    Button {
        objectName: "retry"
        visible: form.offline
        text: qsTrId("connection.action.retry")
        onClicked: form.connection.retry()
    }

    Column {
        visible: form.available && form.login?.labelId !== "login.signed_in"
        spacing: 6
        Label { objectName: "title"; text: qsTrId("login.title"); font.bold: true }
        Label { objectName: "usernameLabel"; text: qsTrId("login.username") }
        TextField {
            id: username
            objectName: "username"
            width: form.width
            enabled: signIn.enabled
            onAccepted: password.forceActiveFocus()
        }
        Label { objectName: "passwordLabel"; text: qsTrId("login.password") }
        TextField {
            id: password
            objectName: "password"
            width: form.width
            enabled: signIn.enabled
            echoMode: TextInput.Password
            onAccepted: form.submit()
        }
        Button {
            id: signIn
            objectName: "signIn"
            enabled: form.available && !!form.login && form.login.canSignIn
            text: qsTrId("login.action.sign_in")
            onClicked: form.submit()
        }
    }
    // #1187: initial-owner setup next to sign-in, offered whenever the server advertises
    // api.owner-setup.v1; the client never asks whether an owner exists (owner-setup l.156).
    Column {
        objectName: "setupForm"
        visible: form.setupAvailable && form.login?.labelId !== "login.signed_in"
            && !form.setupCompleted
        spacing: 6
        Label { objectName: "setupTitle"; text: qsTrId("owner_setup.title"); font.bold: true }
        Label { objectName: "setupCodeLabel"; text: qsTrId("owner_setup.code") }
        TextField {
            id: setupCode
            objectName: "setupCode"
            width: form.width
            enabled: setUp.enabled
            echoMode: TextInput.Password
            onAccepted: setupUsername.forceActiveFocus()
        }
        Label { objectName: "setupUsernameLabel"; text: qsTrId("login.username") }
        TextField {
            id: setupUsername
            objectName: "setupUsername"
            width: form.width
            enabled: setUp.enabled
            onAccepted: setupPassword.forceActiveFocus()
        }
        Label { objectName: "setupPasswordLabel"; text: qsTrId("login.password") }
        TextField {
            id: setupPassword
            objectName: "setupPassword"
            width: form.width
            enabled: setUp.enabled
            echoMode: TextInput.Password
            onAccepted: form.submitSetup()
        }
        Button {
            id: setUp
            objectName: "setUp"
            enabled: form.setupAvailable && form.ownerSetup.canSetUp
            text: qsTrId("owner_setup.action")
            onClicked: form.submitSetup()
        }
    }
    Label {
        objectName: "setupMessage"
        width: parent.width
        wrapMode: Text.WordWrap
        text: form.ownerSetup && form.ownerSetup.labelId ? qsTrId(form.ownerSetup.labelId) : ""
        visible: text.length > 0
    }
    // The recovery codes are shown once: confirming wipes them from the model.
    Column {
        objectName: "recoveryCodes"
        visible: !!form.ownerSetup && form.ownerSetup.recoveryCodes.length > 0
        Repeater {
            model: form.ownerSetup ? form.ownerSetup.recoveryCodes : []
            Label { objectName: "recoveryCode"; text: modelData; font.family: "monospace" }
        }
    }
    Button {
        objectName: "codesSaved"
        visible: !!form.ownerSetup && form.ownerSetup.recoveryCodes.length > 0
        enabled: visible
        text: qsTrId("owner_setup.codes_saved")
        onClicked: form.acknowledgeCodes()
    }
    Label {
        objectName: "message"
        width: parent.width
        wrapMode: Text.WordWrap
        text: form.login && form.login.labelId ? qsTrId(form.login.labelId) : ""
        visible: text.length > 0
    }
    Button {
        objectName: "twitch"
        text: qsTrId("login.action.twitch")
        visible: !!form.login
        onClicked: form.login.signInWithTwitch()
    }
    Label {
        objectName: "twitchMessage"
        visible: !!form.login && form.login.twitchUnavailable
        text: qsTrId("login.twitch.unavailable")
    }
}
