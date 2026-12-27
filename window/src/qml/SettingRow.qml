import QtQuick
import QtQuick.Layouts

// A line with the name and what it does at the left, and the control at the right. Below 640 px
// the control moves under the text.
Item {
    id: row
    property string label
    property string help
    property string link              // a small action under the text, such as "reset to default (80 W)"
    default property alias control: holder.data
    signal linked()

    Layout.fillWidth: true
    implicitHeight: grid.implicitHeight + 12

    function flash() { glow.opacity = 1; fade.restart() }
    Rectangle {
        id: glow
        anchors.fill: parent
        radius: 8 * theme.round
        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, .16)
        opacity: 0
        NumberAnimation on opacity { id: fade; running: false; from: 1; to: 0; duration: window.reducedMotion ? 0 : 1600 }
    }

    GridLayout {
        id: grid
        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter }
        columns: row.width > 640 ? 2 : 1
        columnSpacing: 24; rowSpacing: 8
        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            spacing: 2
            Words { text: row.label; color: theme.foreground; font.weight: Font.Medium; Layout.fillWidth: true; elide: Text.ElideNone; wrapMode: Text.Wrap }
            Words { text: row.help; visible: text !== ""; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true; elide: Text.ElideNone; wrapMode: Text.Wrap }
            AppButton {
                visible: row.link !== ""
                flat: true; implicitHeight: 22; leftPadding: 0; font.pixelSize: 12; font.weight: Font.Normal
                ink: hovered ? theme.foreground : theme.accent
                text: row.link
                onClicked: row.linked()
            }
        }
        ColumnLayout {
            id: holder
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop | (row.width > 640 ? Qt.AlignRight : Qt.AlignLeft)
            spacing: 8
        }
    }
}
