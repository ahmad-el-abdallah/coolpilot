import QtQuick

// Shows where the keyboard is.
Rectangle {
    property real corner: 7
    property bool shown: parent.visualFocus === true
    anchors.fill: parent
    anchors.margins: -2
    radius: (corner + 2) * theme.round
    color: "transparent"
    border.color: theme.accent
    border.width: 2
    visible: shown
}
