import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "SearchData.js" as Data

// Ctrl+K: every page, every setting of the laptop and a few actions (frontend/src/app/SearchPalette.tsx).
Sheet {
    id: palette
    sheetWidth: 620
    padding: 14
    property string query: ""
    property int sel: 0
    property var items: []
    readonly property var results: Data.search(items, query)

    function build() {
        const out = window.pageList.map(p => ({ id: "page-" + p.id, title: p.label, hint: "Page", keywords: Data.PAGE_KEYWORDS[p.id] || "", page: p.id, anchor: "" }))
        const labelOf = id => (window.pageList.filter(p => p.id === id)[0] || ({})).label
        for (const s of store.list) {
            const target = Data.GROUP_PAGE[s.group]
            out.push({ id: "set-" + s.key, title: s.label, hint: "Setting · " + labelOf(target),
                       keywords: s.help + " " + (s.keywords || []).join(" ") + " " + (s.choices || []).join(" "), page: target, anchor: "setting-" + s.key })
        }
        return out.concat(Data.extras())
    }
    function choose(it) {
        if (!it) return
        close()
        if (it.page) { window.go(it.page, it.anchor); return }
        client.call(palette, it.action.method, it.action.path, it.action.body, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); return }
            window.toast(it.action.done, "good")
            store.refresh()
        })
    }
    onAboutToShow: { query = ""; sel = 0; items = build(); store.refresh() }
    onOpened: input.forceActiveFocus()
    Connections { target: store; function onListChanged() { if (palette.visible) palette.items = palette.build() } }

    TextField {
        id: input
        Layout.fillWidth: true
        implicitHeight: 40
        placeholderText: "Search settings, pages, actions…  (e.g. fan, ghz, battery, crash)"
        placeholderTextColor: theme.dim
        color: theme.foreground
        font.pixelSize: 15
        selectByMouse: true
        leftPadding: 12
        text: palette.query
        onTextChanged: { palette.query = text; palette.sel = 0 }
        Accessible.name: "Search"
        background: Rectangle { radius: 8 * theme.round; color: theme.field; border.color: input.activeFocus ? theme.accent : theme.outline }
        Keys.onDownPressed: palette.sel = Math.min(palette.sel + 1, palette.results.length - 1)
        Keys.onUpPressed: palette.sel = Math.max(palette.sel - 1, 0)
        Keys.onReturnPressed: palette.choose(palette.results[palette.sel])
        Keys.onEnterPressed: palette.choose(palette.results[palette.sel])
    }
    ListView {
        id: list
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(contentHeight, 380)
        clip: true
        model: palette.results
        currentIndex: palette.sel
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Scroller {}
        delegate: Rectangle {
            required property var modelData
            required property int index
            width: ListView.view.width
            height: 38
            radius: 7 * theme.round
            color: index === palette.sel ? theme.button : "transparent"
            Words { text: modelData.title; color: theme.foreground; anchors { left: parent.left; leftMargin: 12; right: hint.left; rightMargin: 12; verticalCenter: parent.verticalCenter } }
            Words { id: hint; text: modelData.hint; color: theme.dim; font.pixelSize: 12; width: Math.min(implicitWidth, 200); anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } }
            MouseArea { anchors.fill: parent; hoverEnabled: true; onEntered: palette.sel = index; onClicked: palette.choose(modelData); cursorShape: Qt.PointingHandCursor }
        }
    }
    Words {
        visible: palette.results.length === 0
        text: "Nothing found for “" + palette.query + "”"
        color: theme.dim; Layout.fillWidth: true; Layout.margins: 8
    }
}
