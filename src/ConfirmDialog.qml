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
    Material.roundedScale: theme.corner
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.corner
    }
    // Material's title paints a strip of its own over the frame; this one
    // leaves the border and corners whole.
    header: Label {
        text: dialog.title
        elide: Label.ElideRight
        padding: dialog.padding
        bottomPadding: 0
        font.pixelSize: Math.round(dialog.ui * 1.6)
        background: null
    }
    onAccepted: if (dialog.action) dialog.action()
    // Each question starts on its action, whichever button had the keyboard last.
    onOpened: confirmButton.forceActiveFocus()

    // A layout computes its own implicitWidth, so the width goes on a child.
    ColumnLayout {
        spacing: Math.round(dialog.ui * 1.2)
        LayoutMirroring.enabled: dialog.rightToLeft
        LayoutMirroring.childrenInherit: true

        Label {
            Layout.fillWidth: true
            Layout.preferredWidth: Math.round(dialog.ui * 24)
            textFormat: Text.PlainText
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
                objectName: "cancelButton"
                flat: true
                Material.roundedScale: theme.corner
                onClicked: dialog.reject()
                // Return answers with the button that has the keyboard.
                Keys.onReturnPressed: dialog.reject()
                Keys.onEnterPressed: dialog.reject()
            }
            PrimaryButton {
                id: confirmButton
                objectName: "confirmButton"
                text: dialog.confirmText
                focus: true
                onClicked: dialog.accept()
                Keys.onReturnPressed: dialog.accept()
                Keys.onEnterPressed: dialog.accept()
            }
        }
    }
}
