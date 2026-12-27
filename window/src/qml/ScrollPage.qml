import QtQuick
import QtQuick.Controls.Basic

// A page that scrolls as a whole, and follows the keyboard's focus.
Flickable {
    id: page
    default property alias content: column.data
    property alias spacing: column.spacing
    readonly property real margin: width > 700 ? 28 : 18
    contentWidth: width
    contentHeight: column.implicitHeight + 24 + 40
    boundsBehavior: Flickable.StopAtBounds
    clip: true
    ScrollBar.vertical: Scroller {}
    Column { id: column; x: page.margin; y: 24; width: page.width - page.margin * 2 }
    function reveal(item) {
        if (!item || !visible) return
        let p = item
        while (p && p !== column) p = p.parent
        if (!p) return
        const top = item.mapToItem(contentItem, 0, 0).y, bottom = top + item.height
        if (top < contentY + 8) contentY = Math.max(0, top - 24)
        else if (bottom > contentY + height - 8) contentY = Math.min(Math.max(0, contentHeight - height), bottom - height + 24)
    }
    // Scrolls to the item with this objectName (a setting, a fan) and makes it glow. False when it isn't there (yet).
    function revealNamed(name) {
        const find = (parentItem) => {
            for (const c of parentItem.children) {
                if (c.objectName === name) return c
                const r = find(c)
                if (r) return r
            }
            return null
        }
        const item = find(column)
        if (!item || !item.visible || item.height <= 0) return false
        const top = item.mapToItem(contentItem, 0, 0).y
        contentY = Math.max(0, Math.min(Math.max(0, contentHeight - height), top - (height - item.height) / 2))
        if (item.flash) item.flash()
        return true
    }
    Connections { target: window; function onActiveFocusItemChanged() { if (window.keyboardMoved) page.reveal(window.activeFocusItem) } }
}
