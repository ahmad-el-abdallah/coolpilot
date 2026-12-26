import QtQuick
import QtQuick.Layouts
import "Docker.js" as Docker

// One Compose app: its state, start/restart/stop for all of it, and its containers.
ColumnLayout {
    id: group
    property var app
    property var dock
    property bool open: true
    readonly property int total: app.items.length
    readonly property string tone: app.running === total ? "good" : app.running === 0 ? "bad" : "warn"
    readonly property bool busy: dock.busyKey === "app:" + app.key
    readonly property bool canStart: app.items.some(Docker.canStart)
    readonly property bool canStop: app.running + app.restarting > 0
    Layout.fillWidth: true
    spacing: 0

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 46
        radius: 8 * theme.round
        color: theme.button
        Accessible.role: Accessible.Button
        Accessible.name: group.app.name
        Accessible.expanded: group.open
        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: group.dock.toggleGroup(group.app.key) }
        RowLayout {
            anchors { fill: parent; leftMargin: 12; rightMargin: 10 }
            spacing: 10
            Glyph { name: group.open ? "down" : "right"; color: theme.dim; size: 14 }
            Dot { level: group.tone === "good" ? 3 : group.tone === "bad" ? 2 : 1 }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Words { text: group.app.name; color: theme.foreground; font.weight: Font.DemiBold; Layout.fillWidth: true }
                Words { visible: group.app.dir !== ""; text: group.app.dir; color: theme.dim; font.pixelSize: 11; font.family: monoFont; elide: Text.ElideMiddle; Layout.fillWidth: true }
            }
            Badge { text: group.app.running + "/" + group.total + " running"; tone: group.tone }
            Badge { visible: group.app.restarting > 0; text: group.app.restarting + " restarting"; tone: "warn" }
            IconButton { objectName: "app-start"; glyph: "play"; primary: true; hint: "Start all in " + group.app.name; enabled: group.canStart && !group.busy; onClicked: group.dock.groupAction(group.app, "start") }
            IconButton { objectName: "app-restart"; glyph: "restart"; hint: "Restart all in " + group.app.name; enabled: group.canStop && !group.busy; onClicked: group.dock.groupAction(group.app, "restart") }
            IconButton { objectName: "app-stop"; glyph: "stop"; hint: "Stop all in " + group.app.name; enabled: group.canStop && !group.busy; onClicked: group.dock.groupAction(group.app, "stop") }
        }
    }
    Repeater {
        model: group.open ? group.app.items.length : 0
        delegate: ContainerRow { required property int index; c: group.app.items[index]; dock: group.dock; grouped: true }
    }
}
