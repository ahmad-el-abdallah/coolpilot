import QtQuick
import QtQuick.Layouts
import "Vms.js" as Vms

// The settings a machine has in common, whether it is there already or about to be made. `values` holds them and
// `changed(key, value)` asks for a new one; `locked` greys out what only changes while it is off.
ColumnLayout {
    id: root
    property var values: ({})
    property var host: ({})
    property bool locked: false
    property bool existing: false
    signal changed(string key, var value)
    function snapBack() { for (const s of [memory, cpus, vram]) s.snapBack() }

    Layout.fillWidth: true
    spacing: 4

    SettingRow {
        label: "Memory"; help: root.host.memory ? "This computer has " + Vms.gb(root.host.memory) + ", " + Vms.gb(root.host.memory_free) + " free now." : ""
        ValueSlider {
            id: memory
            objectName: "vm-memory"
            from: 512; to: Math.max(1024, Math.floor((root.host.memory || 1024) / 256) * 256); stepSize: 256
            value: root.values.memory || 0; format: Vms.gb; locked: root.locked
            onCommitted: (v) => root.changed("memory", v)
        }
    }
    SettingRow {
        label: "Processors"; help: root.host.cores ? "Half of the " + root.host.cores + " cores is a good choice." : ""
        ValueSlider {
            id: cpus
            objectName: "vm-cpus"
            from: 1; to: root.host.threads || 1
            value: root.values.cpus || 0; locked: root.locked
            onCommitted: (v) => root.changed("cpus", v)
        }
    }
    SettingRow {
        label: "Video memory"; help: "128 MB is enough for a full-size screen."
        ValueSlider {
            id: vram
            from: 16; to: 256; stepSize: 16
            value: root.values.vram || 0; format: (v) => v + " MB"; locked: root.locked
            onCommitted: (v) => root.changed("vram", v)
        }
    }
    SettingRow {
        label: "Crash protection"; help: "Protected: the machine runs apart from its window, so a crash of the window can't stop it."
        Segmented {
            objectName: "vm-frontend"
            options: ["separate", "gui", "headless"]; labels: Vms.FRONTENDS; current: root.values.frontend; locked: root.locked
            onPicked: (v) => root.changed("frontend", v)
        }
    }
    SettingRow {
        label: "Sound"
        Select { options: ["pulse", "default", "alsa", "null"]; labels: Vms.AUDIO; current: root.values.audio; custom: Vms.AUDIO[root.values.audio] || String(root.values.audio || ""); enabled: !root.locked; onPicked: (v) => root.changed("audio", v) }
    }
    SettingRow {
        label: "Network"; help: "NAT: internet through this computer. Bridged: its own address on your network."
        Segmented { options: ["nat", "bridged", "none"]; labels: Vms.NETWORKS; current: root.values.network; locked: root.locked; onPicked: (v) => root.changed("network", v) }
        Select {
            visible: root.values.network === "bridged" && (root.host.adapters || []).length > 1
            options: root.host.adapters || []; current: root.values.adapter; custom: root.values.adapter || "Network card"; enabled: !root.locked
            onPicked: (v) => root.changed("adapter", v)
        }
    }
    SettingRow {
        visible: root.existing
        label: "Graphics"; help: "VMSVGA suits Linux, VBoxSVGA suits Windows."
        Select { options: ["vmsvga", "vboxsvga", "vboxvga"]; labels: Vms.GRAPHICS; current: root.values.graphics; custom: String(root.values.graphics || ""); enabled: !root.locked; onPicked: (v) => root.changed("graphics", v) }
    }
    SettingRow {
        visible: root.existing
        label: "3D acceleration"
        Toggle { objectName: "vm-3d"; on: root.values.accelerate3d === true; text: "3D acceleration"; enabled: !root.locked; onClicked: root.changed("accelerate3d", !on) }
    }
    Repeater {
        model: root.risks.length
        delegate: Banner {
            required property int index
            Paragraph { width: Math.min(implicitWidth, parent.width); text: root.risks[index] || ""; color: theme.foreground; font.pixelSize: 13 }
        }
    }
    readonly property var risks: Vms.warnings(values, host.memory ? host : null, !existing || !locked)
}
