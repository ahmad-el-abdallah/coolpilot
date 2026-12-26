import QtQuick
import QtQuick.Controls.Basic

ToolTip {
    id: tip
    property bool shown: false
    visible: shown && text !== ""
    delay: 500
    padding: 7
    contentItem: Words { text: tip.text; color: theme.foreground; font.pixelSize: 12; wrapMode: Text.Wrap }
    background: Rectangle { color: theme.panel; border.color: theme.outline; radius: 6 * theme.round }
}
