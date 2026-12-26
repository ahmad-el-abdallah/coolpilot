import QtQuick
import QtQuick.Controls.Basic

Rectangle {
    id: side
    width: window.narrow ? 60 : 224
    color: theme.side

    Rectangle { width: 1; color: theme.line; anchors { right: parent.right; top: parent.top; bottom: parent.bottom } }

    Item {
        id: brand
        height: 56
        anchors { left: parent.left; right: parent.right; top: parent.top }
        Image {
            id: logo
            source: "qrc:/coolpilot.svg"
            sourceSize: Qt.size(28, 28)
            width: 28; height: 28
            x: window.narrow ? 16 : 20
            anchors.verticalCenter: parent.verticalCenter
        }
        Heading { visible: !window.narrow; text: "CoolPilot"; font.pixelSize: 16; anchors { left: logo.right; leftMargin: 10; verticalCenter: parent.verticalCenter } }
    }

    Flickable {
        anchors { left: parent.left; right: parent.right; top: brand.bottom; bottom: parent.bottom }
        contentHeight: list.implicitHeight + 24
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: Scroller {}
        Column {
            id: list
            x: 10; y: 4
            width: side.width - 21
            spacing: 2
            Accessible.role: Accessible.List
            Accessible.name: "Pages"
            NavRow { width: list.width; glyph: "search"; text: "Search"; count: window.narrow ? "" : "Ctrl K"; onClicked: window.openSearch() }
            Repeater {
                model: window.sections
                delegate: Column {
                    id: group
                    required property var modelData
                    required property int index
                    width: list.width
                    spacing: 2
                    Item {
                        width: parent.width; height: window.narrow ? (group.index === 0 ? 0 : 10) : (group.index === 0 ? 0 : 28)
                        Words { visible: !window.narrow && group.index > 0; text: group.modelData.name; color: theme.dim; font.pixelSize: 12; anchors { left: parent.left; leftMargin: 10; bottom: parent.bottom; bottomMargin: 4 } }
                    }
                    Repeater {
                        model: group.modelData.pages
                        delegate: NavRow {
                            required property var modelData
                            width: group.width
                            glyph: modelData.glyph
                            text: modelData.label
                            on: window.page === modelData.id
                            onClicked: window.go(modelData.id)
                        }
                    }
                }
            }
        }
    }
}
