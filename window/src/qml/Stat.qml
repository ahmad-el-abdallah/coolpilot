import QtQuick
import QtQuick.Layouts

// One reading: what it is, its value, and a small note under it.
ColumnLayout {
    property string label
    property string value
    property string sub
    property string tone // "good", "warn", "bad" or nothing
    Layout.fillWidth: true
    Layout.preferredWidth: 1
    Layout.alignment: Qt.AlignTop
    spacing: 1
    Words { text: parent.label; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
    Words { text: parent.value; font.pixelSize: 19; font.weight: Font.DemiBold; Layout.fillWidth: true
            color: parent.tone === "bad" ? theme.bad : parent.tone === "warn" ? theme.warning : parent.tone === "good" ? theme.good : theme.foreground }
    Words { text: parent.sub; visible: text !== ""; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
}
