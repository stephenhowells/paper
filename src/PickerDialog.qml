import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A field over a short list that narrows as you type: a source to go to
// (G G), or a link in the article (G L). Up and Down move, Return picks,
// Shift+Return picks the other way (a link in the desktop's browser), and
// Escape leaves things as they were.
Popup {
    id: picker

    readonly property int ui: Math.round(theme.textSize * 1.17)
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // Each {title, detail, icon, glyph, value}: icon is a feed's picture,
    // glyph a line icon's name; either may be empty. One with typedFor set
    // waits until something is typed.
    property var items: []
    property string label
    property string emptyText
    // The item picked, and whether Shift was held.
    signal picked(var item, bool alternate)

    // New items for the list shown, keeping what is typed and the row picked.
    function update(items) {
        const current = picker.matches[list.currentIndex]
        const key = current ? JSON.stringify(current.value) : ""
        picker.items = items
        const at = picker.matches.findIndex((item) => JSON.stringify(item.value) === key)
        list.currentIndex = Math.max(0, at)
    }

    function show(items, label, emptyText) {
        picker.items = items
        picker.label = label
        picker.emptyText = emptyText
        field.text = ""
        list.currentIndex = 0
        picker.open()
    }

    // Best first: a title that starts with the text, then one with a word
    // that does, then one that has it anywhere, then a detail that has it.
    // Otherwise in their own order, or by `tie` where an item has one.
    readonly property var matches: {
        const query = field.text.trim().toLocaleLowerCase()
        // An item marked typedFor shows only when typed for.
        if (query === "")
            return picker.items.filter((item) => !item.typedFor)
        const ranked = []
        picker.items.forEach((item, order) => {
            const title = item.title.toLocaleLowerCase()
            const detail = (item.detail ?? "").toLocaleLowerCase()
            const at = title.indexOf(query)
            const rank = at === 0 ? 0
                       : at > 0 && /[\s\-–—:,.(/]/.test(title[at - 1]) ? 1
                       : at > 0 ? 2
                       : detail.indexOf(query) >= 0 ? 3 : -1
            if (rank >= 0)
                ranked.push({ item: item, rank: rank, order: item.tie ?? order })
        })
        ranked.sort((a, b) => a.rank - b.rank || a.order - b.order)
        return ranked.map((entry) => entry.item)
    }
    onMatchesChanged: list.currentIndex = 0

    function pick(alternate) {
        const item = picker.matches[list.currentIndex]
        if (!item)
            return
        picker.close()
        picker.picked(item, alternate)
    }

    // In the upper third, where the eye already is; never off the window.
    x: Math.round(((parent ? parent.width : 1280) - width) / 2)
    y: Math.round((parent ? parent.height : 800) * 0.16)
    width: Math.min(Math.round(ui * 30), (parent ? parent.width : 1280) - ui * 2)
    modal: true
    focus: true
    padding: Math.round(ui * 0.8)
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, theme.light ? 0.18 : 0.45) }
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.corner
    }
    onOpened: field.forceActiveFocus()

    contentItem: ColumnLayout {
        spacing: Math.round(picker.ui * 0.5)
        LayoutMirroring.enabled: picker.rightToLeft
        LayoutMirroring.childrenInherit: true

        Field {
            id: field
            objectName: "pickerField"
            Layout.fillWidth: true
            label: picker.label
            Keys.onDownPressed: list.currentIndex = Math.min(list.count - 1, list.currentIndex + 1)
            Keys.onUpPressed: list.currentIndex = Math.max(0, list.currentIndex - 1)
            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    picker.pick((event.modifiers & Qt.ShiftModifier) !== 0)
                    event.accepted = true
                } else if (event.key === Qt.Key_PageDown) {
                    list.currentIndex = Math.min(list.count - 1, list.currentIndex + 8)
                    event.accepted = true
                } else if (event.key === Qt.Key_PageUp) {
                    list.currentIndex = Math.max(0, list.currentIndex - 8)
                    event.accepted = true
                }
            }
        }

        ListView {
            id: list
            objectName: "pickerList"
            Layout.fillWidth: true
            // Eight rows at most; the rest scroll.
            Layout.preferredHeight: Math.min(contentHeight, Math.round(picker.ui * 2.3) * 8)
            visible: count > 0
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: picker.matches
            highlightMoveDuration: 0
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: Item {
                id: row
                required property var modelData
                required property int index
                width: ListView.view.width
                height: Math.round(picker.ui * 2.3)
                Accessible.role: Accessible.ListItem
                Accessible.name: row.modelData.detail ? row.modelData.title + ", " + row.modelData.detail : row.modelData.title
                Accessible.selected: row.ListView.isCurrentItem

                RowHighlight {
                    id: lit
                    anchors.fill: parent
                    on: row.index === list.currentIndex
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Math.round(picker.ui * 0.7)
                    anchors.rightMargin: Math.round(picker.ui * 0.7)
                    spacing: Math.round(picker.ui * 0.6)

                    FeedIcon {
                        visible: (row.modelData.icon ?? "") !== "" || (row.modelData.feed ?? false)
                        Layout.preferredWidth: Math.round(picker.ui * 1.1)
                        Layout.preferredHeight: Math.round(picker.ui * 1.1)
                        source: row.modelData.icon ?? ""
                        title: row.modelData.title
                    }
                    LineIcon {
                        visible: (row.modelData.glyph ?? "") !== ""
                        Layout.preferredWidth: Math.round(picker.ui * 1.1)
                        Layout.preferredHeight: Math.round(picker.ui * 1.1)
                        name: row.modelData.glyph ?? ""
                        color: theme.quiet(0.55, theme.background, 3)
                    }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignLeft
                        textFormat: Text.PlainText
                        text: row.modelData.title
                        elide: Text.ElideRight
                        color: theme.foreground
                    }
                    Label {
                        Layout.maximumWidth: Math.round(row.width * 0.4)
                        visible: text !== ""
                        horizontalAlignment: Text.AlignRight
                        textFormat: Text.PlainText
                        text: row.modelData.detail ?? ""
                        elide: Text.ElideMiddle
                        font.pixelSize: Math.round(picker.ui * 0.86)
                        color: theme.quiet(0.55, lit.shown ? theme.colors.selection : theme.background, 4.5)
                    }
                }

                TapHandler {
                    onTapped: (point, button) => {
                        list.currentIndex = row.index
                        picker.pick((point.modifiers & Qt.ShiftModifier) !== 0)
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: Math.round(picker.ui * 0.7)
            Layout.bottomMargin: Math.round(picker.ui * 0.3)
            visible: list.count === 0
            horizontalAlignment: Text.AlignLeft
            text: picker.items.length === 0 ? picker.emptyText : qsTr("Nothing matches.")
            color: theme.quiet(0.55, theme.background, 4.5)
        }
    }
}
