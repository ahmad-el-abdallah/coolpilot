import QtQuick
import QtQuick.Layouts
import "Docker.js" as Docker

// One container in the list. Clicking the row opens its drawer; the switch and the buttons do their own thing.
Item {
    id: row
    property var c
    property var dock
    property bool grouped: false         // inside an app: the service first
    readonly property bool busy: dock.busyKey === c.id || dock.busyKey === "app:" + (c.project || "__standalone__")
    readonly property var widths: [2.2, 1, 2.4, 2, .8, 2.2]
    implicitHeight: 44
    Layout.fillWidth: true

    Rectangle { width: parent.width; height: 1; color: theme.line }
    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: row.dock.openContainer(row.c) }
    RowLayout {
        anchors { fill: parent; leftMargin: 4; rightMargin: 4 }
        spacing: 12
        ColumnLayout {
            Layout.fillWidth: true; Layout.preferredWidth: row.widths[0] * 100; Layout.minimumWidth: 0
            spacing: 0
            RowLayout {
                spacing: 6
                Words { text: row.grouped ? (row.c.service || row.c.name) : row.c.name; color: theme.foreground; font.weight: Font.DemiBold; Layout.fillWidth: true }
                Badge { visible: !!row.c.oneoff; text: "one-off"; tone: "info" }
            }
            Words { visible: row.grouped && !!row.c.service && row.c.service !== row.c.name; text: row.c.name; color: theme.dim; font.pixelSize: 11; font.family: monoFont; Layout.fillWidth: true }
        }
        Item {
            Layout.preferredWidth: row.widths[1] * 100; Layout.fillWidth: true; Layout.minimumWidth: 0; implicitHeight: 20
            Badge { text: row.c.status; tone: Docker.STATUS_TONE[row.c.status] || "info" }
        }
        Words { text: row.c.image; font.family: monoFont; font.pixelSize: 12; color: theme.body; Layout.fillWidth: true; Layout.preferredWidth: row.widths[2] * 100; Layout.minimumWidth: 0 }
        Words { text: row.c.ports.length ? row.c.ports.join(", ") : "—"; font.family: monoFont; font.pixelSize: 12; color: theme.body; Layout.fillWidth: true; Layout.preferredWidth: row.widths[3] * 100; Layout.minimumWidth: 0 }
        Item {
            Layout.preferredWidth: row.widths[4] * 100; Layout.fillWidth: true; Layout.minimumWidth: 0; implicitHeight: 20
            Toggle { objectName: "autostart"; on: row.c.restart_policy !== "no"; text: "Auto-start " + row.c.name; enabled: !row.busy; onClicked: row.dock.setAutostart(row.c, !on) }
        }
        Item {
            Layout.preferredWidth: row.widths[5] * 100; Layout.fillWidth: true; Layout.minimumWidth: 0; implicitHeight: 28
            ContainerActions { anchors.right: parent.right; c: row.c; busy: row.busy; onAction: name => row.dock.containerAction(name, row.c) }
        }
    }
}
