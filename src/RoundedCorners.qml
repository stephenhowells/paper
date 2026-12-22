import QtQuick
import QtQuick.Window

// Rounds a picture's corners by painting what lies outside them in the colour
// behind it. A shader mask would be simpler, but the software renderer (no
// GPU, or QT_QUICK_BACKEND=software) can't run one and would show nothing.
Canvas {
    id: corners

    property real radius: 6
    property color color: "black"

    readonly property real dpr: Screen.devicePixelRatio
    canvasSize: Qt.size(Math.ceil(width * dpr), Math.ceil(height * dpr))

    onPaint: {
        const context = getContext("2d")
        context.setTransform(1, 0, 0, 1, 0, 0)
        context.clearRect(0, 0, canvasSize.width, canvasSize.height)
        context.setTransform(dpr, 0, 0, dpr, 0, 0)
        context.fillStyle = corners.color
        context.fillRule = Qt.OddEvenFill
        context.beginPath()
        context.rect(0, 0, width, height)
        context.roundedRect(0, 0, width, height, corners.radius, corners.radius)
        context.fill()
    }

    onColorChanged: requestPaint()
    onRadiusChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onDprChanged: requestPaint()
}
