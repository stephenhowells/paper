import QtQuick

// The surface under a row of a menu or a popup list, with the corner every
// box shares, shown while the pointer or the keyboard is on the row. Its
// control insets it (leftInset, rightInset) so it clears the popup's frame.
Rectangle {
    property bool on: false
    implicitHeight: Math.round(theme.textSize * 1.17 * 2.4)
    radius: theme.corner
    color: on ? theme.colors.selection : "transparent"
    Behavior on color { ColorAnimation { duration: 70 } }
}
