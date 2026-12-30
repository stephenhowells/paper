import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Templates as T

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
    // Instrument Sans ships with Paper, for everything but the article
    // body: narrow and editorial, it sits beside Literata. Scripts it
    // doesn't cover, such as Arabic, fall back to the system's fonts.
    font.family: sans.status === FontLoader.Ready ? sans.font.family : "Sans Serif"
    FontLoader { id: sans; source: "qrc:/fonts/InstrumentSans.ttf" }
    FontLoader { source: "qrc:/fonts/InstrumentSans-Italic.ttf" }

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // All type scales from the desktop's text size (12 px by default).
    readonly property int ui: Math.round(theme.textSize * 1.17)

    // How many panes show: 3 is sources, articles and the reader; 2 drops the
    // sources; 1 is the reading column alone.
    property int panes: backend.panes
    // The panes that fit beside each other: the lists keep their widths and
    // the reader its measure. A narrower window shows fewer, and follows the
    // keyboard from one to the next.
    readonly property int sourcesWidth: Math.round(win.ui * 16)
    readonly property int entriesWidth: Math.round(win.ui * 27)
    // Another pane shows only once the reader keeps a full line beside it.
    readonly property int fits: win.width >= win.sourcesWidth + win.entriesWidth + reader.floorWidth ? 3
                              : win.width >= win.entriesWidth + reader.floorWidth ? 2 : 1
    readonly property int shown: Math.min(win.panes, win.fits)
    // The leftmost pane shown: the chosen one, moved along to keep the
    // focused pane in view.
    readonly property int firstPane: Math.max(3 - win.panes, Math.min(win.focusPane, 3 - win.shown))
    // The pane J, K and Enter act on: 0 sources, 1 articles, 2 the reader.
    property int focusPane: 1
    property bool changingServer: false
    readonly property bool setupShown: !backend.configured || win.changingServer

    // Single-key shortcuts are off while a field has the keyboard or a dialog
    // is up, so typing a letter never triggers one.
    readonly property bool typing: (win.activeFocusItem instanceof TextInput) || win.setupShown
                                   || subscribeDialog.visible || confirm.visible || help.visible
                                   || optionsMenu.visible || articleMenu.visible || feedMenu.visible || categoryMenu.visible || listMenu.visible
                                   || nameDialog.visible || picker.visible || editFeed.visible || integrations.visible || reader.figureShown || reader.noteShown
    // A page with the keyboard keeps the keys that move around in it; the
    // letters and numbers stay Paper's, and a field in the page claims
    // every key while it's being typed in.
    // A button reached with the keyboard takes Space and Return for itself.
    readonly property bool paging: !win.typing && !reader.webFocused
                                   && (win.activeFocusItem as T.Control)?.visualFocus !== true

    // Marks, stars and exports on their way finish before Paper quits.
    // The window stays meanwhile, so a failure can still be read.
    onClosing: (close) => {
        close.accepted = false
        backend.quitWhenIdle()
    }

    // Relative times ("5 min") move on when the window comes forward.
    // The lists come up to date quietly too, after a while away.
    onActiveChanged: if (win.active) {
        entries.now = new Date()
        backend.refreshQuietly()
    }
    onPanesChanged: win.focusPane = Math.max(win.focusPane, 3 - win.panes)

    // Space past the last unread says which end it is: a sync came while
    // reading, whose list the next Space loads (it may hold nothing new); the end of what was
    // downloaded, offline; or the end of the list.
    property bool loadOnSpace: false
    function reachedTheEnd() {
        if (win.loadOnSpace && backend.listStale) {
            win.loadOnSpace = false
            toast.shown = false
            backend.loadNewArticles()
        } else if (backend.listStale && !backend.offline) {
            win.loadOnSpace = true
            toast.show(qsTr("Synced · Space shows what's new"), false)
        } else {
            toast.show(backend.offline ? qsTr("End of downloaded articles.") : qsTr("No more unread articles here."), false)
        }
    }
    Connections {
        target: backend
        function onListStaleChanged() { if (!backend.listStale) win.loadOnSpace = false }
        function onEndReached() { win.reachedTheEnd() }
    }

    // 1, 2 and 3, or a swipe with room for more than one pane: a choice
    // kept for next time. Panes opened along the way, by a search or one
    // pane at a time, aren't.
    function choosePanes(count) {
        win.panes = count
        backend.panes = count
    }

    function paneShown(pane) {
        return pane >= win.firstPane && pane < win.firstPane + win.shown
    }

    // Return reads: the selected article, or the first, in the reader.
    function open() {
        if (win.focusPane === 0) {
            win.moveFocus(1)
            return
        }
        if (backend.entries.count === 0 || (backend.listSwitching && backend.entryIndex < 0))
            return
        if (backend.entryIndex < 0)
            backend.selectEntry(0)
        win.focusPane = 2
        reader.openLinkedNow()
    }

    // One pane at a time, a list chosen afresh (G then U, a source
    // clicked) leaves no article: back to its list, unless the reader
    // alone was asked for.
    Connections {
        target: backend
        function onArticleChanged() {
            if (win.shown === 1 && win.panes > 1 && win.focusPane === 2 && backend.entryIndex < 0)
                win.focusPane = 1
        }
    }

    function moveFocus(step) {
        // One pane at a time, an empty reader is no place to go.
        const last = win.shown === 1 && backend.entryIndex < 0 ? 1 : 2
        const target = Math.max(0, Math.min(last, win.focusPane + step))
        // One pane at a time, every pane is in reach, whatever 1, 2 or 3
        // chose: going back past the first opens the one before it.
        if (win.shown === 1 && target < 3 - win.panes)
            win.panes = 3 - target
        win.focusPane = Math.max(3 - win.panes, target)
    }

    function step(delta) {
        if (win.focusPane === 0) {
            sources.step(delta)
            return
        }
        const count = backend.entries.count
        // The rows of the list being left are out of sight: none to step to.
        if (count === 0 || backend.listSwitching)
            return
        if (backend.entryIndex < 0)
            backend.selectEntry(delta > 0 ? 0 : count - 1)
        else
            backend.selectEntry(Math.max(0, Math.min(count - 1, backend.entryIndex + delta)))
    }

    // Marks at once; Z takes it back for a few seconds.
    function markAllRead() {
        if (backend.entries.count === 0 || backend.listPending)
            return
        backend.markAllRead(backend.listKey)
    }

    // Every source, to go to by typing part of its name (G G): the three
    // smart lists, the articles opened last, the rest of the sources, then
    // the rest of what was read lately, findable offline by its title: all
    // the articles kept once something is typed.
    function jumpToSource() {
        const sources = []
        let category = ""
        for (let i = 0; i < backend.sources.count; ++i) {
            const row = backend.sources.rowAt(i)
            if (row.kind === 3)
                category = row.title
            sources.push({
                title: row.title,
                detail: row.kind === 3 ? qsTr("Category") : row.kind === 4 ? category : "",
                icon: row.kind === 4 ? row.icon : "",
                feed: row.kind === 4,
                glyph: ["inbox", "star", "sun"][row.kind] ?? "",
                value: { kind: "source", row: i },
                // Typed for, a source still comes before an article.
                tie: i
            })
        }
        // Every article kept, found by typing; untyped, only the latest 60.
        const recent = backend.recentArticles(1000).map((article, index) => ({
            title: article.title,
            detail: qsTr("Opened · %1").arg(article.feed),
            icon: article.feedIcon,
            feed: true,
            value: { kind: "recent", id: article.id },
            tie: backend.sources.count + index,
            typedFor: index >= 60
        }))
        const items = sources.slice(0, 3).concat(recent.slice(0, 3), sources.slice(3), recent.slice(3))
        picker.show(items, qsTr("Go to"), qsTr("No sources yet."))
    }

    // The open article's feed, its articles in view however many panes
    // show; the article stays selected, for Return.
    function showArticleFeed() {
        backend.showArticleFeed()
        if (!win.paneShown(1)) {
            win.panes = Math.max(win.panes, 2)
            win.focusPane = 1
        }
    }

    // The selection as a quote, with the article's title and link.
    function copyMarkdown() {
        if (reader.hasArticle)
            backend.copyMarkdown(reader.selectedText)
    }

    // N: the feeds of the site the reader shows, or an address copied.
    function subscribe() {
        // The site only, never the page's path, and nothing is asked of
        // the server until Return says so.
        if (reader.browsing && reader.webPage) {
            const site = /^(https?:)\/\/(?:[^@\/?#]*@)?([^\/?#]+)/i.exec(reader.webPage.current.toString())
            if (site) {
                subscribeDialog.suggest(site[1] + "//" + site[2])
                return
            }
        }
        subscribeDialog.suggest(backend.clipboardAddress())
    }

    // The article's links, to open by typing part of one (G L).
    function pickLink() {
        if (!reader.hasArticle)
            return
        const comments = backend.article.comments ?? ""
        const discussion = comments === "" ? [] : [{
            title: qsTr("Discussion"), detail: comments.replace(/^https?:\/\/(www\.)?/i, "").replace(/\/.*$/, ""),
            glyph: "link", value: { kind: "link", url: comments }
        }]
        // The article's headings, to go to its sections by name.
        const sections = reader.headings().map((heading) => ({
            title: heading.title, detail: qsTr("Section"), glyph: "", value: { kind: "section", position: heading.position }
        }))
        const items = discussion.concat(sections).concat(backend.articleLinks().filter((link) => link.url !== comments).map((link) => ({
            title: link.text, detail: link.host, value: { kind: "link", url: link.url }
        })).concat(backend.footnotes().map((note) => ({
            title: note.text, detail: qsTr("Note %1").arg(note.number), glyph: "", value: { kind: "note", key: note.key }
        }))))
        picker.show(items, qsTr("Links and sections"), qsTr("This article has no links or sections."))
    }

    function picked(item, alternate) {
        const value = item.value
        if (value.kind === "source") {
            backend.selectSource(value.row)
            // Its articles, next: in view however many panes show.
            win.panes = Math.max(win.panes, 2)
            win.focusPane = 1
        } else if (value.kind === "recent") {
            backend.openRecent(value.id)
            if (!win.paneShown(2))
                win.focusPane = 2
        } else if (value.kind === "markdown") {
            if (value.page)
                backend.copyMarkdown("", value.page, value.pageTitle ?? "")
            else
                win.copyMarkdown()
        } else if (value.kind === "save") {
            backend.save(value.id, value.collection, value.title ?? "", value.page ?? "", value.pageTitle ?? "")
        } else if (value.kind === "section") {
            if (!win.paneShown(2))
                win.focusPane = 2
            reader.page = ""
            reader.goToPosition(value.position)
        } else if (value.kind === "note") {
            if (!win.paneShown(2))
                win.focusPane = 2
            reader.page = ""
            reader.showNote(value.key)
        } else if (value.kind === "link") {
            // Web pages open here, or with Shift in the desktop's browser;
            // mail goes to the desktop. Nothing else opens.
            if (/^mailto:/i.test(value.url) || (alternate && /^https?:/i.test(value.url))) {
                Qt.openUrlExternally(value.url)
                return
            }
            if (!/^https?:/i.test(value.url))
                return
            if (!win.paneShown(2))
                win.focusPane = 2
            reader.page = value.url
        }
    }

    // In the sources, Left and Right fold and unfold the category selected,
    // following the reading direction; false when there is none to fold.
    function fold(closing) {
        if (win.focusPane !== 0)
            return false
        const row = backend.sources.rowAt(backend.sourceIndex)
        if (row.kind !== 3)
            return false
        const folded = backend.folded.includes(row.sourceId)
        if (folded === closing)
            return false
        backend.setFolded(row.sourceId, closing)
        return true
    }

    // A new category, named in a small dialog that stays up until the
    // server has it, and says why when it won't.
    function newCategory() {
        nameDialog.ask(qsTr("New Category"), "", qsTr("Create"), (name) => {
            nameDialog.busy = true
            nameDialog.kind = "category"
            nameDialog.request = backend.createCategory(name)
        })
    }

    function renameCategory(id, title) {
        // As a new one: the dialog waits for the server, and keeps the name
        // typed if it is refused.
        nameDialog.ask(qsTr("Rename Category"), title, qsTr("Rename"), (name) => {
            nameDialog.busy = true
            nameDialog.kind = "category"
            nameDialog.request = backend.renameCategory(id, name)
        })
    }

    // A service, connected by its token, which the service checks before
    // Paper keeps it.
    // Asked from the Integrations sheet, which steps aside for it and comes
    // back when it closes, connected or not.
    function connectService(id) {
        const reader = id === "reader"
        nameDialog.returnTo = integrations.visible ? integrations : null
        if (nameDialog.returnTo) {
            integrations.returnTo = id
            integrations.close()
        }
        // An AI provider, by an API key from its own site.
        const ai = backend.aiProviders.find((p) => p.id === id)
        if (ai) {
            nameDialog.ask(qsTr("Connect %1").arg(ai.name), "", qsTr("Connect"), (key) => {
                nameDialog.busy = true
                nameDialog.kind = "service"
                nameDialog.request = backend.connectService(id, key)
            }, {
                label: qsTr("API key"),
                secret: true,
                note: qsTr("Create a key at %1.").arg("<a href=\"" + ai.keysPage + "\">" + ai.keysPage.replace(/^https:\/\//, "") + "</a>")
            })
            return
        }
        nameDialog.ask(reader ? qsTr("Connect Readwise Reader") : qsTr("Connect Raindrop"), "", qsTr("Connect"), (token) => {
            nameDialog.busy = true
            nameDialog.kind = "service"
            nameDialog.request = backend.connectService(id, token)
        }, {
            label: reader ? qsTr("Access token") : qsTr("Test token"),
            secret: true,
            note: reader ? qsTr("Copy your token from %1.").arg("<a href=\"https://readwise.io/access_token\">readwise.io/access_token</a>")
                         : qsTr("In %1, create an app and copy its test token.").arg("<a href=\"https://app.raindrop.io/settings/integrations\">" + qsTr("Raindrop's integrations") + "</a>")
        })
    }

    // W: where the reader chose; with nowhere chosen, ask.
    function save() {
        if (!reader.hasArticle || !backend.canSave)
            return
        if (backend.saveTarget !== "")
            backend.save(backend.saveTarget)
        else
            win.pickSave()
    }

    // From the command line, a feed: link, or a second launch: come forward,
    // then show Starred or subscribe to the address given.
    function handleRequest(request) {
        if (win.visibility === Window.Minimized)
            win.showNormal()
        win.raise()
        win.requestActivate()
        // Kept through setup, and until the sources have arrived.
        const merged = Object.assign({}, win.pendingRequest ?? {}, request)
        // An open of the user's own isn't held to an earlier assistant's check.
        if (request.open && request.mcpAccount === undefined) {
            delete merged.mcpAccount
            delete merged.mcpGeneration
        }
        win.pendingRequest = merged
        win.takeRequest()
    }
    property var pendingRequest: null
    function takeRequest() {
        const request = win.pendingRequest
        if (!request || win.setupShown || backend.sources.count < 3)
            return
        win.pendingRequest = null
        if (request.starred) {
            backend.selectSource(1)
            // Its articles, in view however many panes show, as from the picker.
            win.panes = Math.max(win.panes, 2)
            win.focusPane = 1
        }
        if (request.subscribe)
            subscribeDialog.openWith(request.subscribe)
        // An article by id, from `--open` or an assistant: in view however
        // many panes show, as one from the picker.
        // One an assistant asked for, with Paper closed, opens only if MCP is
        // still on for the account and session it was asked in.
        if (request.open && (request.mcpAccount === undefined
                             || backend.mcpAllows(request.mcpAccount, request.mcpGeneration ?? -1))) {
            backend.openArticle(request.open)
            if (!win.paneShown(2))
                win.focusPane = 2
        }
    }

    // What an assistant sees beside the article (McpListener): the passage
    // selected, and the page shown over the article.
    function mcpView() {
        const browsing = reader.browsing && reader.webPage
        return { selection: reader.selectedText,
                 page: browsing ? reader.webPage.current.toString() : "",
                 pageTitle: browsing ? reader.webPage.title : "" }
    }
    Connections {
        target: backend.sources
        function onCountChanged() { win.takeRequest() }
    }
    onSetupShownChanged: win.takeRequest()

    // Shift+W: anywhere connected, once; for Raindrop, any collection by name.
    // Whether one of Paper's other shortcuts already has the key, or
    // starts with it (G, for G U).
    function shortcutTaken(text) {
        for (const item of win.contentItem.resources) {
            if (!(item instanceof Shortcut) || item.objectName === "saveShortcut" || item.objectName === "pickShortcut")
                continue
            const sequences = item.sequences.length > 0 ? item.sequences : [item.sequence]
            if (sequences.some((sequence) => {
                const normal = backend.normalShortcut(String(sequence))
                return normal === text || normal.startsWith(text + ", ")
            }))
                return true
        }
        return false
    }

    // Keys from a file edited by hand that one of Paper's own has are
    // W and Shift+W until changed on the panel.
    Component.onCompleted: {
        if (win.shortcutTaken(backend.saveShortcut) || win.shortcutTaken(backend.pickShortcut))
            backend.resetShortcuts(false)
    }

    function pickSave() {
        if (!reader.hasArticle)
            return
        picker.show(win.saveItems(), backend.canSave ? qsTr("Save to") : qsTr("Copy"), qsTr("Nothing matches."))
        win.savePicking = true
        // Fresh: the list shown takes them in as they come.
        if (backend.services.some((s) => s.id === "raindrop" && s.connected))
            backend.loadRaindropCollections()
    }
    property bool savePicking: false
    Connections {
        target: picker
        function onClosed() { win.savePicking = false }
    }
    Connections {
        target: backend
        function onRaindropCollectionsChanged() {
            if (win.savePicking && picker.visible)
                picker.update(win.saveItems())
        }
    }
    function saveItems() {
        const items = []
        for (const service of backend.services) {
            if (!service.connected)
                continue
            if (service.id === "reader") {
                items.push({ title: service.name, glyph: "readwise", value: { kind: "save", id: "reader", collection: -2 } })
                continue
            }
            items.push({ title: qsTr("Unsorted"), detail: service.name, glyph: "raindrop",
                         value: { kind: "save", id: "raindrop", collection: -1, title: "" } })
            // The one W saves to is offered even before the list arrives.
            const collections = backend.raindropCollections.slice()
            if (service.collectionId !== -1 && !collections.some((c) => c.id === service.collectionId))
                collections.unshift({ id: service.collectionId, title: service.collection })
            for (const collection of collections)
                items.push({ title: collection.title, detail: service.name, glyph: "raindrop",
                             value: { kind: "save", id: "raindrop", collection: collection.id, title: collection.title } })
        }
        // Needs no service: a citation for notes, with any passage selected.
        items.push({ title: qsTr("Copy as Markdown"), detail: "Shift+C", glyph: "document", value: { kind: "markdown" } })
        // The page the browser has gone on to, as well, named by its site
        // so where it goes is plain; W stays on the article.
        const page = reader.browsing && reader.webPage ? reader.webPage.current.toString() : ""
        // The same page, give or take a trailing slash or a place in it,
        // is the article's.
        const bare = (url) => String(url ?? "").replace(/#.*$/, "").replace(/\/+$/, "").toLowerCase()
        if (/^https?:\/\//i.test(page) && bare(page) !== bare(backend.article.url)) {
            const host = page.replace(/^https?:\/\/(www\.)?/i, "").replace(/[\/?#].*$/, "")
            const title = reader.webPage.title
            for (const service of backend.services) {
                if (service.connected)
                    items.push({ title: qsTr("Current page"), detail: service.name + " · " + host,
                                 glyph: service.id === "reader" ? "readwise" : "raindrop",
                                 value: { kind: "save", id: service.id, collection: -2, title: "", page: page, pageTitle: title } })
            }
            items.push({ title: qsTr("Current page"), detail: qsTr("Copy as Markdown") + " · " + host, glyph: "document",
                         value: { kind: "markdown", page: page, pageTitle: title } })
        }
        return items
    }

    // Categories and services count their requests apart.
    function categoryAnswered(kind, request, error) {
        if (!nameDialog.visible || kind !== nameDialog.kind || request !== nameDialog.request)
            return
        nameDialog.busy = false
        if (error !== "")
            nameDialog.error = error
        else
            nameDialog.close()
    }

    function markSourceRead(kind, id) {
        backend.markSourceRead(kind, id)
    }

    // A menu at the pointer, or from the keyboard below the row it is for.
    function popupAt(menu, at) {
        if (at)
            menu.popup(at, win.rightToLeft ? at.width - menu.implicitWidth : Math.round(win.ui), at.height)
        else
            menu.popup()
    }

    function askUnsubscribe(feedId, title) {
        confirm.ask(qsTr("Unsubscribe?"),
                    qsTr("%1 and its articles will be removed from your server.").arg(title),
                    qsTr("Unsubscribe"), () => backend.unsubscribe(feedId))
    }

    // The menu opens upward from the ⋯ at the foot of the sources. With the
    // sources hidden it opens from the window's corner instead.
    function openOptions() {
        if (sources.visible)
            optionsMenu.popup(sources.optionsButton,
                              win.rightToLeft ? 0 : sources.optionsButton.width - optionsMenu.implicitWidth,
                              -optionsMenu.implicitHeight - 4)
        else
            optionsMenu.popup(win.rightToLeft ? win.width - optionsMenu.implicitWidth - Math.round(win.ui) : Math.round(win.ui),
                              win.height - optionsMenu.implicitHeight - Math.round(win.ui))
    }

    function changeServer() {
        win.changingServer = true
    }

    Shortcut { sequence: "?"; enabled: !win.typing || help.visible; onActivated: help.visible ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: win.close() }
    Shortcut { sequence: "J"; enabled: !win.typing; onActivated: win.step(1) }
    Shortcut { sequence: "K"; enabled: !win.typing; onActivated: win.step(-1) }
    // The sources, from any pane: Shift steps through them, G goes to one.
    Shortcut { sequence: "Shift+J"; enabled: !win.typing; onActivated: sources.step(1) }
    Shortcut { sequence: "Shift+K"; enabled: !win.typing; onActivated: sources.step(-1) }
    Shortcut { sequences: ["G, I", "G, U"]; enabled: !win.typing; onActivated: backend.selectSource(0) }
    Shortcut { sequence: "G, S"; enabled: !win.typing; onActivated: backend.selectSource(1) }
    Shortcut { sequence: "G, T"; enabled: !win.typing; onActivated: backend.selectSource(2) }
    // Ctrl+P too, where a command palette usually is.
    Shortcut { sequences: ["G, G", "Ctrl+P"]; enabled: !win.typing; onActivated: win.jumpToSource() }
    Shortcut { sequence: "G, L"; enabled: !win.typing && reader.hasArticle; onActivated: win.pickLink() }
    // Words in the article, or the page shown.
    Shortcut {
        sequence: "Ctrl+F"
        enabled: !win.typing && (reader.hasArticle || reader.browsing)
        onActivated: {
            if (!win.paneShown(2))
                win.focusPane = 2
            reader.openFind()
        }
    }
    // The figure, in the reader, shown first when it was hidden.
    Shortcut {
        sequence: "I"
        enabled: !win.typing && reader.hasArticle && !reader.browsing
        onActivated: {
            if (!win.paneShown(2))
                win.focusPane = 2
            reader.openFigure()
        }
    }
    // The reading size, kept between sessions: larger, smaller, as the desktop's.
    Shortcut { sequences: ["Ctrl++", "Ctrl+="]; enabled: !win.typing; onActivated: backend.readingScale += 0.1 }
    Shortcut { sequence: "Ctrl+-"; enabled: !win.typing; onActivated: backend.readingScale -= 0.1 }
    Shortcut { sequence: "Ctrl+0"; enabled: !win.typing; onActivated: backend.readingScale = 1 }
    Shortcut { sequence: "Down"; enabled: win.paging; onActivated: win.step(1) }
    Shortcut { sequence: "Up"; enabled: win.paging; onActivated: win.step(-1) }
    // H and L move toward the left and right of the screen, so they follow
    // the mirrored panes in a right-to-left language.
    Shortcut { sequence: "H"; enabled: !win.typing; onActivated: win.moveFocus(win.rightToLeft ? 1 : -1) }
    Shortcut { sequence: "L"; enabled: !win.typing; onActivated: win.moveFocus(win.rightToLeft ? -1 : 1) }
    Shortcut { sequence: "Left"; enabled: win.paging; onActivated: if (!win.fold(!win.rightToLeft)) win.moveFocus(win.rightToLeft ? 1 : -1) }
    Shortcut { sequence: "Right"; enabled: win.paging; onActivated: if (!win.fold(win.rightToLeft)) win.moveFocus(win.rightToLeft ? -1 : 1) }
    Shortcut { sequences: ["Return", "Enter"]; enabled: win.paging; onActivated: win.open() }
    Shortcut {
        sequence: "Space"
        enabled: win.paging
        onActivated: {
            if (win.paneShown(2)) {
                if (!reader.pageDown() && !backend.nextUnread())
                    win.reachedTheEnd()
                return
            }
            // A narrow window shows the reader for what Space reads, once
            // there is something in it.
            if (!reader.hasArticle && !backend.nextUnread()) {
                win.reachedTheEnd()
                return
            }
            if (backend.entryIndex >= 0)
                win.focusPane = 2
        }
    }
    Shortcut { sequence: "Shift+Space"; enabled: win.paging; onActivated: reader.pageUp() }
    Shortcut { sequence: "M"; enabled: !win.typing; onActivated: backend.toggleRead() }
    Shortcut { sequence: "S"; enabled: !win.typing; onActivated: backend.toggleStar() }
    Shortcut {
        sequence: "V"
        enabled: !win.typing
        onActivated: {
            // A narrow window shows the reader for the page, when there is one.
            if (!reader.browsing && !reader.hasArticle)
                return
            if (!win.paneShown(2))
                win.focusPane = 2
            reader.toggleOriginal()
        }
    }
    Shortcut { sequence: "Shift+V"; enabled: !win.typing; onActivated: reader.openInBrowser() }
    // The menu key opens the selected source's menu, as a right click does.
    Shortcut {
        sequences: ["Menu", "Shift+F10"]
        enabled: !win.typing && win.focusPane < 2
        onActivated: win.focusPane === 0 ? sources.openMenu() : entries.openMenu()
    }
    // The page shown, when there is one; the article's link otherwise.
    Shortcut {
        sequence: "C"
        enabled: !win.typing
        onActivated: backend.copyLink(reader.browsing && reader.webPage ? reader.webPage.current.toString() : "")
    }
    // Back and forward through the pages opened in the reader; back from
    // the first goes to the article.
    // Outside a page, back and forward through the articles read.
    Shortcut {
        sequence: "Alt+Left"
        enabled: !win.typing && (reader.browsing ? reader.webPage !== null : reader.hasArticle)
        onActivated: {
            // A place gone to in the article comes back first.
            if (!reader.browsing) {
                if (!reader.backInArticle())
                    backend.retrace(-1)
            }
            else if (reader.webPage.canGoBack)
                reader.webPage.goBack()
            else
                reader.page = ""
        }
    }
    Shortcut {
        sequence: "Alt+Right"
        enabled: !win.typing && (reader.browsing ? reader.webPage !== null : reader.hasArticle)
        onActivated: reader.browsing ? reader.webPage.goForward() : backend.retrace(1)
    }
    Shortcut { sequence: "Shift+C"; enabled: !win.typing && reader.hasArticle; onActivated: win.copyMarkdown() }
    Shortcut { sequence: "G, F"; enabled: !win.typing && reader.hasArticle; onActivated: win.showArticleFeed() }
    // The article's TL;DR, shown or hidden; asked for only the first time.
    // A page shown over the article goes, as for F: the TL;DR is the article's.
    Shortcut { sequence: "T"; autoRepeat: false; enabled: !win.typing && reader.hasArticle; onActivated: { reader.page = ""; backend.toggleSummary() } }
    // The reader's own keys for these, set on the Integrations sheet.
    // Held down, a key saves once.
    Shortcut { objectName: "saveShortcut"; sequence: backend.saveShortcut; autoRepeat: false; enabled: !win.typing && backend.canSave && reader.hasArticle; onActivated: win.save() }
    Shortcut { objectName: "pickShortcut"; sequence: backend.pickShortcut; autoRepeat: false; enabled: !win.typing && reader.hasArticle; onActivated: win.pickSave() }
    Shortcut { sequence: "F"; enabled: !win.typing; onActivated: { reader.page = ""; backend.fetchFullContent() } }
    Shortcut { sequence: "R"; enabled: !win.typing; onActivated: backend.refresh() }
    Shortcut { sequence: "A"; enabled: !win.typing; onActivated: win.markAllRead() }
    Shortcut { sequence: "Shift+A"; enabled: !win.typing && reader.hasArticle; onActivated: backend.markOlderRead() }
    Shortcut { sequence: "Z"; enabled: !win.typing && backend.undoable; onActivated: { toast.shown = false; backend.undoMarkRead() } }
    // Where the search began, to go back to when it is let go.
    property var beforeSearch: null
    Shortcut {
        sequence: "/"
        enabled: !win.typing
        onActivated: {
            // A search already shown keeps the place it was begun from.
            if (!entries.searching && backend.searchText === "")
                win.beforeSearch = { pane: win.focusPane, panes: win.panes, article: backend.article.id ?? 0 }
            win.panes = Math.max(win.panes, 2)
            win.focusPane = 1
            entries.openSearch()
        }
    }
    Shortcut { sequence: "N"; enabled: !win.typing; onActivated: win.subscribe() }
    Shortcut { sequence: "O"; enabled: !win.typing; onActivated: win.openOptions() }
    Shortcut { sequence: "D"; enabled: !win.typing; onActivated: theme.toggleAppearance() }
    Shortcut { sequence: "U"; enabled: !win.typing && backend.listFiltersRead && backend.sources.feeds > 0; onActivated: backend.showAll = !backend.showAll }
    Shortcut {
        sequence: "Delete"
        enabled: !win.typing && win.focusPane === 0 && backend.listIsFeed && !backend.listPending
        onActivated: win.askUnsubscribe(backend.listFeedId, backend.listTitle)
    }
    // Esc closes a page, even one that has the keyboard. One pane at a
    // time, it then goes back a pane: the article to its list, keeping a
    // search, and the list, once out of a search, to the sources.
    Shortcut {
        sequence: "Escape"
        enabled: !win.typing && (reader.browsing || backend.searchText !== "" || (win.shown === 1 && win.focusPane > 0))
        onActivated: {
            if (reader.browsing)
                reader.page = ""
            else if (win.shown === 1 && win.focusPane === 2)
                win.moveFocus(-1)
            else if (backend.searchText !== "")
                entries.closeSearch()
            else
                win.moveFocus(-1)
        }
    }
    // A page that goes, however it goes, gives the keyboard back.
    Connections {
        target: reader
        function onBrowsingChanged() {
            if (!reader.browsing && reader.webFocused)
                win.contentItem.forceActiveFocus()
        }
    }
    // Two fingers swiped sideways anywhere but over a page close a pane or
    // open one, one per swipe: toward the reader closes the panes before
    // it, sources first; away from it opens them again.
    Binding { target: paneSwipe; property: "area"; value: win.contentItem }
    Binding { target: paneSwipe; property: "exclude"; value: reader.sheetArea }
    Binding { target: paneSwipe; property: "enabled"; value: !win.typing }
    Binding { target: paneSwipe; property: "direction"; value: 0 }
    Connections {
        target: paneSwipe
        property real travel: 0
        property bool done: false
        function onMoved(distance) {
            if (done)
                return
            travel += distance
            if (Math.abs(travel) < 30)
                return
            // Toward the reader is left, or right in a right-to-left language.
            const closing = (travel < 0) !== win.rightToLeft
            // Too narrow for more panes, the swipe steps from one to the
            // next: on toward the reader, or back to the lists.
            // Otherwise it counts the panes in view, from the first shown to
            // the reader: room for two, opening the third brings the
            // sources in beside the articles, and closing goes back.
            if (win.shown === 1) {
                win.moveFocus(closing ? 1 : -1)
            } else {
                const open = 3 - win.firstPane
                win.choosePanes(closing ? Math.max(1, open - 1) : Math.min(3, open + 1))
                if (!closing && win.firstPane > 3 - win.panes)
                    win.focusPane = 3 - win.panes
            }
            done = true
        }
        function onReleased() {
            travel = 0
            done = false
        }
        function onCancelled() {
            travel = 0
            done = false
        }
    }
    Shortcut { sequence: "1"; enabled: !win.typing; onActivated: win.choosePanes(1) }
    Shortcut { sequence: "2"; enabled: !win.typing; onActivated: win.choosePanes(2) }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: win.choosePanes(3) }

    Connections {
        target: backend
        function onNotice(text, error) { toast.show(text, error) }
        function onUndoOffered(text) { toast.show(text, false, qsTr("Undo") + "  Z", () => backend.undoMarkRead(), 8000, "undo") }
        function onUndoableChanged() { if (!backend.undoable) toast.dropAction("undo") }
        function onCategoryCreated(request, id, error) { win.categoryAnswered("category", request, error) }
        function onCategoryRenamed(request, error) { win.categoryAnswered("category", request, error) }
        function onServiceConnectFinished(request, error) { win.categoryAnswered("service", request, error) }
        function onServiceNeedsReconnect(id, text) { toast.show(text, true, qsTr("Reconnect"), () => win.connectService(id), 10000, "reconnect") }
        // A subscription the dialog no longer waits on still reports failure.
        function onSubscribeFinished(request, error, added) {
            if (error !== "" && (!subscribeDialog.visible || request !== subscribeDialog.request))
                toast.show(error, true)
        }
        function onConfiguredChanged() { win.changingServer = false }
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            id: panesRow
            anchors.fill: parent
            spacing: 0
            visible: !win.setupShown
            // One pane at a time, the next slides in from the side it lies
            // on, and the one before from the other.
            transform: Translate { id: paneShift }
            property int lastFirst: win.firstPane
            Connections {
                target: win
                function onFirstPaneChanged() {
                    const forward = win.firstPane > panesRow.lastFirst
                    panesRow.lastFirst = win.firstPane
                    if (win.fits !== 1)
                        return
                    const side = (forward ? 1 : -1) * (win.rightToLeft ? -1 : 1)
                    paneSlide.from = side * Math.round(win.ui * 2)
                    paneSlide.restart()
                    paneFade.restart()
                }
            }
            NumberAnimation { id: paneSlide; target: paneShift; property: "x"; to: 0; duration: theme.ms(170); easing.type: Easing.OutCubic }
            NumberAnimation { id: paneFade; target: panesRow; property: "opacity"; from: 0.9; to: 1; duration: theme.ms(170); easing.type: Easing.OutQuad }

            SourcesPane {
                id: sources
                objectName: "sources"
                Layout.fillHeight: true
                Layout.preferredWidth: win.paneShown(0) ? win.sourcesWidth : 0
                Layout.fillWidth: win.paneShown(0) && !win.paneShown(1)
                visible: Layout.preferredWidth > 0
                focused: win.focusPane === 0
                onPicked: win.focusPane = 0
                // One pane at a time, a source clicked shows its articles.
                onChosen: if (win.shown === 1) win.focusPane = 1
                onFeedMenuRequested: (feedId, title, categoryId, fullText, at) => feedMenu.show(feedId, title, categoryId, fullText, at)
                onCategoryMenuRequested: (categoryId, title, empty, at) => categoryMenu.show(categoryId, title, empty, at)
                onListMenuRequested: (kind, title, at) => listMenu.show(kind, at)
                onNewCategoryRequested: win.newCategory()
                onOptionsRequested: win.openOptions()
                // Wide enough for more than one pane, they open and close in
                // place, to and from the reading column alone; narrower, one
                // slides in after another.
                Behavior on Layout.preferredWidth { enabled: win.fits > 1; NumberAnimation { duration: theme.ms(160); easing.type: Easing.OutCubic } }
            }

            EntriesPane {
                id: entries
                objectName: "entries"
                Layout.fillHeight: true
                Layout.preferredWidth: win.paneShown(1) ? win.entriesWidth : 0
                Layout.fillWidth: win.paneShown(1) && !win.paneShown(2)
                visible: Layout.preferredWidth > 0
                focused: win.focusPane === 1
                // One pane at a time, the list clears as the sources come
                // in, so a source chosen there slides in without the last
                // list's rows, and fills as its own arrive.
                hideRows: win.shown === 1 && (win.focusPane === 0 || backend.listPending)
                onPicked: win.focusPane = 1
                onOpened: {
                    if (!win.paneShown(2))
                        win.focusPane = 2
                    reader.openLinkedNow()
                }
                onSubscribeAsked: subscribeDialog.open()
                onRowMenuRequested: (row, unread, starred, at) => articleMenu.show(row, unread, starred, at)
                // Let go, before or after its results were read, the search
                // gives back the article being read, at its line; done, its
                // results take the keyboard.
                returnArticle: win.beforeSearch?.article ?? 0
                onSearchFinished: (cancelled) => {
                    const back = win.beforeSearch
                    // Submitted, the place stays for when the search is let go.
                    if (cancelled)
                        win.beforeSearch = null
                    if (cancelled && back && back.pane === 2 && backend.article.id === back.article) {
                        win.panes = back.panes
                        win.focusPane = 2
                    } else {
                        win.focusPane = 1
                    }
                    win.contentItem.forceActiveFocus()
                }
                Behavior on Layout.preferredWidth { enabled: win.fits > 1; NumberAnimation { duration: theme.ms(160); easing.type: Easing.OutCubic } }
            }

            ReaderPane {
                id: reader
                objectName: "reader"
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: win.paneShown(2)
                focused: win.focusPane === 2
                canGoBack: !win.paneShown(1)
                onPicked: win.focusPane = 2
                onNoteClosed: win.contentItem.forceActiveFocus()
                onBack: win.moveFocus(-1)
                onFeedAsked: win.showArticleFeed()
                onDownloadAsked: (url) => confirm.ask(qsTr("Download this file?"),
                                                      qsTr("A file from %1 will open in your browser, which saves it.")
                                                          .arg(url.toString().replace(/^[a-z]+:\/\/([^\/?#]+).*$/i, "$1")),
                                                      qsTr("Download"), () => Qt.openUrlExternally(url))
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

    // Rows a little tighter than Material's 48 px, closer to the text, lit
    // under the pointer.
    component PaperMenuItem: MenuItem {
        id: menuItem
        // A setting that is on: a check at the trailing end, where a
        // submenu's arrow goes, so every label keeps its place.
        property bool ticked: false
        // An on-and-off setting, said so to assistive technology.
        property bool toggle: false
        // Its key, faint at the trailing end, so the menu teaches it.
        property string hint
        Accessible.checkable: menuItem.toggle
        Accessible.checked: menuItem.ticked
        // Room for the check or the key, so a long label never runs into it.
        readonly property real trailing: menuItem.toggle || menuItem.subMenu ? Math.round(win.ui * 2.6)
                    : menuItem.hint !== "" ? Math.round(win.ui * 2.2) + keyLabel.implicitWidth : Math.round(win.ui * 1.1)
        // Mirroring moves the label and the check, not the padding.
        rightPadding: win.rightToLeft ? Math.round(win.ui * 1.1) : menuItem.trailing
        leftPadding: win.rightToLeft ? menuItem.trailing : undefined
        // A popup doesn't inherit the window's mirroring: right to left, the
        // label starts at the right and the check and key end at the left.
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true
        implicitHeight: Math.round(win.ui * 2.4)
        leftInset: 5
        rightInset: 5
        background: RowHighlight { id: menuRow; on: menuItem.highlighted; active: menuItem.enabled }
        // A submenu's row ends in the same fine line as the other icons,
        // pointing the way it opens.
        arrow: LineIcon {
            visible: menuItem.subMenu
            x: win.rightToLeft ? Math.round(win.ui * 1.1) : menuItem.width - width - Math.round(win.ui * 1.1)
            y: (menuItem.height - height) / 2
            width: Math.round(win.ui * 1.1)
            height: width
            name: "chevron"
            rotation: win.rightToLeft ? 90 : -90
            color: theme.quiet(0.5, menuRow.shown ? theme.colors.selection : theme.background, 4.5)
        }
        LineIcon {
            visible: menuItem.ticked
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: Math.round(win.ui * 1.1)
            width: Math.round(win.ui * 1.1)
            height: width
            name: "check"
            color: theme.accent
        }
        Label {
            id: keyLabel
            visible: menuItem.hint !== ""
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: Math.round(win.ui * 1.1)
            text: menuItem.hint
            font.pixelSize: Math.round(win.ui * 0.82)
            // Faint, and still readable on the row as it is lit.
            color: theme.quiet(0.5, menuRow.shown ? theme.colors.selection : theme.background, 4.5)
        }
    }

    // The article's text size, in a menu row that stays open: − and + step
    // it, and the size between them goes back to the usual one. Left and
    // Right do the same from the keyboard, as Ctrl − and + do anywhere.
    component TextSizeRow: Item {
        id: sizeRow
        objectName: "textSizeRow"
        // Reached with Up and Down, as the menu's items are.
        activeFocusOnTab: true
        implicitHeight: Math.round(win.ui * 2.4)
        implicitWidth: sizeLabel.implicitWidth + steps.implicitWidth + Math.round(win.ui * 3.4)
        Accessible.role: Accessible.Slider
        Accessible.name: qsTr("Text Size")
        Accessible.description: sizeValue.text
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true
        Keys.onPressed: (event) => {
            const forward = win.rightToLeft ? Qt.Key_Left : Qt.Key_Right
            const back = win.rightToLeft ? Qt.Key_Right : Qt.Key_Left
            if (event.key === forward || event.key === Qt.Key_Plus || event.key === Qt.Key_Equal)
                backend.readingScale += 0.1
            else if (event.key === back || event.key === Qt.Key_Minus)
                backend.readingScale -= 0.1
            else if (event.key === Qt.Key_0)
                backend.readingScale = 1
            else
                return
            event.accepted = true
        }
        RowHighlight {
            anchors.fill: parent
            anchors.leftMargin: 5
            anchors.rightMargin: 5
            on: sizeRow.activeFocus
        }
        Label {
            id: sizeLabel
            anchors.left: parent.left
            // Where the other rows' labels start.
            anchors.leftMargin: Math.round(win.ui * 1.1) + (win.rightToLeft ? 0 : 1)
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Text Size")
        }
        Row {
            id: steps
            anchors.right: parent.right
            anchors.rightMargin: Math.round(win.ui * 0.7)
            anchors.verticalCenter: parent.verticalCenter
            spacing: Math.round(win.ui * 0.15)
            SizeStep { glyph: "minus"; step: -0.1; objectName: "textSmaller"; Accessible.name: qsTr("Smaller") }
            Label {
                id: sizeValue
                anchors.verticalCenter: parent.verticalCenter
                width: Math.round(win.ui * 3)
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("%1%").arg(Math.round(backend.readingScale * 100).toLocaleString(Qt.locale(), "f", 0))
                font.pixelSize: Math.round(win.ui * 0.86)
                font.features: { "tnum": 1 }
                color: theme.quiet(0.55, theme.background, 4.5)
                TapHandler { onTapped: backend.readingScale = 1 }
            }
            SizeStep { glyph: "plus"; step: 0.1; objectName: "textLarger"; Accessible.name: qsTr("Larger") }
        }
    }

    // What is kept to read offline, measured as the menu opens, and a way
    // to let it go: the article open, places and unsent changes stay.
    component StorageRow: Item {
        id: storageRow
        objectName: "storageRow"
        // Reached with Up and Down, as the menu's items are.
        activeFocusOnTab: true
        implicitHeight: Math.round(win.ui * 2.4)
        implicitWidth: storageLabel.implicitWidth + storageValue.implicitWidth + clearButton.implicitWidth + Math.round(win.ui * 4.2)
        Accessible.role: Accessible.StaticText
        Accessible.name: storageLabel.text + ", " + storageValue.text
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true
        readonly property bool clearable: backend.storage.clearable
        // From the keyboard, the row is the button: Return or Space clears.
        Keys.onPressed: (event) => {
            if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter && event.key !== Qt.Key_Space)
                return
            event.accepted = true
            if (storageRow.clearable)
                backend.clearStorage()
        }
        RowHighlight {
            anchors.fill: parent
            anchors.leftMargin: 5
            anchors.rightMargin: 5
            on: storageRow.activeFocus
        }
        Label {
            id: storageLabel
            anchors.left: parent.left
            anchors.leftMargin: Math.round(win.ui * 1.1) + (win.rightToLeft ? 0 : 1)
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Offline")
        }
        Label {
            id: storageValue
            anchors.right: clearButton.left
            anchors.rightMargin: Math.round(win.ui * 0.5)
            anchors.verticalCenter: parent.verticalCenter
            font.pixelSize: Math.round(win.ui * 0.86)
            font.features: { "tnum": 1 }
            color: theme.quiet(0.55, theme.background, 4.5)
            text: !backend.storage.measured ? "…"
                : qsTr("%Ln articles", "", backend.storage.articles) + " · "
                  + Qt.locale().formattedDataSize(backend.storage.bytes, 0, Locale.DataSizeTraditionalFormat)
        }
        Item {
            id: clearButton
            objectName: "clearStorage"
            anchors.right: parent.right
            anchors.rightMargin: Math.round(win.ui * 0.7)
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: clearText.implicitWidth + Math.round(win.ui * 1.2)
            width: implicitWidth
            height: Math.round(win.ui * 1.9)
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Clear Offline Copies")
            Accessible.onPressAction: if (storageRow.clearable) backend.clearStorage()
            Rectangle {
                anchors.fill: parent
                radius: theme.corner
                readonly property color lit: theme.colors.selection
                color: Qt.rgba(lit.r, lit.g, lit.b, storageRow.clearable && clearHover.hovered && !storageRow.activeFocus ? 1 : 0)
                Behavior on color { ColorAnimation { duration: 70 } }
            }
            Label {
                id: clearText
                anchors.centerIn: parent
                text: qsTr("Clear")
                font.pixelSize: Math.round(win.ui * 0.86)
                color: storageRow.clearable ? theme.foreground : theme.quiet(0.3, theme.background, 1.5)
            }
            HoverHandler { id: clearHover; cursorShape: storageRow.clearable ? Qt.PointingHandCursor : Qt.ArrowCursor }
            TapHandler { onTapped: if (storageRow.clearable) backend.clearStorage() }
        }
    }

    component SizeStep: Item {
        id: sizeStep
        property string glyph
        property real step
        readonly property bool possible: step < 0 ? backend.readingScale > 0.85 : backend.readingScale < 1.55
        width: Math.round(win.ui * 1.9)
        height: width
        Accessible.role: Accessible.Button
        Accessible.onPressAction: backend.readingScale += sizeStep.step
        Rectangle {
            anchors.fill: parent
            radius: theme.corner
            readonly property color lit: theme.colors.selection
            color: Qt.rgba(lit.r, lit.g, lit.b, sizeStep.possible && stepHover.hovered ? 1 : 0)
            Behavior on color { ColorAnimation { duration: 70 } }
        }
        LineIcon {
            anchors.centerIn: parent
            width: Math.round(win.ui * 1.05)
            height: width
            name: sizeStep.glyph
            color: sizeStep.possible ? theme.foreground : theme.quiet(0.3, theme.background, 1.5)
        }
        HoverHandler { id: stepHover; cursorShape: sizeStep.possible ? Qt.PointingHandCursor : Qt.ArrowCursor }
        TapHandler { onTapped: backend.readingScale += sizeStep.step }
    }

    // A menu on an opaque surface of its own: Material draws the menu's
    // inside an elevation effect, which the software renderer leaves out.
    // A hairline between groups in every menu.
    component PaperMenuSeparator: MenuSeparator {
        topPadding: Math.round(win.ui * 0.2)
        bottomPadding: Math.round(win.ui * 0.2)
        contentItem: Rectangle { implicitHeight: 1; color: theme.colors.selection }
    }

    component PaperMenu: Menu {
        id: paperMenu
        // As wide as its longest row, which Danish needs more often.
        readonly property real widest: {
            let width = 0
            for (let i = 0; i < paperMenu.count; ++i) {
                const row = paperMenu.itemAt(i)
                if (row)
                    width = Math.max(width, row.implicitWidth)
            }
            return width
        }
        Material.roundedScale: theme.corner
        topPadding: Math.round(win.ui * 0.35)
        bottomPadding: Math.round(win.ui * 0.35)
        // A submenu's own row, lit like the rest.
        delegate: PaperMenuItem {}
        background: Rectangle {
            implicitWidth: Math.max(Math.round(win.ui * 14), Math.ceil(paperMenu.widest))
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.corner
        }
    }

    PaperMenu {
        id: optionsMenu
        objectName: "optionsMenu"
        onAboutToShow: backend.measureStorage()
        PaperMenuItem { text: qsTr("Subscribe…"); hint: "N"; onTriggered: subscribeDialog.open() }
        PaperMenuItem { text: qsTr("New Category…"); onTriggered: win.newCategory() }
        PaperMenuItem { text: qsTr("Import Subscriptions…"); onTriggered: backend.importOpml() }
        PaperMenuItem { text: qsTr("Export Subscriptions…"); onTriggered: backend.exportOpml() }
        PaperMenuSeparator {}
        PaperMenuItem {
            text: theme.light ? qsTr("Switch to Dark") : qsTr("Switch to Light")
            hint: "D"
            onTriggered: theme.toggleAppearance()
        }
        TextSizeRow {}
        // How often the lists come up to date from the server, which fetches
        // the feeds on its own schedule.
        PaperMenu {
            id: syncMenu
            objectName: "syncMenu"
            title: qsTr("Sync")
            Instantiator {
                model: [5, 15, 30, 60, 0]
                delegate: PaperMenuItem {
                    required property int modelData
                    objectName: "sync" + modelData
                    // Numbers in the desktop's digits, as the counts are.
                    text: modelData === 0 ? qsTr("Only at Startup")
                        : modelData === 60 ? qsTr("Every Hour") : qsTr("Every %Ln Minutes", "", modelData)
                    toggle: true
                    ticked: backend.syncMinutes === modelData
                    onTriggered: backend.syncMinutes = modelData
                }
                onObjectAdded: (index, object) => syncMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => syncMenu.removeItem(object)
            }
        }
        StorageRow {}
        PaperMenuItem {
            objectName: "copyMarkdownItem"
            text: qsTr("Copy as Markdown")
            hint: "Shift+C"
            enabled: reader.hasArticle
            onTriggered: win.copyMarkdown()
        }
        PaperMenuItem { text: qsTr("Change Server…"); onTriggered: win.changeServer() }
        PaperMenuItem { objectName: "integrationsItem"; text: qsTr("Integrations…"); onTriggered: integrations.open() }
        // AI assistants may see the article open and open others, through
        // `paper-reader --mcp`; off until chosen.
        PaperMenuItem {
            objectName: "enableMcpItem"
            text: qsTr("Enable MCP")
            toggle: true
            ticked: backend.mcpEnabled
            onTriggered: backend.mcpEnabled = !backend.mcpEnabled
        }
        PaperMenuItem { text: qsTr("Keyboard Shortcuts"); hint: "?"; onTriggered: help.open() }
        // A colophon at the foot: the app's name and version, small and
        // quiet, there to read and not to choose.
        Item {
            objectName: "versionLine"
            enabled: false
            implicitWidth: colophon.implicitWidth + Math.round(win.ui * 2.2)
            implicitHeight: Math.round(win.ui * 2)
            Accessible.role: Accessible.StaticText
            Accessible.name: qsTr("Paper %1").arg(Qt.application.version)
            // Where the rows' labels start: at the right, right to left, but
            // read in its own order, as the name and number are Latin.
            Row {
                id: colophon
                anchors.left: win.rightToLeft ? undefined : parent.left
                anchors.right: win.rightToLeft ? parent.right : undefined
                anchors.leftMargin: Math.round(win.ui * 1.1) + 1
                anchors.rightMargin: Math.round(win.ui * 1.1)
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: Math.round(win.ui * 0.1)
                spacing: Math.round(win.ui * 0.3)
                readonly property color ink: theme.quiet(0.45, theme.background, 4.5)
                Label {
                    text: "Paper"
                    font.pixelSize: Math.round(win.ui * 0.74)
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.3
                    color: colophon.ink
                }
                Label {
                    text: Qt.application.version
                    font.pixelSize: Math.round(win.ui * 0.74)
                    font.letterSpacing: 0.3
                    font.features: { "tnum": 1 }
                    color: colophon.ink
                }
            }
        }
    }

    // A headline's own menu, to act on it without opening it. Its keys are
    // shown when it is the article open, the one they act on.
    PaperMenu {
        id: articleMenu
        objectName: "articleMenu"
        property int row: -1
        property bool unread: false
        property bool starred: false
        property string listKey
        readonly property bool open: articleMenu.row >= 0 && articleMenu.row === backend.entryIndex
        function show(row, unread, starred, at) {
            articleMenu.row = row
            articleMenu.unread = unread
            articleMenu.starred = starred
            articleMenu.listKey = backend.listKey
            win.popupAt(articleMenu, at)
        }
        // Its row is an index: once the rows under it move or another list
        // comes, it would act on another article, so it closes instead.
        // Flags changed meanwhile (a sync) are read again.
        Connections {
            target: articleMenu.visible ? backend.entries : null
            function onModelReset() { articleMenu.close() }
            function onRowsInserted(parent, first) { if (first <= articleMenu.row) articleMenu.close() }
            function onRowsRemoved(parent, first) { if (first <= articleMenu.row) articleMenu.close() }
            function onDataChanged(from, to) {
                if (from.row <= articleMenu.row && articleMenu.row <= to.row) {
                    const flags = backend.entryFlags(articleMenu.row)
                    articleMenu.unread = flags.unread
                    articleMenu.starred = flags.starred
                }
            }
        }
        Connections {
            target: articleMenu.visible ? backend : null
            function onListChanged() { if (backend.listKey !== articleMenu.listKey || backend.listPending) articleMenu.close() }
        }
        PaperMenuItem {
            objectName: "rowReadItem"
            text: articleMenu.unread ? qsTr("Mark as Read") : qsTr("Mark as Unread")
            hint: articleMenu.open ? "M" : ""
            onTriggered: backend.toggleReadAt(articleMenu.row)
        }
        PaperMenuItem {
            objectName: "rowStarItem"
            text: articleMenu.starred ? qsTr("Unstar") : qsTr("Star")
            hint: articleMenu.open ? "S" : ""
            onTriggered: backend.toggleStarAt(articleMenu.row)
        }
        PaperMenuItem {
            text: qsTr("Mark Older as Read")
            hint: articleMenu.open ? "Shift+A" : ""
            onTriggered: backend.markOlderRead(articleMenu.row)
        }
        PaperMenuSeparator {}
        // Only for the article open, which T summarizes.
        PaperMenuItem {
            objectName: "rowSummaryItem"
            visible: articleMenu.open && backend.canSummarize
            height: visible ? implicitHeight : 0
            text: backend.summary.text || backend.summary.loading || backend.summary.error ? qsTr("Hide TL;DR") : qsTr("Show TL;DR")
            hint: "T"
            onTriggered: { reader.page = ""; backend.toggleSummary() }
        }
        PaperMenuItem {
            text: qsTr("Copy Link")
            hint: articleMenu.open ? "C" : ""
            enabled: backend.entryUrl(articleMenu.row) !== ""
            onTriggered: backend.copyLink(backend.entryUrl(articleMenu.row))
        }
        PaperMenuItem {
            text: qsTr("Open in Browser")
            hint: articleMenu.open ? "Shift+V" : ""
            enabled: backend.entryUrl(articleMenu.row) !== ""
            onTriggered: Qt.openUrlExternally(backend.entryUrl(articleMenu.row))
        }
    }

    PaperMenu {
        id: feedMenu
        objectName: "feedMenu"
        property var feedId: 0
        property string feedTitle
        property var categoryId: 0
        property bool fullText: false
        property bool broken: false
        property bool opensLinks: false
        property var options: ({})
        function show(feedId, title, categoryId, fullText, at) {
            feedMenu.feedId = feedId
            feedMenu.feedTitle = title
            feedMenu.categoryId = categoryId
            feedMenu.fullText = fullText
            feedMenu.broken = (backend.feedInfo(feedId).error ?? "") !== ""
            feedMenu.options = backend.listOptions(4, feedId)
            feedMenu.opensLinks = backend.opensLinks(feedId)
            win.popupAt(feedMenu, at)
        }
        // A feed Miniflux can't fetch says so first, and how to mend it.
        PaperMenuItem {
            objectName: "feedProblemItem"
            text: qsTr("Can't Be Fetched…")
            visible: feedMenu.broken
            height: visible ? implicitHeight : 0
            onTriggered: editFeed.edit(feedMenu.feedId)
        }
        PaperMenuItem {
            text: qsTr("Try Again Now")
            visible: feedMenu.broken
            height: visible ? implicitHeight : 0
            onTriggered: backend.refreshFeed(feedMenu.feedId)
        }
        PaperMenuSeparator {
            visible: feedMenu.broken
            height: visible ? implicitHeight : 0
        }
        PaperMenuItem {
            text: qsTr("Mark All as Read")
            hint: backend.listIsFeed && backend.sources.rowAt(backend.sourceIndex).sourceId === feedMenu.feedId ? "A" : ""
            onTriggered: win.markSourceRead(4, feedMenu.feedId)
        }
        PaperMenuItem {
            text: qsTr("Oldest First")
            toggle: true
            ticked: feedMenu.options.oldestFirst ?? false
            onTriggered: backend.setListOption(4, feedMenu.feedId, "oldestFirst", !ticked)
        }
        // Into any other category; dragging the feed there does the same.
        PaperMenu {
            id: moveMenu
            title: qsTr("Move to")
            enabled: backend.categories.length > 1
            Instantiator {
                model: backend.categories.filter((c) => c.id !== feedMenu.categoryId)
                delegate: PaperMenuItem {
                    required property var modelData
                    text: modelData.title
                    onTriggered: backend.moveFeed(feedMenu.feedId, modelData.id)
                }
                onObjectAdded: (index, object) => moveMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => moveMenu.removeItem(object)
            }
        }
        // For a feed that sends only a summary: each article from its site.
        PaperMenuItem {
            objectName: "fullTextItem"
            text: qsTr("Always Full Text")
            toggle: true
            ticked: feedMenu.fullText
            onTriggered: backend.setFullText(feedMenu.feedId, !feedMenu.fullText)
        }
        // For a link blog: a post that points elsewhere opens that page.
        PaperMenuItem {
            objectName: "openLinksItem"
            text: qsTr("Open Links")
            toggle: true
            ticked: feedMenu.opensLinks
            onTriggered: backend.setOpensLinks(feedMenu.feedId, !feedMenu.opensLinks)
        }
        // Only the articles in the feed's latest response; older ones keep
        // their text, and F fetches any of them.
        PaperMenuItem {
            text: qsTr("Fetch Recent Articles in Full")
            visible: feedMenu.fullText
            height: visible ? implicitHeight : 0
            onTriggered: backend.refetchFullText(feedMenu.feedId)
        }
        PaperMenuSeparator {}
        PaperMenuItem { objectName: "editFeedItem"; text: qsTr("Edit Feed…"); onTriggered: editFeed.edit(feedMenu.feedId) }
        PaperMenuItem { text: qsTr("Unsubscribe…"); onTriggered: win.askUnsubscribe(feedMenu.feedId, feedMenu.feedTitle) }
    }

    PaperMenu {
        id: categoryMenu
        objectName: "categoryMenu"
        property var categoryId: 0
        property string categoryTitle
        property bool empty: false
        property var options: ({})
        function show(categoryId, title, empty, at) {
            categoryMenu.categoryId = categoryId
            categoryMenu.categoryTitle = title
            categoryMenu.empty = empty
            categoryMenu.options = backend.listOptions(3, categoryId)
            win.popupAt(categoryMenu, at)
        }
        PaperMenuItem {
            text: qsTr("Mark All as Read")
            hint: backend.sources.rowAt(backend.sourceIndex).kind === 3 && backend.sources.rowAt(backend.sourceIndex).sourceId === categoryMenu.categoryId ? "A" : ""
            enabled: !categoryMenu.empty
            onTriggered: win.markSourceRead(3, categoryMenu.categoryId)
        }
        PaperMenuItem {
            text: qsTr("Oldest First")
            toggle: true
            ticked: categoryMenu.options.oldestFirst ?? false
            onTriggered: backend.setListOption(3, categoryMenu.categoryId, "oldestFirst", !ticked)
        }
        // Uncategorized is the server's own: feeds go there given no other.
        PaperMenuItem {
            text: qsTr("Rename…")
            visible: categoryMenu.categoryId !== backend.uncategorizedId
            height: visible ? implicitHeight : 0
            onTriggered: win.renameCategory(categoryMenu.categoryId, categoryMenu.categoryTitle)
        }
        // Miniflux deletes a category's feeds with it, so only an empty one goes.
        PaperMenuItem {
            text: categoryMenu.empty ? qsTr("Delete Category") : qsTr("Delete (empty it first)")
            visible: categoryMenu.categoryId !== backend.uncategorizedId
            height: visible ? implicitHeight : 0
            enabled: categoryMenu.empty
            onTriggered: backend.deleteCategory(categoryMenu.categoryId)
        }
    }

    // Inbox, Starred and Today: how each lists its articles.
    PaperMenu {
        id: listMenu
        objectName: "listMenu"
        property int kind: 0
        property var options: ({})
        function show(kind, at) {
            listMenu.kind = kind
            listMenu.options = backend.listOptions(kind, 0)
            win.popupAt(listMenu, at)
        }
        PaperMenuItem {
            objectName: "listMarkAll"
            text: qsTr("Mark All as Read")
            hint: backend.sources.rowAt(backend.sourceIndex).kind === listMenu.kind ? "A" : ""
            onTriggered: win.markSourceRead(listMenu.kind, 0)
        }
        PaperMenuItem {
            text: qsTr("Oldest First")
            toggle: true
            ticked: listMenu.options.oldestFirst ?? false
            onTriggered: backend.setListOption(listMenu.kind, 0, "oldestFirst", !ticked)
        }
    }

    SubscribeDialog { id: subscribeDialog; objectName: "subscribeDialog" }
    ConfirmDialog { id: confirm; objectName: "confirm" }
    NameDialog {
        id: nameDialog
        objectName: "nameDialog"
        // The request this dialog waits on, and whose it is.
        property int request: -1
        property string kind
        // The sheet it was asked from, to go back to.
        property var returnTo: null
        onAboutToShow: nameDialog.request = -1
        onClosed: {
            // A token check let go is dropped, even if it answers yes later.
            if (nameDialog.kind === "service" && nameDialog.busy)
                backend.cancelServiceConnect()
            nameDialog.request = -1
            nameDialog.kind = ""
            const back = nameDialog.returnTo
            nameDialog.returnTo = null
            if (back)
                back.open()
        }
    }
    HelpOverlay { id: help; objectName: "help" }
    PickerDialog {
        id: picker
        objectName: "picker"
        onPicked: (item, alternate) => win.picked(item, alternate)
    }
    EditFeedDialog { id: editFeed; objectName: "editFeed" }
    IntegrationsDialog {
        id: integrations
        objectName: "integrations"
        isTaken: (text) => win.shortcutTaken(text)
        onConnectRequested: (id) => win.connectService(id)
    }
}
