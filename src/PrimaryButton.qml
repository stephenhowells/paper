import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// The one main action in a screen or dialog, drawn in the accent. It paints
// its own fill and caption: with the window's Material.background set,
// Material's highlighted button can come out without its fill, and its
// caption color doesn't read on every accent.
Button {
    id: button

    highlighted: true
    Keys.onReturnPressed: button.clicked()
    Keys.onEnterPressed: button.clicked()
    Material.roundedScale: theme.corner

    background: Rectangle {
        implicitWidth: 88
        implicitHeight: 40
        radius: theme.corner
        // Not ready yet: a quiet grey, not a dimmed accent that reads as on.
        color: !button.enabled ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.1)
             : button.down ? Qt.darker(theme.accent, 1.15)
             : button.hovered ? Qt.lighter(theme.accent, 1.08) : theme.accent
        // Reached with the keyboard: a ring just outside, in the accent.
        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            radius: theme.corner + 3
            color: "transparent"
            border.width: 2
            border.color: theme.accent
            visible: button.visualFocus
        }
    }

    contentItem: Label {
        text: button.text
        font: button.font
        color: button.enabled ? theme.accentForeground : theme.quiet(0.4, theme.background)
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
}
