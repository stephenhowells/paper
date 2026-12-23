import QtQuick
import QtWebEngine

// A web page in the reading pane: the article's original, or a link from it.
// Only web pages open here; a mail link goes to the desktop, and anything
// else goes nowhere. The page has no way into Paper: no channel to it, and
// its own profile, so its cookies and logins stay with it between runs.
Item {
    id: page

    property url url
    // A link meant for a new window, to show here in place of this page;
    // the reader decides, so the page's address has one owner.
    signal opened(url url)
    // A download, for the desktop's browser once the user says so.
    signal downloadAsked(url url)
    // The keyboard is in the page, so the keys that move around in it are its own.
    readonly property bool focused: view.activeFocus
    readonly property url current: view.url
    // Still coming in, as far as anyone looking can tell. A page that has
    // drawn can stay loading for as long as one of its requests hangs (an
    // advert, an analytics call), so a page at 100%, or one stalled for two
    // seconds, counts as done.
    readonly property bool loading: view.loading && view.loadProgress < 100 && !stall.stalled
    readonly property int progress: view.loadProgress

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
        // own is written for it. Shown once the page has mostly drawn, so a
        // dark window doesn't flash white as it starts.
        backgroundColor: "white"
        opacity: view.loadProgress >= 60 || !view.loading ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 160 } }

        onNavigationRequested: (request) => {
            const scheme = request.url.toString().split(":")[0].toLowerCase()
            if (scheme === "http" || scheme === "https" || request.url.toString() === "about:blank")
                return
            request.reject()
            if (scheme === "mailto")
                Qt.openUrlExternally(request.url)
        }
        // A link clicked to open in a new window opens here instead; a
        // window a page opens by itself, a pop-up, opens nowhere.
        onNewWindowRequested: (request) => {
            const scheme = request.requestedUrl.toString().split(":")[0].toLowerCase()
            if (request.userInitiated && (scheme === "http" || scheme === "https"))
                page.opened(request.requestedUrl)
        }
    }

    // A download goes to the desktop's browser, which knows where to keep
    // it, once the user has said so.
    Connections {
        target: view.profile
        function onDownloadRequested(download) {
            download.cancel()
            page.downloadAsked(download.url)
        }
    }
}
