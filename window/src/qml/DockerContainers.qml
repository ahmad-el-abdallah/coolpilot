import QtQuick
import QtQuick.Layouts
import "Docker.js" as Docker

// Every container, grouped by Compose app or as one sortable list.
Card {
    id: tab
    property var dock
    property string sortKey: "name"
    property bool sortDesc: false
    readonly property var all: dock.containers || []
    readonly property var apps: Docker.groupByApp(Docker.filtered(all, dock.filter))
    readonly property var flat: Docker.sortedAll(all, dock.filter, sortKey, sortDesc)
    readonly property var heads: [["name", "Name", 2.2], ["status", "Status", 1], ["image", "Image", 2.4], ["ports", "Ports", 2], ["", "Auto-start", .8], ["", "Actions", 2.2]]

    title: "Containers"
    subtitle: apps.length + " app(s) · " + all.length + " container(s) · " + all.filter(c => c.status === "running").length + " running"
    RowLayout {
        Layout.fillWidth: true
        spacing: 12
        Segmented { options: ["apps", "all"]; labels: ({ apps: "By app", all: "All" }); current: tab.dock.view; onPicked: v => tab.dock.setView(v) }
        Field { objectName: "docker-filter"; placeholderText: "Filter app, service, image, status…"; text: tab.dock.filter; onTextEdited: tab.dock.filter = text }
    }
    ColumnLayout {
        visible: tab.dock.view === "apps"
        Layout.fillWidth: true
        spacing: 8
        Repeater {
            model: tab.apps.length
            delegate: DockerApp {
                required property int index
                app: tab.apps[index]; dock: tab.dock
                open: dock.filter !== "" || !dock.collapsed[app.key]
            }
        }
    }
    ColumnLayout {
        visible: tab.dock.view === "all"
        Layout.fillWidth: true
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 4; Layout.rightMargin: 4
            spacing: 12
            Repeater {
                model: tab.heads.length
                delegate: Item {
                    id: head
                    required property int index
                    readonly property string key: tab.heads[index][0]
                    objectName: "sort-" + (key || "none")
                    Layout.fillWidth: true; Layout.preferredWidth: tab.heads[index][2] * 100; Layout.minimumWidth: 0
                    implicitHeight: 24
                    Words {
                        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter }
                        font.pixelSize: 12; font.weight: Font.DemiBold
                        color: tab.sortKey === head.key ? theme.foreground : theme.dim
                        text: tab.heads[head.index][1] + (tab.sortKey === head.key ? (tab.sortDesc ? "  ▼" : "  ▲") : "")
                    }
                    MouseArea {
                        anchors.fill: parent; enabled: head.key !== ""; cursorShape: Qt.PointingHandCursor
                        onClicked: { if (tab.sortKey === head.key) tab.sortDesc = !tab.sortDesc; else { tab.sortKey = head.key; tab.sortDesc = false } }
                    }
                }
            }
        }
        Repeater {
            model: tab.dock.view === "all" ? tab.flat.length : 0
            delegate: ContainerRow { required property int index; c: tab.flat[index]; dock: tab.dock }
        }
    }
    Words {
        visible: (tab.dock.view === "apps" ? tab.apps.length : tab.flat.length) === 0
        text: tab.dock.filter !== "" ? "No containers match the filter" : "No containers yet"
        color: theme.dim; Layout.alignment: Qt.AlignHCenter
    }
}
