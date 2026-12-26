import QtQuick
import QtQuick.Layouts

Card {
    id: tab
    property var dock
    property string name: ""
    readonly property var builtIn: ["bridge", "host", "none"]
    title: "Networks"
    subtitle: dock.networks.length + " network(s)"
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Field { objectName: "network-name"; Layout.maximumWidth: 300; placeholderText: "New network name"; text: tab.name; onTextEdited: tab.name = text; onAccepted: create.clicked() }
        AppButton { id: create; objectName: "network-create"; text: tab.dock.busyKey === "create-net" ? "Creating…" : "Create network"; primary: true; enabled: tab.dock.busyKey !== "create-net" && tab.name.trim() !== ""; onClicked: tab.dock.createNetwork(tab.name.trim(), () => tab.name = "") }
        Item { Layout.fillWidth: true }
    }
    Table {
        columns: ["Name", "ID", "Driver", "Scope", "Containers", ""]
        widths: [2, 1.6, 1, 1, 1, 1]
        rows: tab.dock.networks.map(n => [n.name, { text: n.id, mono: true }, { text: n.driver, mono: true }, { text: n.scope, mono: true }, { text: String(n.containers.length), mono: true },
                                          tab.builtIn.indexOf(n.name) >= 0 ? "built-in" : { text: "Remove", link: true }])
        onLinked: (row, col) => tab.dock.removeNetwork(tab.dock.networks[row])
    }
    Words { visible: tab.dock.networks.length === 0; text: "No networks"; color: theme.dim }
}
