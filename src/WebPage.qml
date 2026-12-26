import QtQuick
import QtWebEngine

// A web page in the reading pane: the article's original, or a link from it.
// Only web pages open here; a mail link goes to the desktop, and anything
// else goes nowhere. The page has no way into Paper: no channel to it, and
// its own profile, so its cookies and logins stay with it between runs.
Item {
    id: page

    property url url
    // A download, for the desktop's browser once the user says so.
    signal downloadAsked(url url)
    // The keyboard is in the page, so the keys that move around in it are its own.
    readonly property bool focused: view.activeFocus
    readonly property url current: view.url
    readonly property string title: view.title
    // Still coming in, as far as anyone looking can tell. A page that has
    // drawn can stay loading for as long as one of its requests hangs (an
    // advert, an analytics call), so a page at 100%, or one stalled for two
    // seconds, counts as done.
    readonly property bool loading: view.loading && view.loadProgress < 100 && !stall.stalled
    readonly property int progress: view.loadProgress

    // Matches of the last find, and which is shown (Ctrl+F).
    property int found: 0
    property int foundAt: 0
    // Finds words in the page, the next match or the one before; nothing
    // clears the matches.
    function find(text, backward) {
        if (text === "")
            page.found = 0
        view.findText(text, backward ? WebEngineView.FindBackward : 0)
    }

    // Where the page was scrolled when finding began, to go back to.
    property real findFromY: 0
    function rememberScroll() {
        view.runJavaScript("window.scrollY", (y) => page.findFromY = y)
    }
    function restoreScroll() {
        view.runJavaScript("window.scrollTo(0, " + page.findFromY + ")")
    }

    // Alt+Left and Alt+Right, through the pages opened here.
    readonly property bool canGoBack: view.canGoBack
    function goBack() { view.goBack() }
    function goForward() { view.goForward() }

    // Scrolls by part of the page's height (Space, Shift+Space).
    function scroll(fraction) {
        view.runJavaScript("window.scrollBy({ top: window.innerHeight * " + fraction + ", behavior: 'smooth' })")
    }

    Timer {
        id: stall
        property bool stalled: false
        interval: 2000
        onTriggered: stalled = true
    }
    Connections {
        target: view
        function onLoadProgressChanged() {
            stall.stalled = false
            stall.restart()
        }
    }

    WebEngineProfilePrototype {
        id: storage
        storageName: "paper-reader"
    }

    WebEngineView {
        id: view
        objectName: "webView"
        anchors.fill: parent
        profile: storage.instance()
        url: page.url
        // White, as browsers assume: a page that sets no background of its
        // own is written for it. A page made for dark too gets the window's
        // dark, so it doesn't flash white between its own paints. Shown once
        // the page has mostly drawn, so a dark window doesn't flash as it starts.
        property bool darkReady: false
        // A page the reader opens starts its own history; links followed
        // in it add to that.
        property bool fresh: true
        Connections {
            target: page
            function onUrlChanged() { view.fresh = true }
        }
        backgroundColor: view.darkReady && !theme.light ? theme.background : "white"
        // A page stalled on its way shows what it has, rather than nothing.
        opacity: !view.failed && (view.loadProgress >= 60 || !view.loading || stall.stalled) ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: theme.ms(160) } }

        onFindTextFinished: (result) => {
            page.found = result.numberOfMatches
            page.foundAt = result.activeMatch
        }

        property bool failed: false
        onLoadingChanged: (info) => {
            if (info.status === WebEngineView.LoadStartedStatus) {
                view.failed = false
                view.darkReady = false
            } else if (info.status === WebEngineView.LoadFailedStatus && info.errorDomain !== WebEngineView.NoErrorDomain) {
                view.failed = true
            } else if (info.status === WebEngineView.LoadSucceededStatus) {
                if (view.fresh) {
                    view.history.clear()
                    view.fresh = false
                }
                // Pages say so with color-scheme, in CSS or a meta tag, and
                // are dark only when they were asked for dark.
                view.runJavaScript("matchMedia('(prefers-color-scheme: dark)').matches && /dark/.test("
                                   + "(getComputedStyle(document.documentElement).colorScheme || '') + ' '"
                                   + " + ((document.querySelector('meta[name=color-scheme]') || {}).content || ''))",
                                   (dark) => view.darkReady = dark === true)
            }
        }

        onNavigationRequested: (request) => {
            const scheme = request.url.toString().split(":")[0].toLowerCase()
            if (scheme === "http" || scheme === "https" || request.url.toString() === "about:blank")
                return
            request.reject()
            // Only a mail link the reader clicked goes to the mail app.
            if (scheme === "mailto" && request.isMainFrame
                    && request.navigationType === WebEngineNavigationRequest.LinkClickedNavigation)
                Qt.openUrlExternally(request.url)
        }
        // A link clicked to open in a new window opens here instead; a
        // window a page opens by itself, a pop-up, opens nowhere.
        // As an ordinary click: it joins this page's history, so Alt+Left
        // comes back.
        onNewWindowRequested: (request) => {
            const scheme = request.requestedUrl.toString().split(":")[0].toLowerCase()
            if (request.userInitiated && (scheme === "http" || scheme === "https"))
                view.runJavaScript("location.href = " + JSON.stringify(request.requestedUrl.toString()))
        }
    }

    // A page that couldn't load says so, quietly, where it would have been.
    Column {
        objectName: "pageFailed"
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, Math.round(theme.textSize * 26))
        visible: view.failed
        spacing: Math.round(theme.textSize * 0.5)
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: qsTr("This page couldn't be loaded.")
            color: theme.foreground
            font.pixelSize: Math.round(theme.textSize * 1.17)
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: qsTr("Shift+V opens it in your browser; Esc goes back to the article.")
            color: theme.quiet(0.55, theme.background)
            font.pixelSize: Math.round(theme.textSize * 0.95)
        }
    }

    // A download goes to the desktop's browser, which knows where to keep
    // it, once the user has said so.
    Connections {
        target: view.profile
        function onDownloadRequested(download) {
            download.cancel()
            // Only a file another browser can fetch: one on the web, with
            // a host, not one the page made for itself (blob:, data:).
            if (/^https?:\/\/[^\/?#]+/i.test(download.url.toString()))
                page.downloadAsked(download.url)
        }
    }
}
