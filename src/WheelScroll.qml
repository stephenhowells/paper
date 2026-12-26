import QtQuick

// Scrolls a Flickable at a reading pace, by wheel or touchpad.
//
// A mouse wheel's notch glides about three lines. Wayland also reports a
// notch as about 15 px, and Qt's Flickable scrolls by that, so the wheel
// would crawl.
//
// A touchpad scrolls as Chromium does on Wayland, so Paper feels like the
// browser beside it: the page moves twelve times the touchpad's value (on
// Omarchy, whose touchpad scroll factor is 0.4, about five times the
// fingers' travel), a frame at a time, and when the fingers lift it carries
// on at their speed and slows on Chromium's fling curve. Qt's own handling
// follows the fingers one to one, and its fling tops out early and brakes
// at a constant rate.
MouseArea {
    id: area
    required property Flickable flickable
    property real notch: Math.round(theme.textSize * 1.17 * 6)
    // Chromium's: a compositor's 10 per wheel click, as 120 px.
    property real gain: 12
    // Distance the fingers moved since the last frame, in px.
    property real pending: 0
    // Recent moves, [time in ms, px], to tell the fingers' speed at lifting.
    property var recent: []
    // The speed the page carries on at, in px/s.
    property real coast: 0
    property bool touching: false
    // The page is moving under the touchpad, or carrying on after it.
    readonly property bool busy: frames.running

    // Pull to refresh: fingers moving the page down past its top stretch
    // it instead, with a resistance that grows; let go past `pullThreshold`
    // and `pulled` is said. Only fingers pull: a fling, or a wheel's
    // notches, stops at the top as before.
    property bool pullable: false
    // How far the top is stretched, in px.
    property real pull: 0
    readonly property real pullThreshold: Math.round(theme.textSize * 1.17 * 4)
    readonly property real pullLimit: pullThreshold * 1.8
    // Where the stretch rests while what it asked for happens; 0 lets go.
    property real pullRest: 0
    signal pulled()
    onPullRestChanged: if (!area.touching) area.settle()
    function settle() {
        settling.to = area.pullRest
        settling.restart()
    }
    // A child of the Flickable, over its content: a wheel event it declines
    // goes on to its parent, the Flickable.
    parent: flickable
    anchors.fill: parent
    LoggingCategory { id: scrollLog; name: "paper.scroll"; defaultLogLevel: LoggingCategory.Warning }
    // Takes only the wheel: clicks, drags and hovers reach what is below.
    acceptedButtons: Qt.NoButton

    // The fingers' speed as they lift, in px/s, worked out as Chromium does:
    // a least-squares fit of where they were, anchored at their last move
    // and counting back through the moves of the last 200 ms, pause before
    // lifting included.
    function liftSpeed(now) {
        const moves = area.recent
        if (moves.length === 0)
            return 0
        let elapsed = now - moves[moves.length - 1][0]
        // Fingers that came to rest before lifting meant to stop.
        if (elapsed > 150)
            return 0
        let n = 1, t = 0, x = 0, tt = 0, st = 0, tx = 0, sx = 0
        for (let i = moves.length - 1; i >= 0; --i) {
            // Each move took the time since the one before it.
            const dt = i > 0 ? moves[i][0] - moves[i - 1][0] : 16
            elapsed += dt
            if (elapsed > 200)
                break
            t += dt / 1000
            x += moves[i][1]
            ++n
            tt += t * t; st += t; tx += t * x; sx += x
        }
        if (n === 1)
            return 0
        const det = n * tt - st * st
        const v = det > 0 ? (n * tx - st * sx) / det : 0
        return Math.max(-20000, Math.min(20000, v))
    }

    // Lets go: whatever the page was doing stops where it is.
    function stop() {
        glide.stop()
        frames.stop()
        area.pending = 0
        area.coast = 0
        area.recent = []
    }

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

        // The compositor's time for this event, as Chromium uses.
        const now = wheelClock.last()
        // Fingers down stop nothing yet: only a move up or down does. A
        // sideways tick as they lift, which the compositor can send as a
        // gesture of its own, leaves the page carrying on.
        if (wheel.phase === Qt.ScrollBegin) {
            area.pending = 0
            area.recent = []
            area.touching = true
            settling.stop()
            return
        }
        if (wheel.phase === Qt.ScrollEnd || wheel.phase === Qt.ScrollMomentum) {
            area.touching = false
            // Let go of a stretch: it asks once, if far enough, and goes
            // back to rest, never into a fling.
            if (area.pull > 0 || settling.running) {
                frames.stop()
                area.pending = 0
                area.recent = []
                area.coast = 0
                if (area.pull >= area.pullThreshold)
                    area.pulled()
                area.settle()
                return
            }
            console.debug(scrollLog, "lift at", now, "moves", JSON.stringify(area.recent))
            // An end with no moves before it, such as the same end handed
            // on again, leaves the page carrying on.
            if (area.recent.length === 0)
                return
            area.coast = area.liftSpeed(now)
            console.debug(scrollLog, "coast", area.coast)
            area.recent = []
            if (area.coast !== 0)
                frames.start()
            return
        }
        // Wayland's own units: Qt's angle is twelve times them, and its
        // pixels are rounded with the error carried on, so only one is read.
        const pixels = wheel.angleDelta.y !== 0 ? wheel.angleDelta.y / 12 : wheel.pixelDelta.y
        if (pixels === 0)
            return
        if (area.recent.length === 0) {
            glide.stop()
            f.cancelFlick()
            area.coast = 0
        }
        const moved = pixels * area.gain
        area.pending += moved
        area.recent = area.recent.filter((m) => now - m[0] <= 200).concat([[now, moved]])
        frames.start()
    }

    FrameAnimation {
        id: frames
        onTriggered: {
            const f = area.flickable
            const dt = Math.min(frames.frameTime, 0.05)
            let step = area.pending
            area.pending = 0
            // At the top, with the fingers on: down stretches, up gives the
            // stretch back before the page moves.
            if (area.pullable && area.touching) {
                const top = area.scrollTo(-Infinity)
                if (area.pull > 0 && step < 0) {
                    area.pull = Math.max(0, area.pull + step * 0.2)
                    step = 0
                } else if (step > 0 && f.contentY - step < top) {
                    const over = top - (f.contentY - step)
                    area.pull = Math.min(area.pullLimit, area.pull + over * 0.2 * (1 - area.pull / area.pullLimit))
                    step = f.contentY - top
                }
            }
            if (area.coast !== 0) {
                step += area.coast * dt
                // Chromium's fling curve: a falling exponential, less a
                // steady 172 px/s, so it comes to a definite stop.
                const sign = area.coast > 0 ? 1 : -1
                const speed = (Math.abs(area.coast) + 172) * Math.exp(-3.7 * dt) - 172
                area.coast = speed > 0 ? sign * speed : 0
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
        id: settling
        target: area
        property: "pull"
        duration: 260
        easing.type: Easing.OutCubic
    }

    NumberAnimation {
        id: glide
        target: area.flickable
        property: "contentY"
        duration: 160
        easing.type: Easing.OutCubic
    }
}
