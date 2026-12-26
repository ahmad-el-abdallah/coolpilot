import QtQuick
import QtTest
import "../../src/qml"
import "../../src/qml/Processes.js" as Rows
import "../../src/qml/WipeText.js" as Wipe
import "../../src/qml/Docker.js" as Docker

// The words and lists of the tool pages (Processes, Wipe files, Docker). Run by tests/run-qml.sh.
Item {
    id: root
    width: 800; height: 700
    QtObject {
        id: theme
        readonly property color accent: "#6f6"; readonly property color accentForeground: "#000"; readonly property color background: "#000"
        readonly property color bad: "#f66"; readonly property color body: "#ccc"; readonly property color button: "#223"; readonly property color buttonHover: "#334"
        readonly property color dim: "#889"; readonly property color foreground: "#fff"; readonly property color line: "#223"; readonly property color outline: "#334"
        readonly property color panel: "#112"; readonly property color warning: "#fc6"; readonly property color good: "#6f6"; readonly property real round: 1; readonly property bool light: false
    }
    QtObject { id: window; readonly property bool mirrored: false; readonly property bool reducedMotion: true; readonly property bool keyboardMoved: false }
    readonly property string monoFont: "monospace"
    // What the service client does, for the picker: answers a folder listing.
    QtObject {
        id: client
        property var asked: []
        function call(owner, method, path, body, done) {
            asked.push(path)
            done({ path: "/home/me", parent: "/home", home: "/home/me", truncated: false,
                   entries: [{ name: "Docs", type: "folder", size: 0, hidden: false }, { name: "a.txt", type: "file", size: 2400, hidden: false },
                             { name: ".secret", type: "file", size: 5, hidden: true }] }, "")
        }
    }
    function find(item, name) {
        for (const c of item.children) {
            if (c.objectName === name) return c
            const r = find(c, name)
            if (r) return r
        }
        return null
    }


    // What the Docker page offers its parts, recording what they ask for.
    QtObject {
        id: dock
        property string busyKey: ""
        property var details: ({ id: "abc123", name: "web-1", status: "running", exit_code: 0, created: "yesterday", started_at: "today", restart_policy: "no", restart_count: 2,
                                 ports: ["8080->80"], labels: { a: "b" }, env: ["X=1"], cmd: ["nginx"], entrypoint: [], working_dir: "", user: "",
                                 networks: { default: { ip: "1.2.3.4", gateway: "1.2.3.1", mac: "aa" } }, mounts: [],
                                 resources: { cpus: null, memory_limit: 0, memory_swap_limit: 0, cpuset_cpus: "", cpu_shares: 1024, blkio_weight: 0, oom_score_adj: 0 } })
        property var container: ({ id: "abc123", name: "web-1" })
        property string drawerTab: "overview"
        property int logTail: 100
        property bool logLive: false
        property string logs: ""
        property string execCmd: ""
        property string execOutput: ""
        property var calls: []
        function openContainer(c) { calls.push(["open", c.id]) }
        function closeContainer() { calls.push(["close"]) }
        function containerAction(a, c) { calls.push([a, c.id]) }
        function setAutostart(c, on) { calls.push(["autostart", c.id, on]) }
        function setPolicy(c, p) { calls.push(["policy", p]) }
        function updateLimits(id, l) { calls.push(["limits", id, l]) }
        function loadLogs() { calls.push(["logs"]) }
        function runExec() { calls.push(["exec", execCmd]) }
    }
    ContainerRow { id: crow; width: 800; y: 400; dock: dock; c: ({ id: "c1", name: "web-1", project: "shop", service: "web", image: "nginx", status: "running", ports: [], restart_policy: "no", oneoff: false }) }
    DockerDrawer { id: ddrawer; dock: dock }
    FindResult { id: found; width: 700; y: 500; f: ({ state: "done", path: "/x.img", total: 3, recoverable: 2, wiped: 1, truncated: false,
        files: [{ name: "/Documents/passport-scan.pdf", size: 2400000, state: "recoverable" }, { name: "/notes.txt", size: 9, state: "unknown" }, { name: "/old/a.png", size: 5000, state: "wiped" }] }) }
    WipePicker { id: picker }
    SignalSpy { id: chosen; target: picker; signalName: "chosen" }

    TestCase {
        name: "Processes"
        readonly property var list: [{ pid: 10, name: "alpha", cmdline: "/bin/alpha --x", rss_kb: 5, rss_gb: 0.1, pct_mem: 1 },
                                     { pid: 2, name: "Beta", cmdline: "/bin/beta", rss_kb: 9, rss_gb: 0.2, pct_mem: 2 },
                                     { pid: 33, name: "gamma", cmdline: "/opt/alpha-helper", rss_kb: 7, rss_gb: 0.15, pct_mem: 1.5 }]
        function names(rows) { return rows.map(r => r.name).join(",") }
        function test_sort() {
            compare(names(Rows.visibleRows(list, "", "rss_kb", true)), "Beta,gamma,alpha")
            compare(names(Rows.visibleRows(list, "", "rss_kb", false)), "alpha,gamma,Beta")
            compare(names(Rows.visibleRows(list, "", "pid", false)), "Beta,alpha,gamma", "PIDs sort as numbers, not as words")
        }
        function test_filter() {
            compare(names(Rows.visibleRows(list, "ALPHA", "pid", false)), "alpha,gamma", "name or command, whatever the case")
            compare(names(Rows.visibleRows(list, "33", "pid", false)), "gamma", "a PID")
            compare(Rows.visibleRows(list, "nothing", "pid", false).length, 0)
            compare(list.length, 3, "the list itself is not reordered")
        }
    }

    TestCase {
        name: "WipeText"
        function test_size() {
            compare(Wipe.size(0), "0 B")
            compare(Wipe.size(999), "999 B")
            compare(Wipe.size(1500), "1.5 kB")
            compare(Wipe.size(2400000), "2.4 MB")
            compare(Wipe.size(120e9), "120 GB", "a hundred or more: no decimals")
            compare(Wipe.size(undefined), "0 B")
        }
        function test_words() {
            compare(Wipe.plural(1, "file"), "1 file")
            compare(Wipe.plural(2, "other name"), "2 other names")
            compare(Wipe.list(["a", "b", "c"]), "a, b and c")
            compare(Wipe.list(["a"]), "a")
            compare(Wipe.nameOf("/home/me/x.pdf"), "x.pdf")
            compare(Wipe.folderOf("/home/me/x.pdf"), "/home/me")
            compare(Wipe.folderOf("/x"), "/")
            compare(Wipe.seconds(75), "1m 15s")
            compare(Wipe.seconds(3700), "1h 01m")
            compare(Wipe.seconds(9), "9s")
            compare(Wipe.duration(100e9, "hdd"), "16 minutes")
            compare(Wipe.duration(1e12, "hdd"), "3 hours")
        }
        function test_outcome() {
            const it = { verdict: "wiped" }
            compare(Wipe.outcome({ blocked: true }, undefined), "blocked")
            compare(Wipe.outcome(it, undefined), "wiped", "before the wipe: the promise")
            compare(Wipe.outcome(it, { complete: true, level: "cleaned" }), "cleaned", "after: what was kept")
            compare(Wipe.outcome(it, { complete: false, partly: 1, removed: 3 }), "partly")
            compare(Wipe.outcome(it, { complete: false, partly: 0, emptied: 0, removed: 3 }), "some")
            compare(Wipe.outcome(it, { complete: false, partly: 0, emptied: 0, removed: 0 }), "untouched")
        }
        function test_driveAndSpace() {
            const d = { free: 100e9, reserve: 5e9, system: true, media: "ssd", filesystem: "btrfs", encrypted: true }
            const lines = Wipe.driveWarnings(d)
            compare(lines[0], "Writes up to 95.0 GB of random data, then deletes it again.")
            verify(lines.some(l => l.indexOf("wears flash") >= 0))
            verify(lines.some(l => l.indexOf("Snapshots") >= 0))
            verify(lines.some(l => l === Wipe.ENCRYPTED_NOTE))
            const r = { drive: "/", end: "full", cleaned: true, written: 5e9, keptBySystem: 0, unwritable: 0, awake: true, reserve: 0, leftover: "" }
            compare(Wipe.spaceHeading(r), "Free space wiped on This computer's main drive")
            compare(Wipe.spaceHeading(Object.assign({}, r, { cleaned: false })), "Free space only partly wiped on This computer's main drive")
            verify(Wipe.spaceLines(Object.assign({}, r, { end: "stopped" }))[0].indexOf("You stopped it") === 0)
            compare(Wipe.foundSummary({ recoverable: 2, wiped: 1 }), "2 may still be there, 1 wiped.")
        }
    }

    TestCase {
        name: "WipePicker"
        when: windowShown
        function test_listsAndChooses() {
            picker.open()
            tryVerify(function () { return picker.listing !== null })
            compare(client.asked[0], "/wipe-files/browse?path=", "starts at the home folder")
            compare(picker.shown.length, 2, "hidden files are left out")
            picker.hidden = true
            compare(picker.shown.length, 3)
            picker.toggle("/home/me/a.txt")
            picker.toggle("/home/me/Docs")
            compare(picker.picked.length, 2)
            picker.toggle("/home/me/Docs")
            compare(picker.picked.join(), "/home/me/a.txt")
            picker.chosen(picker.picked)
            compare(chosen.count, 1)
            picker.close()
        }
    }

    TestCase {
        name: "Docker"
        readonly property var list: [
            { id: "1", name: "web-1", service: "web", project: "shop", status: "exited", image: "nginx", working_dir: "/srv/shop" },
            { id: "2", name: "db-1", service: "db", project: "shop", status: "running", image: "postgres", working_dir: "/srv/shop" },
            { id: "3", name: "cache", service: "", project: "", status: "running", image: "redis" },
            { id: "4", name: "blog-1", service: "app", project: "blog", status: "exited", image: "ghost" },
            { id: "5", name: "api-1", service: "api", project: "shop", status: "restarting", image: "api" }]
        function test_groups() {
            const g = Docker.groupByApp(list)
            compare(g.map(x => x.name).join(), "shop,blog,Standalone", "an app with something running first, standalone always last")
        }
        function test_groupDetails() {
            const g = Docker.groupByApp(list)
            const shop = g.find(x => x.key === "shop")
            compare(shop.running, 1)
            compare(shop.restarting, 1)
            compare(shop.dir, "/srv/shop")
            compare(shop.items.map(c => c.service).join(), "db,api,web", "running first, then by name")
        }
        function test_standaloneLast() {
            const g = Docker.groupByApp([{ id: "a", name: "x", project: "", status: "running" }, { id: "b", name: "y", project: "zed", status: "running" }])
            compare(g.map(x => x.name).join(), "zed,Standalone")
        }
        function test_filter() {
            compare(Docker.filtered(list, "POSTGRES").length, 1)
            compare(Docker.filtered(list, "shop").length, 3, "the app name counts")
            compare(Docker.filtered(list, "").length, 5)
            compare(Docker.sortedAll(list, "", "name", false).map(c => c.name).join(), "api-1,blog-1,cache,db-1,web-1")
            compare(Docker.sortedAll(list, "", "name", true)[0].name, "web-1")
            compare(Docker.sortedAll(list, "running", "name", false).length, 2)
        }
        function test_words() {
            compare(Docker.formatBytes(0), "0 B")
            compare(Docker.formatBytes(1536), "1.5 KB")
            compare(Docker.formatBytes(5 * 1024 * 1024 * 1024), "5.0 GB")
            compare(Docker.mem(512.4), "512 MB")
            compare(Docker.mem(2048), "2.0 GB")
            compare(Docker.mem(null), "—")
            verify(Docker.canStart({ status: "exited" }))
            verify(!Docker.canStart({ status: "paused" }))
            verify(Docker.isUp({ status: "restarting" }))
        }
        function test_historyKeepsSixty() {
            let h = {}
            for (let i = 0; i < 70; ++i) h = Docker.addHistory(h, [{ id: "a", cpu_percent: i, memory_percent: 1 }])
            compare(h.a.length, 60)
            compare(h.a[59].cpu, 69)
            compare(h.a[0].cpu, 10)
        }
        function test_limitsSendOnlyFilled() {
            const o = Docker.filledOnly({ cpus: "", memory: "512m", cpu_shares: "1024" })
            compare(Object.keys(o).join(), "memory,cpu_shares")
        }
    }

    TestCase {
        name: "DockerParts"
        when: windowShown
        function init() { dock.calls = [] }
        function cleanup() { ddrawer.close() }
        function test_rowButtonsAskTheirAction() {
            const stop = root.find(crow, "stop")
            verify(stop !== null && stop.visible, "a running container can be stopped")
            verify(root.find(crow, "start") === null || !root.find(crow, "start").visible, "and cannot be started")
            mouseClick(stop)
            compare(dock.calls.length, 1)
            compare(dock.calls[0][0], "stop")
            compare(dock.calls[0][1], "c1")
            mouseClick(root.find(crow, "remove"))
            compare(dock.calls[1][0], "remove")
        }
        function test_rowSwitchSetsAutostart() {
            mouseClick(root.find(crow, "autostart"))
            compare(dock.calls[0][0], "autostart")
            compare(dock.calls[0][2], true, "it was off, so it is switched on")
        }
        function test_drawerLimitsSendOnlyWhatWasFilled() {
            ddrawer.open()
            tryVerify(function () { return root.find(ddrawer.contentItem, "limit-memory") !== null })
            dock.drawerTab = "resources"
            const memory = root.find(ddrawer.contentItem, "limit-memory")
            memory.forceActiveFocus()
            memory.text = "512m"
            memory.textEdited()
            root.find(ddrawer.contentItem, "limits-apply").clicked()   // below the fold of the sheet, so not clicked with the mouse
            const call = dock.calls.find(c => c[0] === "limits")
            verify(call !== undefined, "Apply asks for the limits")
            compare(call[1], "abc123")
            compare(JSON.stringify(call[2]), JSON.stringify({ memory: "512m", cpu_shares: "1024", blkio_weight: "0" }), "empty fields are left out")
            ddrawer.close()
        }
        function test_drawerExecAndLogs() {
            ddrawer.open()
            tryVerify(function () { return root.find(ddrawer.contentItem, "exec-cmd") !== null })
            dock.drawerTab = "exec"
            dock.execCmd = "ls /app"
            mouseClick(root.find(ddrawer.contentItem, "exec-run"))
            verify(dock.calls.some(c => c[0] === "exec" && c[1] === "ls /app"))
            dock.drawerTab = "logs"
            mouseClick(root.find(ddrawer.contentItem, "log-load"))
            verify(dock.calls.some(c => c[0] === "logs"))
            ddrawer.close()
        }
    }

    TestCase {
        name: "FindResult"
        when: windowShown
        function test_showsWhatWasFound() {
            compare(root.find(found, "found-summary").text, "3 deleted files: 2 may still be there, 1 wiped.")
            const row = root.find(found, "found-row-0")
            verify(row !== null, "a row for each file")
            verify(root.find(found, "found-row-2") !== null)
            verify(root.find(found, "found-row-3") === null)
        }
    }
}
