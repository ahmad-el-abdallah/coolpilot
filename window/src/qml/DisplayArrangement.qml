import QtQuick
import QtQuick.Layouts
import "DisplayPlacement.js" as P

// The numbered displays as they stand on the desk. Click one to select it; drag it to move it
// (frontend/src/features/devices/DisplayArrangement.tsx). `boxes` come from DisplayPlacement.boxesOf.
Item {
    id: canvas
    property var boxes: []
    property string selected
    signal select(string name)
    signal moved(string name, real x, real y)

    readonly property real cw: 760      // the canvas in its own units; the item stretches it to its width
    readonly property real ch: 300
    readonly property real snap: 12     // canvas units within which edges line up
    // The view stands still during a drag, or the display would slide away from under the pointer.
    property var dragging: null         // { name, startX, startY, from, now, view, moved }
    readonly property var view: dragging ? dragging.view : (boxes.length ? P.fit(boxes, cw, ch, 28, .1) : ({ zoom: 1, left: 0, top: 0 }))
    readonly property real unit: width / cw

    implicitHeight: width * ch / cw
    height: implicitHeight
    Layout.fillWidth: true

    function others(name) { return boxes.filter(b => b.name !== name && !b.off) }

    Rectangle { anchors.fill: parent; radius: 8 * theme.round; color: theme.background; border.color: theme.line }

    Repeater {
        model: canvas.boxes.length
        delegate: Rectangle {
            id: box
            required property int index
            readonly property var b: canvas.boxes[index]
            readonly property bool grabbed: canvas.dragging !== null && canvas.dragging.name === b.name && canvas.dragging.moved
            readonly property var at: grabbed ? canvas.dragging.now : b
            readonly property bool chosen: canvas.selected === b.name
            x: (canvas.view.left + at.x * canvas.view.zoom) * canvas.unit
            y: (canvas.view.top + at.y * canvas.view.zoom) * canvas.unit
            width: b.width * canvas.view.zoom * canvas.unit
            height: b.height * canvas.view.zoom * canvas.unit
            radius: 4 * theme.round
            color: b.off ? "transparent" : chosen ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, .22) : theme.panel
            border.width: chosen ? 2 : 1
            border.color: chosen ? theme.accent : theme.outline
            opacity: grabbed ? .85 : b.off ? .6 : 1
            z: grabbed ? 2 : chosen ? 1 : 0
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.name: "Display " + b.number + ", " + b.label + (b.off ? ", off" : "")
            Keys.onReturnPressed: canvas.select(b.name)
            Keys.onSpacePressed: canvas.select(b.name)
            FocusRing { corner: 4; shown: box.activeFocus && window.keyboardMoved }
            Column {
                anchors.centerIn: parent
                width: parent.width - 8
                Words { width: parent.width; horizontalAlignment: Text.AlignHCenter; text: box.b.number; color: theme.foreground; font.pixelSize: Math.max(12, Math.min(28, box.height * .4)); font.weight: Font.Bold }
                Words { width: parent.width; horizontalAlignment: Text.AlignHCenter; text: box.b.label; color: theme.dim; font.pixelSize: 11; visible: box.height > 44 }
            }
            MouseArea {
                anchors.fill: parent
                preventStealing: true   // the page scrolls otherwise, and the drag with it
                cursorShape: box.b.off ? Qt.ArrowCursor : box.grabbed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                onPressed: (m) => {
                    canvas.select(box.b.name)
                    box.forceActiveFocus(Qt.MouseFocusReason)
                    if (box.b.off || canvas.others(box.b.name).length === 0) return
                    const p = mapToItem(canvas, m.x, m.y)
                    const from = { x: box.b.x, y: box.b.y, width: box.b.width, height: box.b.height }
                    canvas.dragging = { name: box.b.name, startX: p.x, startY: p.y, from: from, now: from, view: canvas.view, moved: false }
                }
                onPositionChanged: (m) => {
                    const d = canvas.dragging
                    if (!d) return
                    const p = mapToItem(canvas, m.x, m.y)
                    const perUnit = canvas.unit * d.view.zoom
                    const dx = (p.x - d.startX) / perUnit, dy = (p.y - d.startY) / perUnit
                    const far = d.moved || Math.hypot(p.x - d.startX, p.y - d.startY) > 4
                    canvas.dragging = { name: d.name, startX: d.startX, startY: d.startY, from: d.from, view: d.view, moved: far,
                                        now: { x: d.from.x + dx, y: d.from.y + dy, width: d.from.width, height: d.from.height } }
                }
                onReleased: {
                    const d = canvas.dragging
                    canvas.dragging = null
                    if (!d || !d.moved) return
                    const spot = P.place(d.now, canvas.others(d.name), canvas.snap / d.view.zoom)
                    if (spot.x !== d.from.x || spot.y !== d.from.y) canvas.moved(d.name, spot.x, spot.y)
                }
                onCanceled: canvas.dragging = null
            }
        }
    }
}
