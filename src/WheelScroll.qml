import QtQuick

// Scrolls a Flickable at a reading pace, by wheel or touchpad.
//
// A mouse wheel's notch glides about three lines. Wayland also reports a
// notch as about 15 px, and Qt's Flickable scrolls by that, so the wheel
// would crawl.
//
// A touchpad's gesture comes in phases. Qt would follow the fingers one to
// one, which is slow on Omarchy, whose touchpad scroll factor of 0.4 suits
// browsers that speed scrolling up themselves. So the fingers move the page
// `gain` times as far, and it carries on after they lift.
MouseArea {
    id: area
    required property Flickable flickable
    property real notch: Math.round(theme.textSize * 1.17 * 6)
    property real gain: 2.5
    // The fingers' speed, in px/s, smoothed over the last few moves.
    property real velocity: 0
    property double lastMove: 0
    // A child of the Flickable, over its content: a wheel event it declines
    // goes on to its parent, the Flickable.
    parent: flickable
    anchors.fill: parent
    // Takes only the wheel: clicks, drags and hovers reach what is below.
    acceptedButtons: Qt.NoButton

    function scrollTo(y) {
        const f = area.flickable
        const top = f.originY - f.topMargin
        const bottom = Math.max(top, f.originY + f.contentHeight + f.bottomMargin - f.height)
        return Math.max(top, Math.min(bottom, y))
    }

    onWheel: (wheel) => {
        if (wheel.modifiers & Qt.ControlModifier) {
            wheel.accepted = false
            return
        }
        const f = area.flickable
        if (wheel.phase === Qt.NoScrollPhase) {
            const dy = wheel.angleDelta.y
            if (dy === 0) {
                wheel.accepted = false
                return
            }
            // Notches in quick succession add up rather than restart.
            const from = glide.running ? glide.to : f.contentY
            glide.to = area.scrollTo(from - dy / 120 * area.notch)
            glide.restart()
            return
        }

        const now = Date.now()
        if (wheel.phase === Qt.ScrollBegin) {
            glide.stop()
            f.cancelFlick()
            area.velocity = 0
            area.lastMove = now
            return
        }
        if (wheel.phase === Qt.ScrollEnd || wheel.phase === Qt.ScrollMomentum) {
            // The page carries on at the fingers' speed, and slows to a stop.
            if (wheel.phase === Qt.ScrollEnd && Math.abs(area.velocity) > 120 && now - area.lastMove < 80)
                f.flick(0, area.velocity)
            area.velocity = 0
            return
        }
        const pixels = wheel.pixelDelta.y !== 0 ? wheel.pixelDelta.y : wheel.angleDelta.y / 12
        const moved = pixels * area.gain
        f.contentY = area.scrollTo(f.contentY - moved)
        const dt = Math.max(8, now - area.lastMove)
        area.velocity = 0.6 * (moved * 1000 / dt) + 0.4 * area.velocity
        area.lastMove = now
    }

    NumberAnimation {
        id: glide
        target: area.flickable
        property: "contentY"
        duration: 160
        easing.type: Easing.OutCubic
    }
}
