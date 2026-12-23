import QtQuick
import QtWebEngine

// A web page in the reading pane: the article's original, or a link from it.
// Only web pages open here; a mail link goes to the desktop, and anything
// else goes nowhere. The page has no way into Paper: no channel to it, and
// its own profile, so its cookies and logins stay with it between runs.
Item {
    id: page

    property url url
    // The keyboard is in the page, so the keys that move around in it are its own.
    readonly property bool focused: view.activeFocus
    readonly property url current: view.url
    readonly property bool loading: view.loading
    readonly property int progress: view.loadProgress

    // Scrolls by part of the page's height (Space, Shift+Space).
    function scroll(fraction) {
        view.runJavaScript("window.scrollBy({ top: window.innerHeight * " + fraction + ", behavior: 'smooth' })")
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
        // A link meant for a new window opens here instead.
        onNewWindowRequested: (request) => view.url = request.requestedUrl
    }

    // A download goes to the desktop's browser, which knows where to keep it.
    Connections {
        target: view.profile
        function onDownloadRequested(download) {
            download.cancel()
            Qt.openUrlExternally(download.url)
        }
    }
}
