import QtQuick
import QtQuick.Layouts
import "Docker.js" as Docker

Card {
    id: tab
    property var dock
    property string name: ""
    title: "Images"
    subtitle: dock.images.length + " image(s)"
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Field { objectName: "pull-name"; Layout.maximumWidth: 400; placeholderText: "Image to pull, e.g. nginx:alpine"; text: tab.name; onTextEdited: tab.name = text; onAccepted: pull.clicked() }
        AppButton { id: pull; objectName: "pull"; text: tab.dock.busyKey === "pull" ? "Pulling…" : "Pull image"; primary: true; enabled: tab.dock.busyKey !== "pull" && tab.name.trim() !== ""; onClicked: tab.dock.pullImage(tab.name.trim(), () => tab.name = "") }
        Item { Layout.fillWidth: true }
    }
    Table {
        columns: ["Repository:Tag", "ID", "Size", "Created", ""]
        widths: [3, 1.6, 1, 1.4, 1]
        rows: tab.dock.images.map(i => [{ text: i.repo_tags.join(", "), mono: true }, { text: i.id, mono: true }, { text: Docker.mem(i.size_mb), mono: true }, { text: i.created, mono: true }, { text: "Remove", link: true }])
        onLinked: (row, col) => tab.dock.removeImage(tab.dock.images[row])
    }
    Words { visible: tab.dock.images.length === 0; text: "No images"; color: theme.dim }
}
