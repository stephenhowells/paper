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
    modal: true
    focus: true
    padding: Math.round(ui * 2)
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }

    ColumnLayout {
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
            columns: 2
            columnSpacing: Math.round(help.ui * 3)
            rowSpacing: 0

            Repeater {
                model: [
                    [
                        { keys: "J  K", action: qsTr("Next or previous article") },
                        { keys: "H  L", action: qsTr("Move between panes") },
                        { keys: "Space", action: qsTr("Page down, then the next unread") },
                        { keys: "Enter", action: qsTr("Open the selection") },
                        { keys: "1  2  3", action: qsTr("Show one, two or three panes") },
                        { keys: "/", action: qsTr("Search") },
                        { keys: "Esc", action: qsTr("Clear the search") },
                        { keys: "?", action: qsTr("Show or hide the shortcuts") },
                        { keys: "Q", action: qsTr("Quit") }
                    ],
                    [
                        { keys: "M", action: qsTr("Mark read or unread") },
                        { keys: "S", action: qsTr("Star or unstar") },
                        { keys: "A", action: qsTr("Mark all as read") },
                        { keys: "V", action: qsTr("Open the original") },
                        { keys: "C", action: qsTr("Copy the link") },
                        { keys: "F", action: qsTr("Fetch the full article") },
                        { keys: "R", action: qsTr("Refresh") },
                        { keys: "N", action: qsTr("Subscribe") },
                        { keys: "Del", action: qsTr("Unsubscribe from the feed") },
                        { keys: "O", action: qsTr("Menu") }
                    ]
                ]
                delegate: ColumnLayout {
                    id: helpColumn
                    required property var modelData
                    Layout.alignment: Qt.AlignTop
                    spacing: Math.round(help.ui * 0.45)

                    Repeater {
                        model: helpColumn.modelData
                        delegate: RowLayout {
                            required property var modelData
                            spacing: Math.round(help.ui * 1.2)

                            Label {
                                Layout.preferredWidth: Math.round(help.ui * 4.2)
                                text: modelData.keys
                                font.family: "monospace"
                                font.pixelSize: Math.round(help.ui * 0.9)
                                font.weight: Font.DemiBold
                                color: theme.accent
                            }
                            Label {
                                text: modelData.action
                                color: Qt.rgba(help.fg.r, help.fg.g, help.fg.b, 0.8)
                            }
                        }
                    }
                }
            }
        }
    }
}
