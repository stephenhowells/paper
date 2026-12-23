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
// `gain` times as far, a frame at a time so it moves evenly however the
// touchpad's reports fall between frames. When they lift, the page carries
// on at their speed and eases to a stop, as a browser's does; Qt's own
// fling tops out at 2500 px/s and brakes at a constant rate, which cuts a
// quick flick short and stops it abruptly.
MouseArea {
    id: area
    required property Flickable flickable
    property real notch: Math.round(theme.textSize * 1.17 * 6)
    property real gain: 2.5
    // Distance the fingers moved since the last frame, in px.
    property real pending: 0
    // Recent moves, [time in ms, px], to tell the fingers' speed at lifting.
    property var recent: []
    // The speed the page carries on at, in px/s.
    property real coast: 0
    property bool touching: false
    // The page is moving under the touchpad, or carrying on after it.
    readonly property bool busy: frames.running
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
            area.coast = 0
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
            area.coast = 0
            area.pending = 0
            area.recent = []
            area.touching = true
            return
        }
        if (wheel.phase === Qt.ScrollEnd || wheel.phase === Qt.ScrollMomentum) {
            area.touching = false
            // The speed over the last tenth of a second, if the fingers were
            // still moving when they lifted.
            const moves = area.recent.filter((m) => now - m[0] <= 100)
            if (moves.length >= 2 && now - moves[moves.length - 1][0] < 60) {
                const span = Math.max(16, now - moves[0][0])
                const distance = moves.reduce((sum, m) => sum + m[1], 0)
                area.coast = Math.max(-12000, Math.min(12000, distance * 1000 / span))
                if (Math.abs(area.coast) < 100)
                    area.coast = 0
            }
            area.recent = []
            if (area.coast !== 0)
                frames.start()
            return
        }
        const pixels = wheel.pixelDelta.y !== 0 ? wheel.pixelDelta.y : wheel.angleDelta.y / 12
        const moved = pixels * area.gain
        area.pending += moved
        area.recent = area.recent.filter((m) => now - m[0] <= 150).concat([[now, moved]])
        frames.start()
    }

    FrameAnimation {
        id: frames
        onTriggered: {
            const f = area.flickable
            const dt = Math.min(frames.frameTime, 0.05)
            let step = area.pending
            area.pending = 0
            if (area.coast !== 0) {
                step += area.coast * dt
                // Eases off by about two thirds every third of a second.
                area.coast *= Math.exp(-dt / 0.33)
                if (Math.abs(area.coast) < 20)
                    area.coast = 0
            }
            const y = area.scrollTo(f.contentY - step)
            // An end of the page stops it.
            if (y !== f.contentY - step)
                area.coast = 0
            f.contentY = y
            if (area.pending === 0 && area.coast === 0)
                frames.stop()
        }
    }

    NumberAnimation {
        id: glide
        target: area.flickable
        property: "contentY"
        duration: 160
        easing.type: Easing.OutCubic
    }
}
