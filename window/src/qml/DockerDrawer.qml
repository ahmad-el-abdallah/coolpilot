import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "Docker.js" as Docker

// Everything about one container: overview, settings, network, storage, limits, logs and a command box.
Sheet {
    id: drawer
    property var dock
    sheetWidth: 820
    // The details stay until other ones arrive, so nothing below ever reads from nothing.
    readonly property var d: dock.details
    readonly property bool ready: !!d && !!dock.container && d.id === dock.container.id
    readonly property var tabs: ["overview", "config", "network", "storage", "resources", "logs", "exec"]
    readonly property var labels: ({ overview: "Overview", config: "Config", network: "Network", storage: "Storage", resources: "Resources", logs: "Logs", exec: "Exec" })
    property var limits: ({})
    property string limitsFor
    onAboutToShow: dock.drawerTab = "overview"
    onClosed: { limitsFor = ""; dock.closeContainer() }

    function resetLimits() {
        const r = d.resources
        limits = { cpus: "", memory: "", memory_swap: "", cpuset_cpus: r.cpuset_cpus || "", cpu_shares: String(r.cpu_shares), blkio_weight: String(r.blkio_weight) }
    }
    function setLimit(key, value) { const l = Object.assign({}, limits); l[key] = value; limits = l }
    onDChanged: if (d && limitsFor !== d.id) { resetLimits(); limitsFor = d.id }

    RowLayout {
        Layout.fillWidth: true
        spacing: 10
        Heading { text: drawer.dock.container ? drawer.dock.container.name : ""; font.pixelSize: 18 }
        Words { text: drawer.dock.container ? drawer.dock.container.id.slice(0, 12) : ""; color: theme.dim; font.family: monoFont; font.pixelSize: 12; Layout.fillWidth: true }
        IconButton { objectName: "drawer-close"; glyph: "close"; hint: "Close"; onClicked: drawer.close() }
    }
    Segmented { objectName: "drawer-tabs"; options: drawer.tabs; labels: drawer.labels; current: drawer.dock.drawerTab; onPicked: v => drawer.dock.drawerTab = v }

    Words { visible: !drawer.ready; text: "Loading…"; color: theme.dim }
    Loader {
        active: drawer.ready
        Layout.fillWidth: true
        sourceComponent: ColumnLayout {
            id: content
            readonly property var d: drawer.d
            readonly property var mounts: (d && d.mounts) || []
            readonly property var ref: ({ id: d.id, name: d.name })
            readonly property bool busy: drawer.dock.busyKey === d.id
            width: parent ? parent.width : 0
            spacing: 12

            // overview
            ColumnLayout {
                visible: drawer.dock.drawerTab === "overview"
                Layout.fillWidth: true
                spacing: 12
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    ColumnLayout {
                        Layout.fillWidth: true; Layout.preferredWidth: 1
                        Words { text: "Status"; color: theme.dim; font.pixelSize: 12 }
                        Badge { text: content.d.status; tone: Docker.STATUS_TONE[content.d.status] || "info" }
                    }
                    Stat { label: "Exit code"; value: String(content.d.exit_code) }
                    Stat { label: "Created"; value: content.d.created }
                    Stat { label: "Started"; value: content.d.started_at }
                }
                Heading { text: "Now"; font.pixelSize: 14 }
                Flow {
                    Layout.fillWidth: true
                    spacing: 8
                    AppButton { visible: content.d.status === "running"; objectName: "ov-pause"; text: "Pause"; glyph: "pause"; enabled: !content.busy; onClicked: drawer.dock.containerAction("pause", content.ref) }
                    AppButton { visible: content.d.status === "running"; objectName: "ov-restart"; text: "Restart"; glyph: "restart"; enabled: !content.busy; onClicked: drawer.dock.containerAction("restart", content.ref) }
                    AppButton { visible: content.d.status === "running"; objectName: "ov-stop"; text: "Stop"; glyph: "stop"; enabled: !content.busy; onClicked: drawer.dock.containerAction("stop", content.ref) }
                    AppButton { visible: content.d.status === "paused"; text: "Resume"; glyph: "play"; primary: true; enabled: !content.busy; onClicked: drawer.dock.containerAction("unpause", content.ref) }
                    AppButton { visible: content.d.status !== "running" && content.d.status !== "paused"; text: "Start"; glyph: "play"; primary: true; enabled: !content.busy; onClicked: drawer.dock.containerAction("start", content.ref) }
                    AppButton { objectName: "ov-remove"; text: "Remove"; glyph: "trash"; danger: true; enabled: !content.busy; onClicked: drawer.dock.containerAction("remove", content.ref) }
                }
                Heading { text: "On boot"; font.pixelSize: 14 }
                RowLayout {
                    spacing: 10
                    Toggle { on: content.d.restart_policy !== "no"; text: "Auto-start"; enabled: !content.busy; onClicked: drawer.dock.setAutostart(content.ref, !on) }
                    Words { text: "Start automatically when Docker starts"; color: theme.body }
                }
                RowLayout {
                    spacing: 10
                    Words { text: "Restart policy"; color: theme.dim; font.pixelSize: 12 }
                    Select {
                        options: ["no", "always", "unless-stopped", "on-failure"]
                        labels: ({ "no": "No restart", "always": "Always", "unless-stopped": "Unless stopped", "on-failure": "On failure" })
                        current: content.d.restart_policy || "no"
                        enabled: !content.busy
                        onPicked: v => drawer.dock.setPolicy(content.ref, v)
                    }
                    Words { text: "restarted " + content.d.restart_count + "×"; color: theme.dim; font.pixelSize: 12 }
                }
            }

            // config
            ColumnLayout {
                visible: drawer.dock.drawerTab === "config"
                Layout.fillWidth: true
                spacing: 8
                Heading { text: "Environment variables"; font.pixelSize: 14 }
                Console { text: content.d.env.length ? content.d.env.join("\n") : "None"; maxHeight: 180 }
                Heading { text: "Labels"; font.pixelSize: 14 }
                Console { text: Object.keys(content.d.labels).length ? Object.keys(content.d.labels).map(k => k + ": " + content.d.labels[k]).join("\n") : "None"; maxHeight: 180 }
                Heading { text: "Command"; font.pixelSize: 14 }
                Console { text: ((content.d.entrypoint && content.d.entrypoint.length ? content.d.entrypoint.join(" ") + " " : "") + (content.d.cmd || []).join(" ")) || "—" }
                Heading { text: "Working directory"; font.pixelSize: 14 }
                Console { text: content.d.working_dir || "/" }
                Heading { text: "User"; font.pixelSize: 14 }
                Console { text: content.d.user || "root" }
            }

            // network
            ColumnLayout {
                visible: drawer.dock.drawerTab === "network"
                Layout.fillWidth: true
                spacing: 8
                Heading { text: "Networks"; font.pixelSize: 14 }
                Repeater {
                    model: Object.keys((content.d && content.d.networks) || {})
                    delegate: Card {
                        id: net
                        required property string modelData
                        readonly property var n: ((content.d && content.d.networks) || {})[modelData] || ({})
                        Layout.fillHeight: false
                        title: modelData
                        RowLayout {
                            Layout.fillWidth: true
                            Stat { label: "IP"; value: net.n.ip || "—" }
                            Stat { label: "Gateway"; value: net.n.gateway || "—" }
                            Stat { label: "MAC"; value: net.n.mac || "—" }
                        }
                    }
                }
                Heading { text: "Ports"; font.pixelSize: 14 }
                Console { text: content.d.ports.length ? content.d.ports.join("\n") : "No ports published"; maxHeight: 140 }
            }

            // storage
            ColumnLayout {
                visible: drawer.dock.drawerTab === "storage"
                Layout.fillWidth: true
                spacing: 8
                Heading { text: "Mounts"; font.pixelSize: 14 }
                Words { visible: content.mounts.length === 0; text: "No mounts"; color: theme.dim }
                Repeater {
                    model: content.mounts.length
                    delegate: Card {
                        id: mount
                        required property int index
                        readonly property var m: content.mounts[index] || ({})
                        Layout.fillHeight: false
                        Words { text: mount.m.source + " → " + mount.m.destination; font.family: monoFont; color: theme.foreground; Layout.fillWidth: true; elide: Text.ElideMiddle }
                        RowLayout {
                            Layout.fillWidth: true
                            Stat { label: "Type"; value: mount.m.type }
                            Stat { label: "Access"; value: mount.m.rw ? "Read/Write" : "Read-only" }
                        }
                    }
                }
            }

            // limits
            ColumnLayout {
                id: limitsTab
                visible: drawer.dock.drawerTab === "resources"
                Layout.fillWidth: true
                spacing: 8
                readonly property var r: content.d.resources
                function lim(v) { return v ? Docker.mem(v / 1024 / 1024) : "Unlimited" }
                Heading { text: "Resource limits"; font.pixelSize: 14 }
                Repeater {
                    model: [["cpus", "CPUs", limitsTab.r.cpus ? limitsTab.r.cpus.toFixed(1) : "unlimited"], ["memory", "Memory limit", limitsTab.lim(limitsTab.r.memory_limit)], ["memory_swap", "Memory + swap", limitsTab.lim(limitsTab.r.memory_swap_limit)],
                            ["cpuset_cpus", "CPU set", "e.g. 0,1"], ["cpu_shares", "CPU shares", ""], ["blkio_weight", "Block I/O weight", ""]]
                    delegate: RowLayout {
                        id: limit
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 12
                        Words { text: modelData[1]; color: theme.body; Layout.preferredWidth: 140 }
                        Field { objectName: "limit-" + limit.modelData[0]; Layout.maximumWidth: 260; placeholderText: limit.modelData[2]; text: drawer.limits[limit.modelData[0]] || ""; onTextEdited: drawer.setLimit(limit.modelData[0], text) }
                        Item { Layout.fillWidth: true }
                    }
                }
                AppButton { objectName: "limits-apply"; text: "Apply limits"; primary: true; Layout.alignment: Qt.AlignLeft; onClicked: drawer.dock.updateLimits(content.d.id, Docker.filledOnly(drawer.limits)) }
                Heading { text: "Current"; font.pixelSize: 14 }
                RowLayout {
                    Layout.fillWidth: true
                    Stat { label: "CPUs"; value: limitsTab.r.cpus ? limitsTab.r.cpus + " cores" : "Unlimited" }
                    Stat { label: "Memory"; value: limitsTab.lim(limitsTab.r.memory_limit) }
                    Stat { label: "Swap"; value: limitsTab.lim(limitsTab.r.memory_swap_limit) }
                    Stat { label: "CPU set"; value: limitsTab.r.cpuset_cpus || "All" }
                    Stat { label: "OOM adj"; value: String(limitsTab.r.oom_score_adj) }
                }
            }

            // logs
            ColumnLayout {
                visible: drawer.dock.drawerTab === "logs"
                Layout.fillWidth: true
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Field { objectName: "log-tail"; Layout.maximumWidth: 100; text: String(drawer.dock.logTail); inputMethodHints: Qt.ImhDigitsOnly; onTextEdited: drawer.dock.logTail = parseInt(text) || 100 }
                    Words { text: "lines"; color: theme.dim; font.pixelSize: 12 }
                    AppButton { objectName: "log-load"; text: "Load"; primary: true; onClicked: drawer.dock.loadLogs() }
                    Toggle { objectName: "log-live"; on: drawer.dock.logLive; text: "Auto-refresh"; onClicked: drawer.dock.logLive = !on }
                    Words { text: "Auto-refresh"; color: theme.body }
                    Item { Layout.fillWidth: true }
                }
                Console { objectName: "log-view"; text: drawer.dock.logs || "Click “Load” to fetch logs."; maxHeight: 360 }
            }

            // exec
            ColumnLayout {
                visible: drawer.dock.drawerTab === "exec"
                Layout.fillWidth: true
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Field { objectName: "exec-cmd"; placeholderText: "Command, e.g. ls -la /app"; text: drawer.dock.execCmd; onTextEdited: drawer.dock.execCmd = text; onAccepted: drawer.dock.runExec() }
                    AppButton { objectName: "exec-run"; text: "Run"; primary: true; enabled: drawer.dock.execCmd.trim() !== ""; onClicked: drawer.dock.runExec() }
                }
                Console { text: drawer.dock.execOutput || "Output will appear here."; maxHeight: 360 }
            }
        }
    }
}
