import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The services an article can be saved to, one row each: what it does, and
// Connect or Disconnect; then the AI providers T can ask for a TL;DR. With more than one connected, the reader chooses
// which W uses; Shift+W saves a single article elsewhere. Both keys are the
// reader's to change, to any key Paper doesn't already use.
Dialog {
    id: dialog

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property int connectedCount: backend.services.filter((s) => s.connected).length
    readonly property int aiConnectedCount: backend.aiProviders.filter((p) => p.connected).length
    // Whether one of Paper's other shortcuts has the key; the window knows.
    property var isTaken: (text) => false
    // The shortcut waiting for its new key, "save" or "pick", or none.
    property string capturing
    // What the Shortcuts section says under its rows, and whether it's a refusal.
    property string shortcutMessage
    property bool shortcutRefused
    // Asks the window for a token, in its own dialog.
    signal connectRequested(string id)
    // The service whose row asked, to give the keyboard back to.
    property string returnTo

    anchors.centerIn: Overlay.overlay
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.55) }
    modal: true
    focus: true
    padding: Math.round(ui * 1.6)
    // The sheet runs to the dialog's sides and its rows keep the padding,
    // so a control's focus halo at the edge isn't clipped.
    leftPadding: 0
    rightPadding: 0
    // And below: the last radio's halo has room inside the sheet.
    readonly property int halo: Math.round(ui * 0.5)
    bottomPadding: padding - halo
    // Saving beside the TL;DR when the window has the room, so neither
    // scrolls; one column in a narrow tile, as wide as it allows.
    readonly property real room: (parent ? parent.width : 800) - ui * 2
    readonly property bool twoColumns: room >= ui * 50
    width: Math.min(Math.round(ui * (twoColumns ? 62 : 42)), room)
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
    onAboutToShow: {
        dialog.capturing = ""
        dialog.shortcutMessage = ""
    }
    onOpened: {
        if (backend.services.some((s) => s.id === "raindrop" && s.connected))
            backend.loadRaindropCollections()
        // Each connected provider's models, fresh for the choice.
        for (const provider of backend.aiProviders)
            if (provider.connected)
                backend.loadAiModels(provider.id)
        const row = backend.services.findIndex((s) => s.id === dialog.returnTo)
        const aiRow = backend.aiProviders.findIndex((p) => p.id === dialog.returnTo)
        dialog.returnTo = ""
        const rowItem = row >= 0 ? services.itemAt(row) : aiRow >= 0 ? providers.itemAt(aiRow) : null
        const button = rowItem ? rowItem.children.find((child) => child.objectName === "connectButton") : null
        if (button)
            button.forceActiveFocus(Qt.TabFocusReason)
        else
            done.forceActiveFocus()
    }

    // Whatever the keyboard reaches comes into view, also when the window
    // resizes under it and the columns move.
    Connections {
        target: dialog.visible ? dialog.contentItem.Window.window : null
        function onActiveFocusItemChanged() { dialog.reveal() }
    }
    function reveal() {
        if (!dialog.visible)
            return
        sheet.contentY = Math.max(0, Math.min(sheet.contentY, sheet.contentHeight - sheet.height))
        const item = dialog.contentItem.Window.window.activeFocusItem
        // Only the sheet's own controls: Done and other popups stay put.
        let inside = item
        while (inside && inside !== rows)
            inside = inside.parent
        if (!inside)
            return
        const top = item.mapToItem(rows, 0, 0).y
        const margin = Math.round(dialog.ui * 0.6)
        if (top - margin < sheet.contentY)
            sheet.contentY = Math.max(0, top - margin)
        else if (top + item.height + margin > sheet.contentY + sheet.height)
            sheet.contentY = Math.min(sheet.contentHeight - sheet.height, top + item.height + margin - sheet.height)
    }

    contentItem: Flickable {
        id: sheet
        implicitHeight: rows.implicitHeight + dialog.halo
        contentHeight: implicitHeight
        contentWidth: width
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        onHeightChanged: Qt.callLater(dialog.reveal)
        onContentHeightChanged: Qt.callLater(dialog.reveal)

        GridLayout {
            id: rows
            x: dialog.padding
            width: parent.width - 2 * dialog.padding
            columns: dialog.twoColumns ? 3 : 1
            columnSpacing: Math.round(dialog.ui * 1.6)
            rowSpacing: Math.round(dialog.ui * 1.1)
            // Each side's width: the two share what the rule between them leaves.
            readonly property real column: dialog.twoColumns ? (width - 2 * columnSpacing - 1) / 2 : width
            LayoutMirroring.enabled: dialog.rightToLeft
            LayoutMirroring.childrenInherit: true

            // Saving: where W saves to, then the keys that save.
            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: rows.column
                Layout.maximumWidth: rows.column
                spacing: Math.round(dialog.ui * 1.1)
                Repeater {
                    id: services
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
                            // The collection and the W choice: side by side when the row has the room.
                            GridLayout {
                                id: serviceChoice
                                visible: service.connected && (service.modelData.id === "raindrop" || dialog.connectedCount > 1)
                                Layout.fillWidth: true
                                Layout.topMargin: collection.visible ? Math.round(dialog.ui * 0.3) : 0
                                columns: collection.visible && width >= dialog.ui * 15 + saveHere.implicitWidth ? 2 : 1
                                columnSpacing: Math.round(dialog.ui * 0.6)
                                rowSpacing: Math.round(dialog.ui * 0.2)
                                // Where Raindrop files what W saves.
                                ComboBox {
                                    id: collection
                                    objectName: "raindropCollectionBox"
                                    Layout.fillWidth: true
                                    visible: service.connected && service.modelData.id === "raindrop"
                                    // The one chosen is in the list even before it loads.
                                    model: {
                                        const chosen = service.modelData.collectionId ?? -1
                                        const list = backend.raindropCollections.slice()
                                        if (chosen !== -1 && !list.some((c) => c.id === chosen))
                                            list.unshift({ id: chosen, title: service.modelData.collection })
                                        return [{ id: -1, title: qsTr("Unsorted") }].concat(list)
                                    }
                                    textRole: "title"
                                    valueRole: "id"
                                    currentIndex: Math.max(0, collection.model.findIndex((c) => c.id === (service.modelData.collectionId ?? -1)))
                                    displayText: qsTr("Collection: %1").arg(collection.currentText)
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
                                // With two connected, which one W uses: one choice,
                                // so a radio in each row.
                                RadioButton {
                                    id: saveHere
                                    // Alone on its line, a long shortcut elides rather than pushes the row wider;
                                    // a short one keeps its label beside the circle, also right to left.
                                    Layout.fillWidth: serviceChoice.columns === 1
                                    Layout.maximumWidth: Math.ceil(implicitWidth)
                                    objectName: "defaultBox"
                                    verticalPadding: Math.round(dialog.ui * 0.3)
                                    Layout.leftMargin: serviceChoice.columns === 2 ? 0 : -Math.round(dialog.ui * 0.5)
                                    visible: service.connected && dialog.connectedCount > 1
                                    text: qsTr("%1 saves here").arg(backend.saveShortcut)
                                    autoExclusive: false
                                    checked: service.modelData.isDefault
                                    Material.accent: theme.accent
                                    Accessible.name: qsTr("%1 saves to %2").arg(backend.saveShortcut, service.modelData.name)
                                    onClicked: {
                                        backend.setSaveTarget(service.modelData.id)
                                        checked = Qt.binding(() => service.modelData.isDefault)
                                    }
                                }
                            }
                        }

                        Button {
                            id: connectButton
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

                // The keys that save, each to change in place: click it (or Space),
                // press the new one. Esc keeps the old.
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: backend.canSave
                    spacing: Math.round(dialog.ui * 0.55)

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.bottomMargin: Math.round(dialog.ui * 0.45)
                        implicitHeight: 1
                        color: theme.colors.selection
                    }
                    // One Reset for both, so W and Shift+W can always come back,
                    // even after trading places.
                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignLeft
                            text: qsTr("Shortcuts")
                            font.weight: Font.DemiBold
                        }
                        Button {
                            objectName: "shortcutsReset"
                            visible: backend.saveShortcut !== "W" || backend.pickShortcut !== "Shift+W"
                            flat: true
                            topInset: 0
                            bottomInset: 0
                            topPadding: 0
                            bottomPadding: 0
                            implicitHeight: Math.round(dialog.ui * 1.9)
                            Material.roundedScale: theme.corner
                            text: qsTr("Reset")
                            Accessible.name: qsTr("Reset to %1 and %2").arg("W", "Shift+W")
                            onClicked: {
                                dialog.stopCapture()
                                const error = backend.resetShortcuts()
                                if (error !== "")
                                    dialog.refuse(error)
                                else
                                    dialog.shortcutMessage = ""
                            }
                        }
                    }
                    ShortcutRow {
                        action: "save"
                        label: backend.saveTarget !== "" ? qsTr("Save to %1").arg(backend.saveTargetName) : qsTr("Save…")
                    }
                    ShortcutRow {
                        action: "pick"
                        label: qsTr("Save somewhere else")
                    }
                }
            }

            Rectangle {
                visible: dialog.twoColumns
                Layout.fillHeight: true
                implicitWidth: 1
                color: theme.colors.selection
            }

            // AI providers a TL;DR comes from, by the reader's own key; with
            // more than one, which one T asks. Nothing is sent before T.
            ColumnLayout {
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: rows.column
                Layout.maximumWidth: rows.column
                spacing: Math.round(dialog.ui * 1.1)

                Rectangle {
                    visible: !dialog.twoColumns
                    Layout.fillWidth: true
                    implicitHeight: 1
                    color: theme.colors.selection
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Math.round(dialog.ui * 0.25)
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignLeft
                        text: qsTr("TL;DR")
                        font.weight: Font.DemiBold
                    }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignLeft
                        wrapMode: Text.Wrap
                        font.pixelSize: Math.round(dialog.ui * 0.88)
                        color: theme.quiet(0.62, theme.background, 4.5)
                        text: qsTr("%1 sums up the article open, with your own API key. The article goes to the provider only when you press %1.").arg("T")
                    }
                    // How it reads; also with no provider, so TL;DRs kept in
                    // either style can be read offline.
                    RowLayout {
                        objectName: "summaryStyle"
                        Layout.leftMargin: -Math.round(dialog.ui * 0.5)
                        spacing: 0
                        Repeater {
                            model: [{ id: "points", name: qsTr("Key points") }, { id: "paragraph", name: qsTr("Short paragraph") }]
                            delegate: RadioButton {
                                required property var modelData
                                // Material's touch height, trimmed: a sheet that
                                // fits matters more on a desktop than the target.
                                verticalPadding: Math.round(dialog.ui * 0.3)
                                text: modelData.name
                                autoExclusive: false
                                checked: backend.summaryStyle === modelData.id
                                Material.accent: theme.accent
                                Accessible.name: qsTr("TL;DR as %1").arg(modelData.name)
                                onClicked: {
                                    backend.setSummaryStyle(modelData.id)
                                    checked = Qt.binding(() => backend.summaryStyle === modelData.id)
                                }
                            }
                        }
                    }
                }

                Repeater {
                    id: providers
                    model: backend.aiProviders
                    delegate: RowLayout {
                        id: provider
                        required property var modelData
                        readonly property bool connected: modelData.connected
                        Layout.fillWidth: true
                        spacing: Math.round(dialog.ui * 0.9)

                        LineIcon {
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 2
                            Layout.preferredWidth: Math.round(dialog.ui * 1.6)
                            Layout.preferredHeight: Layout.preferredWidth
                            name: "sparkle"
                            filled: provider.modelData.active
                            color: provider.connected ? theme.foreground : theme.quiet(0.5, theme.background, 3)
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Math.round(dialog.ui * 0.25)
                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignLeft
                                text: provider.modelData.name
                                font.weight: Font.DemiBold
                            }
                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignLeft
                                wrapMode: Text.Wrap
                                visible: !provider.connected
                                font.pixelSize: Math.round(dialog.ui * 0.88)
                                color: theme.quiet(0.62, theme.background, 4.5)
                                text: provider.modelData.unavailable ? qsTr("Its key is in the keyring, which is locked.")
                                    : provider.modelData.id === "openrouter" ? qsTr("Models from many providers, with one key.")
                                    : qsTr("With an API key from %1.").arg(provider.modelData.id === "claude" ? "Anthropic"
                                                                         : provider.modelData.id === "gemini" ? "Google AI Studio" : "OpenAI")
                            }
                            // The model and the T choice: side by side when the row has the room.
                            GridLayout {
                                id: providerChoice
                                visible: provider.connected
                                Layout.fillWidth: true
                                Layout.topMargin: modelBox.visible ? Math.round(dialog.ui * 0.3) : 0
                                columns: modelBox.visible && width >= dialog.ui * 15 + summarizeHere.implicitWidth ? 2 : 1
                                columnSpacing: Math.round(dialog.ui * 0.6)
                                rowSpacing: Math.round(dialog.ui * 0.2)
                                // The model that writes it: a quick one to begin
                                // with, any the key offers.
                                ComboBox {
                                    id: modelBox
                                    objectName: "aiModelBox"
                                    Layout.fillWidth: true
                                    visible: provider.connected
                                    model: provider.modelData.models
                                    currentIndex: Math.max(0, provider.modelData.models.indexOf(provider.modelData.model))
                                    // In a narrow column the name alone: the provider is just above.
                                    displayText: provider.modelData.model === "" ? qsTr("Model: loading…")
                                               : rows.column < dialog.ui * 25 ? provider.modelData.model
                                               : qsTr("Model: %1").arg(provider.modelData.model)
                                    Material.roundedScale: theme.corner
                                    Accessible.name: qsTr("%1 model").arg(provider.modelData.name)
                                    background: Rectangle {
                                        implicitHeight: Math.round(dialog.ui * 2.6)
                                        radius: theme.corner
                                        color: "transparent"
                                        border.width: modelBox.activeFocus ? 2 : 1
                                        border.color: modelBox.activeFocus ? theme.accent : theme.quiet(0.35, theme.background, 3)
                                    }
                                    delegate: ItemDelegate {
                                        id: modelOption
                                        required property string modelData
                                        required property int index
                                        width: ListView.view.width
                                        highlighted: modelBox.highlightedIndex === index
                                        leftInset: 5
                                        rightInset: 5
                                        background: RowHighlight { on: modelOption.highlighted }
                                        contentItem: Label {
                                            text: modelOption.modelData
                                            textFormat: Text.PlainText
                                            // Variants differ at the end, such as a date.
                                            elide: Text.ElideMiddle
                                            horizontalAlignment: Text.AlignLeft
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                    }
                                    // Wide enough to tell the models apart, however narrow the box.
                                    popup.width: Math.max(modelBox.width, Math.round(dialog.ui * 19))
                                    popup.x: dialog.rightToLeft ? modelBox.width - popup.width : 0
                                    popup.background: Rectangle {
                                        color: theme.background
                                        border.color: theme.colors.selection
                                        radius: theme.corner
                                    }
                                    onActivated: (row) => backend.setAiModel(provider.modelData.id, provider.modelData.models[row])
                                }
                                RadioButton {
                                    id: summarizeHere
                                    // Alone on its line, a long shortcut elides rather than pushes the row wider;
                                    // a short one keeps its label beside the circle, also right to left.
                                    Layout.fillWidth: providerChoice.columns === 1
                                    Layout.maximumWidth: Math.ceil(implicitWidth)
                                    objectName: "aiActiveBox"
                                    verticalPadding: Math.round(dialog.ui * 0.3)
                                    Layout.leftMargin: providerChoice.columns === 2 ? 0 : -Math.round(dialog.ui * 0.5)
                                    // Also when the one chosen is locked away: this one can be chosen.
                                    visible: provider.connected && (dialog.aiConnectedCount > 1 || !provider.modelData.active)
                                    text: qsTr("%1 summarizes here").arg("T")
                                    autoExclusive: false
                                    checked: provider.modelData.active
                                    Material.accent: theme.accent
                                    Accessible.name: qsTr("%1 summarizes with %2").arg("T", provider.modelData.name)
                                    onClicked: {
                                        backend.setAiProvider(provider.modelData.id)
                                        checked = Qt.binding(() => provider.modelData.active)
                                    }
                                }
                            }
                        }

                        Button {
                            objectName: "connectButton"
                            Layout.alignment: Qt.AlignTop
                            flat: true
                            Material.roundedScale: theme.corner
                            text: provider.connected ? qsTr("Disconnect") : qsTr("Connect…")
                            Accessible.name: (provider.connected ? qsTr("Disconnect %1") : qsTr("Connect %1")).arg(provider.modelData.name)
                            onClicked: provider.connected ? backend.disconnectService(provider.modelData.id)
                                                          : dialog.connectRequested(provider.modelData.id)
                        }
                    }
                }
            }
        }
    }

    // A shortcut as keycaps: Ctrl+Shift+S as Ctrl, Shift, S; Ctrl++ as Ctrl, +.
    function caps(text) {
        return text.replace(/\+(?!$)/g, "\n").split("\n")
    }

    function capture(action) {
        dialog.capturing = action
        dialog.shortcutRefused = false
        dialog.shortcutMessage = qsTr("Press the new shortcut. Esc keeps %1.")
            .arg(action === "save" ? backend.saveShortcut : backend.pickShortcut)
    }

    function stopCapture() {
        dialog.capturing = ""
        if (!dialog.shortcutRefused)
            dialog.shortcutMessage = ""
    }

    function refuse(message) {
        dialog.shortcutRefused = true
        dialog.shortcutMessage = message
    }

    // A key pressed while one waits. Modifiers alone wait for the rest.
    function press(action, event) {
        if (event.key === Qt.Key_Escape) {
            dialog.shortcutRefused = false
            dialog.stopCapture()
            return
        }
        const text = backend.shortcutText(event.key, event.modifiers)
        const current = action === "save" ? backend.saveShortcut : backend.pickShortcut
        if (text === "" && event.key > 0x7e && event.key < 0x01000000) {
            dialog.refuse(qsTr("Choose it with a Latin keyboard layout, such as English."))
            return
        }
        if (text === "") {
            if ([Qt.Key_Shift, Qt.Key_Control, Qt.Key_Alt, Qt.Key_Meta, Qt.Key_AltGr, Qt.Key_Super_L,
                 Qt.Key_Super_R, Qt.Key_Hyper_L, Qt.Key_Hyper_R].indexOf(event.key) < 0)
                dialog.refuse(qsTr("A shortcut needs a letter, number, symbol or F key."))
            return
        }
        if (text !== current && dialog.isTaken(text)) {
            dialog.refuse(qsTr("%1 is already taken.").arg(text))
            return
        }
        const error = backend.setShortcut(action, text)
        if (error !== "") {
            dialog.refuse(error)
            return
        }
        dialog.shortcutRefused = false
        dialog.stopCapture()
    }

    component ShortcutRow: RowLayout {
        id: shortcutRow
        required property string action
        required property string label
        readonly property string current: action === "save" ? backend.saveShortcut : backend.pickShortcut
        readonly property bool capturing: dialog.capturing === action
        Layout.fillWidth: true
        spacing: Math.round(dialog.ui * 0.5)

        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignLeft
            elide: Text.ElideRight
            text: shortcutRow.label
            color: theme.quiet(0.8, theme.background)
        }
        // The key itself, as the shortcuts sheet draws it.
        Button {
            id: keyField
            objectName: shortcutRow.action + "ShortcutField"
            flat: true
            topInset: 0
            bottomInset: 0
            topPadding: 0
            bottomPadding: 0
            leftPadding: Math.round(dialog.ui * 0.45)
            rightPadding: leftPadding
            Accessible.name: qsTr("%1, shortcut %2").arg(shortcutRow.label, shortcutRow.current)
            Accessible.description: qsTr("Press to change")
            onClicked: shortcutRow.capturing ? dialog.stopCapture() : dialog.capture(shortcutRow.action)
            implicitHeight: Math.round(dialog.ui * 2.1)
            // Another control taking the keyboard stops the wait; the window
            // losing it for a moment (to a keyboard switch) doesn't.
            onActiveFocusChanged: if (!activeFocus && shortcutRow.capturing) Qt.callLater(() => {
                if (shortcutRow.capturing && !keyField.activeFocus && keyField.Window.active)
                    dialog.stopCapture()
            })
            // Waiting, every key is the new shortcut's, even Esc and Ctrl ones.
            Keys.onShortcutOverride: (event) => event.accepted = shortcutRow.capturing
            Keys.onPressed: (event) => {
                if (!shortcutRow.capturing)
                    return
                // Tab still moves on, and leaves the old key.
                if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                    dialog.shortcutRefused = false
                    dialog.stopCapture()
                    return
                }
                event.accepted = true
                dialog.press(shortcutRow.action, event)
            }
            background: Rectangle {
                implicitHeight: Math.round(dialog.ui * 2.1)
                radius: theme.corner
                color: keyField.hovered && !shortcutRow.capturing
                       ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05) : "transparent"
                border.width: shortcutRow.capturing || keyField.visualFocus ? 2 : 0
                border.color: theme.legible(theme.accent, theme.background, 3)
            }
            contentItem: RowLayout {
                spacing: 4
                Repeater {
                    model: shortcutRow.capturing ? [] : dialog.caps(shortcutRow.current)
                    delegate: Rectangle {
                        required property string modelData
                        implicitWidth: Math.max(implicitHeight, cap.implicitWidth + Math.round(dialog.ui * 0.8))
                        implicitHeight: Math.round(dialog.ui * 1.55)
                        radius: theme.corner
                        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.06)
                        border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.14)
                        Label {
                            id: cap
                            anchors.centerIn: parent
                            text: parent.modelData
                            font.pixelSize: Math.round(dialog.ui * 0.82)
                            font.weight: Font.DemiBold
                        }
                    }
                }
                Label {
                    visible: shortcutRow.capturing
                    text: qsTr("Press keys…")
                    color: theme.legible(theme.accent, theme.background)
                    font.pixelSize: Math.round(dialog.ui * 0.86)
                }
            }
        }
    }

    // What capture says, beside Done: always in view however short the
    // window, and nothing at rest.
    footer: Item {
        implicitHeight: Math.max(done.implicitHeight, message.implicitHeight) + dialog.padding
        LayoutMirroring.enabled: dialog.rightToLeft
        LayoutMirroring.childrenInherit: true
        Label {
            id: message
            objectName: "shortcutMessage"
            anchors.left: parent.left
            anchors.right: done.left
            anchors.leftMargin: dialog.padding
            anchors.rightMargin: Math.round(dialog.ui * 0.9)
            anchors.verticalCenter: done.verticalCenter
            horizontalAlignment: Text.AlignLeft
            wrapMode: Text.Wrap
            font.pixelSize: Math.round(dialog.ui * 0.86)
            color: dialog.shortcutRefused ? theme.legible(theme.colors.red, theme.background)
                                          : theme.quiet(0.62, theme.background, 4.5)
            text: dialog.shortcutMessage
        }
        PrimaryButton {
            id: done
            objectName: "integrationsDone"
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.rightMargin: dialog.padding
            text: qsTr("Done")
            onClicked: dialog.close()
        }
    }
}
