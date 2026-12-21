import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Asks before an action that can't be taken back. Escape, or closing it,
// answers no.
Dialog {
    id: dialog

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    property string message
    property string confirmText
    property var action: null

    function ask(title, message, confirmText, action) {
        dialog.title = title
        dialog.message = message
        dialog.confirmText = confirmText
        dialog.action = action
        dialog.open()
    }

    anchors.centerIn: Overlay.overlay
    // A dim over the window rather than Material's grey wash.
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.55) }
    modal: true
    focus: true
    padding: Math.round(ui * 1.6)
    Material.roundedScale: theme.radius
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }
    onAccepted: if (dialog.action) dialog.action()

    ColumnLayout {
        implicitWidth: Math.round(dialog.ui * 24)
        spacing: Math.round(dialog.ui * 1.2)
        LayoutMirroring.enabled: dialog.rightToLeft
        LayoutMirroring.childrenInherit: true
        Keys.onReturnPressed: dialog.accept()
        Keys.onEnterPressed: dialog.accept()

        Label {
            Layout.fillWidth: true
            text: dialog.message
            wrapMode: Text.Wrap
            color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.75)
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Cancel")
                flat: true
                Material.roundedScale: theme.radius
                onClicked: dialog.reject()
            }
            Button {
                id: confirmButton
                objectName: "confirmButton"
                text: dialog.confirmText
                highlighted: true
                focus: true
                Material.roundedScale: theme.radius
                onClicked: dialog.accept()
                contentItem: Label {
                    text: confirmButton.text
                    font: confirmButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
}
