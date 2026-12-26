import QtQuick
import QtQuick.Layouts
import CoolPilot

// Click a workspace to go there; drag a window to another one, or use its "…" button
// (frontend/src/features/devices/WorkspacesPage.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "workspaces"
    readonly property var info: spaces.data
    property string moving: ""      // the window whose "Move to…" list is open
    // a window being dragged: where it came from and where the pointer is, in window coordinates
    property var drag: null

    // not while a window is being carried: a poll could rebuild the card under the pointer, and the drop would never come
    Poller { id: spaces; path: "/workspaces"; interval: 3000; active: page.shown && page.drag === null }

    function accept(r, error) {
        if (error !== "") { window.toast(error, "bad"); spaces.refresh(); return }
        spaces.put(r)
    }
    function switchTo(id) { client.call(page, "POST", "/workspaces/switch", { workspace: id }, accept) }
    function moveTo(address, id) { client.call(page, "POST", "/workspaces/move", { address: address, workspace: id, follow: false }, accept) }
    // the slot under a point of the window, or -1
    function slotAt(x, y) {
        for (let i = 0; i < slots.count; ++i) {
            const s = slots.itemAt(i)
            if (!s) continue
            const p = s.mapToItem(window.contentItem, 0, 0)
            if (x >= p.x && x <= p.x + s.width && y >= p.y && y <= p.y + s.height) return i
        }
        return -1
    }
    function drop(x, y) {
        const d = drag
        drag = null
        if (!d) return
        const i = slotAt(x, y)
        if (i < 0) return
        const id = page.info.workspaces[i].id
        if (id !== d.from) moveTo(d.address, id)
    }

    // what is carried: it lives above the page so the page's scrolling can't cut it off
    Rectangle {
        parent: window.contentItem
        z: 1000
        visible: page.drag !== null
        x: page.drag ? page.drag.x + 8 : 0
        y: page.drag ? page.drag.y + 8 : 0
        width: Math.min(220, ghostText.implicitWidth + 24); height: 30
        radius: 6 * theme.round
        color: theme.accent
        opacity: .92
        Words { id: ghostText; anchors { fill: parent; leftMargin: 12; rightMargin: 12 } text: page.drag ? page.drag.title : ""; color: theme.accentForeground; font.weight: Font.Medium }
    }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.info; text: spaces.error !== "" ? spaces.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }
        Card {
            visible: !!page.info && !page.info.available
            title: "Workspaces"
            Words { text: "Not supported — this isn't a Hyprland session."; color: theme.foreground; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
        }
        Card {
            visible: !!page.info && page.info.available === true
            objectName: "workspace-grid"
            title: "Workspaces"
            subtitle: "Click a workspace to switch to it, or drag a window card to move it to another one."
            GridLayout {
                Layout.fillWidth: true
                columns: Math.max(1, Math.floor(width / 200))
                columnSpacing: 10; rowSpacing: 10
                Repeater {
                    id: slots
                    model: page.info && page.info.workspaces ? page.info.workspaces.length : 0   // a count: the windows come and go on every poll
                    delegate: Rectangle {
                        id: slot
                        required property int index
                        readonly property var ws: page.info.workspaces[index]
                        readonly property bool over: page.drag !== null && page.slotAt(page.drag.x, page.drag.y) === index && page.drag.from !== ws.id
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.alignment: Qt.AlignTop
                        implicitHeight: Math.max(96, inner.implicitHeight + 24)
                        radius: 8 * theme.round
                        color: over ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, .16) : theme.background
                        border.color: ws.active || over ? theme.accent : theme.line
                        border.width: ws.active ? 2 : 1
                        activeFocusOnTab: true
                        Accessible.role: Accessible.Button
                        Accessible.name: "Workspace " + ws.id + (ws.active ? ", the one you are on" : "")
                        Keys.onReturnPressed: page.switchTo(ws.id)
                        Keys.onSpacePressed: page.switchTo(ws.id)
                        FocusRing { corner: 8; shown: slot.activeFocus && window.keyboardMoved }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: { slot.forceActiveFocus(); page.switchTo(slot.ws.id) } }
                        ColumnLayout {
                            id: inner
                            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                Words { text: slot.ws.id; color: theme.foreground; font.weight: Font.DemiBold; font.family: monoFont }
                                Words { visible: !!slot.ws.monitor; text: "· " + slot.ws.monitor; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
                                Item { Layout.fillWidth: !slot.ws.monitor }
                                Badge { visible: slot.ws.active; text: "here"; tone: "good" }
                            }
                            Repeater {
                                model: slot.ws.windows.length
                                delegate: Rectangle {
                                    id: card
                                    required property int index
                                    readonly property var w: slot.ws.windows[index]
                                    readonly property string title: w.title || w.class
                                    Layout.fillWidth: true
                                    implicitHeight: 34
                                    radius: 6 * theme.round
                                    color: grab.pressed ? theme.outline : theme.panel
                                    border.color: theme.line
                                    opacity: page.drag && page.drag.address === w.address ? .4 : 1
                                    MouseArea {
                                        id: grab
                                        anchors { fill: parent; rightMargin: 34 }
                                        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                        preventStealing: true   // the page scrolls otherwise, and the drag with it
                                        property real startX; property real startY
                                        onPressed: (m) => { const p = mapToItem(window.contentItem, m.x, m.y); startX = p.x; startY = p.y }
                                        onPositionChanged: (m) => {
                                            const p = mapToItem(window.contentItem, m.x, m.y)
                                            if (!page.drag && Math.hypot(p.x - startX, p.y - startY) < 5) return
                                            page.drag = { address: card.w.address, title: card.title, from: slot.ws.id, x: p.x, y: p.y }
                                        }
                                        onReleased: (m) => { const p = mapToItem(window.contentItem, m.x, m.y); if (page.drag) page.drop(p.x, p.y) }
                                        onCanceled: page.drag = null
                                    }
                                    Words { anchors { left: parent.left; leftMargin: 10; right: more.left; rightMargin: 4; verticalCenter: parent.verticalCenter } text: card.title; color: theme.foreground; font.pixelSize: 13 }
                                    AppButton {
                                        id: more
                                        glyph: "menu"; flat: true; hint: "Move to another workspace"
                                        implicitHeight: 26; implicitWidth: 28
                                        anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                                        onClicked: page.moving = page.moving === card.w.address ? "" : card.w.address
                                    }
                                    Select {
                                        id: moveList
                                        visible: page.moving === card.w.address
                                        anchors { right: parent.right; top: parent.bottom; topMargin: 2 }
                                        width: 160
                                        opacity: 0   // only its list shows
                                        custom: "Move to…"
                                        options: page.info.workspaces.filter(o => o.id !== slot.ws.id).map(o => o.id)
                                        labels: { const l = {}; for (const o of page.info.workspaces) l[o.id] = "Workspace " + o.id; return l }
                                        onVisibleChanged: if (visible) { forceActiveFocus(); popup.open() }
                                        onPicked: (id) => { page.moving = ""; page.moveTo(card.w.address, id) }
                                        Connections { target: moveList.popup; function onClosed() { page.moving = "" } }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
