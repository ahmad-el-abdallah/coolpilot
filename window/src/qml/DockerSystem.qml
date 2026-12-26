import QtQuick
import QtQuick.Layouts
import "Docker.js" as Docker

// The disk space Docker uses, and clearing what is unused.
ColumnLayout {
    id: tab
    property var dock
    readonly property var df: dock.df
    readonly property var kinds: [["containers", "Stopped containers"], ["images", "Unused images"], ["networks", "Unused networks"], ["volumes", "Unused volumes"], ["builder", "Build cache"]]
    Layout.fillWidth: true
    spacing: 14

    GridLayout {
        Layout.fillWidth: true
        columns: width > 700 ? 4 : 2
        columnSpacing: 12; rowSpacing: 12
        Card { title: "Images"; Stat { label: "Disk used"; value: Docker.formatBytes(tab.df ? tab.df.images_size : 0); sub: tab.df && tab.df.images !== undefined ? tab.df.images + " image(s)" : "" } }
        Card { title: "Containers"; Stat { label: "Writable layers"; value: Docker.formatBytes(tab.df ? tab.df.containers_size : 0); sub: tab.df && tab.df.containers !== undefined ? tab.df.containers + " container(s)" : "" } }
        Card { title: "Volumes"; Stat { label: "Disk used"; value: Docker.formatBytes(tab.df ? tab.df.volumes_size : 0); sub: tab.df && tab.df.volumes !== undefined ? tab.df.volumes + " volume(s)" : "" } }
        Card { title: "Build cache"; Stat { label: "Disk used"; value: Docker.formatBytes(tab.df ? tab.df.build_cache_size : 0); sub: tab.df && tab.df.build_cache !== undefined ? tab.df.build_cache + " entr" + (tab.df.build_cache === 1 ? "y" : "ies") : "" } }
    }
    Card {
        title: "Clean up"
        subtitle: "Remove unused Docker data to free disk space"
        Repeater {
            model: tab.kinds.length
            delegate: RowLayout {
                required property int index
                readonly property string key: tab.kinds[index][0]
                Layout.fillWidth: true
                spacing: 10
                Toggle { objectName: "prune-" + key; on: tab.dock.prune[key]; text: tab.kinds[index][1]; onClicked: tab.dock.setPrune(key, !on) }
                Words { text: tab.kinds[index][1]; color: theme.body }
            }
        }
        AppButton { objectName: "prune"; text: tab.dock.busyKey === "prune" ? "Pruning…" : "Prune now"; glyph: "trash"; danger: true; enabled: tab.dock.busyKey !== "prune"; Layout.alignment: Qt.AlignLeft; onClicked: tab.dock.askPrune() }
    }
}
