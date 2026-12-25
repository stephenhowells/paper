import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The services an article can be saved to, one row each: what it does, and
// Connect or Disconnect. With more than one connected, the reader chooses
// which W uses; Shift+W saves a single article elsewhere.
Dialog {
    id: dialog

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property int connectedCount: backend.services.filter((s) => s.connected).length
    // Asks the window for a token, in its own dialog.
    signal connectRequested(string id)

    anchors.centerIn: Overlay.overlay
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.55) }
    modal: true
    focus: true
    padding: Math.round(ui * 1.6)
    width: Math.min(Math.round(ui * 30), (parent ? parent.width : 800) - ui * 2)
    height: Math.min(implicitHeight, (parent ? parent.height : 800) - Math.round(ui * 2))
    Material.roundedScale: theme.corner
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.corner
    }
    header: Label {
        text: qsTr("Integrations")
        elide: Label.ElideRight
        padding: dialog.padding
        bottomPadding: 0
        font.pixelSize: Math.round(dialog.ui * 1.43)
        font.weight: Font.DemiBold
        background: null
    }
    onOpened: {
        if (backend.services.some((s) => s.id === "raindrop" && s.connected))
            backend.loadRaindropCollections()
        done.forceActiveFocus()
    }

    contentItem: Flickable {
        implicitHeight: rows.implicitHeight
        contentHeight: rows.implicitHeight
        contentWidth: width
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        ColumnLayout {
            id: rows
            width: parent.width
            spacing: Math.round(dialog.ui * 1.1)
            LayoutMirroring.enabled: dialog.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: backend.services
                delegate: RowLayout {
                    id: service
                    required property var modelData
                    required property int index
                    readonly property bool connected: modelData.connected
                    Layout.fillWidth: true
                    spacing: Math.round(dialog.ui * 0.9)

                    LineIcon {
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: 2
                        Layout.preferredWidth: Math.round(dialog.ui * 1.6)
                        Layout.preferredHeight: Layout.preferredWidth
                        name: service.modelData.id === "reader" ? "readwise" : service.modelData.id
                        color: service.connected ? theme.foreground : theme.quiet(0.5, theme.background, 3)
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Math.round(dialog.ui * 0.25)
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignLeft
                            text: service.modelData.name
                            font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignLeft
                            wrapMode: Text.Wrap
                            font.pixelSize: Math.round(dialog.ui * 0.88)
                            color: theme.quiet(0.62, theme.background, 4.5)
                            text: service.modelData.id === "reader"
                                  ? qsTr("Keeps the article to read later in Reader, with your highlights.")
                                  : qsTr("Bookmarks the article in a Raindrop collection.")
                        }
                        // Where Raindrop files what W saves.
                        ComboBox {
                            id: collection
                            objectName: "raindropCollectionBox"
                            Layout.fillWidth: true
                            Layout.topMargin: Math.round(dialog.ui * 0.3)
                            visible: service.connected && service.modelData.id === "raindrop"
                            model: [{ id: -1, title: qsTr("Unsorted") }].concat(backend.raindropCollections)
                            textRole: "title"
                            valueRole: "id"
                            displayText: qsTr("Collection: %1").arg(service.modelData.collection ?? "")
                            Material.roundedScale: theme.corner
                            Accessible.name: qsTr("Raindrop collection")
                            background: Rectangle {
                                implicitHeight: Math.round(dialog.ui * 2.6)
                                radius: theme.corner
                                color: "transparent"
                                border.width: collection.activeFocus ? 2 : 1
                                border.color: collection.activeFocus ? theme.accent : theme.quiet(0.35, theme.background, 3)
                            }
                            delegate: ItemDelegate {
                                id: option
                                required property var modelData
                                required property int index
                                width: ListView.view.width
                                highlighted: collection.highlightedIndex === index
                                leftInset: 5
                                rightInset: 5
                                background: RowHighlight { on: option.highlighted }
                                contentItem: Label {
                                    text: option.modelData.title
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    horizontalAlignment: Text.AlignLeft
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                            popup.background: Rectangle {
                                color: theme.background
                                border.color: theme.colors.selection
                                radius: theme.corner
                            }
                            onActivated: (row) => {
                                const chosen = collection.model[row]
                                backend.setRaindropCollection(chosen.id, chosen.title)
                            }
                        }
                        // With two connected, which one W uses.
                        CheckBox {
                            objectName: "defaultBox"
                            Layout.leftMargin: -Math.round(dialog.ui * 0.5)
                            visible: service.connected && dialog.connectedCount > 1
                            text: qsTr("W saves here")
                            checked: service.modelData.isDefault
                            Material.accent: theme.accent
                            onClicked: {
                                backend.setSaveTarget(service.modelData.id)
                                checked = Qt.binding(() => service.modelData.isDefault)
                            }
                        }
                    }

                    Button {
                        objectName: "connectButton"
                        Layout.alignment: Qt.AlignTop
                        flat: true
                        Material.roundedScale: theme.corner
                        text: service.connected ? qsTr("Disconnect") : qsTr("Connect…")
                        Accessible.name: (service.connected ? qsTr("Disconnect %1") : qsTr("Connect %1")).arg(service.modelData.name)
                        onClicked: service.connected ? backend.disconnectService(service.modelData.id)
                                                     : dialog.connectRequested(service.modelData.id)
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                Layout.topMargin: Math.round(dialog.ui * 0.3)
                horizontalAlignment: Text.AlignLeft
                wrapMode: Text.Wrap
                font.pixelSize: Math.round(dialog.ui * 0.86)
                color: theme.quiet(0.62, theme.background, 4.5)
                text: backend.saveTarget !== ""
                      ? qsTr("W saves to %1. Shift+W saves one article somewhere else.").arg(backend.saveTargetName)
                      : backend.canSave ? qsTr("Choose where W saves. Shift+W asks each time.")
                      : qsTr("Connect a service, and W saves the article you're reading to it.")
            }
        }
    }

    footer: Item {
        implicitHeight: done.implicitHeight + dialog.padding
        PrimaryButton {
            id: done
            objectName: "integrationsDone"
            anchors.top: parent.top
            anchors.right: dialog.rightToLeft ? undefined : parent.right
            anchors.left: dialog.rightToLeft ? parent.left : undefined
            anchors.leftMargin: dialog.padding
            anchors.rightMargin: dialog.padding
            text: qsTr("Done")
            onClicked: dialog.close()
        }
    }
}
