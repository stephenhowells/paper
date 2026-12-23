import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Names a category: a new one, or one already there. Return names it;
// Escape, or closing it, leaves things as they were.
Dialog {
    id: dialog

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    property string confirmText
    // Called with the name typed.
    property var action: null
    // Shown under the field while the server is asked, and why it said no.
    property bool busy: false
    property string error

    function ask(title, name, confirmText, action) {
        dialog.title = title
        dialog.confirmText = confirmText
        dialog.action = action
        dialog.busy = false
        dialog.error = ""
        field.text = name
        dialog.open()
    }

    function submit() {
        if (dialog.busy || field.text.trim() === "")
            return
        if (dialog.action)
            dialog.action(field.text.trim())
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
        font.pixelSize: Math.round(dialog.ui * 1.43)
        font.weight: Font.DemiBold
        background: null
    }
    onOpened: {
        field.forceActiveFocus()
        field.selectAll()
    }

    // A layout computes its own implicitWidth, so the width goes on a child.
    ColumnLayout {
        spacing: Math.round(dialog.ui * 1.2)
        LayoutMirroring.enabled: dialog.rightToLeft
        LayoutMirroring.childrenInherit: true

        Field {
            id: field
            objectName: "nameField"
            Layout.fillWidth: true
            Layout.preferredWidth: Math.round(dialog.ui * 22)
            label: qsTr("Name")
            enabled: !dialog.busy
            onAccepted: dialog.submit()
            onTextEdited: dialog.error = ""
        }

        Label {
            Layout.fillWidth: true
            visible: dialog.error !== ""
            textFormat: Text.PlainText
            text: dialog.error
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignLeft
            color: theme.legible(theme.colors.red, theme.background)
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Cancel")
                flat: true
                Material.roundedScale: theme.corner
                onClicked: dialog.reject()
            }
            PrimaryButton {
                objectName: "nameButton"
                text: dialog.confirmText
                enabled: !dialog.busy && field.text.trim() !== ""
                onClicked: dialog.submit()
            }
        }
    }
}
