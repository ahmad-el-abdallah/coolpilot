import QtQuick
import QtQuick.Layouts
import CoolPilot
import "Docker.js" as Docker

// Docker containers, resources, images, networks, volumes and cleaning up (frontend/src/features/docker/DockerPage.tsx).
// The state of every tab lives here, so nothing typed or loaded is lost when switching between them.
ScrollPage {
    id: page
    readonly property bool shown: window.page === "docker"
    readonly property bool available: !!availablePoll.data && availablePoll.data.available
    readonly property var daemon: daemonPoll.data
    readonly property var containers: available ? containersPoll.data : null
    property string tab: "containers"
    property string busyKey: ""
    property string filter: ""
    // what the web page keeps in the browser, kept here while the window is open
    readonly property string view: window.dockerPrefs.view
    readonly property var collapsed: window.dockerPrefs.collapsed
    property var images: []
    property var networks: []
    property var volumes: []
    property var df: null
    property var prune: ({ containers: true, images: true, volumes: false, networks: true, builder: true })
    // the container open in the drawer
    property var container: null
    property var details: null
    property string drawerTab: "overview"
    property int logTail: 100
    property bool logLive: false
    property string logs: ""
    property string execCmd: ""
    property string execOutput: ""
    // the last 60 readings of every container, for the small charts
    property var history: ({})
    readonly property var tabs: ["containers", "resources", "images", "networks", "volumes", "system"]
    readonly property var tabLabels: ({ containers: "Containers", resources: "Resources", images: "Images", networks: "Networks", volumes: "Volumes", system: "System" })
    readonly property bool needStats: available && (tab === "resources" || container !== null)
    readonly property var statsById: {
        const m = {}
        const list = statsPoll.data || []
        for (const s of list) m[s.id] = s
        return m
    }

    Poller { id: availablePoll; path: "/docker/available"; interval: 15000; active: page.shown }
    Poller { id: daemonPoll; path: "/docker/daemon/status"; interval: 5000; active: page.shown }
    Poller { id: containersPoll; path: "/docker/containers"; interval: 5000; active: page.shown && page.available }
    // The stats are the expensive part: only asked for while something on the screen shows them.
    Poller { id: statsPoll; path: "/docker/stats"; interval: 3000; active: page.shown && page.needStats }
    Poller { id: logPoll; path: page.container ? "/docker/containers/" + page.container.id + "/logs?tail=" + page.logTail : ""; interval: 2000; active: page.shown && !!page.container && page.drawerTab === "logs" && page.logLive }
    Connections {
        target: statsPoll
        function onDataChanged() { if (statsPoll.data) page.history = Docker.addHistory(page.history, statsPoll.data) }
    }
    Connections {
        target: logPoll
        function onDataChanged() { if (logPoll.data && logPoll.data.logs !== undefined) page.logs = logPoll.data.logs }
    }
    onTabChanged: loadTab()
    onAvailableChanged: loadTab()

    function loadTab() {
        if (!available) return
        if (tab === "images") load("/docker/images", r => images = r)
        else if (tab === "networks") load("/docker/networks", r => networks = r)
        else if (tab === "volumes") load("/docker/volumes", r => volumes = r)
        else if (tab === "system") load("/docker/system/df", r => df = r)
    }
    function load(path, then) { client.call(page, "GET", path, null, (r, error) => { if (error !== "") window.toast(error, "bad"); else then(r) }) }
    function refreshAll() { availablePoll.refresh(); daemonPoll.refresh(); containersPoll.refresh(); loadTab() }

    function setView(v) { window.dockerPrefs = { view: v, collapsed: collapsed } }
    function toggleGroup(key) { const c = Object.assign({}, collapsed); c[key] = !c[key]; window.dockerPrefs = { view: view, collapsed: c } }
    function setPrune(key, on) { const p = Object.assign({}, prune); p[key] = on; prune = p }

    // One request that keeps its button busy: `key` says what is busy, `after` runs when it worked.
    function run(key, path, body, message, after) {
        busyKey = key
        client.call(page, "POST", path, body === undefined ? {} : body, (r, error) => {
            busyKey = ""
            if (error !== "") { window.toast(error, "bad"); return }
            window.toast(message, "good")
            if (after) after(r)
        })
    }
    function ask(title, body, okText, then) { asking.title = title; asking.body = body; asking.okText = okText; asking.then = then; asking.open() }

    function afterChange(id) { containersPoll.refresh(); if (container && container.id === id) loadDetails(id) }
    function containerAction(action, c) {
        const base = "/docker/containers/" + c.id + "/" + action
        const go = () => run(c.id, base, action === "stop" ? { timeout: "10" } : action === "remove" ? { force: true, volumes: true } : {},
                             c.name + " " + (Docker.ACTION_DONE[action] || action),
                             () => { if (action === "remove") { closeDrawer(); containersPoll.refresh() } else afterChange(c.id) })
        if (action === "remove") ask("Remove " + c.name + "?", "The container and its anonymous volumes are deleted. This cannot be undone.", "Remove", go)
        else go()
    }
    // Start, restart or stop every container of one app that it applies to, one after the other.
    function groupAction(app, action) {
        const targets = app.items.filter(c => action === "start" ? Docker.canStart(c) : Docker.isUp(c))
        if (!targets.length) return
        const go = () => {
            busyKey = "app:" + app.key
            let ok = 0
            const failed = []
            const next = (i) => {
                if (i >= targets.length) {
                    busyKey = ""
                    const done = Docker.ACTION_DONE[action]
                    window.toast(failed.length ? app.name + ": " + ok + " " + done + ", " + failed.length + " failed — " + failed[0] : app.name + ": " + ok + " " + done, failed.length ? "bad" : "good")
                    containersPoll.refresh()
                    return
                }
                const c = targets[i]
                client.call(page, "POST", "/docker/containers/" + c.id + "/" + action, action === "stop" ? { timeout: "10" } : {}, (r, error) => {
                    if (error === "") ok++; else failed.push((c.service || c.name) + ": " + error)
                    next(i + 1)
                })
            }
            next(0)
        }
        if (action === "stop") ask("Stop " + app.name + "?", targets.length + " running container(s) of this app will be stopped.", "Stop all", go)
        else go()
    }
    function setAutostart(c, on) { setPolicy(c, on ? "unless-stopped" : "no") }
    function setPolicy(c, policy) {
        run(c.id, "/docker/containers/" + c.id + "/restart-policy", { policy: policy },
            policy === "no" ? c.name + " will not start automatically" : c.name + " will start automatically (" + policy + ")", () => afterChange(c.id))
    }
    function daemonAction(action) {
        const msg = { start: "Docker started", stop: "Docker stopped", enable: "Docker will start at boot", disable: "Docker will not start at boot" }[action]
        const go = () => run("daemon-" + action, "/docker/daemon/" + action, {}, msg, () => { daemonPoll.refresh(); availablePoll.refresh(); containersPoll.refresh() })
        if (action === "stop") ask("Stop Docker?", "All running containers will be stopped. This does not change whether Docker starts at boot.", "Stop Docker", go)
        else go()
    }
    function updateLimits(id, limits) { run("res", "/docker/containers/" + id + "/update", limits, "Resource limits updated", () => { closeDrawer(); containersPoll.refresh() }) }
    function askRemove(what, name, fn) { ask("Remove " + what + " " + name + "?", "This cannot be undone.", "Remove", fn) }
    function pullImage(name, cleared) { run("pull", "/docker/images/pull", { image: name }, "Pulled " + name, () => { cleared(); loadTab() }) }
    function removeImage(img) { askRemove("image", img.id, () => run(img.id, "/docker/images/" + img.id + "/remove", { force: true }, "Image removed", loadTab)) }
    function createNetwork(name, cleared) { run("create-net", "/docker/networks", { name: name, driver: "bridge" }, "Created network " + name, () => { cleared(); loadTab() }) }
    function removeNetwork(n) { askRemove("network", n.name, () => run(n.id, "/docker/networks/" + n.id + "/remove", {}, "Network removed", loadTab)) }
    function createVolume(name, cleared) { run("create-vol", "/docker/volumes", { name: name, driver: "local" }, "Created volume " + name, () => { cleared(); loadTab() }) }
    function removeVolume(name) { askRemove("volume", name, () => run(name, "/docker/volumes/" + name + "/remove", { force: true }, "Volume removed", loadTab)) }
    function askPrune() {
        ask("Prune unused resources?", "Removes the selected unused resources. Volumes are only removed if ticked.", "Prune", () => {
            busyKey = "prune"
            client.call(page, "POST", "/docker/system/prune", prune, (r, error) => {
                busyKey = ""
                if (error !== "") { window.toast(error, "bad"); return }
                window.toast("Pruned — " + Docker.formatBytes(r.space_reclaimed) + " reclaimed", "good")
                containersPoll.refresh(); loadTab()
            })
        })
    }

    // the drawer
    function loadDetails(id) { load("/docker/containers/" + id + "/details", r => { if (container && container.id === id) details = r }) }
    function openContainer(c) { container = c; drawerTab = "overview"; loadDetails(c.id); drawer.open() }
    function closeContainer() { container = null; logs = ""; logLive = false; execOutput = "" }
    function closeDrawer() { if (drawer.opened) drawer.close(); else closeContainer() }
    function loadLogs() {
        if (!container) return
        const id = container.id
        client.call(page, "GET", "/docker/containers/" + id + "/logs?tail=" + logTail, null, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); logLive = false; return }
            if (container && container.id === id) logs = r.logs
        })
    }
    function runExec() {
        if (!container || execCmd.trim() === "") return
        client.call(page, "POST", "/docker/containers/" + container.id + "/exec", { cmd: ["sh", "-c", execCmd], tty: true }, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); return }
            execOutput = r.output || "Exit code: " + r.exit_code
        })
    }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.daemon && !page.available && availablePoll.data === undefined; text: daemonPoll.error !== "" ? daemonPoll.error : "Checking Docker…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !page.daemon && daemonPoll.error !== ""
            title: "Docker"
            subtitle: "Could not read the Docker daemon status"
            Banner { tone: "bad"; Words { text: daemonPoll.error; color: theme.foreground } }
            Words { text: "Check that CoolPilot can run systemctl, then press Retry."; color: theme.dim; font.pixelSize: 12 }
            AppButton { text: "Retry"; glyph: "refresh"; Layout.alignment: Qt.AlignLeft; onClicked: daemonPoll.refresh() }
        }

        Card {
            visible: !!page.daemon && !page.available && !!availablePoll.data
            title: "Docker"
            subtitle: page.daemon && page.daemon.running ? "The daemon is up but not answering yet" : "The Docker daemon is not running"
            DaemonBar { daemon: page.daemon; busyKey: page.busyKey; onAction: name => page.daemonAction(name) }
            Words {
                text: page.daemon && page.daemon.init ? "Start Docker to manage containers here. If it is not installed, install it from your package manager first." : "No supported init system (systemd/OpenRC) was found."
                color: theme.dim; font.pixelSize: 12; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true
            }
        }

        ColumnLayout {
            visible: page.available && !!page.daemon
            Layout.fillWidth: true
            spacing: 14
            Banner {
                visible: containersPoll.error !== "" || (page.needStats && statsPoll.error !== "")
                tone: "bad"
                Words { text: "Lost contact with the backend — retrying… (" + (containersPoll.error || statsPoll.error) + ")"; color: theme.foreground }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Segmented { objectName: "docker-tabs"; options: page.tabs; labels: page.tabLabels; current: page.tab; onPicked: v => page.tab = v }
                IconButton { objectName: "docker-refresh"; glyph: "refresh"; hint: "Refresh"; onClicked: page.refreshAll() }
            }
            DaemonBar { daemon: page.daemon; busyKey: page.busyKey; onAction: name => page.daemonAction(name) }
            DockerContainers { visible: page.tab === "containers"; dock: page }
            DockerResources { visible: page.tab === "resources"; dock: page }
            DockerImages { visible: page.tab === "images"; dock: page }
            DockerNetworks { visible: page.tab === "networks"; dock: page }
            DockerVolumes { visible: page.tab === "volumes"; dock: page }
            DockerSystem { visible: page.tab === "system"; dock: page }
        }
    }

    DockerDrawer { id: drawer; dock: page }
    Confirm {
        id: asking
        property var then
        danger: true
        onAccepted: if (then) then()
    }
}
