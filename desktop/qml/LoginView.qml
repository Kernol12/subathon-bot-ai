// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls.Basic

// Connecting, local sign-in and initial-owner setup as cards. With room the two forms stand
// side by side, otherwise sign-in comes first.
Column {
    id: form
    property var application: null
    property var connection: null
    property var login: null
    property var ownerSetup: null
    // The shipped window switches this off while the program cannot sign in with Twitch.
    property bool twitchOffered: true
    // Asks the surrounding view to bring an outcome into sight.
    signal show(Item item)

    readonly property alias statusLabel: status.label
    readonly property bool offline: !!connection && connection.state === Connection.Offline
    readonly property bool canConnect: !!application && (!application.connection
        || application.connection.state === Connection.Offline
        || application.connection.state === Connection.Incompatible)
    readonly property bool connected: !!connection && connection.state === Connection.Connected
    readonly property bool available: connected && connection.capabilities.includes("api.login.v1")
    readonly property bool setupAvailable: connected && !!ownerSetup
        && connection.capabilities.includes("api.owner-setup.v1")
    readonly property string loginLabel: login?.labelId ?? ""
    readonly property bool signedIn: loginLabel === "login.signed_in"
    // Signed in, the page Server shows both cards whole. On the others only a lost connection
    // shows, as one line with Retry.
    property bool whole: true
    readonly property bool connects: whole && !connected
    readonly property var codes: ownerSetup?.recoveryCodes ?? []
    readonly property bool codesPending: codes.length > 0
    // A completed setup is not offered again; sign-in follows.
    readonly property bool setupCompleted: !!ownerSetup
        && ["owner_setup.codes", "owner_setup.completed"].includes(ownerSetup.labelId)
    readonly property bool signInOffered: available && !signedIn && !codesPending
    readonly property bool setupOffered: setupAvailable && !signedIn && !setupCompleted
    // The outcome of a setup is news until the next successful sign-in.
    property bool setupSettled: false
    readonly property string setupLabel: codesPending || !setupSettled ? ownerSetup?.labelId ?? "" : ""
    readonly property bool promptsSignIn: setupCompleted && !codesPending && setupLabel.length > 0
    property bool invalidAddress: false
    property bool wrongLength: false
    property string server: ""

    width: 460
    spacing: 14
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
        if (!signIn.enabled)
            return
        const secret = password.text
        password.wipe()
        login.signIn(username.text, secret)
        if (login && !login.canSignIn)
            username.wipe()
        settle(message)
    }

    function focusSignIn() { if (username.visible) username.focusInput() }

    // Only spaces and line breaks around the code are dropped. The code and the password leave
    // the fields, masked, before the request; the username stays for sign-in.
    function submitSetup() {
        if (!setUp.enabled)
            return
        const code = setupCode.text.replace(/^[ \r\n]+|[ \r\n]+$/g, "")
        // Characters, not UTF-16 units: a surrogate pair counts once.
        wrongLength = code.replace(/[\uD800-\uDBFF][\uDC00-\uDFFF]/g, "-").length !== 26
        if (wrongLength) {
            setupCode.focusInput()
            settle(setupCodeError)
            return
        }
        const secret = setupPassword.text
        wipeSetup()
        setupSettled = false
        ownerSetup.submit(code, setupUsername.text, secret)
        settle(codesPending ? recoveryTitle : setupMessage)
    }

    function wipeSetup() {
        setupCode.wipe()
        setupPassword.wipe()
        wrongLength = false
    }

    function acknowledgeCodes() {
        ownerSetup.acknowledgeCodes()
        settle(setupMessage)
    }

    // An outcome changes which sections show, so they are positioned at once (a Column
    // otherwise waits for the next frame and input could hit the old positions).
    function settle(outcome) {
        for (const part of [recoveryCodes, setupForm, promptSlot, setupSlot, connectCard, signInCard, setupCard, cards, form])
            part.forceLayout()
        show(outcome)
    }

    // An automatic retry always negotiates the previously accepted origin.
    onCanConnectChanged: {
        if (!canConnect && server.length) {
            address.text = server
            invalidAddress = false
        }
    }
    onSignedInChanged: if (signedIn) setupSettled = true
    onSignInOfferedChanged: if (!signInOffered) password.wipe()
    onSetupOfferedChanged: if (!setupOffered) wipeSetup()
    onLoginChanged: {
        username?.wipe()
        password?.wipe()
    }
    onOwnerSetupChanged: {
        setupSettled = false
        setupUsername?.wipe()
        if (setupCode && setupPassword)
            wipeSetup()
    }

    component Paragraph: Label {
        width: parent.width
        wrapMode: Text.Wrap
        font.pixelSize: 16
        lineHeight: 1.15
        color: palette.placeholderText
    }
    component Notice: Paragraph {
        visible: text.length > 0
        color: palette.windowText
    }
    component Heading: Column {
        property alias context: context.text
        property alias title: title.text
        property alias titleName: title.objectName
        width: parent.width
        spacing: 6
        Label {
            id: context
            visible: text.length > 0
            width: parent.width
            wrapMode: Text.Wrap
            font.pixelSize: 13
            font.weight: Font.DemiBold
            color: palette.placeholderText
        }
        Label {
            id: title
            width: parent.width
            wrapMode: Text.Wrap
            font.pixelSize: 32
            font.bold: true
        }
    }

    OrbitCard {
        id: connectCard
        width: form.signedIn ? form.width : Math.min(514, form.width)
        // Whole pixels, so that nothing below stands between two of them, and at least as high as
        // the card below.
        height: form.signedIn ? Math.max(Math.ceil(implicitHeight), cards.height) : implicitHeight
        anchors.horizontalCenter: parent.horizontalCenter
        slim: !form.connects
        Heading {
            visible: form.connects
            context: qsTrId("connection.context")
            title: qsTrId("connection.title")
        }
        Row {
            id: line
            visible: !!form.connection
            width: parent.width
            spacing: 14
            ConnectionStatus {
                id: status
                anchors.verticalCenter: parent.verticalCenter
                width: line.width - (retry.parent === line && retry.visible ? retry.width + line.spacing : 0)
                connectionState: form.connection ? form.connection.state : Connection.Connecting
                detail: form.connected ? form.server : ""
            }
        }
        OrbitField {
            id: address
            visible: form.connects
            width: parent.width
            name: "address"
            label: qsTrId("server.address")
            readOnly: !form.canConnect
            onEdited: form.invalidAddress = false
            onAccepted: form.connectServer()
        }
        Notice {
            objectName: "addressError"
            visible: form.whole && form.invalidAddress
            color: palette.linkVisited
            text: qsTrId("server.address.invalid")
        }
        OrbitButton {
            objectName: "connectButton"
            visible: form.connects
            width: parent.width
            text: qsTrId("connection.action.connect")
            enabled: form.canConnect
            onClicked: form.connectServer()
        }
        Column {
            id: below
            visible: form.whole && form.offline
            width: parent.width
        }
        OrbitButton {
            id: retry
            objectName: "retry"
            parent: form.whole ? below : line
            visible: form.offline
            width: form.whole ? below.width : implicitWidth
            compact: !form.whole
            primary: false
            text: qsTrId("connection.action.retry")
            onClicked: form.connection.retry()
        }
    }

    Grid {
        id: cards
        readonly property bool wide: form.width >= 760
        readonly property bool pair: signInCard.offered && setupCard.offered
        readonly property real cardWidth: form.signedIn ? form.width
            : Math.min(514, columns > 1 ? (form.width - spacing) / 2 : form.width)
        visible: form.whole
        anchors.horizontalCenter: parent.horizontalCenter
        columns: wide && pair ? 2 : 1
        spacing: 14

        OrbitCard {
            id: signInCard
            readonly property bool offered: !form.codesPending && (form.signInOffered || form.promptsSignIn
                                                                   || form.loginLabel.length > 0)
            visible: offered
            width: cards.cardWidth
            height: form.signedIn ? Math.ceil(implicitHeight) : implicitHeight
            slim: form.signedIn
            rim: cards.wide ? 36 : 24
            Heading {
                visible: !form.signedIn
                context: cards.pair && !cards.wide ? "" : qsTrId("login.context")
                titleName: "title"
                title: qsTrId("login.title")
            }
            Column {
                id: promptSlot
                visible: form.promptsSignIn
                width: parent.width
            }
            OrbitField {
                id: username
                visible: form.signInOffered
                width: parent.width
                name: "username"
                label: qsTrId("login.username")
                enabled: signIn.enabled
                onAccepted: password.focusInput()
            }
            OrbitField {
                id: password
                visible: form.signInOffered
                width: parent.width
                name: "password"
                label: qsTrId("login.password")
                enabled: signIn.enabled
                secret: true
                onAccepted: form.submit()
            }
            OrbitButton {
                id: signIn
                objectName: "signIn"
                visible: form.signInOffered
                width: parent.width
                enabled: form.available && !!form.login && form.login.canSignIn
                text: qsTrId("login.action.sign_in")
                onClicked: form.submit()
            }
            Notice {
                id: message
                objectName: "message"
                text: form.loginLabel ? qsTrId(form.loginLabel) : ""
                color: form.signedIn || form.loginLabel === "login.signed_out" ? palette.link : palette.linkVisited
            }
        }

        // #1187: initial-owner setup, offered whenever the server advertises
        // api.owner-setup.v1; the client never asks whether an owner exists (owner-setup l.156).
        // Its recovery codes take the place of both forms until they are confirmed.
        OrbitCard {
            id: setupCard
            readonly property bool offered: form.setupOffered || form.codesPending
                                            || (form.setupLabel.length > 0 && !form.promptsSignIn)
            visible: offered
            width: cards.cardWidth
            rim: cards.wide ? 36 : 24
            Heading {
                visible: !form.codesPending
                context: cards.pair && !cards.wide ? "" : qsTrId("owner_setup.context")
                titleName: "setupTitle"
                title: qsTrId("owner_setup.title")
            }
            Heading {
                id: recoveryTitle
                visible: form.codesPending
                context: qsTrId("owner_setup.codes_context")
                title: qsTrId("owner_setup.codes_title")
            }
            Column {
                id: setupForm
                objectName: "setupForm"
                visible: form.setupOffered
                width: parent.width
                spacing: parent.spacing
                Paragraph {
                    objectName: "setupHint"
                    text: qsTrId("owner_setup.hint")
                }
                OrbitField {
                    id: setupCode
                    width: parent.width
                    name: "setupCode"
                    label: qsTrId("owner_setup.code")
                    enabled: setUp.enabled
                    secret: true
                    revealable: true
                    // Windows has no font named monospace.
                    font.family: Qt.platform.os === "windows" ? "Consolas" : "monospace"
                    onEdited: form.wrongLength = false
                    onAccepted: setupUsername.focusInput()
                }
                Notice {
                    id: setupCodeError
                    objectName: "setupCodeError"
                    visible: form.wrongLength
                    color: palette.linkVisited
                    text: qsTrId("owner_setup.code_length")
                }
                OrbitField {
                    id: setupUsername
                    width: parent.width
                    name: "setupUsername"
                    label: qsTrId("login.username")
                    enabled: setUp.enabled
                    onAccepted: setupPassword.focusInput()
                }
                OrbitField {
                    id: setupPassword
                    width: parent.width
                    name: "setupPassword"
                    label: qsTrId("login.password")
                    enabled: setUp.enabled
                    secret: true
                    onAccepted: form.submitSetup()
                }
                OrbitButton {
                    id: setUp
                    objectName: "setUp"
                    width: parent.width
                    enabled: form.setupAvailable && form.ownerSetup.canSetUp
                    text: qsTrId("owner_setup.action")
                    onClicked: form.submitSetup()
                }
            }
            Column {
                id: setupSlot
                visible: form.setupLabel.length > 0 && !form.promptsSignIn
                width: parent.width
                // Moves to the sign-in card once sign-in is what is left to do.
                Notice {
                    id: setupMessage
                    objectName: "setupMessage"
                    parent: form.promptsSignIn ? promptSlot : setupSlot
                    text: form.setupLabel ? qsTrId(form.setupLabel) : ""
                    color: form.setupCompleted ? palette.windowText : palette.linkVisited
                }
            }
            // The recovery codes are shown once: confirming wipes them from the model.
            Rectangle {
                visible: form.codesPending
                width: parent.width
                height: recoveryCodes.height + 24
                radius: 6
                color: palette.base
                border.color: palette.midlight
                Column {
                    id: recoveryCodes
                    objectName: "recoveryCodes"
                    x: 15
                    y: 12
                    width: parent.width - 30
                    spacing: 6
                    Repeater {
                        model: form.codes
                        TextEdit {
                            required property string modelData
                            objectName: "recoveryCode"
                            width: recoveryCodes.width
                            text: modelData
                            textFormat: TextEdit.PlainText
                            readOnly: true
                            selectByMouse: true
                            activeFocusOnTab: true
                            wrapMode: TextEdit.WrapAnywhere
                            font.family: Qt.platform.os === "windows" ? "Consolas" : "monospace"
                            font.pixelSize: 16
                            color: palette.text
                            selectionColor: palette.highlight
                            selectedTextColor: palette.highlightedText
                            Accessible.name: qsTrId("owner_setup.recovery_code")
                            Rectangle {
                                visible: parent.activeFocus
                                anchors.fill: parent
                                anchors.margins: -3
                                radius: 6
                                color: "transparent"
                                border.width: 2
                                border.color: palette.highlight
                            }
                        }
                    }
                }
            }
            OrbitButton {
                objectName: "copyCodes"
                visible: form.codesPending
                enabled: form.codesPending
                width: parent.width
                primary: false
                text: qsTrId("owner_setup.codes_copy")
                onClicked: OrbitClipboard.copy(form.ownerSetup.recoveryCodes)
            }
            Paragraph {
                objectName: "copyCodesNote"
                visible: form.codesPending
                font.pixelSize: 14
                text: qsTrId("owner_setup.codes_copy_note")
            }
            OrbitButton {
                objectName: "codesSaved"
                visible: form.codesPending
                enabled: form.codesPending
                width: parent.width
                text: qsTrId("owner_setup.codes_saved")
                onClicked: form.acknowledgeCodes()
            }
        }
    }
    OrbitButton {
        objectName: "twitch"
        width: Math.min(514, form.width)
        primary: false
        text: qsTrId("login.action.twitch")
        visible: form.twitchOffered && !!form.login
        onClicked: form.login.signInWithTwitch()
    }
    Notice {
        objectName: "twitchMessage"
        visible: form.twitchOffered && !!form.login && form.login.twitchUnavailable
        text: qsTrId("login.twitch.unavailable")
    }
}
