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
    signal feedMenuRequested(var feedId, string title)
    signal optionsRequested()

    readonly property int ui: Math.round(theme.textSize * 1.17)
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

    function step(delta) {
        const next = backend.sourceIndex + delta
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
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        // Labels say AlignLeft so mirroring puts them on the right in a
        // right-to-left language even when a feed's name is in English.
        delegate: Item {
            id: row
            required property int index
            required property string title
            required property int unread
            required property bool isFeed
            required property bool isCategory
            required property int kind
            required property var sourceId
            required property string icon

            readonly property bool current: row.index === backend.sourceIndex
            readonly property color surface: row.current ? (pane.focused ? pane.selection : Qt.rgba(pane.selection.r, pane.selection.g, pane.selection.b, 0.55))
                                                         : pane.color
            // A category starts a group, with room above it.
            readonly property real gap: row.isCategory ? pane.ui * 1.1 : 0

            width: ListView.view.width
            height: Math.round(label.implicitHeight + pane.ui * 0.95 + row.gap)

            Rectangle {
                anchors.fill: parent
                anchors.topMargin: row.gap
                radius: theme.corner
                // Clear is a clear copy of the selection's colour: "transparent" is
                // clear black, and a fade from it to a light grey passes through a dark one.
                color: row.current ? row.surface
                     : hover.hovered ? Qt.rgba(pane.fg.r, pane.fg.g, pane.fg.b, 0.05)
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
                anchors.right: count.left
                anchors.leftMargin: row.isCategory ? 10 : Math.round(10 + pane.ui * 1.15 + pane.ui * 0.65)
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: row.gap / 2
                textFormat: Text.PlainText
                text: row.title
                elide: Text.ElideRight
                font.pixelSize: row.isCategory ? Math.round(pane.ui * 0.78) : pane.ui
                font.weight: row.isCategory ? Font.DemiBold : Font.Normal
                font.letterSpacing: row.isCategory ? 0.9 : 0
                font.capitalization: row.isCategory ? Font.AllUppercase : Font.MixedCase
                color: row.isCategory ? theme.quiet(0.5, row.surface)
                                      : row.unread > 0 || row.current ? pane.fg : theme.quiet(0.62, row.surface)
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
                    backend.selectSource(row.index)
                    pane.picked()
                    if (button === Qt.RightButton && row.isFeed)
                        pane.feedMenuRequested(row.sourceId, row.title)
                }
            }
        }
    }

    WheelScroll { flickable: list; notch: Math.round(pane.ui * 2.3 * 3) }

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
        anchors.leftMargin: 20
        anchors.rightMargin: 8
        height: Math.round(pane.ui * 3)
        spacing: 4

        Label {
            Layout.fillWidth: true
            elide: Text.ElideRight
            font.pixelSize: Math.round(pane.ui * 0.82)
            color: backend.offline ? theme.colors.red : pane.muted
            text: backend.offline ? qsTr("Offline") : backend.refreshing ? qsTr("Refreshing…") : ""
        }

        ToolButton {
            id: options
            objectName: "optionsButton"
            text: "⋯"
            font.pixelSize: Math.round(pane.ui * 1.3)
            Material.foreground: pane.muted
            Material.roundedScale: theme.corner
            focusPolicy: Qt.NoFocus
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: qsTr("Menu (O)")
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
