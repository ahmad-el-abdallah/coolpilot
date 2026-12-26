import QtQuick
import QtQuick.Layouts
import "Docker.js" as Docker

Card {
    id: tab
    property var dock
    property string name: ""
    title: "Volumes"
    subtitle: dock.volumes.length + " volume(s)"
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Field { objectName: "volume-name"; Layout.maximumWidth: 300; placeholderText: "New volume name"; text: tab.name; onTextEdited: tab.name = text; onAccepted: create.clicked() }
        AppButton { id: create; objectName: "volume-create"; text: tab.dock.busyKey === "create-vol" ? "Creating…" : "Create volume"; primary: true; enabled: tab.dock.busyKey !== "create-vol" && tab.name.trim() !== ""; onClicked: tab.dock.createVolume(tab.name.trim(), () => tab.name = "") }
        Item { Layout.fillWidth: true }
    }
    Table {
        columns: ["Name", "Driver", "Mountpoint", "Size", ""]
        widths: [2, 1, 3, 1, 1]
        rows: tab.dock.volumes.map(v => [v.name.length > 24 ? v.name.slice(0, 12) + "…" : v.name, { text: v.driver, mono: true }, { text: v.mountpoint, mono: true, elide: true },
                                         { text: v.size_mb ? Docker.mem(v.size_mb) : "—", mono: true }, { text: "Remove", link: true }])
        onLinked: (row, col) => tab.dock.removeVolume(tab.dock.volumes[row].name)
    }
    Words { visible: tab.dock.volumes.length === 0; text: "No volumes"; color: theme.dim }
}
