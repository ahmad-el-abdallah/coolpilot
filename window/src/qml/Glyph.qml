import QtQuick
import QtQuick.Window

// One of Vibe's own line icons, in any colour.
Image {
    property string name
    property color color: theme.body
    property int size: 16

    function hex(c) { const s = String(c); return s.length === 9 ? s.slice(3) : s.slice(1) }

    width: size
    height: size
    source: name ? "image://icon/" + name + "/" + hex(color) : ""
    sourceSize: Qt.size(Math.ceil(size * Screen.devicePixelRatio), Math.ceil(size * Screen.devicePixelRatio))
    opacity: color.a
}
