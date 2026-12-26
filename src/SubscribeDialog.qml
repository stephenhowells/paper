import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Subscribe the way Reeder does: type a feed or any page of a website, see
// the feeds Miniflux finds there, tick the ones to follow, and pick their
// category. Enter finds, then subscribes; Space ticks the highlighted feed.
Dialog {
    id: dialog

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color fg: theme.foreground
    property bool busy: false
    property string error
    // What Miniflux found: [{title, url, type, subscribed}].
    property var feeds: []
    // The ticked feeds, by URL.
    property var chosen: ({})
    // The request this dialog waits on; other answers are someone else's.
    property int request: -1
    readonly property var chosenUrls: dialog.feeds.filter(f => dialog.chosen[f.url] && !f.subscribed).map(f => f.url)
    readonly property bool picking: dialog.feeds.length > 0

    anchors.centerIn: Overlay.overlay
    // A dim over the window rather than Material's grey wash.
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, theme.light ? 0.25 : 0.55) }
    modal: true
    focus: true
    padding: Math.round(ui * 1.6)
    title: qsTr("Subscribe")
    Material.roundedScale: theme.corner
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.corner
    }
    // Material's title paints a strip of its own over the frame; this one
    // leaves the border and corners whole.
    header: Label {
        text: dialog.title
        elide: Label.ElideRight
        padding: dialog.padding
        bottomPadding: 0
        font.pixelSize: Math.round(dialog.ui * 1.43)
        font.weight: Font.DemiBold
        background: null
    }

    function find() {
        if (dialog.busy || address.text.trim() === "")
            return
        dialog.busy = true
        dialog.subscribing = false
        dialog.error = ""
        dialog.feeds = []
        dialog.request = backend.discover(address.text)
    }

    function toggle(index) {
        const feed = dialog.feeds[index]
        if (!feed || feed.subscribed || dialog.busy)
            return
        const chosen = Object.assign({}, dialog.chosen)
        chosen[feed.url] = !chosen[feed.url]
        dialog.chosen = chosen
    }

    function submit() {
        if (dialog.busy || dialog.chosenUrls.length === 0 || (dialog.newCategory && newName.text.trim() === ""))
            return
        dialog.busy = true
        dialog.subscribing = true
        dialog.error = ""
        // A new category is made first, then the feeds go into it.
        if (dialog.newCategory) {
            dialog.categoryRequest = backend.createCategory(newName.text)
            return
        }
        dialog.request = backend.subscribe(dialog.chosenUrls, category.currentValue ?? 0)
    }

    // The request for a new category this dialog waits on.
    property int categoryRequest: -1
    readonly property bool newCategory: category.currentValue === -1
    Connections {
        target: backend
        function onCategoryCreated(request, id, error) {
            if (!dialog.visible || request !== dialog.categoryRequest)
                return
            dialog.categoryRequest = -1
            if (error !== "") {
                dialog.busy = false
                dialog.subscribing = false
                dialog.error = error
                dialog.takePending()
                return
            }
            // Picked in the list, so a second try goes there too.
            category.currentIndex = backend.categories.findIndex((c) => c.id === id)
            dialog.request = backend.subscribe(dialog.chosenUrls, id)
        }
    }

    // Feeds being added now, rather than looked for.
    property bool subscribing: false
    // Opens on an address from a feed: link, and looks for its feeds. A
    // search under way gives way to it, its feeds gone with it; feeds being
    // added finish first, and the link opens after.
    property string pendingAddress
    function openWith(link) {
        if (dialog.visible && dialog.busy && dialog.subscribing) {
            dialog.pendingAddress = link
            return
        }
        if (dialog.visible) {
            backend.cancelDiscover()
            dialog.request = -1
            dialog.busy = false
            dialog.feeds = []
            dialog.chosen = ({})
            dialog.error = ""
            address.text = link
            address.forceActiveFocus()
            dialog.find()
            return
        }
        dialog.pendingAddress = link
        dialog.open()
    }
    // Opens with an address filled in and chosen, for Enter to look up or
    // typing to replace (one copied before pressing N).
    property string suggested
    function suggest(link) {
        dialog.suggested = link
        dialog.open()
    }
    // A link that came in while feeds were being added.
    function takePending() {
        if (dialog.pendingAddress === "")
            return
        const link = dialog.pendingAddress
        dialog.pendingAddress = ""
        dialog.openWith(link)
    }

    // Cleared before the dialog shows, so it never opens on the last add.
    onAboutToShow: {
        address.text = dialog.pendingAddress !== "" ? dialog.pendingAddress : dialog.suggested
        dialog.searchOnOpen = dialog.pendingAddress !== ""
        dialog.pendingAddress = ""
        dialog.suggested = ""
        dialog.error = ""
        dialog.busy = false
        dialog.subscribing = false
        dialog.feeds = []
        dialog.chosen = ({})
        dialog.request = -1
        dialog.categoryRequest = -1
        newName.text = ""
    }
    property bool searchOnOpen: false
    onOpened: {
        address.forceActiveFocus()
        if (dialog.searchOnOpen)
            dialog.find()
        else
            address.selectAll()
    }
    // A search still on its way is for a dialog that has gone.
    onClosed: {
        backend.cancelDiscover()
        dialog.request = -1
        if (dialog.pendingAddress !== "")
            Qt.callLater(dialog.open)
    }

    Connections {
        target: backend
        function onDiscoverFinished(request, feeds, error) {
            if (!dialog.visible || request !== dialog.request)
                return
            dialog.busy = false
            dialog.error = error
            // The first feed not yet followed starts ticked, as in Reeder.
            const first = feeds.findIndex(f => !f.subscribed)
            const chosen = {}
            if (first >= 0)
                chosen[feeds[first].url] = true
            dialog.chosen = chosen
            dialog.feeds = feeds
            if (feeds.length > 0) {
                choices.currentIndex = Math.max(0, first)
                choices.forceActiveFocus()
            }
        }
        function onSubscribeFinished(request, error, added) {
            if (!dialog.visible || request !== dialog.request)
                return
            dialog.busy = false
            dialog.subscribing = false
            dialog.error = error
            if (error === "") {
                dialog.close()
                return
            }
            // Feeds that did get added show as followed now.
            dialog.feeds = dialog.feeds.map(f => added.indexOf(f.url) >= 0 ? Object.assign({}, f, { subscribed: true }) : f)
            dialog.takePending()
        }
    }

    ColumnLayout {
        spacing: Math.round(dialog.ui * 0.7)
        LayoutMirroring.enabled: dialog.rightToLeft
        LayoutMirroring.childrenInherit: true

        Field {
            id: address
            objectName: "subscribeField"
            // A layout computes its own implicitWidth, so the width goes on a child.
            Layout.fillWidth: true
            Layout.preferredWidth: Math.round(dialog.ui * 28)
            label: qsTr("Feed or website address")
            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase
            enabled: !dialog.busy
            onAccepted: dialog.find()
            // A changed address needs a new search.
            onTextEdited: if (dialog.picking) { dialog.feeds = []; dialog.error = "" }
            Keys.onDownPressed: if (dialog.picking) choices.forceActiveFocus()
        }

        Label {
            Layout.fillWidth: true
            visible: !dialog.picking && !dialog.busy && dialog.error === ""
            text: qsTr("Paste a feed, or any page of a website, and Paper finds its feeds.")
            wrapMode: Text.Wrap
            font.pixelSize: Math.round(dialog.ui * 0.86)
            color: theme.quiet(0.5, theme.background)
        }

        // The feeds found, each with a tick.
        ListView {
            id: choices
            objectName: "feedChoices"
            Layout.fillWidth: true
            // Short windows keep the buttons in view; the list scrolls instead.
            Layout.preferredHeight: Math.min(contentHeight, Math.round(dialog.ui * 15),
                                             Math.max(Math.round(dialog.ui * 4), (dialog.parent ? dialog.parent.height : 800) - Math.round(dialog.ui * 21)))
            visible: dialog.picking
            clip: true
            model: dialog.feeds
            boundsBehavior: Flickable.StopAtBounds
            keyNavigationEnabled: true
            highlightMoveDuration: 0
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            Keys.onSpacePressed: dialog.toggle(choices.currentIndex)
            Keys.onReturnPressed: dialog.submit()
            Keys.onEnterPressed: dialog.submit()
            Keys.onUpPressed: (event) => {
                if (choices.currentIndex === 0)
                    address.forceActiveFocus()
                else
                    choices.decrementCurrentIndex()
            }

            delegate: Item {
                id: choice
                required property int index
                required property var modelData
                readonly property bool ticked: !!dialog.chosen[modelData.url] || modelData.subscribed
                readonly property bool current: choices.activeFocus && ListView.isCurrentItem
                readonly property color surface: choice.current ? theme.colors.selection : theme.background
                Accessible.role: Accessible.CheckBox
                Accessible.name: choice.modelData.title || choice.modelData.url
                Accessible.checked: choice.ticked

                width: ListView.view.width
                height: Math.round(texts.implicitHeight + dialog.ui * 1.1)

                Rectangle {
                    anchors.fill: parent
                    radius: theme.corner
                    color: choice.current ? theme.colors.selection
                         : hover.hovered && !choice.modelData.subscribed ? Qt.rgba(dialog.fg.r, dialog.fg.g, dialog.fg.b, 0.05)
                         : "transparent"
                }

                // A round tick in the accent, or an empty ring.
                Rectangle {
                    id: tick
                    anchors.left: parent.left
                    anchors.leftMargin: Math.round(dialog.ui * 0.6)
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.round(dialog.ui * 1.35)
                    height: width
                    radius: width / 2
                    color: choice.ticked ? (choice.modelData.subscribed ? Qt.rgba(dialog.fg.r, dialog.fg.g, dialog.fg.b, 0.25) : theme.accent)
                                         : "transparent"
                    border.width: choice.ticked ? 0 : 1.5
                    border.color: theme.quiet(0.35, theme.background, 3)
                    LineIcon {
                        anchors.centerIn: parent
                        visible: choice.ticked
                        width: Math.round(parent.width * 0.8)
                        height: width
                        name: "check"
                        color: choice.modelData.subscribed ? theme.background : theme.accentForeground
                    }
                }

                ColumnLayout {
                    id: texts
                    anchors.left: tick.right
                    anchors.right: kind.left
                    anchors.leftMargin: Math.round(dialog.ui * 0.8)
                    anchors.rightMargin: Math.round(dialog.ui * 0.6)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignLeft
                        textFormat: Text.PlainText
                        text: choice.modelData.title
                        elide: Text.ElideRight
                        font.weight: Font.DemiBold
                        color: choice.modelData.subscribed ? theme.quiet(0.5, choice.surface) : dialog.fg
                    }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignLeft
                        textFormat: Text.PlainText
                        text: choice.modelData.url.replace(/^https?:\/\//, "")
                        elide: Text.ElideMiddle
                        font.pixelSize: Math.round(dialog.ui * 0.86)
                        color: theme.quiet(0.5, choice.surface)
                    }
                }

                Label {
                    id: kind
                    anchors.right: parent.right
                    anchors.rightMargin: Math.round(dialog.ui * 0.6)
                    anchors.verticalCenter: parent.verticalCenter
                    textFormat: Text.PlainText
                    text: choice.modelData.subscribed ? qsTr("Following") : choice.modelData.type
                    // RSS and ATOM as small capitals; "Following" as a word.
                    font.pixelSize: choice.modelData.subscribed ? Math.round(dialog.ui * 0.86) : Math.round(dialog.ui * 0.78)
                    font.weight: choice.modelData.subscribed ? Font.Normal : Font.DemiBold
                    font.letterSpacing: choice.modelData.subscribed ? 0 : 0.6
                    color: theme.quiet(0.45, choice.surface)
                }

                HoverHandler { id: hover }
                TapHandler {
                    onTapped: {
                        choices.currentIndex = choice.index
                        dialog.toggle(choice.index)
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: dialog.picking
            spacing: Math.round(dialog.ui * 0.8)
            Label {
                text: qsTr("Category")
                color: theme.quiet(0.6, theme.background)
            }
            ComboBox {
                id: category
                objectName: "categoryBox"
                Layout.fillWidth: true
                // The server's categories, then a new one.
                model: backend.categories.concat([{ id: -1, title: qsTr("New category…") }])
                textRole: "title"
                valueRole: "id"
                enabled: !dialog.busy
                Material.roundedScale: theme.corner
                // The same frame as the address field above it.
                background: Rectangle {
                    implicitHeight: Math.round(dialog.ui * 3)
                    radius: theme.corner
                    color: "transparent"
                    border.width: category.activeFocus ? 2 : 1
                    border.color: category.activeFocus ? theme.accent : theme.quiet(0.35, theme.background, 3)
                }
                // Category names come from the server: never read as markup.
                delegate: ItemDelegate {
                    id: option
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    highlighted: category.highlightedIndex === index
                    leftInset: 5
                    rightInset: 5
                    background: RowHighlight { on: option.highlighted }
                    contentItem: Label {
                        text: modelData.title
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
                onActivated: if (dialog.newCategory) newName.forceActiveFocus()
            }
        }

        // The new category's name, when that is the choice.
        Field {
            id: newName
            objectName: "newCategoryField"
            Layout.fillWidth: true
            visible: dialog.picking && dialog.newCategory
            label: qsTr("New category name")
            enabled: !dialog.busy
            onAccepted: dialog.submit()
        }

        Label {
            objectName: "subscribeStatus"
            Layout.fillWidth: true
            Layout.preferredWidth: Math.round(dialog.ui * 28)
            visible: text !== ""
            textFormat: Text.PlainText
            maximumLineCount: 4
            elide: Text.ElideRight
            text: dialog.busy ? (dialog.picking ? qsTr("Subscribing…") : qsTr("Looking for feeds…")) : dialog.error
            wrapMode: Text.Wrap
            color: dialog.busy ? theme.quiet(0.6, theme.background) : theme.colors.red
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Math.round(dialog.ui * 0.4)
            spacing: 8
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Cancel")
                flat: true
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.corner
                onClicked: dialog.close()
            }
            PrimaryButton {
                objectName: "subscribeButton"
                focusPolicy: Qt.NoFocus
                text: dialog.picking ? qsTr("Subscribe") : qsTr("Find Feeds")
                enabled: !dialog.busy && (dialog.picking ? dialog.chosenUrls.length > 0 && (!dialog.newCategory || newName.text.trim() !== "")
                                                         : address.text.trim() !== "")
                onClicked: dialog.picking ? dialog.submit() : dialog.find()
            }
        }
    }
}
