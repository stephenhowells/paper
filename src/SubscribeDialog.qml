import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Subscribe to a feed, or a website whose feed Miniflux finds, in a category.
Dialog {
    id: dialog

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    property bool busy: false
    property string error

    anchors.centerIn: Overlay.overlay
    // A dim over the window rather than Material's grey wash.
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.55) }
    modal: true
    focus: true
    padding: Math.round(ui * 1.6)
    title: qsTr("Subscribe")
    Material.roundedScale: theme.radius
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }

    function submit() {
        if (dialog.busy)
            return
        dialog.busy = true
        dialog.error = ""
        backend.subscribe(address.text, category.currentValue ?? 0)
    }

    onOpened: {
        address.text = ""
        dialog.error = ""
        dialog.busy = false
        address.forceActiveFocus()
    }

    Connections {
        target: backend
        function onSubscribeFinished(error) {
            dialog.busy = false
            dialog.error = error
            if (error === "")
                dialog.close()
        }
    }

    ColumnLayout {
        implicitWidth: Math.round(dialog.ui * 26)
        spacing: Math.round(dialog.ui * 0.7)
        LayoutMirroring.enabled: dialog.rightToLeft
        LayoutMirroring.childrenInherit: true

        TextField {
            id: address
            objectName: "subscribeField"
            Layout.fillWidth: true
            placeholderText: qsTr("Feed or website address")
            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase
            enabled: !dialog.busy
            Material.roundedScale: theme.radius
            onAccepted: dialog.submit()
        }

        ComboBox {
            id: category
            objectName: "categoryBox"
            Layout.fillWidth: true
            model: backend.categories
            textRole: "title"
            valueRole: "id"
            enabled: !dialog.busy
            Material.roundedScale: theme.radius
        }

        Label {
            Layout.fillWidth: true
            visible: text !== ""
            text: dialog.busy ? qsTr("Looking for the feed…") : dialog.error
            wrapMode: Text.Wrap
            color: dialog.busy ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.6) : theme.colors.red
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Math.round(dialog.ui * 0.4)
            spacing: 8
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Cancel")
                flat: true
                Material.roundedScale: theme.radius
                onClicked: dialog.close()
            }
            Button {
                id: subscribeButton
                objectName: "subscribeButton"
                text: qsTr("Subscribe")
                highlighted: true
                enabled: !dialog.busy && address.text.trim() !== ""
                Material.roundedScale: theme.radius
                onClicked: dialog.submit()
                contentItem: Label {
                    text: subscribeButton.text
                    font: subscribeButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
}
