import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: control
    property bool on: false
    implicitWidth: 34
    implicitHeight: 20
    focusPolicy: Qt.StrongFocus
    Accessible.role: Accessible.CheckBox
    Accessible.name: text
    Accessible.checkable: true
    Accessible.checked: on
    Keys.onReturnPressed: click()
    opacity: enabled ? 1 : .45
    background: Rectangle {
        radius: height / 2 * theme.round
        color: control.on ? theme.accent : theme.button
        FocusRing { corner: 10; shown: control.visualFocus }
        Rectangle {
            width: 14; height: 14; y: 3
            radius: 7 * theme.round
            x: (control.on !== window.mirrored) ? parent.width - 17 : 3
            color: control.on ? theme.accentForeground : theme.dim
            Behavior on x { enabled: !window.reducedMotion; NumberAnimation { duration: 110 } }
        }
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
