import QtQuick
import QtQuick.Shapes

// A fan curve: temperature across, fan speed up. Drag a point with the mouse, or pick one with
// Left and Right and move it with the arrow keys (Shift for bigger steps). Temperatures and
// speeds are kept from going down so the service accepts them. Nothing is sent from here:
// `edited(points)` says what the curve is now, and the page decides what to do with it.
FocusScope {
    id: curve
    property var points: []          // [[temp °C, pwm 0..255], ...]
    property var currentTemp: null
    property bool editable: true
    property bool mini: false        // only the line, for the mode tiles
    signal edited(var points)

    readonly property real tMin: 20
    readonly property real tMax: 110
    readonly property real padL: mini ? 0 : 40
    readonly property real padR: mini ? 0 : 12
    readonly property real padT: mini ? 2 : 12
    readonly property real padB: mini ? 2 : 28
    property var draft: points
    property int dragging: -1
    property int selected: 0
    onPointsChanged: if (dragging < 0) draft = points

    implicitHeight: mini ? 50 : Math.max(180, Math.min(280, width * 0.46))
    activeFocusOnTab: editable && !mini

    function px(t) { return padL + (t - tMin) / (tMax - tMin) * (width - padL - padR) }
    function py(pwm) { return height - padB - pwm / 255 * (height - padT - padB) }
    function toT(x) { return tMin + (x - padL) / (width - padL - padR) * (tMax - tMin) }
    function toPwm(y) { return (height - padB - y) / (height - padT - padB) * 255 }
    function clamp(v, lo, hi) { return Math.max(lo, Math.min(hi, v)) }

    function line(close) {
        const d = draft, out = []
        if (!d || d.length < 2 || width <= 0) return out
        if (close) out.push(Qt.point(px(d[0][0]), py(0)))
        for (let i = 0; i < d.length; ++i) out.push(Qt.point(px(d[i][0]), py(d[i][1])))
        if (close) out.push(Qt.point(px(d[d.length - 1][0]), py(0)))
        return out
    }
    // Moves one point, keeping it between its neighbours.
    function moveTo(i, t, pwm) {
        const next = draft.map(p => [p[0], p[1]])
        const lo = i > 0 ? next[i - 1] : [tMin, 0]
        const hi = i < next.length - 1 ? next[i + 1] : [tMax, 255]
        next[i] = [Math.round(clamp(t, lo[0], hi[0])), Math.round(clamp(pwm, lo[1], hi[1]))]
        draft = next
    }

    // grid
    Repeater {
        model: curve.mini ? [] : [0, 25, 50, 75, 100]
        delegate: Item {
            required property int modelData
            Rectangle { x: curve.padL; width: curve.width - curve.padL - curve.padR; y: curve.py(modelData * 2.55); height: 1; color: theme.line }
            Words { text: modelData + "%"; x: 0; width: curve.padL - 6; y: curve.py(modelData * 2.55) - 8; horizontalAlignment: Text.AlignRight; font.pixelSize: 11; color: theme.dim }
        }
    }
    Repeater {
        model: curve.mini ? [] : [30, 50, 70, 90, 110]
        delegate: Words {
            required property int modelData
            text: modelData + "°"; font.pixelSize: 11; color: theme.dim
            x: curve.px(modelData) - 20; width: 40; y: curve.height - 20; horizontalAlignment: Text.AlignHCenter
        }
    }
    Rectangle {
        visible: !curve.mini && curve.currentTemp !== null && curve.currentTemp !== undefined
        x: curve.px(curve.currentTemp === null ? 0 : curve.currentTemp); width: 1
        y: curve.padT; height: curve.height - curve.padT - curve.padB
        color: theme.warning; opacity: .8
    }
    Shape {
        anchors.fill: parent
        ShapePath {
            fillColor: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, .14)
            strokeColor: "transparent"
            PathPolyline { path: curve.line(true) }
        }
        ShapePath {
            fillColor: "transparent"
            strokeColor: curve.editable || curve.mini ? theme.accent : theme.dim
            strokeWidth: 2
            joinStyle: ShapePath.RoundJoin
            PathPolyline { path: curve.line(false) }
        }
    }
    Repeater {
        model: curve.mini ? [] : curve.draft
        delegate: Rectangle {
            required property var modelData
            required property int index
            width: curve.dragging === index ? 16 : 12; height: width; radius: width / 2
            x: curve.px(modelData[0]) - width / 2; y: curve.py(modelData[1]) - height / 2
            color: curve.editable ? theme.accent : theme.dim
            border.color: theme.panel; border.width: 2
            Rectangle { // where the keyboard is
                anchors.centerIn: parent; width: parent.width + 8; height: width; radius: width / 2
                color: "transparent"; border.color: theme.accent; border.width: 2
                visible: curve.activeFocus && curve.selected === index && curve.editable
            }
        }
    }
    Words {
        visible: curve.dragging >= 0 || (curve.activeFocus && curve.editable)
        readonly property var p: curve.draft[curve.dragging >= 0 ? curve.dragging : curve.selected]
        text: p ? p[0] + "° → " + Math.round(p[1] / 255 * 100) + "%" : ""
        color: theme.foreground; font.pixelSize: 12; font.weight: Font.DemiBold
        x: p ? Math.max(0, Math.min(curve.width - width, curve.px(p[0]) - width / 2)) : 0
        y: p ? Math.max(0, curve.py(p[1]) - 30) : 0
    }

    MouseArea {
        anchors.fill: parent
        enabled: curve.editable && !curve.mini
        hoverEnabled: true
        preventStealing: curve.dragging >= 0   // the page scrolls otherwise, and ends the drag
        cursorShape: curve.dragging >= 0 ? Qt.ClosedHandCursor : Qt.ArrowCursor
        onPressed: (m) => {
            curve.forceActiveFocus(Qt.MouseFocusReason)
            let best = -1, dist = 22 * 22
            for (let i = 0; i < curve.draft.length; ++i) {
                const dx = curve.px(curve.draft[i][0]) - m.x, dy = curve.py(curve.draft[i][1]) - m.y
                if (dx * dx + dy * dy < dist) { dist = dx * dx + dy * dy; best = i }
            }
            curve.dragging = best
            if (best >= 0) curve.selected = best
        }
        onPositionChanged: (m) => { if (curve.dragging >= 0) curve.moveTo(curve.dragging, curve.toT(m.x), curve.toPwm(m.y)) }
        onReleased: { if (curve.dragging >= 0) { curve.dragging = -1; curve.edited(curve.draft) } }
        onCanceled: { curve.dragging = -1; curve.draft = curve.points }
    }

    Keys.onPressed: (event) => {
        if (!editable || mini || draft.length === 0) return
        const big = (event.modifiers & Qt.ShiftModifier) !== 0
        const p = draft[selected]
        if (event.key === Qt.Key_Up) { moveTo(selected, p[0], p[1] + (big ? 13 : 3)); event.accepted = true }
        else if (event.key === Qt.Key_Down) { moveTo(selected, p[0], p[1] - (big ? 13 : 3)); event.accepted = true }
        else if (event.key === Qt.Key_Right) { moveTo(selected, p[0] + (big ? 5 : 1), p[1]); event.accepted = true }
        else if (event.key === Qt.Key_Left) { moveTo(selected, p[0] - (big ? 5 : 1), p[1]); event.accepted = true }
        else if (event.key === Qt.Key_PageDown && selected < draft.length - 1) { selected++; event.accepted = true }
        else if (event.key === Qt.Key_PageUp && selected > 0) { selected--; event.accepted = true }
    }
    Keys.onReleased: (event) => {
        if (!event.isAutoRepeat && [Qt.Key_Up, Qt.Key_Down, Qt.Key_Left, Qt.Key_Right].indexOf(event.key) >= 0) edited(draft)
    }
    Accessible.role: Accessible.Slider
    Accessible.name: "Fan curve. Page up and page down pick a point, arrow keys move it."
    FocusRing { corner: 6; shown: curve.activeFocus && curve.editable && !curve.mini && curve.dragging < 0 }
}
