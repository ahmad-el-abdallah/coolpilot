import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// One line of text to type into.
TextField {
    id: field
    Layout.fillWidth: true
    implicitHeight: 30
    font.pixelSize: 14
    color: theme.foreground
    placeholderTextColor: theme.dim
    selectionColor: theme.accent
    selectedTextColor: theme.accentForeground
    selectByMouse: true
    background: Rectangle { radius: 6 * theme.round; color: theme.button; border.color: field.activeFocus ? theme.accent : "transparent" }
}
