import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T // Overlay, which Basic lacks in Qt 6.4

// Short messages at the bottom.
Item {
    id: root
    anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 22 }
    parent: T.Overlay.overlay
    z: 1000
    width: 1; height: 1

    function show(text, kind) {
        for (let i = 0; i < list.count; ++i) if (list.get(i).text === text) list.remove(i--)
        while (list.count > 2) list.remove(0)
        list.append({ text: text, kind: kind || "info" })
    }

    ListModel { id: list }
    Column {
        anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
        spacing: 8
        Repeater {
            model: list
            delegate: Rectangle {
                id: toast
                required property int index
                required property string text
                required property string kind
                width: Math.min(row.implicitWidth + 28, window.width - 32)
                height: Math.max(42, message.implicitHeight + 22)
                anchors.horizontalCenter: parent.horizontalCenter
                radius: 8 * theme.round
                color: theme.panel
                border.color: theme.outline
                Accessible.role: Accessible.AlertMessage
                Accessible.name: text
                Row {
                    id: row
                    anchors.centerIn: parent
                    spacing: 10
                    Glyph {
                        name: toast.kind === "good" ? "check" : "warning"
                        visible: toast.kind !== "info"
                        color: toast.kind === "good" ? theme.good : theme.bad
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Words {
                        id: message
                        text: toast.text; color: theme.foreground
                        width: Math.min(implicitWidth, window.width - 32 - 28 - 60)
                        wrapMode: Text.Wrap; maximumLineCount: 4
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    IconButton {
                        glyph: "close"; hint: "Close"
                        anchors.verticalCenter: parent.verticalCenter
                        onClicked: list.remove(toast.index)
                    }
                }
                HoverHandler { id: over }
                Timer { interval: toast.kind === "bad" ? 14000 : 4500; running: !over.hovered; onTriggered: list.remove(toast.index) }
            }
        }
    }
}
