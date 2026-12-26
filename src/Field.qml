import QtQuick
import QtQuick.Templates as T

// A text field drawn with Paper's own corner. Qt Material's outline keeps
// a fixed 4 px radius whatever its roundedScale, so it couldn't match the
// dialogs and thumbnails. The label sits inside while the field is empty
// and moves into a gap in the border once it has focus or text.
T.TextField {
    id: field

    property string label
    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool floated: field.activeFocus || field.text !== "" || field.preeditText !== ""
    readonly property color line: field.activeFocus ? theme.accent : theme.quiet(0.35, theme.background, 3)

    implicitWidth: Math.round(ui * 16)
    implicitHeight: Math.round(ui * 3.4)
    topPadding: topInset + Math.round(ui * 0.6)
    bottomPadding: Math.round(ui * 0.6)
    leftPadding: Math.round(ui * 0.95)
    rightPadding: Math.round(ui * 0.95)
    // Room above for the floated label.
    topInset: Math.round(ui * 0.4)
    verticalAlignment: TextInput.AlignVCenter
    // Material cuts the gap on the alignment side; so does this field, and
    // an explicit alignment keeps the label and gap together in Arabic.
    horizontalAlignment: TextInput.AlignLeft
    font.pixelSize: ui
    color: theme.foreground
    selectionColor: theme.colors.selection
    selectedTextColor: theme.foreground
    placeholderTextColor: theme.quiet(0.5, theme.background)
    opacity: enabled ? 1 : 0.6

    background: Rectangle {
        radius: theme.corner
        color: "transparent"
        border.width: field.activeFocus ? 2 : 1
        border.color: field.line
        Behavior on border.color { ColorAnimation { duration: 120 } }
    }

    Text {
        id: caption
        // Mirrored with the field: the label keeps to the reading edge.
        x: field.effectiveHorizontalAlignment === TextInput.AlignRight ? field.width - width - (field.floated ? Math.round(field.ui * 0.6) : field.rightPadding)
                          : (field.floated ? Math.round(field.ui * 0.6) : field.leftPadding)
        y: field.floated ? field.topInset - height / 2 : field.topInset + (field.height - field.topInset - height) / 2
        leftPadding: field.floated ? 4 : 0
        rightPadding: field.floated ? 4 : 0
        text: field.label
        textFormat: Text.PlainText
        font.family: field.font.family
        font.pixelSize: field.floated ? Math.round(field.ui * 0.86) : field.ui
        font.weight: field.floated ? Font.Medium : Font.Normal
        color: field.activeFocus ? theme.legible(theme.accent, theme.background) : theme.quiet(0.55, theme.background)
        // The gap: the surface behind the label hides the border under it.
        Rectangle {
            z: -1
            anchors.fill: parent
            anchors.topMargin: parent.height / 2 - 2
            anchors.bottomMargin: parent.height / 2 - 2
            visible: field.floated
            color: theme.background
        }
        Behavior on y { NumberAnimation { duration: theme.ms(120); easing.type: Easing.OutCubic } }
        Behavior on font.pixelSize { NumberAnimation { duration: theme.ms(120); easing.type: Easing.OutCubic } }
    }
}
