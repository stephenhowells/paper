import QtQuick

// The surface under a row of a menu or a popup list, with the corner every
// box shares, shown while the pointer or the keyboard is on the row. Its
// control insets it (leftInset, rightInset) so it clears the popup's frame.
//
// The pointer is followed here, as the sidebar's rows follow it, rather than
// through the control's own hover: Qt Quick Controls drop that on some
// desktops, whatever the app asks.
Rectangle {
    // The keyboard is on the row.
    property bool on: false
    // A disabled row doesn't light up.
    property bool active: true
    implicitHeight: Math.round(theme.textSize * 1.17 * 2.4)
    radius: theme.corner
    // Fades in from a clear copy of its own colour: "transparent" is clear
    // black, and the way from it to a light grey passes through a dark one.
    readonly property color lit: theme.colors.selection
    // Lit now, by the keyboard or the pointer: text on the row reads
    // against this surface.
    readonly property bool shown: active && (on || pointer.hovered)
    color: Qt.rgba(lit.r, lit.g, lit.b, shown ? 1 : 0)
    Behavior on color { ColorAnimation { duration: 70 } }

    HoverHandler { id: pointer }
}
