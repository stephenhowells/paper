import QtQuick

// Rounds a picture's corners by painting what lies outside them in the colour
// behind it. A shader mask would be simpler, but the software renderer (no
// GPU, or QT_QUICK_BACKEND=software) can't run one and would show nothing.
Canvas {
    id: corners

    property real radius: 6
    property color color: "black"

    // Drawn in the item's own units: the canvas already renders at the
    // screen's pixel ratio, and a larger canvasSize would crop the far corners.
    onPaint: {
        const context = getContext("2d")
        context.clearRect(0, 0, width, height)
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
}
