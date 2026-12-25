import QtQuick
import QtQuick.Controls.Basic

ScrollBar {
    id: bar
    policy: size < 1 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
    implicitWidth: 9
    padding: 2
    contentItem: Rectangle { implicitWidth: 5; radius: 3 * theme.round; color: bar.pressed || bar.hovered ? theme.dim : theme.outline; opacity: bar.active ? 1 : .6 }
    background: null
}
