import QtQuick

// A small label: "good", "warn", "info" or plain.
Rectangle {
    id: badge
    property string text
    property string tone
    readonly property color tint: tone === "good" ? theme.good : tone === "bad" ? theme.bad : tone === "warn" ? theme.warning : tone === "info" ? theme.accent : theme.dim
    implicitWidth: label.implicitWidth + 14
    implicitHeight: 20
    radius: 5 * theme.round
    color: Qt.rgba(tint.r, tint.g, tint.b, .16)
    Words { id: label; anchors.centerIn: parent; text: badge.text; font.pixelSize: 11; font.weight: Font.DemiBold; color: badge.tint }
}
