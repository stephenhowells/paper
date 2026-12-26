import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The sources: Unread, Starred and Today, then each category with its feeds,
// each with a quiet count of what is unread.
Rectangle {
    id: pane

    property bool focused: false
    readonly property alias optionsButton: options
    signal picked()
    // A source clicked to read, not to open its menu.
    signal chosen()
    // `at`: the row, when the keyboard asked; otherwise at the pointer.
    signal feedMenuRequested(var feedId, string title, var categoryId, bool fullText, var at)
    signal categoryMenuRequested(var categoryId, string title, bool empty, var at)

    // The selected source's menu, from the keyboard.
    function openMenu() {
        const at = list.currentItem
        const row = backend.sources.rowAt(list.currentIndex)
        if (!at || row.kind === undefined)
            return
        if (row.kind === 4)
            pane.feedMenuRequested(row.sourceId, row.title, row.categoryId, row.fullText, at)
        else if (row.kind === 3)
            pane.categoryMenuRequested(row.sourceId, row.title, backend.categoryEmpty(row.sourceId), at)
        else
            pane.listMenuRequested(row.kind, row.title, at)
    }
    signal listMenuRequested(int kind, string title, var at)
    signal newCategoryRequested()
    signal optionsRequested()

    // The feed being dragged to another category, and the category under it.
    property var dragged: null
    property var dropCategory: 0

    function dragTo(point) {
        // Held near its leading end, which is the right in a right-to-left language.
        ghost.x = point.x - ghost.width * (Qt.application.layoutDirection === Qt.RightToLeft ? 0.75 : 0.25)
        ghost.y = point.y - ghost.height / 2
        const inList = pane.mapToItem(list.contentItem, point.x, point.y)
        // A smart list's category is 0: nowhere to land.
        const target = backend.sources.categoryAt(list.indexAt(inList.x, inList.y))
        pane.dropCategory = target !== pane.dragged.categoryId ? target : 0
    }

    function endDrag() {
        if (pane.dragged && pane.dropCategory > 0)
            backend.moveFeed(pane.dragged.id, pane.dropCategory)
        pane.dragged = null
        pane.dropCategory = 0
    }

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color fg: theme.foreground
    readonly property color muted: theme.quiet(0.5, pane.color)
    readonly property color selection: theme.colors.selection

    // A shade off the window, so the column reads as a margin, not a panel.
    color: Qt.tint(theme.background, Qt.rgba(fg.r, fg.g, fg.b, 0.03))
    clip: true

    // Re-rendered when the language, and so the digits, change.
    function number(value) {
        void translator.language
        return value.toLocaleString(Qt.locale(), "f", 0)
    }

    // A feed in a folded category is out of sight, unless it's the one
    // being read.
    function hidden(row) {
        const source = backend.sources.rowAt(row)
        return source.kind === 4 && backend.folded.includes(source.categoryId) && row !== backend.sourceIndex
    }

    // The next source in sight, skipping folded ones.
    function step(delta) {
        let next = backend.sourceIndex + delta
        while (next >= 0 && next < list.count && pane.hidden(next))
            next += delta
        if (next >= 0 && next < list.count)
            backend.selectSource(next)
    }

    ListView {
        id: list
        objectName: "sourceList"
        anchors.fill: parent
        anchors.topMargin: pane.ui * 1.6
        anchors.bottomMargin: statusRow.height
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        model: backend.sources
        currentIndex: backend.sourceIndex
        boundsBehavior: Flickable.StopAtBounds
        highlightFollowsCurrentItem: false
        // A press and move drags a feed; the wheel and touchpad scroll.
        interactive: false
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        // Labels say AlignLeft so mirroring puts them on the right in a
        // right-to-left language even when a feed's name is in English.
        delegate: Item {
            id: row
            // The feed being dragged stays in place, faint, until it lands.
            opacity: row.isFeed && pane.dragged && pane.dragged.id === row.sourceId ? 0.4 : 1
            required property int index
            required property string title
            required property int unread
            required property bool isFeed
            required property bool isCategory
            required property int kind
            required property var sourceId
            required property string icon
            required property var categoryId
            required property bool fullText
            required property string error
            required property bool disabled
            Accessible.role: Accessible.ListItem
            Accessible.name: row.unread > 0 ? row.title + ", " + qsTr("%Ln unread", "", row.unread) : row.title
            Accessible.selected: row.current
            readonly property bool folded: row.isCategory ? backend.folded.includes(row.sourceId)
                                                          : row.isFeed && backend.folded.includes(row.categoryId)
            // Folded away, unless it's the one being read.
            readonly property bool tucked: row.isFeed && row.folded && !row.current
            // Its category is where a dragged feed would land.
            readonly property bool dropTarget: pane.dropCategory > 0 && row.categoryId === pane.dropCategory

            readonly property bool current: row.index === backend.sourceIndex
            readonly property color surface: row.current ? (pane.focused ? pane.selection : Qt.rgba(pane.selection.r, pane.selection.g, pane.selection.b, 0.55))
                                                         : pane.color
            // A category starts a group, with room above it.
            readonly property real gap: row.isCategory ? pane.ui * 1.1 : 0

            width: ListView.view.width
            height: row.tucked ? 0 : Math.round(label.implicitHeight + pane.ui * 0.95 + row.gap)
            visible: !row.tucked

            Rectangle {
                anchors.fill: parent
                anchors.topMargin: row.gap
                radius: theme.corner
                // Clear is a clear copy of the selection's colour: "transparent" is
                // clear black, and a fade from it to a light grey passes through a dark one.
                color: row.dropTarget && row.isCategory ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16)
                     : row.dropTarget ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.07)
                     : row.current ? row.surface
                     : hover.hovered && !pane.dragged ? Qt.rgba(pane.fg.r, pane.fg.g, pane.fg.b, 0.05)
                     : Qt.rgba(pane.selection.r, pane.selection.g, pane.selection.b, 0)
                Behavior on color { ColorAnimation { duration: 90 } }
            }

            // Smart lists carry a line icon, feeds their own; categories
            // are labels with none.
            LineIcon {
                id: listIcon
                visible: row.kind < 3
                anchors.left: parent.left
                anchors.leftMargin: 10
                anchors.verticalCenter: label.verticalCenter
                width: Math.round(pane.ui * 1.15)
                height: width
                name: ["inbox", "star", "sun"][row.kind] ?? ""
                color: row.current ? theme.accent : theme.quiet(0.55, row.surface, 3)
            }
            FeedIcon {
                id: feedIcon
                visible: row.isFeed
                anchors.left: parent.left
                anchors.leftMargin: 10
                anchors.verticalCenter: label.verticalCenter
                width: Math.round(pane.ui * 1.15)
                height: width
                source: row.icon
                title: row.title
                dim: row.unread > 0 || row.current ? 1 : 0.6
            }

            Label {
                id: label
                horizontalAlignment: Text.AlignLeft
                anchors.left: parent.left
                anchors.right: problem.visible ? problem.left : count.left
                anchors.leftMargin: row.isCategory ? 10 : Math.round(10 + pane.ui * 1.15 + pane.ui * 0.65)
                // Room for the fold's chevron after a category's name, on
                // the side the name ends.
                rightPadding: row.isCategory && !pane.rightToLeft ? Math.round(pane.ui * 1.2) : 0
                leftPadding: row.isCategory && pane.rightToLeft ? Math.round(pane.ui * 1.2) : 0
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: row.gap / 2
                textFormat: Text.PlainText
                text: row.title
                elide: Text.ElideRight
                font.pixelSize: row.isCategory ? Math.round(pane.ui * 0.78) : pane.ui
                font.weight: row.isCategory ? Font.DemiBold : Font.Normal
                // Tracking pulls a joined script's letters apart.
                font.letterSpacing: row.isCategory && !/[\u0590-\u08ff\ufb1d-\ufefc]/.test(row.title) ? 0.9 : 0
                font.capitalization: row.isCategory ? Font.AllUppercase : Font.MixedCase
                color: row.dropTarget && row.isCategory ? theme.legible(theme.accent, row.surface)
                     : row.isCategory ? theme.quiet(0.5, row.surface)
                                      : row.disabled ? theme.quiet(0.45, row.surface, 3)
                                      : row.unread > 0 || row.current ? pane.fg : theme.quiet(0.62, row.surface)
            }

            // A category folds and unfolds from the chevron after its name,
            // shown while folded or under the pointer.
            LineIcon {
                id: chevron
                objectName: "foldChevron"
                visible: row.isCategory
                opacity: row.folded || hover.hovered ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: theme.ms(120) } }
                x: pane.rightToLeft
                   ? Math.max(label.x + label.width - label.contentWidth - Math.round(pane.ui * 0.25) - width, count.x + count.width + 4)
                   : Math.min(label.x + label.contentWidth + Math.round(pane.ui * 0.25), count.x - width - 4)
                anchors.verticalCenter: label.verticalCenter
                width: Math.round(pane.ui * 0.95)
                height: width
                name: "chevron"
                // Folded, it points along the reading, as a closed list does.
                rotation: row.folded ? (pane.rightToLeft ? 90 : -90) : 0
                Behavior on rotation { NumberAnimation { duration: theme.ms(140); easing.type: Easing.OutCubic } }
                color: theme.quiet(0.5, row.surface, 3)
                TapHandler {
                    // Wider than it looks, so it's easy to hit.
                    margin: Math.round(pane.ui * 0.4)
                    gesturePolicy: TapHandler.ReleaseWithinBounds
                    grabPermissions: PointerHandler.TakeOverForbidden
                    onTapped: backend.setFolded(row.sourceId, !row.folded)
                }
            }

            // A feed Miniflux can't fetch: a quiet mark where its count goes.
            LineIcon {
                id: problem
                objectName: "feedProblem"
                visible: row.isFeed && row.error !== ""
                anchors.right: count.left
                anchors.rightMargin: count.text !== "" ? 6 : 0
                anchors.verticalCenter: label.verticalCenter
                width: Math.round(pane.ui * 0.95)
                height: width
                name: "alert"
                color: theme.quiet(0.5, row.surface, 3)
                HoverHandler { id: problemHover }
                ToolTip.visible: problemHover.hovered
                ToolTip.delay: 400
                ToolTip.text: qsTr("Miniflux couldn't fetch this feed. Right-click to see why.")
            }

            Label {
                id: count
                anchors.right: parent.right
                anchors.rightMargin: 10
                anchors.baseline: label.baseline
                text: row.unread > 0 ? pane.number(row.unread) : ""
                font.pixelSize: Math.round(pane.ui * 0.86)
                font.weight: Font.Medium
                font.features: { "tnum": 1 }
                color: theme.quiet(0.5, row.surface)
            }

            HoverHandler { id: hover }
            TapHandler {
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onTapped: (point, button) => {
                    // A menu opened on a source leaves the list shown as it is.
                    if (button === Qt.LeftButton) {
                        backend.selectSource(row.index)
                        pane.picked()
                        pane.chosen()
                    }
                    if (button === Qt.RightButton && row.isFeed)
                        pane.feedMenuRequested(row.sourceId, row.title, row.categoryId, row.fullText, null)
                    else if (button === Qt.RightButton && row.isCategory)
                        pane.categoryMenuRequested(row.sourceId, row.title, backend.categoryEmpty(row.sourceId), null)
                    else if (button === Qt.RightButton)
                        pane.listMenuRequested(row.kind, row.title, null)
                }
            }
            // A feed dragged onto another category moves there.
            DragHandler {
                enabled: row.isFeed
                target: null
                onActiveChanged: {
                    if (active) {
                        pane.dragged = { id: row.sourceId, title: row.title, icon: row.icon, categoryId: row.categoryId }
                        // Under the pointer from the start, not where it last was.
                        pane.dragTo(row.mapToItem(pane, centroid.position))
                    } else
                        pane.endDrag()
                }
                onCentroidChanged: if (active && pane.dragged) pane.dragTo(row.mapToItem(pane, centroid.position))
            }
        }
    }

    WheelScroll { flickable: list; notch: Math.round(pane.ui * 2.3 * 3) }

    // The feed being dragged, under the pointer.
    Rectangle {
        id: ghost
        objectName: "dragGhost"
        visible: pane.dragged !== null
        z: 10
        width: Math.min(list.width * 0.85, ghostRow.implicitWidth + pane.ui * 1.6)
        height: Math.round(pane.ui * 2.3)
        radius: theme.corner
        color: theme.background
        border.color: theme.colors.selection
        opacity: 0.96

        RowLayout {
            id: ghostRow
            anchors.fill: parent
            anchors.leftMargin: Math.round(pane.ui * 0.6)
            anchors.rightMargin: Math.round(pane.ui * 0.8)
            spacing: Math.round(pane.ui * 0.55)
            FeedIcon {
                Layout.preferredWidth: Math.round(pane.ui * 1.15)
                Layout.preferredHeight: Math.round(pane.ui * 1.15)
                source: pane.dragged ? pane.dragged.icon : ""
                title: pane.dragged ? pane.dragged.title : ""
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignLeft
                textFormat: Text.PlainText
                elide: Text.ElideRight
                text: pane.dragged ? pane.dragged.title : ""
                font.pixelSize: pane.ui
                color: pane.fg
            }
        }
    }

    // The empty state is a message, never a blank pane.
    Label {
        anchors.centerIn: parent
        width: parent.width - 40
        visible: list.count === 0
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: backend.offline ? qsTr("Can't reach the server.") : qsTr("Loading…")
        color: pane.muted
    }

    // Status and the one menu, at the foot of the column.
    RowLayout {
        id: statusRow
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        height: Math.round(pane.ui * 3)
        spacing: 4

        // New category in the leading corner, the menu in the trailing one.
        ToolButton {
            objectName: "newCategoryButton"
            text: "+"
            font.pixelSize: Math.round(pane.ui * 1.3)
            Material.foreground: pane.muted
            Material.roundedScale: theme.corner
            focusPolicy: Qt.NoFocus
            Accessible.name: qsTr("New Category…")
            onClicked: pane.newCategoryRequested()
        }

        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignLeft
            elide: Text.ElideRight
            font.pixelSize: Math.round(pane.ui * 0.82)
            objectName: "statusLine"
            color: backend.offline ? theme.colors.red : pane.muted
            // Changes not yet on the server are counted, offline or while
            // it fails, so none is a surprise.
            text: backend.offline ? (backend.waiting > 0 ? qsTr("Offline · %Ln waiting", "", backend.waiting) : qsTr("Offline"))
                : backend.refreshing ? qsTr("Refreshing…")
                : backend.waiting > 0 ? qsTr("%Ln changes waiting", "", backend.waiting) : ""
        }

        ToolButton {
            id: options
            objectName: "optionsButton"
            text: "⋯"
            font.pixelSize: Math.round(pane.ui * 1.3)
            Material.foreground: pane.muted
            Material.roundedScale: theme.corner
            focusPolicy: Qt.NoFocus
            Accessible.name: qsTr("Menu")
            onClicked: pane.optionsRequested()
        }
    }

    // The line between this pane and the next.
    Rectangle {
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 1
        color: Qt.rgba(pane.fg.r, pane.fg.g, pane.fg.b, 0.07)
    }
}
