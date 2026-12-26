import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A framed block: a title, a quiet note, one small link, and what goes inside.
Rectangle {
    id: card
    property string title
    property string subtitle
    property string link          // the small action at the right, such as "tune →"
    property bool accented: false // a quiet accent frame, for what is on
    default property alias content: body.data
    signal linked()

    Layout.fillWidth: true
    Layout.preferredWidth: 1   // cards in a row share it equally, whatever they hold
    Layout.minimumWidth: 0
    Layout.fillHeight: true   // cards in a row are as tall as the tallest
    implicitHeight: column.implicitHeight + 32
    radius: 10 * theme.round
    color: theme.panel
    border.color: card.accented ? theme.accent : theme.line

    ColumnLayout {
        id: column
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
        spacing: 12
        RowLayout {
            visible: card.title !== ""
            Layout.fillWidth: true
            spacing: 8
            Heading { text: card.title; font.pixelSize: 15 }
            Words { text: card.subtitle; visible: text !== ""; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
            Item { Layout.fillWidth: card.subtitle === "" }
            AppButton { visible: card.link !== ""; flat: true; implicitHeight: 24; leftPadding: 6; rightPadding: 6; ink: hovered ? theme.foreground : theme.dim; font.weight: Font.Normal; text: card.link; onClicked: card.linked() }
        }
        ColumnLayout { id: body; Layout.fillWidth: true; spacing: 12 }
    }
}
