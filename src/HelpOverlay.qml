import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Every shortcut, on ?.
Popup {
    id: help

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color fg: theme.foreground

    anchors.centerIn: Overlay.overlay
    // A dim over the window rather than Material's grey wash.
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.55) }
    modal: true
    focus: true
    // Fits the window: as many columns as its height needs and its width
    // holds, so a tiled column shows every shortcut; it scrolls only when
    // even that can't fit.
    readonly property real room: (parent ? parent.width : 1280) - ui * 2
    readonly property real tallest: (parent ? parent.height : 800) - ui * 2
    // Compact too in a short window, so widening it never starts a scroll.
    readonly property bool narrow: room < ui * 56 || tallest < ui * 58
    padding: Math.round(ui * (narrow ? 1.4 : 2))
    readonly property int gap: Math.round(ui * (narrow ? 1.6 : 2.8))
    readonly property int rowSpacing: Math.round(ui * (narrow ? 0.35 : 0.5))
    // A column reads well from 19 lines of type wide, and is never wider than 29.
    readonly property int mostColumns: Math.max(1, Math.min(4, Math.floor((room - 2 * padding + gap) / (ui * 19 + gap))))
    readonly property int columns: {
        // A line's slack, since the estimate can be a little short.
        const rowsRoom = tallest - topPadding - bottomPadding - title.implicitHeight - content.spacing - ui
        let shortest = mostColumns, least = Infinity
        for (let c = 1; c <= mostColumns; ++c) {
            const height = help.balance(help.estimate(c), c).height
            if (height <= rowsRoom)
                return c
            if (height < least) {
                least = height
                shortest = c
            }
        }
        return shortest
    }
    width: Math.min(room, columns * ui * 29 + (columns - 1) * gap + 2 * padding)
    height: Math.min(implicitHeight, tallest)
    onOpened: scroller.contentY = 0
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.corner
    }

    // Every shortcut in reading order: getting around, then acting on an
    // article. The columns cut it wherever balances them.
    readonly property var shortcuts: [
        { keys: "J  K", action: qsTr("Next or previous article") },
        { keys: "Shift  J  K", action: qsTr("Next or previous source") },
        { keys: "G  I", action: qsTr("Go to Inbox") },
        { keys: "G  S", action: qsTr("Go to Starred") },
        { keys: "G  T", action: qsTr("Go to Today") },
        { keys: "G  G", action: qsTr("Go to any source or recent article") },
        { keys: "G  F", action: qsTr("Go to the article's feed") },
        { keys: "Ctrl  P", action: qsTr("Go to any source or recent article") },
        { keys: "H  L", action: qsTr("Move between panes") },
        { keys: "Space", action: qsTr("Page down, then the next unread") },
        { keys: "Shift  Space", action: qsTr("Page up") },
        { keys: "Enter", action: qsTr("Read the selected article") },
        { keys: "1  2  3", action: qsTr("Show one, two or three panes") },
        { keys: "U", action: qsTr("Show unread or all articles") },
        { keys: "Ctrl  +  −  0", action: qsTr("Larger, smaller or usual reading size") },
        { keys: "/", action: qsTr("Search") },
        { keys: "Esc", action: qsTr("Close the page, clear the search, or go back") },
        { keys: "?", action: qsTr("Show or hide the shortcuts") },
        { keys: "Q", action: qsTr("Quit") }
    ].concat([
        { keys: "M", action: qsTr("Mark read or unread") },
        { keys: "S", action: qsTr("Star or unstar") },
        { keys: "A", action: qsTr("Mark all as read") },
        { keys: "Shift  A", action: qsTr("Mark older ones as read") },
        { keys: "Z", action: qsTr("Undo marking as read") },
        { keys: "V", action: qsTr("Show the original here") },
        { keys: "Shift  V", action: qsTr("Open in your browser") },
        { keys: "Alt  ←  →", action: qsTr("Back or forward: articles read, or in the page") },
        { keys: "C", action: qsTr("Copy the link, or the page's") },
        { keys: "Shift  C", action: qsTr("Copy as Markdown, with the selection") },
        { keys: "G  L", action: qsTr("Go to a section or open a link") },
        { keys: "T", action: qsTr("Show or hide a TL;DR") },
        { keys: "I", action: qsTr("Show a picture full size") },
        { keys: "Ctrl  F", action: qsTr("Find in the article or page") }
    ].concat(backend.canSave ? [
        { keys: backend.saveShortcut.replace(/\+(?!$)/g, "  "), action: backend.saveTarget !== "" ? qsTr("Save to %1").arg(backend.saveTargetName) : qsTr("Save…") },
        { keys: backend.pickShortcut.replace(/\+(?!$)/g, "  "), action: qsTr("Save somewhere else") }
    ] : [
        // With nowhere to save, the same key copies.
        { keys: backend.pickShortcut.replace(/\+(?!$)/g, "  "), action: qsTr("Copy as Markdown") }
    ]).concat([
        { keys: "F", action: qsTr("Full article, or the feed's version") },
        { keys: "R", action: qsTr("Refresh") },
        { keys: "N", action: qsTr("Subscribe") },
        { keys: "Del", action: qsTr("Unsubscribe from the feed") },
        { keys: "D", action: qsTr("Switch light and dark") },
        { keys: "O", action: qsTr("Menu") }
    ]))
    // Where an action starts: past the widest keys, so a long shortcut of
    // your own never covers one, and the same in every column.
    readonly property real widestKeys: {
        let widest = 0
        for (let i = 0; i < rows.count; ++i)
            widest = Math.max(widest, rows.itemAt(i) ? rows.itemAt(i).keysWidth : 0)
        return widest
    }
    readonly property real keysWidth: widestKeys + Math.round(ui * 0.6)
    readonly property int keysGap: Math.round(ui * (narrow ? 0.9 : 1.2))
    readonly property int capHeight: Math.round(ui * 1.7)

    function columnWidth(c) {
        return (Math.min(room, c * ui * 29 + (c - 1) * gap + 2 * padding) - 2 * padding - (c - 1) * gap) / c
    }

    // Each row's height in columns of c, before they're laid out: its action
    // in lines at that width, or the keycaps when they're taller.
    function estimate(c) {
        const wide = Math.max(1, (columnWidth(c) - keysWidth - keysGap) * 0.92)
        return help.shortcuts.map((s) => {
            return Math.max(capHeight, Math.ceil(metrics.advanceWidth(s.action) / wide) * metrics.height)
        })
    }

    // The rows in order, cut into c columns whose tallest is as short as it
    // can be: the columns come out about equal, however the rows wrap.
    function balance(heights, c) {
        const n = heights.length
        const prefix = [0]
        for (const h of heights)
            prefix.push(prefix[prefix.length - 1] + h)
        const span = (i, j) => j > i ? prefix[j] - prefix[i] + rowSpacing * (j - i - 1) : 0
        let best = prefix.map((_, j) => span(0, j))
        const cuts = []
        for (let k = 1; k < c; ++k) {
            const next = [], cut = []
            for (let j = 0; j <= n; ++j) {
                next.push(Infinity)
                cut.push(0)
                for (let i = 0; i <= j; ++i) {
                    const tallest = Math.max(best[i], span(i, j))
                    // On a tie, the earlier column takes the row.
                    if (tallest < next[j] || (tallest === next[j] && i < j)) {
                        next[j] = tallest
                        cut[j] = i
                    }
                }
            }
            best = next
            cuts.push(cut)
        }
        const starts = [n]
        for (let k = cuts.length - 1; k >= 0; --k)
            starts.unshift(cuts[k][starts[0]])
        starts.unshift(0)
        return { height: best[n], starts: starts }
    }

    FontMetrics { id: metrics; font: help.font }

    contentItem: Flickable {
        id: scroller
        implicitHeight: content.implicitHeight
        contentWidth: width
        contentHeight: content.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        focus: true
        // The keys that scroll the sheet when it doesn't fit.
        function scrollBy(dy) {
            scroller.contentY = Math.max(0, Math.min(scroller.contentHeight - scroller.height, scroller.contentY + dy))
        }
        Keys.onDownPressed: scroller.scrollBy(help.ui * 2)
        Keys.onUpPressed: scroller.scrollBy(-help.ui * 2)
        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_PageDown || event.key === Qt.Key_Space || event.key === Qt.Key_J) {
                scroller.scrollBy(event.key === Qt.Key_J ? help.ui * 2 : scroller.height * 0.85)
                event.accepted = true
            } else if (event.key === Qt.Key_PageUp || event.key === Qt.Key_K) {
                scroller.scrollBy(event.key === Qt.Key_K ? -help.ui * 2 : -scroller.height * 0.85)
                event.accepted = true
            }
        }
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: content
            width: scroller.width
            spacing: Math.round(help.ui * 1.2)
            // A popup is not an Item and doesn't inherit the window's mirroring,
            // so its content opts in.
            LayoutMirroring.enabled: help.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                id: title
                text: qsTr("Keyboard Shortcuts")
                font.pixelSize: Math.round(help.ui * 1.3)
                font.weight: Font.DemiBold
            }

            Item {
                id: sheet
                objectName: "shortcutColumns"
                Layout.fillWidth: true
                implicitHeight: plan.height
                readonly property real columnWidth: (width - (help.columns - 1) * help.gap) / help.columns
                // Each row's column and place in it, from the rows as laid out.
                readonly property var plan: {
                    const heights = []
                    for (let i = 0; i < rows.count; ++i)
                        heights.push(rows.itemAt(i) ? rows.itemAt(i).implicitHeight : 0)
                    const cut = help.balance(heights, help.columns)
                    const column = [], y = []
                    for (let c = 0; c < help.columns; ++c) {
                        let top = 0
                        for (let i = cut.starts[c]; i < cut.starts[c + 1]; ++i) {
                            column.push(c)
                            y.push(top)
                            top += heights[i] + help.rowSpacing
                        }
                    }
                    return { height: cut.height, column: column, y: y }
                }

                Repeater {
                    id: rows
                    model: help.shortcuts
                    delegate: RowLayout {
                        required property var modelData
                        required property int index
                        readonly property int column: sheet.plan.column[index] ?? 0
                        width: sheet.columnWidth
                        x: help.rightToLeft ? sheet.width - (column + 1) * width - column * help.gap
                                            : column * (width + help.gap)
                        y: sheet.plan.y[index] ?? 0
                        spacing: help.keysGap
                        readonly property real keysWidth: caps.implicitWidth

                        // Each key as a keycap.
                        Row {
                            id: caps
                            Layout.alignment: Qt.AlignTop
                            Layout.preferredWidth: help.keysWidth
                            spacing: 4
                            Repeater {
                                model: modelData.keys.split("  ")
                                delegate: Rectangle {
                                    required property string modelData
                                    width: Math.max(height, cap.implicitWidth + Math.round(help.ui * 0.8))
                                    height: help.capHeight
                                    radius: theme.corner
                                    color: Qt.rgba(help.fg.r, help.fg.g, help.fg.b, 0.06)
                                    border.color: Qt.rgba(help.fg.r, help.fg.g, help.fg.b, 0.14)
                                    Label {
                                        id: cap
                                        anchors.centerIn: parent
                                        text: parent.modelData
                                        font.pixelSize: Math.round(help.ui * 0.86)
                                        font.weight: Font.DemiBold
                                    }
                                }
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignVCenter
                            wrapMode: Text.Wrap
                            text: modelData.action
                            color: theme.quiet(0.8, theme.background)
                        }
                    }
                }
            }
        }
    }
}
