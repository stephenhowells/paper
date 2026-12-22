import QtQuick
import QtQuick.Controls

// A feed's icon from Miniflux, or, when it has none, its initial on a tint
// picked from the feed's name, so each feed keeps the same one.
Item {
    id: feedIcon

    property string source
    property string title
    property real dim: 1

    width: 18
    height: 18

    readonly property bool loaded: picture.status === Image.Ready
    readonly property var tints: [theme.colors.blue, theme.colors.green, theme.colors.magenta,
                                  theme.colors.cyan, theme.colors.yellow, theme.colors.orange, theme.colors.red]
    readonly property color tint: {
        let hash = 0
        for (let i = 0; i < feedIcon.title.length; ++i)
            hash = (hash * 31 + feedIcon.title.charCodeAt(i)) % 9973
        return feedIcon.tints[hash % feedIcon.tints.length]
    }

    Rectangle {
        anchors.fill: parent
        visible: !feedIcon.loaded
        radius: Math.min(4, theme.corner)
        color: Qt.rgba(feedIcon.tint.r, feedIcon.tint.g, feedIcon.tint.b, 0.2 * feedIcon.dim)

        Label {
            anchors.centerIn: parent
            text: feedIcon.title.trim().charAt(0).toUpperCase()
            font.pixelSize: Math.round(feedIcon.height * 0.62)
            font.weight: Font.DemiBold
            color: Qt.rgba(feedIcon.tint.r, feedIcon.tint.g, feedIcon.tint.b, feedIcon.dim)
        }
    }

    Image {
        id: picture
        anchors.fill: parent
        visible: feedIcon.loaded
        source: feedIcon.source
        sourceSize: Qt.size(feedIcon.width * 2, feedIcon.height * 2)
        fillMode: Image.PreserveAspectFit
        asynchronous: true
        smooth: true
        opacity: feedIcon.dim
    }
}
