import QtQuick
import QtQuick.Controls
import QtWebEngine

// A web page in the reading pane: the article's original, or a link from it.
// Only web pages open here; a mail link goes to the desktop, and anything
// else goes nowhere. The page has no way into Paper: no channel to it, and
// its own profile, so its cookies and logins stay with it between runs.
Item {
    id: page

    property url url
    readonly property int ui: Math.round(theme.textSize * 1.17)
    // The keyboard is in the page, so Paper's single keys stand aside.
    readonly property bool focused: view.activeFocus
    readonly property url current: view.url

    // Scrolls by part of the page's height (Space, Shift+Space).
    function scroll(fraction) {
        view.runJavaScript("window.scrollBy({ top: window.innerHeight * " + fraction + ", behavior: 'smooth' })")
    }

    WebEngineProfilePrototype {
        id: storage
        storageName: "paper-reader"
    }

    // The site's name, and how far the page has come, above it.
    Item {
        id: strip
        anchors.left: parent.left
        anchors.right: parent.right
        height: Math.round(page.ui * 2.6)

        Label {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            horizontalAlignment: Text.AlignLeft
            textFormat: Text.PlainText
            elide: Text.ElideRight
            text: view.url.toString().replace(/^https?:\/\/(www\.)?/, "").replace(/[/?#].*$/, "")
            font.pixelSize: Math.round(page.ui * 0.86)
            font.weight: Font.DemiBold
            color: theme.quiet(0.55, theme.background)
        }

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.07)
        }
        Rectangle {
            objectName: "pageProgress"
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            height: 2
            width: parent.width * view.loadProgress / 100
            color: theme.accent
            opacity: view.loading ? 1 : 0
            Behavior on width { NumberAnimation { duration: 120 } }
            Behavior on opacity { NumberAnimation { duration: 200 } }
        }
    }

    WebEngineView {
        id: view
        objectName: "webView"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: strip.bottom
        anchors.bottom: parent.bottom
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
            if (scheme === "http" || scheme === "https")
                return
            request.reject()
            if (scheme === "mailto")
                Qt.openUrlExternally(request.url)
        }
        // A link meant for a new window opens here instead.
        onNewWindowRequested: (request) => view.url = request.requestedUrl
    }

    // The page is a box like any other in Paper, with the same corners.
    RoundedCorners {
        anchors.fill: view
        radius: theme.corner
        color: theme.background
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
