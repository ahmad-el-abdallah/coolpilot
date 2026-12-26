import QtQuick
import QtQuick.Layouts
import "Docker.js" as Docker

// Live CPU, memory, network and disk use, per app and per container.
Card {
    id: tab
    property var dock
    readonly property var apps: Docker.groupByApp(dock.containers || [])
    readonly property var statsOf: dock.statsById
    readonly property var rows: {
        const out = []
        for (const app of apps) {
            const live = app.items.map(c => statsOf[c.id]).filter(s => !!s)
            const cpu = live.reduce((t, x) => t + x.cpu_percent, 0), mem = live.reduce((t, x) => t + x.memory_usage_mb, 0)
            out.push([{ text: app.name + "  " + app.running + "/" + app.items.length + " running", tone: "" }, live.length ? cpu.toFixed(1) + "%" : "—", live.length ? Docker.mem(mem) : "—", "", "", "", ""])
            for (const c of app.items) {
                const s = statsOf[c.id], name = "    " + (c.service || c.name)
                if (!s) out.push([name, { text: c.status === "running" ? "Waiting for stats…" : "Not running" }, "", "", "", "", ""])
                else out.push([name, s.cpu_percent.toFixed(1) + "%", Docker.mem(s.memory_usage_mb) + " / " + Docker.mem(s.memory_limit_mb), s.memory_percent.toFixed(1) + "%",
                               s.network_rx_mb.toFixed(1) + " / " + s.network_tx_mb.toFixed(1), s.block_read_mb.toFixed(1) + " / " + s.block_write_mb.toFixed(1), String(s.pids)])
            }
        }
        return out
    }
    readonly property var running: apps.map(app => ({ name: app.name, items: app.items.filter(c => !!statsOf[c.id]) })).filter(a => a.items.length > 0)

    title: "Resource usage"
    subtitle: "Live stats, updated every 3 s"
    Words { visible: !tab.dock.containers || tab.dock.containers.length === 0; text: "No containers"; color: theme.dim }
    Table {
        visible: !!tab.dock.containers && tab.dock.containers.length > 0
        columns: ["Container", "CPU", "Memory", "Mem %", "Net ↓ / ↑ (MB)", "Disk ↓ / ↑ (MB)", "PIDs"]
        widths: [2.4, 1, 2.2, 1, 1.6, 1.6, .8]
        rows: tab.rows
    }
    Repeater {
        model: tab.running.length
        delegate: ColumnLayout {
            id: sparkGroup
            required property int index
            readonly property var g: tab.running[index]
            Layout.fillWidth: true
            spacing: 8
            Heading { text: sparkGroup.g.name; font.pixelSize: 14 }
            GridLayout {
                Layout.fillWidth: true
                columns: Math.max(1, Math.min(3, Math.floor(width / 260)))
                columnSpacing: 12; rowSpacing: 12
                Repeater {
                    model: sparkGroup.g.items.length
                    delegate: Card {
                        id: spark
                        required property int index
                        readonly property var c: sparkGroup.g.items[index]
                        readonly property var s: tab.statsOf[c.id]
                        readonly property var hist: tab.dock.history[c.id] || []
                        Layout.fillHeight: false
                        title: c.service || c.name
                        subtitle: s ? s.cpu_percent.toFixed(1) + "% CPU · " + s.memory_percent.toFixed(1) + "% memory" : ""
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12
                            ColumnLayout {
                                Layout.fillWidth: true; Layout.preferredWidth: 1
                                Words { text: "CPU"; color: theme.dim; font.pixelSize: 11 }
                                Sparkline { Layout.fillWidth: true; values: spark.hist.map(h => h.cpu); maxValue: 100; color: theme.warning }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true; Layout.preferredWidth: 1
                                Words { text: "Memory"; color: theme.dim; font.pixelSize: 11 }
                                Sparkline { Layout.fillWidth: true; values: spark.hist.map(h => h.mem); maxValue: 100; color: theme.accent }
                            }
                        }
                    }
                }
            }
        }
    }
}
