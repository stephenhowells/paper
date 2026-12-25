import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A feed's settings as Miniflux keeps them: its name, its address, the
// part of its pages that holds the article, and whether it's paused. Why
// it last couldn't be fetched shows at the top. It waits for the server,
// and stays up to say why when the server says no.
Dialog {
    id: dialog

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    property var feedId: 0
    property string problem
    property bool busy: false
    property string error
    property int request: -1
    property var saved: ({})

    function edit(feedId) {
        const info = backend.feedInfo(feedId)
        if (info.title === undefined)
            return
        dialog.feedId = feedId
        dialog.saved = info
        dialog.problem = info.error
        nameField.text = info.title
        address.text = info.feedUrl
        rules.text = info.scraperRules
        paused.checked = info.disabled
        hidden.checked = info.hideGlobally
        dialog.busy = false
        dialog.error = ""
        dialog.open()
    }

    function submit() {
        if (dialog.busy || nameField.text.trim() === "" || address.text.trim() === "")
            return
        // Only what changed, so a feed Miniflux rewrote meanwhile keeps the rest.
        const changes = {}
        if (nameField.text.trim() !== dialog.saved.title)
            changes.title = nameField.text
        if (address.text.trim() !== dialog.saved.feedUrl)
            changes.feedUrl = address.text
        if (rules.text.trim() !== dialog.saved.scraperRules)
            changes.scraperRules = rules.text
        if (paused.checked !== dialog.saved.disabled)
            changes.disabled = paused.checked
        if (hidden.checked !== dialog.saved.hideGlobally)
            changes.hideGlobally = hidden.checked
        if (Object.keys(changes).length === 0) {
            dialog.close()
            return
        }
        dialog.busy = true
        dialog.request = backend.updateFeed(dialog.feedId, changes)
    }

    Connections {
        target: backend
        function onFeedUpdated(request, error) {
            if (!dialog.visible || request !== dialog.request)
                return
            dialog.busy = false
            if (error !== "")
                dialog.error = error
            else
                dialog.close()
        }
    }

    anchors.centerIn: Overlay.overlay
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.55) }
    modal: true
    focus: true
    padding: Math.round(ui * 1.6)
    Material.roundedScale: theme.corner
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.corner
    }
    header: Label {
        text: qsTr("Edit Feed")
        elide: Label.ElideRight
        padding: dialog.padding
        bottomPadding: 0
        font.pixelSize: Math.round(dialog.ui * 1.43)
        font.weight: Font.DemiBold
        background: null
    }
    onOpened: nameField.forceActiveFocus()

    ColumnLayout {
        spacing: Math.round(dialog.ui * 0.9)
        LayoutMirroring.enabled: dialog.rightToLeft
        LayoutMirroring.childrenInherit: true

        // Why Miniflux couldn't fetch it, in Miniflux's own words.
        Label {
            Layout.fillWidth: true
            Layout.preferredWidth: Math.round(dialog.ui * 26)
            visible: dialog.problem !== ""
            textFormat: Text.PlainText
            text: qsTr("Miniflux couldn't fetch this feed: %1").arg(dialog.problem)
            wrapMode: Text.Wrap
            maximumLineCount: 4
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignLeft
            color: theme.legible(theme.colors.red, theme.background)
        }

        Field {
            id: nameField
            objectName: "feedTitleField"
            Layout.fillWidth: true
            Layout.preferredWidth: Math.round(dialog.ui * 26)
            label: qsTr("Name")
            enabled: !dialog.busy
            onAccepted: dialog.submit()
            onTextEdited: dialog.error = ""
        }
        Field {
            id: address
            objectName: "feedUrlField"
            Layout.fillWidth: true
            label: qsTr("Feed address")
            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase
            enabled: !dialog.busy
            onAccepted: dialog.submit()
            onTextEdited: dialog.error = ""
        }
        Field {
            id: rules
            objectName: "scraperField"
            Layout.fillWidth: true
            label: qsTr("Article selector")
            placeholderText: activeFocus ? "article, .post-content" : ""
            inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
            enabled: !dialog.busy
            onAccepted: dialog.submit()
            onTextEdited: dialog.error = ""
        }
        Label {
            Layout.fillWidth: true
            Layout.preferredWidth: nameField.Layout.preferredWidth
            Layout.topMargin: -Math.round(dialog.ui * 0.4)
            text: qsTr("The part of each page that holds the article, as a CSS selector, for full text that comes out wrong.")
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignLeft
            font.pixelSize: Math.round(dialog.ui * 0.86)
            color: theme.quiet(0.62, theme.background, 4.5)
        }

        CheckBox {
            id: paused
            objectName: "pausedBox"
            Layout.leftMargin: -Math.round(dialog.ui * 0.5)
            text: qsTr("Paused: Miniflux stops fetching it")
            enabled: !dialog.busy
            Material.accent: theme.accent
        }
        // A busy feed read when wanted, from its own place in the sources.
        CheckBox {
            id: hidden
            objectName: "hiddenBox"
            Layout.leftMargin: -Math.round(dialog.ui * 0.5)
            Layout.topMargin: -Math.round(dialog.ui * 0.6)
            text: qsTr("Keep out of Unread and Today")
            enabled: !dialog.busy
            Material.accent: theme.accent
        }
        Label {
            Layout.fillWidth: true
            Layout.preferredWidth: nameField.Layout.preferredWidth
            Layout.topMargin: -Math.round(dialog.ui * 0.6)
            // Under the setting's words, not its box.
            Layout.leftMargin: hidden.Layout.leftMargin + hidden.leftPadding + hidden.indicator.width + hidden.spacing
            text: qsTr("Its articles still arrive, under its own name in the sources. Miniflux keeps this setting, so the web version follows it too.")
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignLeft
            font.pixelSize: Math.round(dialog.ui * 0.86)
            color: theme.quiet(0.62, theme.background, 4.5)
        }

        Label {
            Layout.fillWidth: true
            visible: dialog.error !== ""
            textFormat: Text.PlainText
            text: dialog.error
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignLeft
            color: theme.legible(theme.colors.red, theme.background)
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Cancel")
                flat: true
                Material.roundedScale: theme.corner
                onClicked: dialog.reject()
            }
            PrimaryButton {
                objectName: "saveFeedButton"
                text: qsTr("Save")
                enabled: !dialog.busy && nameField.text.trim() !== "" && address.text.trim() !== ""
                onClicked: dialog.submit()
            }
        }
    }
}
