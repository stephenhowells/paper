import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The articles in the selected source, newest first: feed, time, title and
// a two-line excerpt, with a thumbnail when there is one. Unread titles are
// set heavier; read ones step back.
Item {
    id: pane

    property bool focused: false
    property bool searching: false
    // The rows are left out, faded, while they may be another list's.
    property bool hideRows: false
    signal picked()
    // An article was clicked, to be read.
    signal opened()
    // A search done, or let go with Esc (cancelled).
    signal searchFinished(bool cancelled)
    // The Subscribe button of a list with no feeds yet.
    signal subscribeAsked()
    // A row's menu: from the pointer (`at` null) or the keyboard (the row).
    signal rowMenuRequested(int row, bool unread, bool starred, var at)

    function openMenu() {
        if (backend.listSwitching)
            return
        const at = list.currentItem
        const flags = backend.entryFlags(list.currentIndex)
        if (at && flags.unread !== undefined)
            pane.rowMenuRequested(list.currentIndex, flags.unread, flags.starred, at)
    }

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property color fg: theme.foreground
    readonly property color muted: theme.quiet(0.5, theme.background)
    readonly property color selection: theme.colors.selection
    // Moves on when the window comes forward or the list reloads, so "5 min"
    // stays true without a timer ticking in the background.
    property date now: new Date()

    function openSearch() {
        pane.searching = true
        field.text = backend.searchText
        field.forceActiveFocus()
        field.selectAll()
    }

    // The article read before the search, to open again when it's let go.
    property var returnArticle: 0

    function closeSearch() {
        pane.searching = false
        field.text = ""
        backend.clearSearch(pane.returnArticle)
        pane.searchFinished(true)
    }

    // "5 min", "3 h", "Yesterday", a weekday, then a date.
    function ago(date) {
        void translator.language
        const minutes = Math.max(0, Math.floor((pane.now - date) / 60000))
        if (minutes < 1)
            return qsTr("now")
        if (minutes < 60)
            return qsTr("%Ln min", "", minutes)
        const today = new Date(pane.now.getFullYear(), pane.now.getMonth(), pane.now.getDate())
        if (date >= today)
            return qsTr("%Ln h", "", Math.floor(minutes / 60))
        const days = Math.ceil((today - date) / 86400000)
        if (days <= 1)
            return qsTr("Yesterday")
        if (days < 7)
            return date.toLocaleDateString(Qt.locale(), "dddd")
        return date.toLocaleDateString(Qt.locale(), date.getFullYear() === pane.now.getFullYear() ? "d MMM" : "d MMM yyyy")
    }

    Connections {
        target: backend
        function onArticleChanged() {
            list.currentIndex = backend.entryIndex
            if (backend.entryIndex >= 0)
                list.positionViewAtIndex(backend.entryIndex, ListView.Contain)
        }
        function onListChanged() {
            pane.now = new Date()
            // The field follows the search asked for, unless it is being
            // typed in: a source chosen ends it, a failed one comes back.
            if (!field.activeFocus) {
                pane.searching = backend.searchText !== ""
                field.text = backend.searchText
            }
        }
        function onLoadingChanged() { pane.now = new Date() }
    }

    ColumnLayout {
        id: listHeader
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: 26
        anchors.rightMargin: 26
        anchors.topMargin: Math.round(pane.ui * 1.3)
        spacing: 2

        Label {
            objectName: "listTitle"
            Layout.fillWidth: true
            Layout.preferredHeight: field.implicitHeight
            visible: !pane.searching
            verticalAlignment: Text.AlignBottom
            textFormat: Text.PlainText
            text: backend.listTitle
            horizontalAlignment: Text.AlignLeft
            elide: Text.ElideRight
            font.pixelSize: Math.round(pane.ui * 1.7)
            font.weight: Font.DemiBold
        }

        Field {
            id: field
            objectName: "searchField"
            Layout.fillWidth: true
            visible: pane.searching
            label: qsTr("Search all articles")
            onAccepted: {
                if (field.text.trim() === "") {
                    pane.closeSearch()
                    return
                }
                backend.search(field.text)
                pane.searchFinished(false)
            }
            Keys.onEscapePressed: pane.closeSearch()
        }

        // One height, with the choice or without it (Starred, a search).
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(pane.ui * 1.5)
            spacing: 12

            Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                font.pixelSize: Math.round(pane.ui * 0.86)
                color: pane.muted
                text: backend.refreshing ? qsTr("Refreshing…")
                    : backend.searchText !== "" ? qsTr("Esc clears the search")
                    : backend.listUnread > 0 ? qsTr("%Ln unread", "", backend.listUnread)
                    : backend.loading || pane.noFeeds ? "" : qsTr("All read")
            }

            // Unread or All, for every list but Starred and a search (U).
            // The lit side slides across under the words.
            Item {
                id: readFilter
                objectName: "readFilter"
                visible: backend.listFiltersRead && !pane.searching && backend.sources.feeds > 0
                implicitWidth: filterRow.implicitWidth
                implicitHeight: filterRow.implicitHeight
                Accessible.role: Accessible.PageTabList
                Accessible.name: qsTr("Show")

                component Side: Label {
                    id: side
                    property bool all: false
                    readonly property bool chosen: backend.showAll === all
                    leftPadding: Math.round(pane.ui * 0.6)
                    rightPadding: leftPadding
                    topPadding: Math.round(pane.ui * 0.15)
                    bottomPadding: topPadding
                    font.pixelSize: Math.round(pane.ui * 0.8)
                    // Set heavier when chosen, so it reads without the fill.
                    font.weight: chosen ? Font.DemiBold : Font.Normal
                    color: chosen || hover.hovered ? pane.fg : pane.muted
                    Behavior on color { ColorAnimation { duration: theme.ms(100) } }
                    Accessible.role: Accessible.PageTab
                    Accessible.name: text
                    Accessible.selected: chosen
                    Accessible.onPressAction: backend.showAll = side.all
                    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: backend.showAll = side.all }
                }

                // Slides only when the choice changes, not as it first shows.
                property bool settled: false
                Timer { running: true; interval: 50; onTriggered: readFilter.settled = true }
                Rectangle {
                    readonly property Item on: backend.showAll ? allSide : unreadSide
                    x: on.x
                    width: on.width
                    height: parent.height
                    radius: theme.corner
                    color: pane.selection
                    Behavior on x { enabled: readFilter.settled; NumberAnimation { duration: theme.ms(160); easing.type: Easing.OutCubic } }
                    Behavior on width { enabled: readFilter.settled; NumberAnimation { duration: theme.ms(160); easing.type: Easing.OutCubic } }
                }

                Row {
                    id: filterRow
                    Side { id: unreadSide; objectName: "showUnread"; text: qsTr("Unread") }
                    Side { id: allSide; objectName: "showAll"; all: true; text: qsTr("All") }
                }
            }
        }
    }

    // A sync under way, however it started (pulled, R, or the menu): the
    // top of the list stays open on a turning ring until it has finished,
    // and shows for long enough to be seen.
    property bool pullAsked: false
    readonly property bool syncing: backend.refreshing || (pane.pullAsked && backend.loading) || seenLong.running
    // Cleared once it has finished, after this change has been seen.
    onSyncingChanged: if (!pane.syncing) Qt.callLater(() => { if (!pane.syncing) pane.pullAsked = false })
    Connections {
        target: backend
        function onRefreshingChanged() { if (backend.refreshing) seenLong.restart() }
    }
    Timer { id: seenLong; interval: 700 }

    // The ring, in the gap the list leaves as it is pulled down or held
    // open: drawn round as it is pulled, turning while it syncs.
    SyncRing {
        id: syncRing
        objectName: "syncRing"
        anchors.horizontalCenter: list.horizontalCenter
        y: list.y + Math.max(0, (scroll.pull - height) / 2)
        width: Math.round(pane.ui * 1.4)
        height: width
        visible: scroll.pull > 2
        opacity: Math.min(1, scroll.pull / (scroll.pullThreshold * 0.6))
        progress: scroll.pull / scroll.pullThreshold
        spinning: pane.syncing
        color: theme.quiet(0.5, theme.background, 3)
        armedColor: theme.accent
        Accessible.role: Accessible.ProgressBar
        Accessible.name: pane.syncing ? qsTr("Refreshing…") : qsTr("Pull to refresh")
    }

    ListView {
        id: list
        objectName: "entryList"
        // Follows the fingers down past its top, and rests open while it syncs.
        transform: Translate { y: scroll.pull }
        opacity: pane.hideRows ? 0 : 1
        Behavior on opacity { NumberAnimation { duration: theme.ms(140); easing.type: Easing.OutQuad } }
        // Another source or search chosen, the last list's rows go at
        // once, not after a fade, and come back if the new one can't load.
        visible: !backend.listSwitching
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: listHeader.bottom
        anchors.bottom: parent.bottom
        anchors.topMargin: Math.round(pane.ui * 0.8)
        leftMargin: 10
        rightMargin: 10
        clip: true
        model: backend.entries
        boundsBehavior: Flickable.StopAtBounds
        highlightFollowsCurrentItem: false
        reuseItems: true
        // Rows, and their thumbnails, are made two screens ahead of the reader.
        cacheBuffer: Math.max(0, Math.round(list.height * 2))
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        onAtYEndChanged: if (list.atYEnd && backend.canLoadMore) backend.loadMore()
        // A sync replaces the list only while it rests at its top.
        Binding { target: backend; property: "listResting"; value: list.atYBeginning && !list.moving }

        // Labels say AlignLeft so mirroring puts them on the right in a
        // right-to-left language even when a feed's name is in English.
        // Reeder's shape: the feed's icon in its own column, the source line
        // and time, the title, then the excerpt with its picture beside it.
        delegate: Item {
            id: row
            required property int index
            required property string title
            required property string feed
            required property string feedIcon
            required property date published
            required property string excerpt
            // In a search, the passage that matched, its words in bold.
            required property string matched
            required property string thumbnail
            required property bool unread
            required property bool starred

            readonly property bool current: row.index === backend.entryIndex
            Accessible.role: Accessible.ListItem
            Accessible.name: [row.title, row.feed, pane.ago(row.published), row.unread ? qsTr("Unread") : "",
                              row.starred ? qsTr("Starred") : ""].filter((part) => part !== "").join(", ")
            Accessible.selected: row.current
            // What the row's text sits on, so quiet text keeps its contrast.
            readonly property color surface: row.current ? (pane.focused ? pane.selection : Qt.rgba(pane.selection.r, pane.selection.g, pane.selection.b, 0.55))
                                                         : theme.background
            readonly property real pad: Math.round(pane.ui * 0.95)
            readonly property int iconSize: Math.round(pane.ui * 1.35)
            readonly property bool hasThumb: row.thumbnail !== "" && thumb.status !== Image.Error

            width: ListView.view.width - 20
            height: texts.implicitHeight + row.pad * 2

            Rectangle {
                id: rowBackground
                anchors.fill: parent
                anchors.topMargin: 1
                anchors.bottomMargin: 1
                radius: theme.corner
                // Clear is a clear copy of the selection's colour: "transparent" is
                // clear black, and a fade from it to a light grey passes through a dark one.
                color: row.current ? row.surface
                     : hover.hovered ? Qt.rgba(pane.fg.r, pane.fg.g, pane.fg.b, 0.045)
                     : Qt.rgba(pane.selection.r, pane.selection.g, pane.selection.b, 0)
                Behavior on color { ColorAnimation { duration: 90 } }
            }

            // A hairline between articles, hidden around the selected one.
            Rectangle {
                anchors.left: texts.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.rightMargin: 14
                height: 1
                visible: !row.current && row.index + 1 !== backend.entryIndex
                color: Qt.rgba(pane.fg.r, pane.fg.g, pane.fg.b, 0.07)
            }

            FeedIcon {
                id: icon
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.leftMargin: 14
                anchors.topMargin: row.pad + 1
                width: row.iconSize
                height: row.iconSize
                source: row.feedIcon
                title: row.feed
                dim: row.unread ? 1 : 0.55
            }

            ColumnLayout {
                id: texts
                anchors.left: icon.right
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: Math.round(pane.ui * 0.75)
                anchors.rightMargin: 14
                anchors.topMargin: row.pad
                spacing: Math.round(pane.ui * 0.25)

                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: row.iconSize
                    spacing: 6
                    Label {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: row.feed
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        font.pixelSize: Math.round(pane.ui * 0.86)
                        font.weight: Font.DemiBold
                        color: theme.quiet(row.unread ? 0.62 : 0.42, row.surface)
                    }
                    LineIcon {
                        visible: row.starred
                        name: "star"
                        filled: true
                        Layout.preferredWidth: Math.round(pane.ui * 0.8)
                        Layout.preferredHeight: Math.round(pane.ui * 0.8)
                        color: theme.accent
                    }
                    Label {
                        text: pane.ago(row.published)
                        font.pixelSize: Math.round(pane.ui * 0.86)
                        font.weight: Font.Medium
                        font.features: { "tnum": 1 }
                        color: theme.quiet(0.5, row.surface)
                    }
                }

                Label {
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    text: row.title
                    horizontalAlignment: Text.AlignLeft
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    lineHeight: 1.08
                    font.pixelSize: Math.round(pane.ui * 1.05)
                    font.weight: row.unread ? Font.DemiBold : Font.Normal
                    color: row.unread || row.current ? pane.fg : theme.quiet(0.58, row.surface, 5.5)
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 1
                    spacing: Math.round(pane.ui * 0.8)
                    visible: row.excerpt !== "" || row.hasThumb

                    Label {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignTop
                        // Escaped by the backend, with only <b> added.
                        textFormat: row.matched !== "" ? Text.StyledText : Text.PlainText
                        text: row.matched !== "" ? row.matched : row.excerpt
                        horizontalAlignment: Text.AlignLeft
                        wrapMode: Text.Wrap
                        maximumLineCount: row.hasThumb ? 3 : 2
                        elide: Text.ElideRight
                        lineHeight: 1.1
                        font.pixelSize: Math.round(pane.ui * 0.9)
                        color: theme.quiet(row.unread ? 0.58 : 0.4, row.surface)
                    }

                    Item {
                        id: thumbBox
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredWidth: row.hasThumb ? Math.round(pane.ui * 4.6) : 0
                        Layout.preferredHeight: row.hasThumb ? Math.round(pane.ui * 3.6) : 0
                        visible: row.hasThumb
                        // Pictures are content, not chrome, so they keep soft
                        // corners even when the theme's windows are square.
                        readonly property int radius: Math.max(6, theme.corner)

                        // A quiet tile until the picture arrives.
                        Rectangle {
                            anchors.fill: parent
                            visible: thumb.status !== Image.Ready
                            radius: thumbBox.radius
                            color: Qt.rgba(pane.fg.r, pane.fg.g, pane.fg.b, 0.05)
                        }
                        Image {
                            id: thumb
                            anchors.fill: parent
                            source: row.thumbnail
                            sourceSize: Qt.size(Math.round(pane.ui * 9.2), Math.round(pane.ui * 7.2))
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            opacity: thumb.status === Image.Ready ? (row.unread ? 1 : 0.6) : 0
                            Behavior on opacity { NumberAnimation { duration: theme.ms(140) } }
                        }
                        RoundedCorners {
                            anchors.fill: parent
                            visible: thumb.status === Image.Ready
                            radius: thumbBox.radius
                            // What the row shows behind the picture.
                            color: Qt.tint(theme.background, rowBackground.color)
                        }
                    }
                }
            }

            HoverHandler { id: hover }
            TapHandler {
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onTapped: (point, button) => {
                    // Pressed before another list was chosen, let go after:
                    // the row is the hidden list's.
                    if (backend.listSwitching)
                        return
                    // A menu opened on a row leaves the article open as it is.
                    if (button === Qt.RightButton) {
                        pane.rowMenuRequested(row.index, row.unread, row.starred, null)
                        return
                    }
                    backend.selectEntry(row.index)
                    pane.picked()
                    pane.opened()
                }
            }
        }

        footer: Item {
            width: ListView.view.width
            height: Math.round(pane.ui * 3)
            Label {
                anchors.centerIn: parent
                visible: backend.loading && list.count > 0
                text: qsTr("Loading…")
                color: pane.muted
            }
        }
    }

    WheelScroll {
        id: scroll
        objectName: "entryScroll"
        flickable: list
        pullable: backend.configured && !pane.searching && backend.searchText === ""
        pullRest: pane.syncing ? Math.round(pane.ui * 2.8) : 0
        onPulled: {
            pane.pullAsked = true
            seenLong.restart()
            backend.refresh()
        }
    }

    // The last list's rows gone, its footer with them: said here instead,
    // also while the account is asked for before the list can be.
    Label {
        objectName: "switchingLoading"
        anchors.centerIn: list
        visible: backend.listSwitching
        text: qsTr("Loading…")
        color: pane.muted
    }

    // A new account has no feeds: the two ways to get some, right here.
    readonly property bool noFeeds: backend.sources.feeds === 0 && !backend.offline && backend.searchText === ""
    Column {
        anchors.centerIn: list
        width: Math.min(list.width - 48, pane.ui * 20)
        visible: list.count === 0 && !backend.loading && !backend.listSwitching
        spacing: Math.round(pane.ui * 1.2)
        Label {
            objectName: "emptyEntries"
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: pane.muted
            text: backend.offline ? qsTr("Can't reach the server. Press R to try again.")
                : backend.searchText !== "" ? qsTr("Nothing matches “%1”.").arg(backend.searchText)
                : pane.noFeeds ? qsTr("No feeds yet. Subscribe to a site, or bring your subscriptions from another reader.")
                : backend.listFiltersRead && !backend.showAll ? qsTr("All caught up.")
                : qsTr("Nothing here yet.")
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: pane.noFeeds
            spacing: Math.round(pane.ui * 0.6)
            PrimaryButton {
                objectName: "emptySubscribe"
                text: qsTr("Subscribe…")
                onClicked: pane.subscribeAsked()
            }
            Button {
                objectName: "emptyImport"
                text: qsTr("Import OPML…")
                flat: true
                Material.roundedScale: theme.corner
                onClicked: backend.importOpml()
            }
        }
    }

    Rectangle {
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 1
        color: Qt.rgba(pane.fg.r, pane.fg.g, pane.fg.b, 0.07)
    }
}
