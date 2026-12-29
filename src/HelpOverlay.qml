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
    padding: Math.round(ui * 2)
    // Fits the window: one column when two don't, and scrolls when it must.
    readonly property real room: (parent ? parent.width : 1280) - ui * 2
    width: Math.min(implicitWidth, room)
    height: Math.min(implicitHeight, (parent ? parent.height : 800) - ui * 2)
    onOpened: scroller.contentY = 0
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.corner
    }

    contentItem: Flickable {
        id: scroller
        implicitWidth: content.implicitWidth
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
                text: qsTr("Keyboard Shortcuts")
                font.pixelSize: Math.round(help.ui * 1.3)
                font.weight: Font.DemiBold
            }

            GridLayout {
                columns: help.room >= help.ui * 52 ? 2 : 1
                rowSpacing: columns === 1 ? Math.round(help.ui * 0.5) : 0
                columnSpacing: Math.round(help.ui * 2.8)

                Repeater {
                    model: [
                        [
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
                        ],
                        [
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
                        ])
                    ]
                    delegate: ColumnLayout {
                        id: helpColumn
                        required property var modelData
                        // The widest keys in the column set where its actions
                        // start, so a long shortcut of your own never covers one.
                        property real widestKeys: 0
                        Layout.alignment: Qt.AlignTop
                        spacing: Math.round(help.ui * 0.5)

                        Repeater {
                            model: helpColumn.modelData
                            delegate: RowLayout {
                                required property var modelData
                                spacing: Math.round(help.ui * 1.2)

                                // Each key as a keycap.
                                Row {
                                    Layout.preferredWidth: Math.max(Math.round(help.ui * 7.8), helpColumn.widestKeys + Math.round(help.ui * 0.6))
                                    spacing: 4
                                    onImplicitWidthChanged: helpColumn.widestKeys = Math.max(helpColumn.widestKeys, implicitWidth)
                                    Repeater {
                                        model: modelData.keys.split("  ")
                                        delegate: Rectangle {
                                            required property string modelData
                                            width: Math.max(height, cap.implicitWidth + Math.round(help.ui * 0.8))
                                            height: Math.round(help.ui * 1.7)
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
    }
}
