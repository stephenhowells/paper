import QtQuick
import QtQuick.Window

// A thin ring that says a sync is coming or under way: drawn round as far
// as `progress` while it is pulled for, whole and in the accent once a
// release would sync, and a turning arc while it syncs.
Item {
    id: ring

    property real progress: 0
    property bool spinning: false
    property color color: "#888888"
    property color armedColor: color

    implicitWidth: 22
    implicitHeight: 22

    readonly property bool armed: !ring.spinning && ring.progress >= 1
    readonly property color shown: ring.armed ? ring.armedColor : ring.color

    Canvas {
        id: canvas
        // Drawn at the screen's own pixels, so the line stays crisp.
        readonly property real dpr: Screen.devicePixelRatio
        width: ring.width * dpr
        height: ring.height * dpr
        transformOrigin: Item.TopLeft
        scale: 1 / dpr
        onDprChanged: requestPaint()

        onPaint: {
            const context = getContext("2d")
            context.setTransform(1, 0, 0, 1, 0, 0)
            context.clearRect(0, 0, width, height)
            const line = 1.8 * dpr
            const radius = Math.min(width, height) / 2 - line
            // Turning, the arc is three quarters; pulled, as far as pulled.
            const sweep = ring.spinning ? 0.72 : Math.min(1, ring.progress)
            if (sweep <= 0)
                return
            context.strokeStyle = ring.shown
            context.lineWidth = line
            context.lineCap = "round"
            context.beginPath()
            context.arc(width / 2, height / 2, radius, -Math.PI / 2, -Math.PI / 2 + sweep * 2 * Math.PI * 0.999, false)
            context.stroke()
        }
    }

    // Turned whole rather than redrawn: a sync costs no painting.
    RotationAnimator on rotation {
        running: ring.spinning && ring.visible
        from: 0
        to: 360
        duration: 900
        loops: Animation.Infinite
        onRunningChanged: if (!running) ring.rotation = 0
    }

    onProgressChanged: canvas.requestPaint()
    onSpinningChanged: canvas.requestPaint()
    onShownChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
}
