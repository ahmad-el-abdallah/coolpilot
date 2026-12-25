import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A page the window doesn't have yet: the web page still does, so nothing is out of reach.
Item {
    property string pageId
    property string title
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 460)
        spacing: 10
        Heading { text: title; font.pixelSize: 22; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
        Words { text: "This page isn't in the new window yet. It works in the browser."; color: theme.dim; Layout.fillWidth: true; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter }
        AppButton { text: "Open in the browser"; glyph: "external"; primary: true; Layout.alignment: Qt.AlignHCenter; onClicked: Qt.openUrlExternally(client.pageUrl(pageId)) }
    }
}
