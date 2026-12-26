import QtQuick
import QtTest
import "../../src/qml"
import "../../src/qml/Processes.js" as Rows
import "../../src/qml/WipeText.js" as Wipe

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
}
