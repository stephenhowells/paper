import QtQuick

// A mouse wheel's notch glides a Flickable about three lines. Wayland reports
// a notch as about 15 px as well, and Qt's Flickable scrolls by that, so the
// wheel crawls. A touchpad's gesture, which comes in phases, still goes to the
// Flickable, which follows the fingers and carries on after them.
MouseArea {
    id: area
    required property Flickable flickable
    property real notch: Math.round(theme.textSize * 1.17 * 6)
    // A child of the Flickable, over its content: a wheel event it declines
    // goes on to its parent, the Flickable.
    parent: flickable
    anchors.fill: parent
    // Takes only the wheel: clicks, drags and hovers reach what is below.
    acceptedButtons: Qt.NoButton

    onWheel: (wheel) => {
        const dy = wheel.angleDelta.y
        const notched = wheel.phase === Qt.NoScrollPhase || (dy !== 0 && dy % 120 === 0)
        if (dy === 0 || !notched || (wheel.modifiers & Qt.ControlModifier)) {
            wheel.accepted = false
            return
        }
        const f = area.flickable
        const top = f.originY - f.topMargin
        const bottom = Math.max(top, f.originY + f.contentHeight + f.bottomMargin - f.height)
        // Notches in quick succession add up rather than restart.
        const from = glide.running ? glide.to : f.contentY
        glide.to = Math.max(top, Math.min(bottom, from - dy / 120 * area.notch))
        glide.restart()
    }

    NumberAnimation {
        id: glide
        target: area.flickable
        property: "contentY"
        duration: 160
        easing.type: Easing.OutCubic
    }
}
