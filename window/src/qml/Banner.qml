import QtQuick
import QtQuick.Layouts

// A line that wants a look: red when something is broken, yellow when it is worth knowing.
Rectangle {
    id: banner
    property string tone: "warn"   // "warn", "bad" or "info"
    default property alias content: row.data
    Layout.fillWidth: true
    implicitHeight: row.implicitHeight + 24
    radius: 8 * theme.round
    color: Qt.rgba(tint.r, tint.g, tint.b, .1)
    border.color: Qt.rgba(tint.r, tint.g, tint.b, .45)
    readonly property color tint: tone === "bad" ? theme.bad : tone === "info" ? theme.accent : theme.warning
    Flow {
        id: row
        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 14 }
        spacing: 10
    }
}
