import QtQuick
import QtQuick.Templates as T
import QtTest
import "../../src/qml"
import "Items.js" as Items
import "../../src/qml/RecoverText.js" as Recover

// The Recover side of the Wipe & recover page: what it asks the helper for, and its words.
Item {
    id: root
    width: 900; height: 1600
    FakeTheme { id: theme }
    QtObject {
        id: window
        readonly property bool mirrored: false; readonly property bool reducedMotion: true; readonly property bool keyboardMoved: false
        property string page: "wipe"
        property string said: ""
        function toast(text, kind) { said = text }
    }
    readonly property var disk: ({ id: "sdb", name: "Old Disk", size: 1e12, media: "hdd", usb: true, trim: false, system: false, mounted: true, chance: "good",
                                   parts: [{ kind: "ntfs", label: "Family" }, { kind: "ntfs", label: "Family" }] })
    // The helper as the page sees it: a state, 120 files, and what was asked of it.
    QtObject {
        id: client
        property var state
        property var posted: []
        property var asked: []
        property string refusal: ""
        function idle() {
            return { available: true, state: "idle", drive: {}, copy: "", volumes: [], notes: [], counts: { total: 0, kinds: {}, states: {} }, scanned: "", badReads: 0, stopping: false,
                     error: "", restored: {}, tools: { photorec: true, ddrescue: true } }
        }
        function file(n) { return { id: n, name: "photo " + n + ".jpg", folder: "Pictures", size: 1000 * n, time: 0, state: n === 2 ? "lost" : "good", kind: "photo", named: true } }
        function call(owner, method, path, body, done) {
            if (method === "POST") {
                posted.push([path, body])
                return done({}, refusal)
            }
            if (path === "/recover") return done(state, "")
            if (path === "/recover/drives") return done({ drives: [root.disk, Object.assign({}, root.disk, { id: "sda", system: true, chance: "none" })] }, "")
            if (path === "/recover/places") return done({ places: [{ folder: "/media/small", name: "small", free: 10 }, { folder: "/home/me", name: "Home folder", free: 1e12 }] }, "")
            asked.push(path)
            const from = Number(path.match(/from=(\d+)/)[1])
            done({ total: 120, bytes: 5000, items: Array.from({ length: Math.min(50, 120 - from) }, (_, i) => file(from + i + 1)) }, "")
        }
    }
    Loader { id: loader; width: 900; active: false; source: "../../src/qml/RecoverView.qml" }

    TestCase {
        name: "RecoverView"
        when: windowShown
        function item(name) { return Items.find(loader, name) }
        function press(name) {
            const i = item(name)
            verify(i !== null && i.visible && i.enabled, name)
            i.clicked()
        }
        // The questions lie over the page, not in it.
        function inSheet(name) { return Items.find(root.T.Overlay.overlay, name) }
        function show(state) {
            loader.active = false
            client.posted = []; client.asked = []; client.refusal = ""; window.said = ""
            client.state = Object.assign(client.idle(), state)
            loader.active = true
            wait(0)
        }
        readonly property var found: ({ state: "open", drive: root.disk, scanned: "quick", counts: { total: 120, kinds: {}, states: { good: 119, lost: 1 } } })

        function test_a_drive_is_opened() {
            show({})
            verify(!item("open-1").visible, "not the one this computer runs from")
            press("open-0")
            compare(client.posted, [["/recover/open", { drive: "sdb" }]])
            verify(!item("scan-quick").visible)
        }
        function test_a_refusal_is_said() {
            show({})
            client.refusal = "That drive isn't connected any more"
            press("open-0")
            compare(window.said, "That drive isn't connected any more")
        }
        function test_scans_need_their_tools() {
            show({ state: "open", drive: root.disk, tools: { photorec: false, ddrescue: false } })
            verify(!item("scan-deep").enabled); verify(!item("copy-drive").enabled)
            press("scan-quick")
            compare(client.posted, [["/recover/scan", { deep: false }]])
        }
        function test_the_list_is_filtered_and_paged() {
            show(found)
            tryVerify(() => client.asked.length === 1)
            compare(client.asked[0], "/recover/results?text=&kind=&state=usable&sort=&from=0&count=50")
            verify(!item("choose-1").enabled, "only a name: nothing to restore")
            press("found-next")
            tryVerify(() => client.asked.length === 2)
            verify(client.asked[1].indexOf("from=50") > 0)
            const field = item("recover-filter")
            field.forceActiveFocus()
            keyClick("a"); keyClick("&")
            tryVerify(() => client.asked[client.asked.length - 1] === "/recover/results?text=a%26&kind=&state=usable&sort=&from=0&count=50", 1000, "a filter starts at the first page")
        }
        function test_chosen_files_are_restored() {
            show(found)
            tryVerify(() => item("choose-0") !== null)
            press("choose-0"); press("choose-2"); press("choose-3"); press("choose-3")
            compare(item("restore-chosen").text, "Restore 2 files…")
            press("found-next")
            tryVerify(() => !item("choose-0").on)
            compare(item("restore-chosen").text, "Restore 2 files…", "a choice stays when another page is shown")
            press("restore-chosen")
            tryVerify(() => inSheet("place-start") !== null && inSheet("place-start").enabled)
            compare(inSheet("place-folder").text, "/home/me", "the first place with room")
            inSheet("place-start").clicked()
            compare(client.posted, [["/recover/restore", { folder: "/home/me", ids: [1, 3] }]])
        }
        function test_everything_in_the_list_is_restored() {
            show(found)
            tryVerify(() => item("restore-all").enabled)
            press("restore-all")
            tryVerify(() => inSheet("place-start") !== null && inSheet("place-start").enabled)
            inSheet("place-start").clicked()
            compare(client.posted, [["/recover/restore", { folder: "/home/me", text: "", kind: "", state: "usable" }]])
        }
        function test_work_can_be_stopped() {
            show(Object.assign({}, found, { state: "deep", progress: { fraction: 0.5, seconds: 600 } }))
            verify(!item("scan-quick").visible)
            tryVerify(() => item("choose-0") !== null)
            press("choose-0")
            verify(!item("restore-chosen").enabled, "one thing at a time")
            press("recover-stop")
            compare(client.posted, [["/recover/stop", {}]])
        }
    }

    TestCase {
        name: "RecoverText"
        function test_drives() {
            compare(Recover.driveDetails(root.disk), "1.0 TB · USB hard disk · Family, NTFS (Windows) · in use: it is closed before it is read")
            compare(Recover.driveDetails(Object.assign({}, root.disk, { parts: [], mounted: false })), "1.0 TB · USB hard disk · nothing on it that Linux recognises")
            verify(Recover.chanceWhy({ media: "ssd", chance: "poor" }).indexOf("throws deleted data away") > 0)
            verify(Recover.chanceWhy({ system: true, chance: "none" }).indexOf("runs from it") > 0)
        }
        function test_timing() {
            compare(Recover.timing(undefined), "")
            compare(Recover.timing({ fraction: 0.5, seconds: 5 }), "5s", "too early for a guess")
            compare(Recover.timing({ fraction: 0.5, seconds: 600 }), "10m 00s · about 10 minutes left")
            compare(Recover.timing({ fraction: 0.1, seconds: 3600 }), "1h 00m · about 9 hours left")
            compare(Recover.timing({ fraction: -1, seconds: 3600 }), "1h 00m")
        }
        function test_what_was_found_and_restored() {
            compare(Recover.foundSummary({ total: 5, states: { good: 3, damaged: 1, lost: 1 } }), "4 deleted files that may come back (3 good, 1 damaged, 1 only the name).")
            const lines = Recover.restoredLines({ verified: 1, restored: 2, damaged: 0, failed: 0, stopped: true })
            compare(lines.length, 3)
            compare(lines[0], "1 file verified: a checksum inside proves it is whole.")
            compare(Recover.restoredLines({}), ["No file was copied."])
            compare(Recover.fileDetails({ size: 1500, named: false, folder: "", time: 0 }), "1.5 kB · name lost, found by its contents")
            for (const s of Recover.STATES.slice(1)) verify(Recover.STATE_LABEL[s] !== undefined && Recover.LEGEND.some(l => l.id === s), s)
        }
    }
}
