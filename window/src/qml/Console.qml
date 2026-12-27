import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Lines of fixed-width text in a box that scrolls once it is taller than `maxHeight`.
Rectangle {
    id: box
    property string text
    property real maxHeight: 220
    Layout.fillWidth: true
    implicitHeight: Math.min(body.contentHeight + 24, maxHeight)
    radius: 8 * theme.round
    color: theme.background
    border.color: theme.line
    Flickable {
        id: view
        anchors { fill: parent; margins: 12 }
        contentWidth: width
        contentHeight: body.contentHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: Scroller {}
        Text {
            id: body
            width: view.width
            text: box.text.replace(/\u001b\[[0-9;?]*[A-Za-z]/g, "")   // an installer's colour codes
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
            color: theme.body
            font.family: monoFont; font.pixelSize: 12
        }
    }
}
