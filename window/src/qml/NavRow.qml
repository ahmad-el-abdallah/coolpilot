import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: row
    property string glyph
    property string count
    property color countColor: theme.dim
    property bool on: false
    implicitHeight: 34
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    Accessible.role: Accessible.ListItem
    Accessible.name: count ? text + ", " + count : text
    Keys.onReturnPressed: click()
    Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus(Qt.BacktabFocusReason)
    Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)
    background: Rectangle {
        radius: 7 * theme.round
        color: row.on ? theme.button : row.hovered ? theme.panel : "transparent"
        FocusRing { corner: 7; shown: row.visualFocus }
    }
    contentItem: Item {
        Glyph {
            id: icon
            name: row.glyph; size: 17
            color: row.on ? theme.accent : theme.dim
            x: window.mirrored ? parent.width - width - 10 : 10
            anchors.verticalCenter: parent.verticalCenter
        }
        Words {
            visible: !window.narrow
            text: row.text
            color: row.on ? theme.foreground : theme.body
            font.weight: row.on ? Font.Medium : Font.Normal
            anchors { left: icon.right; leftMargin: 11; right: number.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
        }
        Words {
            id: number
            visible: !window.narrow
            text: row.count; color: row.countColor
            anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
        }
        Rectangle { // the count has no room, but what needs a look still shows
            visible: window.narrow && row.count !== "" && row.countColor === theme.warning
            width: 7; height: 7; radius: 4; color: theme.warning
            anchors { right: parent.right; top: parent.top; margins: 5 }
        }
    }
    Tip { text: row.count ? row.text + ", " + row.count : row.text; shown: window.narrow && (row.hovered || row.visualFocus) }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
