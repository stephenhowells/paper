import QtQuick
import QtQuick.Controls

// A line at the foot of the window: an action done, or one that failed.
// It goes by itself; an error stays a little longer.
Rectangle {
    id: toast

    readonly property int ui: Math.round(theme.textSize * 1.17)
    property bool error: false

    function show(text, error) {
        label.text = text
        toast.error = error
        toast.shown = true
        hide.interval = error ? 7000 : 3000
        hide.restart()
    }

    property bool shown: false
    objectName: "toast"
    width: Math.min(label.implicitWidth + ui * 2.4, (parent ? parent.width : 600) - 48)
    height: label.implicitHeight + ui * 1.2
    radius: Math.min(theme.corner, height / 2)
    color: theme.light ? Qt.darker(theme.background, 1.08) : Qt.lighter(theme.background, 1.6)
    border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
    opacity: toast.shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: 160 } }

    Label {
        id: label
        objectName: "toastText"
        anchors.centerIn: parent
        width: Math.min(implicitWidth, toast.width - toast.ui * 2.4)
        elide: Text.ElideRight
        textFormat: Text.PlainText
        color: toast.error ? theme.colors.red : theme.foreground
    }

    Timer {
        id: hide
        onTriggered: toast.shown = false
    }

    TapHandler { onTapped: toast.shown = false }
}
