import QtQuick
import QtQuick.Window

// A small line icon, drawn rather than loaded, in the color it's given, the
// way Plain and Omawrite draw theirs. Paths are SVG path data on a 24-unit
// square. `filled` fills the shape too: a starred star, an unread dot.
Item {
    id: icon

    property string name
    property color color: "#666666"
    property bool filled: false

    width: 18
    height: 18

    readonly property var paths: ({
        "star": "M12 3.6 L14.6 8.9 L20.4 9.7 L16.2 13.8 L17.2 19.6 L12 16.9 L6.8 19.6 L7.8 13.8 L3.6 9.7 L9.4 8.9 Z",
        "back": "M15 5 L8 12 L15 19",
        "forward": "M9 5 L16 12 L9 19",
        // A category's fold: open points down, folded along the reading.
        "chevron": "M8 10 L12 14 L16 10",
        // A feed Miniflux can't fetch: a ring with a stroke and a point.
        "alert": "M19 12 A7 7 0 1 1 5 12 A7 7 0 1 1 19 12 Z M12 8.2 L12 12.6 M12 15.6 L12 15.8",
        "check": "M6 12.5 L10 16.5 L18 8",
        "minus": "M6.5 12 L17.5 12",
        "plus": "M6.5 12 L17.5 12 M12 6.5 L12 17.5",
        "circle": "M19 12 A7 7 0 1 1 5 12 A7 7 0 1 1 19 12 Z",
        "open": "M14 4 L20 4 L20 10 M20 4 L11 13 M18 14 L18 19 L5 19 L5 6 L10 6",
        "document": "M6 3 L15 3 L19 7 L19 21 L6 21 Z M9.5 11 L15.5 11 M9.5 14.5 L15.5 14.5 M9.5 18 L13 18",
        "link": "M10 14 L14 10 M8.5 11.5 L6.5 13.5 A3.5 3.5 0 0 0 11.5 18.5 L13.5 16.5 M15.5 12.5 L17.5 10.5 A3.5 3.5 0 0 0 12.5 5.5 L10.5 7.5",
        // A lens, for finding words.
        "search": "M16 10.5 A5.5 5.5 0 1 1 5 10.5 A5.5 5.5 0 1 1 16 10.5 Z M14.5 14.5 L19.5 19.5",
        "inbox": "M4 13 L4 19 L20 19 L20 13 L17 5 L7 5 Z M4 13 L9 13 L10 15.5 L14 15.5 L15 13 L20 13",
        // Readwise Reader's app mark: its square, and inside it the serif R
        // from the official logo, filled (see `marks`).
        "readwise": "M7.5 3.5 L16.5 3.5 A4 4 0 0 1 20.5 7.5 L20.5 16.5 A4 4 0 0 1 16.5 20.5 L7.5 20.5 A4 4 0 0 1 3.5 16.5 L3.5 7.5 A4 4 0 0 1 7.5 3.5 Z",
        // Raindrop.io's drop, and a bookmark for a save with no service chosen.
        "raindrop": "M12 3.6 C12 3.6 5.6 10.4 5.6 14.6 A6.4 6.4 0 0 0 18.4 14.6 C18.4 10.4 12 3.6 12 3.6 Z",
        // A spark, for what an AI writes.
        "sparkle": "M12 4 Q12.8 11.2 20 12 Q12.8 12.8 12 20 Q11.2 12.8 4 12 Q11.2 11.2 12 4 Z",
        "bookmark": "M7 4 L17 4 L17 20 L12 16.4 L7 20 Z",
        "sun": "M15.5 12 A3.5 3.5 0 1 1 8.5 12 A3.5 3.5 0 1 1 15.5 12 Z M12 3 L12 5 M12 19 L12 21 M3 12 L5 12 M19 12 L21 12 M5.6 5.6 L7 7 M17 17 L18.4 18.4 M5.6 18.4 L7 17 M17 7 L18.4 5.6"
    })

    // Filled marks drawn over a glyph, in the 50-unit grid of the logo they
    // come from, centred in the glyph.
    readonly property var marks: ({
        "readwise": "M36.2225 35.7866C37.2767 37.5404 38.1366 38.1234 39.8953 38.3323V40.0861H31.2186L23.091 26.527H21.0603V35.4174C21.0603 37.7979 21.6481 38.1282 24.15 38.3371V40.0909H11.0525V38.3371C13.5544 38.1282 14.1423 37.793 14.1423 35.4174V15.5524C14.1423 13.1331 13.6322 12.8416 11.0525 12.6327V10.8789H24.5338C32.6615 10.8789 36.9075 12.589 36.9075 18.5985C36.9075 23.1457 34.6971 25.3173 30.2422 26.0655L36.2225 35.7866ZM22.2311 13.7161C21.5266 13.7161 21.0603 14.2164 21.0603 14.9695V23.6898H24.4221C27.9005 23.6898 29.9701 22.4364 29.9701 18.5985C29.9701 14.7168 27.9005 13.7161 24.5387 13.7161H22.2311Z"
    })

    Canvas {
        id: canvas

        // Canvas rasterizes one surface pixel per logical pixel and gets
        // upscaled blurry on hidpi screens. Draw at the physical size and
        // scale the item back down so surface pixels match screen pixels.
        readonly property real dpr: Screen.devicePixelRatio
        width: icon.width * dpr
        height: icon.height * dpr
        transformOrigin: Item.TopLeft
        scale: 1 / dpr
        onDprChanged: requestPaint()

        onPaint: {
            const context = getContext("2d")
            context.setTransform(1, 0, 0, 1, 0, 0)
            context.clearRect(0, 0, width, height)
            context.setTransform(dpr * icon.width / 24, 0, 0, dpr * icon.height / 24, 0, 0)
            context.strokeStyle = icon.color
            context.fillStyle = icon.color
            context.lineWidth = 1.7
            context.lineCap = "round"
            context.lineJoin = "round"
            context.beginPath()
            context.path = icon.paths[icon.name] || ""
            if (icon.filled)
                context.fill()
            context.stroke()
            const mark = icon.marks[icon.name]
            if (mark) {
                const unit = dpr * icon.width / 24
                const k = 0.36 * unit
                context.setTransform(k, 0, 0, k, (12 - 25.5 * 0.36) * unit, (12 - 25.5 * 0.36) * unit)
                context.beginPath()
                context.path = mark
                context.fillRule = Qt.OddEvenFill
                context.fill()
            }
        }

        Connections {
            target: icon
            function onColorChanged() { canvas.requestPaint() }
            function onNameChanged() { canvas.requestPaint() }
            function onFilledChanged() { canvas.requestPaint() }
            function onWidthChanged() { canvas.requestPaint() }
        }
    }
}
