import QtQuick
import QtQuick.Controls

// A line at the foot of the window: an action done, or one that failed.
// It goes by itself; an error stays a little longer.
Rectangle {
    id: toast

    readonly property int ui: Math.round(theme.textSize * 1.17)
    property bool error: false

    // An action it offers for as long as it shows, such as Undo, with
    // its key; empty for none.
    property string actionText
    property var action: null

    function show(text, error, actionText, action, time) {
        label.text = text
        toast.error = error
        toast.actionText = actionText ?? ""
        toast.action = action ?? null
        toast.shown = true
        hide.interval = time ?? (error ? 7000 : 3000)
        hide.restart()
    }
    // The action no longer applies: the line stays, without it.
    function dropAction() {
        toast.actionText = ""
        toast.action = null
    }

    property bool shown: false
    objectName: "toast"
    width: Math.min(label.implicitWidth + (actionLabel.visible ? actionLabel.implicitWidth + ui * 1.2 : 0) + ui * 2.4,
                    (parent ? parent.width : 600) - 48)
    height: label.implicitHeight + ui * 1.2
    radius: Math.min(theme.corner, height / 2)
    color: theme.light ? Qt.darker(theme.background, 1.08) : Qt.lighter(theme.background, 1.6)
    border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
    opacity: toast.shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: 160 } }

    Row {
        anchors.centerIn: parent
        spacing: Math.round(toast.ui * 1.2)
        Label {
            id: label
            objectName: "toastText"
            width: Math.min(implicitWidth, toast.width - toast.ui * 2.4
                            - (actionLabel.visible ? actionLabel.implicitWidth + toast.ui * 1.2 : 0))
            elide: Text.ElideRight
            textFormat: Text.PlainText
            color: toast.error ? theme.colors.red : theme.foreground
        }
        Label {
            id: actionLabel
            objectName: "toastAction"
            visible: toast.actionText !== ""
            textFormat: Text.PlainText
            text: toast.actionText
            font.weight: Font.DemiBold
            color: theme.legible(theme.accent, toast.color)
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            TapHandler {
                onTapped: {
                    const action = toast.action
                    toast.shown = false
                    toast.dropAction()
                    if (action)
                        action()
                }
            }
        }
    }

    Timer {
        id: hide
        onTriggered: toast.shown = false
    }

    TapHandler { onTapped: toast.shown = false }
}
