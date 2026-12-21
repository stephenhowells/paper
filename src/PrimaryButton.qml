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
    Material.roundedScale: theme.radius

    background: Rectangle {
        implicitWidth: 88
        implicitHeight: 40
        radius: Math.min(6, theme.radius)
        color: !button.enabled ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.4)
             : button.down ? Qt.darker(theme.accent, 1.15)
             : button.hovered ? Qt.lighter(theme.accent, 1.08) : theme.accent
    }

    contentItem: Label {
        text: button.text
        font: button.font
        color: theme.accentForeground
        opacity: button.enabled ? 1 : 0.7
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
}
