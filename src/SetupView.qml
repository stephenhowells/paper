import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// First run, and Change Server: the server's address and an API key, checked
// against the server before anything is saved.
Rectangle {
    id: setup

    property bool canCancel: false
    signal cancelled()

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property color fg: theme.foreground

    color: theme.background

    function submit() {
        if (!backend.connecting)
            backend.connectToServer(address.text, key.text)
    }

    onVisibleChanged: {
        if (!setup.visible)
            return
        address.text = backend.serverUrl
        key.text = ""
        if (address.text === "")
            address.forceActiveFocus()
        else
            key.forceActiveFocus()
    }
    Component.onCompleted: if (setup.visible) address.forceActiveFocus()

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 64, setup.ui * 26)
        spacing: Math.round(setup.ui * 0.9)

        Label {
            Layout.fillWidth: true
            text: "Paper"
            font.family: "Serif"
            font.pixelSize: Math.round(setup.ui * 2.6)
            font.weight: Font.DemiBold
        }

        Label {
            Layout.fillWidth: true
            Layout.bottomMargin: setup.ui
            text: qsTr("Connect to your Miniflux server to start reading.")
            wrapMode: Text.Wrap
            color: Qt.rgba(setup.fg.r, setup.fg.g, setup.fg.b, 0.6)
        }

        TextField {
            id: address
            objectName: "serverField"
            // Material cuts the outline's gap for the floating label on the
            // field's alignment side, while an Arabic label aligns itself
            // right; a set alignment (mirrored in Arabic) keeps them together.
            horizontalAlignment: TextInput.AlignLeft
            Layout.fillWidth: true
            placeholderText: qsTr("Server address")
            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase
            Material.roundedScale: theme.radius
            enabled: !backend.connecting
            onAccepted: key.forceActiveFocus()
            Keys.onEscapePressed: if (setup.canCancel) setup.cancelled()
        }

        TextField {
            id: key
            objectName: "keyField"
            // Material cuts the outline's gap for the floating label on the
            // field's alignment side, while an Arabic label aligns itself
            // right; a set alignment (mirrored in Arabic) keeps them together.
            horizontalAlignment: TextInput.AlignLeft
            Layout.fillWidth: true
            placeholderText: qsTr("API key")
            echoMode: TextInput.Password
            Material.roundedScale: theme.radius
            enabled: !backend.connecting
            onAccepted: setup.submit()
            Keys.onEscapePressed: if (setup.canCancel) setup.cancelled()
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("Create a key in Miniflux under Settings, API Keys.")
            wrapMode: Text.Wrap
            font.pixelSize: Math.round(setup.ui * 0.86)
            color: Qt.rgba(setup.fg.r, setup.fg.g, setup.fg.b, 0.5)
        }

        Label {
            objectName: "setupError"
            Layout.fillWidth: true
            visible: text !== ""
            textFormat: Text.PlainText
            text: backend.setupError
            wrapMode: Text.Wrap
            color: theme.colors.red
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: setup.ui * 0.5
            spacing: 8

            Button {
                visible: setup.canCancel
                text: qsTr("Cancel")
                flat: true
                Material.roundedScale: theme.radius
                onClicked: setup.cancelled()
            }

            Item { Layout.fillWidth: true }

            PrimaryButton {
                id: connectButton
                objectName: "connectButton"
                text: backend.connecting ? qsTr("Connecting…") : qsTr("Connect")
                enabled: !backend.connecting
                onClicked: setup.submit()
            }
        }
    }
}
