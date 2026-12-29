import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The article, in a single column of reading type about 66 characters wide.
Item {
    id: pane

    property bool focused: false
    signal picked()
    // A footnote closed: the keyboard goes back to reading.
    signal noteClosed()
    // Asked for from the rail when the list is out of view.
    signal back()
    // The feed's name clicked: its articles, in view.
    signal feedAsked()
    // A page asked to download a file.
    signal downloadAsked(url url)
    property bool canGoBack: false
    // A web page shown in place of the article: its original, or a link
    // from it. Empty while the article shows.
    property string page: ""
    readonly property bool browsing: pane.page !== ""
    // The page on the sheet, kept while it slides away.
    property string shownPage: ""
    onPageChanged: if (pane.page !== "") pane.shownPage = pane.page
    // Qt WebEngine starts with the first page and then stays, blank while
    // no page shows, so its saved logins are never opened twice.
    property bool webStarted: false
    // A page that comes or goes takes the finding with it.
    onBrowsingChanged: {
        if (pane.browsing)
            pane.webStarted = true
        finder.close(false)
    }
    // The keyboard is in the page.
    readonly property bool webFocused: pane.webPage ? pane.webPage.focused : false
    // The loader's page, loosely typed: naming its type would load Qt
    // WebEngine with the window rather than with the first page.
    readonly property var webPage: web.item
    // The page's sheet, which a sideways swipe over it moves.
    readonly property Item sheetArea: sheetFrame
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft

    readonly property int ui: Math.round(theme.textSize * 1.17)
    // The reading size: the desktop's, scaled by Ctrl +, - and 0.
    readonly property int body: Math.round(theme.textSize * 1.5 * backend.readingScale)
    readonly property color fg: theme.foreground
    readonly property color muted: theme.quiet(0.55, theme.background)
    // The rail's buttons are controls: 3:1 is enough, and they stay quieter.
    readonly property color idle: theme.quiet(0.45, theme.background, 3)
    // Literata, made for long reading on screens, ships with Paper so the
    // column reads the same on every machine. Its italic is a face of its
    // own, so quotes and emphasis are never a slanted roman.
    readonly property string readingFamily: roman.status === FontLoader.Ready ? roman.font.family : "Serif"
    FontLoader { id: roman; source: "qrc:/fonts/Literata.ttf" }
    FontLoader { source: "qrc:/fonts/Literata-Italic.ttf" }
    readonly property var article: backend.article
    readonly property bool hasArticle: backend.entryIndex >= 0
    // What is selected in the article, for Copy as Markdown.
    readonly property string selectedText: bodyText.selectedText
    // Room at the column's leading side for the action rail.
    readonly property int railSpace: Math.round(ui * 4.4)
    // The narrowest the reader may be beside other panes: about 55
    // characters, never fewer, with the rail's room on both sides.
    // Measured at the desktop's size, so a larger reading size never hides
    // a pane.
    readonly property int floorWidth: Math.round(baseMetrics.advanceWidth("abcdefghijklmnopqrstuvwxyz") * 2.07) + railSpace * 2
    // A figure shown across the pane (I, or a click on it).
    readonly property bool figureShown: figureView.index >= 0
    readonly property bool noteShown: notePopup.visible
    // A place in the article to go to (a heading from G L, a link within
    // it): brought near the top of the view, the line left kept so
    // Alt+Left can come back to it.
    property real returnY: -1
    function goToPosition(position) {
        if (position < 0)
            return
        pane.returnY = flick.contentY
        pane.scrollToPosition(position)
    }
    // Back to where the view was before going to a place in the article,
    // once.
    function backInArticle() {
        if (pane.returnY < 0)
            return false
        scroll.to = Math.min(pane.returnY, Math.max(0, flick.contentHeight - flick.height))
        pane.returnY = -1
        scroll.restart()
        return true
    }
    function scrollToPosition(position) {
        const line = bodyText.positionToRectangle(position)
        const end = Math.max(0, flick.contentHeight - flick.height)
        scroll.to = Math.max(0, Math.min(end, pane.bodyTop() + line.y - Math.round(pane.ui * 1.5)))
        scroll.restart()
    }
    function headings() {
        return backend.headings(bodyText)
    }

    // A note picked from G L: shown below the top of the view.
    function showNote(key) {
        notePopup.show(backend.footnote(key), Qt.point(pane.width / 2, Math.round(pane.ui * 3)))
    }

    // The place in the article: the text position on the line at the top
    // of the view, how far below the view's top that line sits, and the
    // words from there, which find it again once the text itself changes
    // (F, a picture arriving). Each article's is kept by the backend, across
    // restarts.
    property var placeId
    property int placePos: -1
    property real placeOffset: 0
    property string placeWords: ""
    property bool placing: false

    // An action in the rail: an icon that names itself and its key on hover,
    // in a tip beside it rather than over the article.
    component RailButton: ToolButton {
        id: button
        property string glyph
        property bool on: false
        property string tip
        // Shown at rest, faintly: the way back, and what is on.
        property bool resting: button.on
        implicitWidth: Math.round(pane.ui * 2.6)
        implicitHeight: implicitWidth
        focusPolicy: Qt.TabFocus
        Material.roundedScale: theme.corner
        opacity: rail.revealed ? 1 : button.resting ? 0.6 : 0
        Behavior on opacity { NumberAnimation { duration: theme.ms(140); easing.type: Easing.OutQuad } }
        Accessible.name: button.tip
        Accessible.checkable: button.on || button.glyph !== "back"
        Accessible.checked: button.on
        ToolTip {
            visible: button.hovered || button.visualFocus
            delay: button.visualFocus ? 0 : 400
            x: button.mirrored ? -width - 6 : button.width + 6
            y: Math.round((button.height - height) / 2)
            padding: Math.round(pane.ui * 0.35)
            leftPadding: Math.round(pane.ui * 0.7)
            rightPadding: Math.round(pane.ui * 0.7)
            contentItem: Text {
                text: button.tip
                color: pane.fg
                font.pixelSize: Math.round(pane.ui * 0.82)
            }
            background: Rectangle {
                color: theme.background
                border.color: theme.colors.selection
                radius: theme.corner
            }
        }
        contentItem: Item {
            LineIcon {
                anchors.centerIn: parent
                width: Math.round(pane.ui * 1.3)
                height: width
                name: button.glyph
                filled: button.on
                color: button.on ? theme.accent : button.hovered ? pane.fg : pane.idle
            }
        }
    }

    // Shows the article's original here (V); again, back to the article.
    function toggleOriginal() {
        if (pane.browsing)
            pane.page = ""
        else if (pane.hasArticle)
            pane.page = backend.originalUrl()
    }

    // The page shown, or the article's own, in the desktop's browser.
    function openInBrowser() {
        if (pane.browsing && pane.webPage)
            Qt.openUrlExternally(pane.webPage.current)
        else
            backend.openOriginal()
    }

    // Pages down; false when already at the end, so Space can move on.
    function pageDown() {
        if (pane.browsing && pane.webPage) {
            pane.webPage.scroll(0.88)
            return true
        }
        if (!pane.hasArticle)
            return false
        const end = Math.max(0, flick.contentHeight - flick.height)
        if (flick.contentY >= end - 2)
            return false
        scroll.to = Math.min(end, flick.contentY + flick.height * 0.88)
        scroll.restart()
        return true
    }

    function pageUp() {
        if (pane.browsing && pane.webPage) {
            pane.webPage.scroll(-0.88)
            return
        }
        scroll.to = Math.max(0, flick.contentY - flick.height * 0.88)
        scroll.restart()
    }

    // How far code sits in from its rounded ground.
    readonly property int codeInset: Math.round(pane.body * 0.9)
    // The interface's face, for tables of figures.
    readonly property string uiFamily: pane.ApplicationWindow.window ? pane.ApplicationWindow.window.font.family : "Sans Serif"

    // Blends the text color toward the background: rich text takes no alpha.
    function shade(amount) {
        return Qt.tint(theme.foreground, Qt.rgba(theme.background.r, theme.background.g, theme.background.b, amount))
    }

    FontMetrics {
        id: metrics
        font.family: pane.readingFamily
        font.pixelSize: pane.body
    }
    FontMetrics {
        id: baseMetrics
        font.family: pane.readingFamily
        font.pixelSize: Math.round(theme.textSize * 1.5)
    }

    function bodyTop() {
        return column.y + bodyText.y
    }

    // Notes the place from where the view is now.
    function notePlace() {
        const y = flick.contentY - pane.bodyTop()
        const end = Math.max(0, flick.contentHeight - flick.height)
        // Above the text, or read to its end: next time starts at the top.
        if (!pane.hasArticle || y <= 0 || flick.contentY >= end - 2) {
            pane.placePos = -1
            pane.placeWords = ""
        } else {
            // A picture is a single tall line that can change height as it
            // loads: the place is the first line of words after it.
            // The line's first word, from whichever side its text starts.
            let pos = Math.min(bodyText.positionAt(1, y + 1), bodyText.positionAt(bodyText.width - 1, y + 1))
            while (pos < bodyText.length && /[\ufffc\s]/.test(bodyText.getText(pos, pos + 1)))
                ++pos
            const line = bodyText.positionToRectangle(pos)
            pane.placePos = pos
            pane.placeOffset = pane.bodyTop() + line.y - flick.contentY
            pane.placeWords = bodyText.getText(pos, pos + 60)
        }
        if (pane.placeId !== undefined)
            backend.setPlace(pane.placeId, pane.placePos >= 0
                ? { words: pane.placeWords, pos: pane.placePos, offset: pane.placeOffset } : {})
    }

    // Where the words are now: near where they were, or anywhere.
    function findPlace(words, near) {
        if (words === "")
            return -1
        const text = bodyText.getText(0, bodyText.length)
        for (const probe of [words, words.slice(0, 24)]) {
            let at = text.indexOf(probe, Math.max(0, near - 400))
            if (at < 0)
                at = text.indexOf(probe)
            if (at >= 0)
                return at
        }
        return -1
    }

    // Puts the place's line back where it was in the view.
    function keepPlace() {
        if (pane.placePos < 0 || pane.placePos > bodyText.length)
            return
        const line = bodyText.positionToRectangle(pane.placePos)
        const end = Math.max(0, flick.contentHeight - flick.height)
        pane.placing = true
        flick.contentY = Math.max(0, Math.min(end, pane.bodyTop() + line.y - pane.placeOffset))
        pane.placing = false
    }

    // The article's text, set whole. Another article saves this one's place
    // and goes to its own; the same one, changed, keeps the place.
    function showText() {
        const id = backend.article.id
        if (placeTimer.running) {
            placeTimer.stop()
            pane.notePlace()
        }
        const same = id !== undefined && id === pane.placeId
        if (!same) {
            pane.placeId = id
            const back = id !== undefined ? backend.place(id) : undefined
            pane.placeWords = back?.words ?? ""
            pane.placePos = back?.pos ?? -1
            pane.placeOffset = back?.offset ?? 0
        }
        const words = pane.placeWords
        const near = pane.placePos
        backend.showWhole(bodyText, bodyText.html)
        if (words === "") {
            pane.placePos = -1
            if (!same) {
                pane.placing = true
                flick.contentY = 0
                pane.placing = false
            }
            finder.refresh()
            return
        }
        pane.placePos = pane.findPlace(words, near)
        pane.keepPlace()
        finder.refresh()
    }

    Timer {
        id: placeTimer
        interval: 90
        onTriggered: pane.notePlace()
    }

    // The figure nearest the top of the view, for I.
    function openFigure() {
        if (!pane.hasArticle || pane.browsing)
            return
        const top = flick.contentY - pane.bodyTop()
        for (let y = Math.max(0, top); y < top + flick.height; y += 12) {
            const index = backend.figureAt(bodyText, column.width / 2, y)
            if (index >= 0) {
                figureView.show(index)
                return
            }
        }
        if (backend.figures().length > 0)
            figureView.show(0)
    }

    NumberAnimation {
        id: scroll
        target: flick
        property: "contentY"
        duration: theme.ms(180)
        easing.type: Easing.OutCubic
    }

    Connections {
        id: articleWatch
        target: backend
        property var shownId
        // A new article starts at its top, and fades in.
        function onArticleChanged() {
            const id = backend.article.id
            if (id === articleWatch.shownId)
                return
            // No article (none chosen, another list, another server): the
            // page goes too, and the next article starts afresh.
            articleWatch.shownId = id
            pane.returnY = -1
            pane.linkWanted = false
            pane.page = ""
            figureView.close()
            finder.close(false)
            scroll.stop()
            wheel.stop()
            // A text that didn't change (two empty articles) still moves
            // the place to this article.
            if (id !== pane.placeId)
                pane.showText()
            if (id === undefined)
                return
            fadeIn.restart()
            // A link blog's post opens the page it points to (Open Links),
            // once stepping with the keys settles on it.
            linkTimer.restart()
        }
    }

    // Open Links waits: a site is visited only for the post that stays
    // chosen, and only once the reader is in view.
    Timer {
        id: linkTimer
        interval: 280
        onTriggered: pane.openLinked()
    }
    function openLinked() {
        linkTimer.stop()
        pane.linkWanted = true
        if (!pane.visible)
            return
        pane.linkWanted = false
        const linked = backend.linkedPage()
        if (linked !== "" && !pane.browsing)
            pane.page = linked
    }
    // A click or Enter opens it at once.
    function openLinkedNow() {
        if (linkTimer.running)
            pane.openLinked()
    }
    property bool linkWanted: false
    onVisibleChanged: if (pane.visible && pane.linkWanted) pane.openLinked()

    Flickable {
        id: flick
        anchors.fill: parent
        visible: pane.hasArticle && !sheet.covering
        contentWidth: width
        contentHeight: column.y + column.height + pane.ui * 6
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        // A move under a pixel is the view rounding as the text settles, not
        // the reader scrolling: noting it would keep a place from mid-layout.
        property real notedY: 0
        onContentYChanged: {
            if (!pane.placing && Math.abs(contentY - notedY) >= 1)
                placeTimer.restart()
            notedY = contentY
        }
        // Retiling, a picture arriving above, or another size moves the
        // text under the view: the line being read stays where it was,
        // unless the reader is scrolling.
        onContentHeightChanged: if (!wheel.busy && !scroll.running && !flick.moving && !placeTimer.running) pane.keepPlace()

        TapHandler { onTapped: pane.picked() }

        Column {
            id: column
            objectName: "articleColumn"
            // About 66 characters: two and a half lowercase alphabets, measured
            // in the face itself (a font's own average width can be far off).
            width: Math.min(Math.round(metrics.advanceWidth("abcdefghijklmnopqrstuvwxyz") * 2.5), flick.width - pane.railSpace * 2)
            x: Math.round((flick.width - width) / 2)
            y: Math.round(pane.ui * 3.2)
            spacing: 0
            onWidthChanged: backend.imageWidth = Math.floor(column.width)
            Component.onCompleted: backend.imageWidth = Math.floor(column.width)

            NumberAnimation on opacity {
                id: fadeIn
                from: 0.2
                to: 1
                duration: theme.ms(140)
                easing.type: Easing.OutQuad
            }

            // The feed, by its icon and name.
            // A layout, not a Row: a width taken from x loops when mirrored.
            RowLayout {
                width: parent.width
                spacing: Math.round(pane.ui * 0.55)
                FeedIcon {
                    Layout.preferredWidth: Math.round(pane.ui * 1.3)
                    Layout.preferredHeight: Math.round(pane.ui * 1.3)
                    source: pane.article.feedIcon ?? ""
                    title: pane.article.feed ?? ""
                }
                // A click lists the feed, with the article kept open (G F).
                Label {
                    id: feedName
                    objectName: "articleFeed"
                    // As wide as the name, so only the name takes the click.
                    Layout.maximumWidth: Math.max(0, parent.width - Math.round(pane.ui * 1.85))
                    horizontalAlignment: Text.AlignLeft
                    textFormat: Text.PlainText
                    text: pane.article.feed ?? ""
                    elide: Text.ElideRight
                    font.pixelSize: Math.round(pane.ui * 0.92)
                    font.weight: Font.DemiBold
                    color: feedHover.hovered ? pane.fg : pane.muted
                    Behavior on color { ColorAnimation { duration: 120 } }
                    HoverHandler {
                        id: feedHover
                        cursorShape: Qt.PointingHandCursor
                    }
                    TapHandler { onTapped: pane.feedAsked() }
                }
                Item { Layout.fillWidth: true }
            }
            Item { width: 1; height: Math.round(pane.ui * 0.7) }

            Label {
                objectName: "articleTitle"
                width: parent.width
                textFormat: Text.PlainText
                text: pane.article.title ?? ""
                wrapMode: Text.Wrap
                font.pixelSize: Math.round(pane.body * 1.6)
                // SemiBold at its natural spacing: Instrument Sans's bold
                // is dense, and tightened it clots at this size.
                font.weight: Font.DemiBold
                lineHeight: 0.96
                color: pane.fg
            }

            Item { width: 1; height: Math.round(pane.ui * 0.8) }

            Label {
                width: parent.width
                wrapMode: Text.Wrap
                font.pixelSize: Math.round(pane.ui * 0.9)
                color: pane.muted
                textFormat: Text.PlainText
                text: {
                    void translator.language
                    const parts = []
                    if (pane.article.author)
                        parts.push(pane.article.author)
                    if (pane.article.published)
                        parts.push(pane.article.published.toLocaleDateString(Qt.locale(), Locale.LongFormat) + ", "
                                   + pane.article.published.toLocaleTimeString(Qt.locale(), Locale.ShortFormat))
                    if (pane.article.readingTime > 0)
                        parts.push(qsTr("%Ln min read", "", pane.article.readingTime))
                    if (pane.article.unread)
                        parts.push(qsTr("Unread"))
                    return parts.join("  ·  ")
                }
            }

            Item { width: 1; height: Math.round(pane.ui * 2) }

            // The TL;DR asked for with T: quiet, in the article's face, set
            // off by a rule along its side; T again puts it away.
            RowLayout {
                id: summary
                objectName: "articleSummary"
                readonly property var shown: backend.summary
                width: parent.width
                visible: !!(shown.text || shown.loading || shown.error)
                spacing: Math.round(pane.ui * 0.9)
                Rectangle {
                    Layout.fillHeight: true
                    implicitWidth: 2
                    radius: 1
                    color: pane.shade(0.8)
                }
                Column {
                    Layout.fillWidth: true
                    spacing: Math.round(pane.ui * 0.35)
                    Label {
                        text: qsTr("TL;DR")
                        font.pixelSize: Math.round(pane.ui * 0.78)
                        font.weight: Font.DemiBold
                        font.letterSpacing: 0.4
                        color: pane.muted
                    }
                    Label {
                        width: parent.width
                        visible: summary.shown.loading === true
                        text: qsTr("Writing a TL;DR…")
                        font.family: pane.readingFamily
                        font.pixelSize: Math.round(pane.body * 0.9)
                        font.italic: true
                        color: pane.muted
                    }
                    Label {
                        objectName: "summaryError"
                        width: parent.width
                        visible: !!summary.shown.error
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        text: summary.shown.error ?? ""
                        font.pixelSize: Math.round(pane.ui * 0.9)
                        color: theme.legible(theme.colors.red, theme.background)
                    }
                    // Each line, bullets hanging, so wrapped lines start
                    // under the text and not the bullet.
                    Repeater {
                        model: summary.shown.text ? summary.shown.text.split("\n") : []
                        delegate: RowLayout {
                            id: summaryLine
                            required property string modelData
                            readonly property bool bullet: modelData.startsWith("• ")
                            width: parent.width
                            spacing: Math.round(pane.body * 0.45)
                            Label {
                                Layout.alignment: Qt.AlignTop
                                visible: summaryLine.bullet
                                text: "•"
                                font.family: pane.readingFamily
                                font.pixelSize: Math.round(pane.body * 0.9)
                                color: pane.muted
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                textFormat: Text.PlainText
                                text: summaryLine.bullet ? summaryLine.modelData.slice(2) : summaryLine.modelData
                                font.family: pane.readingFamily
                                font.pixelSize: Math.round(pane.body * 0.9)
                                // A paragraph of prose reads looser than points.
                                lineHeight: backend.summaryStyle === "paragraph" ? 1.3 : 1.12
                                color: theme.quiet(0.8, theme.background)
                            }
                        }
                    }
                }
            }
            Item { width: 1; height: Math.round(pane.ui * 1.8); visible: summary.visible }

            // Kept without its text, and the server not there to send it:
            // said once, quietly, and the article stays unread.
            Label {
                objectName: "textMissing"
                width: parent.width
                visible: pane.article.textMissing === true
                bottomPadding: pane.ui
                wrapMode: Text.Wrap
                text: qsTr("Text unavailable offline. It stays unread until it arrives.")
                font.italic: true
                color: pane.muted
            }

            Label {
                width: parent.width
                visible: backend.fetchingContent
                bottomPadding: pane.ui
                text: qsTr("Fetching the full article…")
                font.italic: true
                color: pane.muted
            }

            TextEdit {
                id: bodyText
                objectName: "articleBody"
                width: parent.width
                readOnly: true
                selectByMouse: true
                activeFocusOnPress: false
                textFormat: TextEdit.RichText
                wrapMode: TextEdit.Wrap
                font.family: pane.readingFamily
                font.pixelSize: pane.body
                color: pane.fg
                // Selected text is marked as with a highlighter, in the yellow of
                // Paper's icon: a light tint on a light page, and on a dark one
                // a pale yellow under dark text, which keeps it readable.
                selectionColor: theme.light ? Qt.tint(theme.background, Qt.rgba(1, 0.84, 0.04, 0.42)) : "#ffe27a"
                selectedTextColor: theme.light ? pane.fg : "#1d1d1f"
                // Sanitized by the backend; the styles here only set the type.
                readonly property string html: "<html><head><style>"
                      + "p, li, dd { line-height: 118%; }"
                      + "p { margin-top: 0; margin-bottom: " + Math.round(pane.body * 0.95) + "px; }"
                      + "h2, h3, h4, h5, h6 { margin-top: " + Math.round(pane.body * 1.4) + "px; margin-bottom: "
                      + Math.round(pane.body * 0.5) + "px; font-weight: 600; }"
                      + "h2 { font-size: " + Math.round(pane.body * 1.3) + "px; }"
                      + "h3 { font-size: " + Math.round(pane.body * 1.15) + "px; }"
                      + "a { color: " + theme.legible(theme.accent, theme.background) + "; text-decoration: underline; }"
                      + "a.note { text-decoration: none; }"
                      // Both sides: rich text indents a right-to-left quote from
                      // its right only by margin-right.
                      + "blockquote { margin-left: " + Math.round(pane.body * 1.2) + "px; margin-right: " + Math.round(pane.body * 1.2)
                      + "px; font-style: italic; color: "
                      + theme.quiet(0.7, theme.background) + "; }"
                      + "pre, code, kbd { font-family: monospace; font-size: " + Math.round(pane.body * 0.82) + "px; }"
                      // Code wraps inside the pane, on a rounded ground drawn
                      // behind the blocks marked with this state.
                      + "pre { white-space: pre-wrap; -qt-user-state: 7; line-height: 125%; margin-top: " + Math.round(pane.body * 1.3)
                      + "px; margin-bottom: " + Math.round(pane.body * 1.9) + "px; margin-left: " + pane.codeInset
                      + "px; margin-right: " + pane.codeInset + "px; }"
                      // Tables: hairlines under each row, figures that line up.
                      + "table { border-collapse: collapse; margin-top: " + Math.round(pane.body * 0.4) + "px; margin-bottom: "
                      + Math.round(pane.body * 1.2) + "px; font-family: '" + pane.uiFamily + "'; font-size: " + Math.round(pane.body * 0.8)
                      + "px; font-feature-settings: 'tnum' 1; }"
                      + "th, td { padding: " + Math.round(pane.body * 0.4) + "px " + Math.round(pane.body * 0.9) + "px "
                      + Math.round(pane.body * 0.4) + "px 0; }"
                      + "th { font-weight: 600; }"
                      + ".caption { font-size: " + Math.round(pane.ui * 0.9) + "px; color: " + theme.quiet(0.55, theme.background) + "; margin-top: 6px; }"
                      + "hr { color: " + pane.shade(0.8) + "; }"
                      + "</style></head><body>" + backend.articleHtml + "</body></html>"
                onHtmlChanged: pane.showText()
                Component.onCompleted: pane.showText()
                // What rich text leaves out: grounds under code and rules
                // under table rows, placed again whenever the text moves.
                property var decorations: ({})
                function decorate() {
                    bodyText.decorations = backend.decorations(bodyText)
                }
                onContentHeightChanged: Qt.callLater(bodyText.decorate)
                onWidthChanged: Qt.callLater(bodyText.decorate)
                Repeater {
                    model: bodyText.decorations.code ?? []
                    Rectangle {
                        required property rect modelData
                        z: -1
                        x: 0
                        y: Math.round(modelData.y - pane.codeInset * 0.75)
                        width: bodyText.width
                        height: Math.round(modelData.height + pane.codeInset * 1.5)
                        radius: theme.corner
                        color: pane.shade(0.95)
                    }
                }
                Repeater {
                    model: (bodyText.decorations.rules ?? []).concat(bodyText.decorations.heads ?? [])
                    Rectangle {
                        required property rect modelData
                        required property int index
                        x: Math.round(modelData.x)
                        y: Math.round(modelData.y)
                        width: Math.round(modelData.width)
                        height: 1
                        color: index >= (bodyText.decorations.rules ?? []).length ? pane.shade(0.7) : pane.shade(0.88)
                    }
                }
                // A web link opens here; the sanitizer lets through mail
                // links too, which go to the desktop.
                onLinkActivated: (link) => {
                    if (link.startsWith("section:")) {
                        pane.goToPosition(backend.anchorPosition(bodyText, link))
                    } else if (link.startsWith("note:")) {
                        const at = bodyText.mapToItem(pane, bodyHover.point.position.x, bodyHover.point.position.y)
                        notePopup.show(backend.footnote(link.slice(5)), at)
                    } else if (/^https?:/i.test(link))
                        pane.page = link
                    else if (/^mailto:/i.test(link))
                        Qt.openUrlExternally(link)
                }

                // A picture opens across the pane; one inside a link follows it.
                TapHandler {
                    onTapped: (point) => {
                        if (bodyText.hoveredLink !== "")
                            return
                        const index = backend.figureAt(bodyText, point.position.x, point.position.y)
                        if (index >= 0)
                            figureView.show(index)
                    }
                }
                HoverHandler {
                    id: bodyHover
                    readonly property bool overFigure: bodyHover.hovered
                        && backend.figureAt(bodyText, bodyHover.point.position.x, bodyHover.point.position.y) >= 0
                    cursorShape: bodyText.hoveredLink !== "" || bodyHover.overFigure ? Qt.PointingHandCursor : Qt.IBeamCursor
                }
            }
        }
    }

    WheelScroll {
        id: wheel
        flickable: flick
        notch: Math.round(pane.body * 1.18 * 3)
        // It lies over the article to take the wheel, so the pointer's
        // shape comes from it: the one the content under it asks for, a
        // hand on a link, a picture or the feed's name, else the text's.
        cursorShape: feedHover.hovered ? Qt.PointingHandCursor : bodyHover.hovered ? bodyHover.cursorShape : Qt.ArrowCursor
    }

    // Every action on the article, out of sight until the pointer comes
    // into the margin it sits in.
    Item {
        id: railZone
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: pane.railSpace
        HoverHandler { id: railHover }
    }
    Column {
        id: rail
        objectName: "actionRail"
        parent: railZone
        anchors.left: parent.left
        anchors.leftMargin: Math.round(pane.ui * 0.8)
        y: Math.round(pane.ui * 3)
        visible: pane.hasArticle
        // Every action shows with the pointer in the margin, or the keyboard
        // on one of them.
        readonly property bool revealed: railHover.hovered
            || (rail.Window.activeFocusItem !== null && rail.Window.activeFocusItem.parent === rail)
        // Under a page, it neither takes the pointer nor shows its tips.
        enabled: !pane.browsing
        spacing: 2

        RailButton {
            objectName: "backButton"
            visible: pane.canGoBack
            glyph: pane.rightToLeft ? "forward" : "back"
            tip: qsTr("Back to the articles") + (pane.rightToLeft ? "  L" : "  H")
            onClicked: pane.back()
        }
        RailButton {
            glyph: "star"
            on: pane.article.starred ?? false
            tip: (pane.article.starred ? qsTr("Unstar") : qsTr("Star")) + "  S"
            onClicked: backend.toggleStar()
        }
        RailButton {
            glyph: "circle"
            on: pane.article.unread ?? false
            tip: (pane.article.unread ? qsTr("Mark as read") : qsTr("Mark as unread")) + "  M"
            onClicked: backend.toggleRead()
        }
        RailButton {
            glyph: "document"
            on: backend.showingFullContent
            tip: (backend.showingFullContent ? qsTr("Show the feed's version") : qsTr("Fetch the full article")) + "  F"
            enabled: !backend.fetchingContent
            onClicked: backend.fetchFullContent()
        }
        RailButton {
            glyph: "open"
            tip: qsTr("Show the original") + "  V"
            onClicked: pane.toggleOriginal()
        }
        RailButton {
            glyph: "link"
            tip: qsTr("Copy the link") + "  C"
            onClicked: backend.copyLink()
        }
        // A button for each service connected, saving there; the one W
        // saves to says so.
        // Made once, by id, so a change to the services updates them in
        // place rather than making them afresh under the pointer.
        Repeater {
            model: ["reader", "raindrop"]
            RailButton {
                required property string modelData
                readonly property var service: backend.services.find((s) => s.id === modelData) ?? ({})
                objectName: "save-" + modelData
                visible: service.connected ?? false
                glyph: modelData === "reader" ? "readwise" : "raindrop"
                tip: qsTr("Save to %1").arg(service.name ?? "") + (service.isDefault ? "  " + backend.saveShortcut : "")
                onClicked: backend.save(modelData)
            }
        }
    }

    // A web page slides over the whole pane from its trailing edge, and
    // back out again; the article stays underneath until it's covered.
    // Two fingers swiped toward that edge take hold of the page: it follows
    // them, stays where they rest, and on lifting carries on out, or back
    // if they were pulling it back or had not taken it halfway.
    Item {
        id: sheetFrame
        anchors.fill: parent
        clip: true
        visible: sheet.position < 1

        Rectangle {
            id: sheet
            objectName: "webSheet"
            readonly property int edge: pane.rightToLeft ? -1 : 1
            // How far out it is, from 0 over the pane to 1 beyond its edge: a
            // share of the width, so the pane changing width never moves it.
            property real position: pane.browsing ? sheet.pull / Math.max(1, sheet.width) : 1
            readonly property bool covering: pane.browsing && sheet.position === 0 && !slide.running
            // How far the fingers have pulled the page toward its edge.
            property real pull: 0
            // Their speed toward the edge, in px/s, over the last few moves.
            property real speed: 0
            property double lastMove: 0
            width: parent.width
            height: parent.height
            x: edge * width * position
            color: theme.background
            Behavior on position {
                enabled: !swipe.active
                NumberAnimation { id: slide; duration: theme.ms(260); easing.type: Easing.OutCubic }
            }

            // A soft shadow on the page's leading side while it is pulled.
            Rectangle {
                width: Math.round(pane.ui * 1.4)
                height: parent.height
                x: sheet.edge > 0 ? -width : parent.width
                visible: sheet.position > 0
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Qt.rgba(0, 0, 0, sheet.edge > 0 ? 0 : 0.16) }
                    GradientStop { position: 1; color: Qt.rgba(0, 0, 0, sheet.edge > 0 ? 0.16 : 0) }
                }
            }

            Loader {
                id: web
                objectName: "webPage"
                anchors.fill: parent
                active: pane.webStarted
                source: "qrc:/WebPage.qml"
                Connections {
                    target: web.item
                    ignoreUnknownSignals: true
                    function onDownloadAsked(url) { pane.downloadAsked(url) }
                }
                // Blanked once the sheet is away, which also stops its sound.
                Binding {
                    target: web.item
                    property: "url"
                    value: pane.browsing || sheet.position < 1 ? pane.shownPage : "about:blank"
                    when: web.status === Loader.Ready
                }
            }

            // How far the page has come, along its top edge.
            Rectangle {
                objectName: "pageProgress"
                anchors.left: parent.left
                anchors.top: parent.top
                height: 2
                width: parent.width * (pane.webPage ? pane.webPage.progress : 0) / 100
                color: theme.accent
                opacity: pane.webPage && pane.webPage.loading ? 1 : 0
                Behavior on width { NumberAnimation { duration: theme.ms(120) } }
                Behavior on opacity { NumberAnimation { duration: theme.ms(200) } }
            }
        }
    }

    Binding { target: swipe; property: "area"; value: sheetFrame }
    Binding { target: swipe; property: "enabled"; value: pane.browsing }
    Binding { target: swipe; property: "direction"; value: sheet.edge }
    Binding { target: swipe; property: "chromiumScroll"; value: true }
    Connections {
        target: swipe
        function onMoved(distance) {
            // The compositor's time: a busy frame handles several moves at once.
            const now = wheelClock.last()
            // The touchpad's own scroll factor slows fingers down; this
            // gives back about what it takes, so the page stays under them.
            const step = distance * 2.5
            const pulled = Math.max(0, Math.min(sheet.width, sheet.pull + step))
            const dt = Math.max(8, now - sheet.lastMove)
            sheet.speed = 0.6 * (step * 1000 / dt) + 0.4 * sheet.speed
            sheet.lastMove = now
            sheet.pull = pulled
        }
        function onReleased() {
            // Fingers still at rest when they lift have no speed.
            const moving = wheelClock.last() - sheet.lastMove < 100
            const speed = moving ? sheet.speed : 0
            const out = speed > 250 || (speed > -250 && sheet.pull > sheet.width / 2)
            const left = out ? sheet.width - sheet.pull : sheet.pull
            // Carries on at about the fingers' pace, never slower than a slide.
            slide.duration = Math.max(120, Math.min(260, left / Math.max(Math.abs(speed), 1) * 1000 * 1.6))
            if (out)
                pane.page = ""
            sheet.pull = 0
            sheet.speed = 0
            usualSlide.interval = slide.duration + 40
            usualSlide.restart()
        }
        // Let go without lifting: the page goes back where it was.
        function onCancelled() {
            sheet.pull = 0
            sheet.speed = 0
        }
    }
    // A slide from a key or a button takes its usual time.
    Timer {
        id: usualSlide
        onTriggered: slide.duration = 260
    }

    HoverHandler { id: paneHover }

    // Nothing open: someone reading in a wingback chair, faint as a
    // watermark, in the corner the reading ends in (mirrored, bottom left).
    Image {
        objectName: "emptyReader"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Math.round(pane.ui * 2.4)
        width: Math.round(Math.min(parent.width * 0.4, parent.height * 0.4, pane.ui * 15))
        height: width
        visible: !pane.hasArticle
        source: "image://article/art/reading/" + theme.foreground.toString().slice(1)
        sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
        fillMode: Image.PreserveAspectFit
        opacity: theme.light ? 0.12 : 0.1
    }

    // A figure across the pane on a dark ground, at its own detail: + and -
    // zoom, the arrows pan, J and K step through the article's figures, and
    // Esc or a click outside it puts it back.
    Rectangle {
        id: figureView
        objectName: "figureView"
        anchors.fill: parent
        z: 5
        property var figures: []
        property int index: -1
        // A share of the size that fits: 1 fits the pane.
        property real zoom: 1
        readonly property var figure: figureView.index >= 0 ? figureView.figures[figureView.index] : null
        readonly property real fit: figureView.figure
            ? Math.min(1, figureFrame.width / figureView.figure.width, figureFrame.height / figureView.figure.height) : 1
        color: Qt.rgba(0.05, 0.05, 0.06, 1)
        opacity: figureView.index >= 0 ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: theme.ms(140); easing.type: Easing.OutQuad } }

        function show(index) {
            figureView.figures = backend.figures()
            if (index < 0 || index >= figureView.figures.length)
                return
            figureView.index = index
            figureView.zoom = 1
            figureView.forceActiveFocus()
        }
        function close() {
            if (figureView.index < 0)
                return
            figureView.index = -1
            if (figureView.activeFocus)
                pane.Window.window.contentItem.forceActiveFocus()
        }
        function step(delta) {
            const next = figureView.index + delta
            if (next >= 0 && next < figureView.figures.length) {
                figureView.index = next
                figureView.zoom = 1
            }
        }
        function zoomBy(factor) {
            const max = figureView.figure ? Math.max(1, 2 / figureView.fit) : 1
            figureView.zoom = Math.max(1, Math.min(max, figureView.zoom * factor))
        }
        function pan(dx, dy) {
            figureFlick.contentX = Math.max(0, Math.min(figureFlick.contentWidth - figureFlick.width, figureFlick.contentX + dx))
            figureFlick.contentY = Math.max(0, Math.min(figureFlick.contentHeight - figureFlick.height, figureFlick.contentY + dy))
        }

        Keys.onPressed: (event) => {
            const k = event.key
            const panStep = Math.round(figureFlick.width * 0.15)
            if (k === Qt.Key_Escape || k === Qt.Key_I || k === Qt.Key_Q)
                figureView.close()
            else if (k === Qt.Key_J || k === Qt.Key_Space)
                figureView.step(1)
            else if (k === Qt.Key_K)
                figureView.step(-1)
            else if (k === Qt.Key_Plus || k === Qt.Key_Equal)
                figureView.zoomBy(1.5)
            else if (k === Qt.Key_Minus)
                figureView.zoomBy(1 / 1.5)
            else if (k === Qt.Key_0)
                figureView.zoom = 1
            else if (k === Qt.Key_Left || k === Qt.Key_H)
                figureView.zoom > 1 ? figureView.pan(-panStep, 0) : figureView.step(pane.rightToLeft ? 1 : -1)
            else if (k === Qt.Key_Right || k === Qt.Key_L)
                figureView.zoom > 1 ? figureView.pan(panStep, 0) : figureView.step(pane.rightToLeft ? -1 : 1)
            else if (k === Qt.Key_Up)
                figureView.pan(0, -panStep)
            else if (k === Qt.Key_Down)
                figureView.pan(0, panStep)
            else
                return
            event.accepted = true
        }

        TapHandler { onTapped: figureView.close() }

        Item {
            id: figureFrame
            anchors.fill: parent
            anchors.margins: Math.round(pane.ui * 2.4)
            anchors.bottomMargin: Math.round(pane.ui * 2.4) + (caption.visible ? caption.implicitHeight + Math.round(pane.ui * 0.8) : 0)

            Flickable {
                id: figureFlick
                anchors.fill: parent
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: Math.max(width, picture.width)
                contentHeight: Math.max(height, picture.height)
                // Zoomed in, a drag pans; at rest a click outside closes.
                interactive: figureView.zoom > 1

                Image {
                    id: picture
                    objectName: "figureImage"
                    width: figureView.figure ? Math.round(figureView.figure.width * figureView.fit * figureView.zoom) : 0
                    height: figureView.figure ? Math.round(figureView.figure.height * figureView.fit * figureView.zoom) : 0
                    x: Math.round((figureFlick.contentWidth - width) / 2)
                    y: Math.round((figureFlick.contentHeight - height) / 2)
                    source: figureView.figure ? figureView.figure.source : ""
                    asynchronous: true
                    smooth: true
                    mipmap: true
                    fillMode: Image.PreserveAspectFit
                    // A click on the picture zooms it, not closes it.
                    TapHandler { onTapped: figureView.zoom > 1 ? figureView.zoom = 1 : figureView.zoomBy(2) }
                }
                // Zooming keeps the middle in view.
                onContentWidthChanged: contentX = Math.max(0, (contentWidth - width) / 2)
                onContentHeightChanged: contentY = Math.max(0, (contentHeight - height) / 2)
            }
        }

        Label {
            id: caption
            objectName: "figureCaption"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: count.top
            anchors.leftMargin: Math.round(pane.ui * 3)
            anchors.rightMargin: Math.round(pane.ui * 3)
            anchors.bottomMargin: Math.round(pane.ui * 0.3)
            horizontalAlignment: Text.AlignHCenter
            textFormat: Text.PlainText
            text: figureView.figure ? figureView.figure.caption : ""
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            font.family: pane.readingFamily
            font.italic: true
            font.pixelSize: Math.round(pane.ui * 1.05)
            color: "#d6d6dc"
            visible: text !== ""
        }
        Label {
            id: count
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Math.round(pane.ui * 1.2)
            visible: figureView.figures.length > 1
            text: {
                void translator.language
                return qsTr("%1 of %2").arg((figureView.index + 1).toLocaleString(Qt.locale(), "f", 0))
                                       .arg(figureView.figures.length.toLocaleString(Qt.locale(), "f", 0))
            }
            font.pixelSize: Math.round(pane.ui * 0.82)
            font.features: { "tnum": 1 }
            color: "#9a9aa4"
        }
    }

    // Ctrl+F: a single line at the top of the pane finds words in the
    // article, or in the page shown. Enter and Shift+Enter step through the
    // matches; Esc goes back to where the reading was, Ctrl+Enter stays,
    // and Ctrl+Shift+Enter stays with the match's paragraph selected.
    function openFind() {
        if (!pane.hasArticle && !pane.browsing)
            return
        finder.open()
    }

    Rectangle {
        id: finder
        objectName: "findBar"
        property bool shown: false
        // Where each match starts in the article's text, and the one shown.
        property var matches: []
        property int match: -1
        // Where the view was when the bar opened, for Esc.
        property real fromY: 0
        readonly property bool web: pane.browsing && pane.webPage !== null
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: Math.round(pane.ui * 0.9)
        anchors.rightMargin: Math.round(pane.ui * 1.6)
        z: 4
        width: Math.min(Math.round(pane.ui * 19), parent.width - pane.ui * 2)
        height: Math.round(pane.ui * 2.4)
        radius: theme.corner
        color: theme.background
        border.color: theme.colors.selection
        visible: opacity > 0
        opacity: finder.shown ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: theme.ms(120); easing.type: Easing.OutQuad } }

        // The article the bar opened on, by its id, or the page, by its
        // address: Esc goes back only within the same one.
        property var fromDocument

        function open() {
            if (!finder.shown) {
                finder.shown = true
                finder.fromY = flick.contentY
                finder.fromDocument = finder.web ? pane.webPage.current.toString() : pane.placeId
                if (finder.web)
                    pane.webPage.rememberScroll()
            }
            findInput.forceActiveFocus()
            findInput.selectAll()
            if (findInput.text !== "")
                finder.search()
        }

        // Back where the reading was, unless staying at the match.
        function close(restore) {
            if (!finder.shown)
                return
            finder.shown = false
            const hadFocus = findInput.activeFocus
            if (finder.web) {
                pane.webPage.find("", false)
                if (restore && pane.webPage.current.toString() === finder.fromDocument)
                    pane.webPage.restoreScroll()
            } else if (restore && pane.placeId === finder.fromDocument && Math.abs(flick.contentY - finder.fromY) >= 1) {
                scroll.to = finder.fromY
                scroll.restart()
            }
            bodyText.deselect()
            finder.matches = []
            finder.match = -1
            if (hadFocus)
                pane.Window.window.contentItem.forceActiveFocus()
        }

        // The first word of the line at the top of the view, in reading
        // order: the line's leftmost or rightmost position, whichever is
        // first, so an Arabic line counts from its right.
        function topPosition() {
            const y = flick.contentY - pane.bodyTop()
            if (y <= 0)
                return 0
            return Math.min(bodyText.positionAt(1, y + 1), bodyText.positionAt(bodyText.width - 1, y + 1))
        }

        // Every match, from the backend's search of the text itself, so
        // case is folded as the text has it.
        function collect() {
            finder.matches = findInput.text === "" ? [] : backend.findText(bodyText, findInput.text)
        }

        function search() {
            if (finder.web) {
                pane.webPage.find(findInput.text, false)
                return
            }
            finder.collect()
            if (finder.matches.length === 0) {
                finder.match = -1
                bodyText.deselect()
                return
            }
            const top = finder.topPosition()
            const next = finder.matches.findIndex((hit) => hit[0] >= top)
            finder.show(next >= 0 ? next : 0, true)
        }

        // The text was drawn again (a picture arrived, the full text came):
        // the same match, or the one nearest where it was, selected again
        // without moving the view.
        function refresh() {
            if (!finder.shown || finder.web || findInput.text === "")
                return
            const was = finder.match >= 0 && finder.match < finder.matches.length ? finder.matches[finder.match][0] : 0
            finder.collect()
            if (finder.matches.length === 0) {
                finder.match = -1
                return
            }
            const near = finder.matches.findIndex((hit) => hit[0] >= was)
            finder.show(near >= 0 ? near : finder.matches.length - 1, false)
        }

        function step(delta) {
            if (finder.web) {
                pane.webPage.find(findInput.text, delta < 0)
                return
            }
            if (finder.matches.length === 0)
                return
            finder.show((finder.match + delta + finder.matches.length) % finder.matches.length, true)
        }

        // Stays at the match with its whole paragraph selected, ready for
        // Shift+C to quote it.
        function takeParagraph() {
            if (finder.web || finder.match < 0 || finder.match >= finder.matches.length) {
                finder.close(false)
                return
            }
            const paragraph = backend.paragraphAt(bodyText, finder.matches[finder.match][0])
            finder.close(false)
            if (paragraph.length === 2 && paragraph[1] > paragraph[0])
                bodyText.select(paragraph[0], paragraph[1])
        }

        // Selects the match, and brings it a third of the way down the view
        // when it's out of sight.
        function show(index, bring) {
            finder.match = index
            const hit = finder.matches[index]
            bodyText.select(hit[0], hit[1])
            if (!bring)
                return
            const line = bodyText.positionToRectangle(hit[0])
            const y = pane.bodyTop() + line.y
            if (y < flick.contentY + pane.ui * 2 || y + line.height > flick.contentY + flick.height - pane.ui * 2) {
                const end = Math.max(0, flick.contentHeight - flick.height)
                scroll.to = Math.max(0, Math.min(end, y - flick.height / 3))
                scroll.restart()
            }
        }

        LineIcon {
            id: findGlyph
            anchors.left: parent.left
            anchors.leftMargin: Math.round(pane.ui * 0.7)
            anchors.verticalCenter: parent.verticalCenter
            width: Math.round(pane.ui * 1.05)
            height: width
            name: "search"
            color: pane.muted
        }
        TextInput {
            id: findInput
            objectName: "findField"
            anchors.left: findGlyph.right
            anchors.right: findCount.left
            anchors.leftMargin: Math.round(pane.ui * 0.5)
            anchors.rightMargin: Math.round(pane.ui * 0.5)
            anchors.verticalCenter: parent.verticalCenter
            clip: true
            horizontalAlignment: TextInput.AlignLeft
            font.pixelSize: Math.round(pane.ui * 0.95)
            color: pane.fg
            selectionColor: theme.colors.selection
            selectedTextColor: pane.fg
            onTextEdited: finder.search()
            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_Escape) {
                    finder.close(true)
                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    if ((event.modifiers & Qt.ControlModifier) && (event.modifiers & Qt.ShiftModifier))
                        finder.takeParagraph()
                    else if (event.modifiers & Qt.ControlModifier)
                        finder.close(false)
                    else
                        finder.step(event.modifiers & Qt.ShiftModifier ? -1 : 1)
                } else if (event.key === Qt.Key_F && (event.modifiers & Qt.ControlModifier)) {
                    findInput.selectAll()
                } else {
                    return
                }
                event.accepted = true
            }
            Text {
                anchors.fill: parent
                verticalAlignment: Text.AlignVCenter
                horizontalAlignment: Text.AlignLeft
                visible: findInput.text === "" && findInput.preeditText === ""
                text: finder.web ? qsTr("Find on this page") : qsTr("Find in this article")
                font: findInput.font
                color: pane.muted
                elide: Text.ElideRight
            }
        }
        Text {
            id: findCount
            anchors.right: parent.right
            anchors.rightMargin: Math.round(pane.ui * 0.8)
            anchors.verticalCenter: parent.verticalCenter
            font.pixelSize: Math.round(pane.ui * 0.82)
            font.features: { "tnum": 1 }
            color: pane.muted
            text: {
                void translator.language
                if (findInput.text === "")
                    return ""
                const total = finder.web ? (pane.webPage ? pane.webPage.found : 0) : finder.matches.length
                const current = finder.web ? (pane.webPage ? pane.webPage.foundAt : 0) : finder.match + 1
                if (total === 0)
                    return qsTr("No matches")
                return qsTr("%1 of %2").arg(current.toLocaleString(Qt.locale(), "f", 0))
                                       .arg(total.toLocaleString(Qt.locale(), "f", 0))
            }
        }
    }
    // A footnote, read where its number is, without losing the place.
    Popup {
        id: notePopup
        objectName: "notePopup"
        property string text
        function show(text, at) {
            if (text === "")
                return
            notePopup.text = text
            const margin = Math.round(pane.ui)
            notePopup.x = Math.max(margin, Math.min(at.x - notePopup.width / 2, pane.width - notePopup.width - margin))
            // Below the number, or above it near the bottom; never taller
            // than the pane, scrolling inside instead.
            const height = Math.min(notePopup.implicitHeight, pane.height - margin * 2)
            const below = at.y + Math.round(pane.ui * 1.2)
            notePopup.y = below + height < pane.height - margin ? below
                                                                : Math.max(margin, at.y - height - Math.round(pane.ui * 1.2))
            noteFlick.contentY = 0
            notePopup.open()
        }
        width: Math.min(Math.round(pane.body * 24), pane.width - Math.round(pane.ui * 2))
        height: Math.min(implicitHeight, pane.height - Math.round(pane.ui * 2))
        padding: Math.round(pane.ui * 1.1)
        topPadding: Math.round(pane.ui * 0.9)
        bottomPadding: Math.round(pane.ui * 0.9)
        // It has the keyboard: Esc closes it, the arrows scroll it, and the
        // reader has the keyboard back after.
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onClosed: {
            pane.picked()
            pane.noteClosed()
        }
        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: theme.ms(120); easing.type: Easing.OutQuad } }
        exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: theme.ms(90) } }
        contentItem: Flickable {
            id: noteFlick
            implicitHeight: noteText.implicitHeight
            contentHeight: noteText.implicitHeight
            contentWidth: width
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            focus: true
            Keys.onDownPressed: noteFlick.contentY = Math.min(noteFlick.contentHeight - noteFlick.height, noteFlick.contentY + pane.body * 2)
            Keys.onUpPressed: noteFlick.contentY = Math.max(0, noteFlick.contentY - pane.body * 2)
            Text {
                id: noteText
                objectName: "noteText"
                width: noteFlick.width
                text: notePopup.text
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                font.family: pane.readingFamily
                font.pixelSize: Math.round(pane.body * 0.85)
                lineHeight: 1.12
                color: pane.fg
            }
            WheelScroll { flickable: noteFlick }
        }
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.corner
        }
    }

    // A picture on its way: a faint rounded box with a small picture in lines.
    Binding {
        target: backend
        property: "placeholder"
        value: ({ fill: pane.shade(0.95), ink: pane.shade(0.78), radius: theme.corner })
    }
}
