import QtQuick
import QtQuick.Window

// The big number on each display for "Identify" (Displays page), shown for a few seconds. One see-through, click-through window per sign,
// full screen on the display whose corner is nearest to the sign's position (some desktops count positions a little differently).
Item {
    id: root
    property var signs: []
    property int seconds: 3
    property var shown: []

    function show(list) {
        hide()
        const made = []
        for (const sign of list) {
            const screens = Qt.application.screens
            if (screens.length === 0) break
            let best = screens[0], distance = Infinity
            for (const s of screens) {
                const d = Math.abs(s.virtualX - sign.x) + Math.abs(s.virtualY - sign.y)
                if (d < distance) { distance = d; best = s }
            }
            const w = sign_.createObject(root, { screen: best, text: sign.text })
            made.push(w)
        }
        shown = made
        gone.restart()
    }
    function hide() {
        for (const w of shown) w.destroy()
        shown = []
    }

    Timer { id: gone; interval: root.seconds * 1000; onTriggered: root.hide() }

    Component {
        id: sign_
        Window {
            id: sign
            property string text
            visible: true
            visibility: Window.FullScreen
            color: "transparent"
            title: "CoolPilot display number"
            flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.WindowTransparentForInput | Qt.WindowDoesNotAcceptFocus
            Rectangle {
                anchors.left: parent.left; anchors.bottom: parent.bottom
                anchors.leftMargin: 48; anchors.bottomMargin: 48
                width: label.implicitWidth + 128; height: label.implicitHeight + 48
                radius: 16; color: Qt.rgba(20 / 255, 22 / 255, 28 / 255, 0.94)
                Text { id: label; anchors.centerIn: parent; text: sign.text; color: "white"; font.pixelSize: 120; font.bold: true }
            }
        }
    }
}
