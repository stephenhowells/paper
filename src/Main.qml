import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1280
    height: 800
    minimumWidth: 640
    minimumHeight: 460
    visible: true
    title: "Paper"
    color: theme.background
    font.pixelSize: win.ui

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // All type scales from the desktop's text size (12 px by default).
    readonly property int ui: Math.round(theme.textSize * 1.17)

    // How many panes show: 3 is sources, articles and the reader; 2 drops the
    // sources; 1 is the reading column alone.
    property int panes: 3
    // The pane J, K and Enter act on: 0 sources, 1 articles, 2 the reader.
    property int focusPane: 1
    property bool changingServer: false
    readonly property bool setupShown: !backend.configured || win.changingServer

    // Single-key shortcuts are off while a field has the keyboard or a dialog
    // is up, so typing a letter never triggers one.
    readonly property bool typing: (win.activeFocusItem instanceof TextInput) || win.setupShown
                                   || subscribeDialog.visible || confirm.visible || help.visible
                                   || optionsMenu.visible || feedMenu.visible

    // Relative times ("5 min") move on when the window comes forward.
    onActiveChanged: if (win.active) entries.now = new Date()
    onPanesChanged: win.focusPane = Math.max(win.focusPane, 3 - win.panes)

    function moveFocus(step) {
        win.focusPane = Math.max(3 - win.panes, Math.min(2, win.focusPane + step))
    }

    function step(delta) {
        if (win.focusPane === 0) {
            sources.step(delta)
            return
        }
        const count = backend.entries.count
        if (count === 0)
            return
        if (backend.entryIndex < 0)
            backend.selectEntry(delta > 0 ? 0 : count - 1)
        else
            backend.selectEntry(Math.max(0, Math.min(count - 1, backend.entryIndex + delta)))
    }

    function askMarkAllRead() {
        if (backend.entries.count === 0)
            return
        // The answer applies to this list only, even if another is shown by then.
        const key = backend.listKey
        confirm.ask(qsTr("Mark all as read?"),
                    qsTr("Everything in %1 will be marked as read.").arg(backend.listTitle),
                    qsTr("Mark All Read"), () => backend.markAllRead(key))
    }

    function askUnsubscribe(feedId, title) {
        confirm.ask(qsTr("Unsubscribe?"),
                    qsTr("%1 and its articles will be removed from your server.").arg(title),
                    qsTr("Unsubscribe"), () => backend.unsubscribe(feedId))
    }

    function changeServer() {
        win.changingServer = true
    }

    Shortcut { sequence: "?"; enabled: !win.typing || help.visible; onActivated: help.visible ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }
    Shortcut { sequence: "J"; enabled: !win.typing; onActivated: win.step(1) }
    Shortcut { sequence: "K"; enabled: !win.typing; onActivated: win.step(-1) }
    Shortcut { sequence: "Down"; enabled: !win.typing; onActivated: win.step(1) }
    Shortcut { sequence: "Up"; enabled: !win.typing; onActivated: win.step(-1) }
    // H and L move toward the left and right of the screen, so they follow
    // the mirrored panes in a right-to-left language.
    Shortcut { sequence: "H"; enabled: !win.typing; onActivated: win.moveFocus(win.rightToLeft ? 1 : -1) }
    Shortcut { sequence: "L"; enabled: !win.typing; onActivated: win.moveFocus(win.rightToLeft ? -1 : 1) }
    Shortcut { sequence: "Left"; enabled: !win.typing; onActivated: win.moveFocus(win.rightToLeft ? 1 : -1) }
    Shortcut { sequence: "Right"; enabled: !win.typing; onActivated: win.moveFocus(win.rightToLeft ? -1 : 1) }
    Shortcut { sequence: "Return"; enabled: !win.typing; onActivated: win.moveFocus(1) }
    Shortcut {
        sequence: "Space"
        enabled: !win.typing
        onActivated: {
            if (!reader.pageDown() && !backend.nextUnread())
                toast.show(qsTr("No more unread articles here."), false)
        }
    }
    Shortcut { sequence: "Shift+Space"; enabled: !win.typing; onActivated: reader.pageUp() }
    Shortcut { sequence: "M"; enabled: !win.typing; onActivated: backend.toggleRead() }
    Shortcut { sequence: "S"; enabled: !win.typing; onActivated: backend.toggleStar() }
    Shortcut { sequence: "V"; enabled: !win.typing; onActivated: backend.openOriginal() }
    Shortcut { sequence: "C"; enabled: !win.typing; onActivated: backend.copyLink() }
    Shortcut { sequence: "F"; enabled: !win.typing; onActivated: backend.fetchFullContent() }
    Shortcut { sequence: "R"; enabled: !win.typing; onActivated: backend.refresh() }
    Shortcut { sequence: "A"; enabled: !win.typing; onActivated: win.askMarkAllRead() }
    Shortcut { sequence: "/"; enabled: !win.typing; onActivated: { win.panes = Math.max(win.panes, 2); entries.openSearch() } }
    Shortcut { sequence: "N"; enabled: !win.typing; onActivated: subscribeDialog.open() }
    Shortcut { sequence: "O"; enabled: !win.typing; onActivated: optionsMenu.popup(sources.optionsButton) }
    Shortcut {
        sequence: "Delete"
        enabled: !win.typing && win.focusPane === 0 && backend.listIsFeed
        onActivated: win.askUnsubscribe(backend.listFeedId, backend.listTitle)
    }
    Shortcut { sequence: "Escape"; enabled: !win.typing && backend.searchText !== ""; onActivated: entries.closeSearch() }
    Shortcut { sequence: "1"; enabled: !win.typing; onActivated: win.panes = 1 }
    Shortcut { sequence: "2"; enabled: !win.typing; onActivated: win.panes = 2 }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: win.panes = 3 }

    Connections {
        target: backend
        function onNotice(text, error) { toast.show(text, error) }
        function onConfiguredChanged() { win.changingServer = false }
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0
            visible: !win.setupShown

            SourcesPane {
                id: sources
                objectName: "sources"
                Layout.fillHeight: true
                Layout.preferredWidth: win.panes >= 3 ? Math.round(win.ui * 16) : 0
                visible: Layout.preferredWidth > 0
                focused: win.focusPane === 0
                onPicked: win.focusPane = 0
                onFeedMenuRequested: (feedId, title) => feedMenu.show(feedId, title)
                onOptionsRequested: optionsMenu.popup(sources.optionsButton)
                Behavior on Layout.preferredWidth { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
            }

            EntriesPane {
                id: entries
                objectName: "entries"
                Layout.fillHeight: true
                Layout.preferredWidth: win.panes >= 2 ? Math.round(win.ui * 27) : 0
                visible: Layout.preferredWidth > 0
                focused: win.focusPane === 1
                onPicked: win.focusPane = 1
                onSearchFinished: win.contentItem.forceActiveFocus()
                Behavior on Layout.preferredWidth { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
            }

            ReaderPane {
                id: reader
                objectName: "reader"
                Layout.fillWidth: true
                Layout.fillHeight: true
                focused: win.focusPane === 2
                onPicked: win.focusPane = 2
            }
        }

        SetupView {
            anchors.fill: parent
            visible: win.setupShown
            canCancel: backend.configured
            onCancelled: {
                backend.cancelSetup()
                win.changingServer = false
            }
        }

        Toast {
            id: toast
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: win.ui * 2
        }
    }

    Menu {
        id: optionsMenu
        objectName: "optionsMenu"
        Material.roundedScale: theme.radius
        MenuItem { text: qsTr("Subscribe…"); onTriggered: subscribeDialog.open() }
        MenuItem { text: qsTr("Import Subscriptions…"); onTriggered: backend.importOpml() }
        MenuItem { text: qsTr("Export Subscriptions…"); onTriggered: backend.exportOpml() }
        MenuSeparator {}
        MenuItem { text: qsTr("Change Server…"); onTriggered: win.changeServer() }
        MenuItem { text: qsTr("Keyboard Shortcuts"); onTriggered: help.open() }
    }

    Menu {
        id: feedMenu
        property var feedId: 0
        property string feedTitle
        function show(feedId, title) {
            feedMenu.feedId = feedId
            feedMenu.feedTitle = title
            feedMenu.popup()
        }
        Material.roundedScale: theme.radius
        MenuItem { text: qsTr("Mark All as Read"); onTriggered: win.askMarkAllRead() }
        MenuItem { text: qsTr("Unsubscribe…"); onTriggered: win.askUnsubscribe(feedMenu.feedId, feedMenu.feedTitle) }
    }

    SubscribeDialog { id: subscribeDialog; objectName: "subscribeDialog" }
    ConfirmDialog { id: confirm; objectName: "confirm" }
    HelpOverlay { id: help; objectName: "help" }
}
