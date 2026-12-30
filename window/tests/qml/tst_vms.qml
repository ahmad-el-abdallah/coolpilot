import QtQuick
import QtQuick.Templates as T
import QtTest
import "../../src/qml"
import "Items.js" as Items
import "../../src/qml/Vms.js" as Vms

// The Virtual machines page: what it shows of each machine, what it asks for, and its words.
Item {
    id: root
    width: 1000; height: 3600
    FakeTheme { id: theme }
    readonly property string monoFont: "monospace"
    QtObject {
        id: window
        readonly property bool mirrored: false; readonly property bool reducedMotion: true; readonly property bool keyboardMoved: false
        property var activeFocusItem: null
        property string page: "vms"
        property string said: ""
        function toast(text, kind) { said = text }
    }
    readonly property var windows: ({ id: "w", name: "Windows 10", os: "Windows 10 (64-bit)", state: "running", off: false, installing: false, window: true, protected: true, frontend: "separate",
                                      memory: 4096, cpus: 4, vram: 128, graphics: "vboxsvga", accelerate3d: false, audio: "pulse", network: "nat", adapter: "", clipboard: "bidirectional",
                                      draganddrop: "bidirectional", additions: 3, width: 1280, height: 720, disc: null, has_drive: true, folder: "/vm", snapshots: [] })
    readonly property var kali: Object.assign({}, windows, { id: "k", name: "Kali Linux", state: "poweroff", off: true, window: false, width: 0, height: 0 })
    readonly property var preset: ({ name: "Kali Linux", memory: 4096, cpus: 4, disk_gb: 100, vram: 128, audio: "pulse", network: "bridged", frontend: "separate" })
    QtObject {
        id: client
        property var state
        property var posted: []
        property string refusal: ""
        function answer(machines) {
            return { available: true, driver: true, setup: "idle", install_command: "sudo pacman -S virtualbox", version: "7.2.22", error: "", protect_new: true, machines: machines,
                     job: { state: "idle", step: "", name: "", error: "", percent: null },
                     installers: [{ path: "/d/Win10.iso", name: "Win10.iso", bytes: 6e9 }],
                     host: { threads: 16, cores: 8, memory: 15360, memory_free: 8192, disk_free: 6e11, adapters: ["wlan0"], adapter: "wlan0", tiling: true, user: "me" },
                     presets: { kali: root.preset, windows: Object.assign({}, root.preset, { name: "Windows 10", disk_gb: 60, network: "nat" }), other: Object.assign({}, root.preset, { name: "My machine" }) } }
        }
        function call(owner, method, path, body, done) {
            if (method === "POST") { posted.push([path, body]); return done({}, refusal) }
            done(path === "/vms" ? state : { zoom: 100, disk_gb: 60 }, "")
        }
    }
    Loader { id: loader; anchors.fill: parent; active: false; source: "../../src/qml/VirtualMachinesPage.qml" }

    TestCase {
        name: "VirtualMachines"
        when: windowShown
        function item(name) { return Items.find(loader, name) }
        function sheet() { return root.T.Overlay.overlay }
        function button(parent, text) {
            for (const c of parent.children) {
                if (c.text === text && c.clicked && c.visible) return c
                const r = button(c, text)
                if (r) return r
            }
            return null
        }
        function show(machines, more) {
            loader.active = false
            client.posted = []; client.refusal = ""; window.said = ""
            client.state = Object.assign(client.answer(machines), more || {})
            loader.active = true
            wait(20)
        }

        function test_without_virtualbox() {
            show([], { available: false })
            verify(item("vbox-setup").visible); verify(!item("vm-create").visible)
            item("vbox-setup").clicked()
            compare(client.posted, [["/vms/setup", {}]])
        }
        function test_no_command_for_this_distribution() {
            show([], { available: false, install_command: "" })
            verify(!item("vbox-setup").visible)
        }
        function test_start_and_the_lost_window() {
            show([kali])
            verify(item("vm-start").visible); verify(!item("vm-shutdown").visible); verify(!item("vm-window").visible)
            item("vm-start").clicked()
            show([Object.assign({}, windows, { window: false })])
            verify(item("vm-window").visible); verify(!item("vm-start").visible)
            item("vm-window").clicked()
            compare(client.posted, [["/vms/w/window", {}]])
        }
        function test_screen_size() {
            show([windows])
            button(item("vm-sizes"), "1600 x 900").clicked()
            item("vm-size").text = "1440x900"
            item("vm-size-set").clicked()
            item("vm-size").text = "big"
            item("vm-size-set").clicked()
            compare(client.posted, [["/vms/w/screen", { width: 1600, height: 900 }], ["/vms/w/screen", { width: 1440, height: 900 }]])
            verify(window.said.indexOf("width x height") > 0)
        }
        function test_the_sliders_show_what_the_machine_has() {
            show([kali])
            item("vm-more").clicked()
            wait(20)
            const settings = Items.find(loader, "vm-memory")
            compare(settings.shown, 4096); compare(Items.find(loader, "vm-cpus").shown, 4)
            verify(!settings.locked)
            settings.committed(2048)
            compare(client.posted, [["/vms/k/settings", { memory: 2048 }]])
        }
        function test_a_refused_setting_goes_back() {
            show([kali])
            item("vm-more").clicked()
            wait(20)
            client.refusal = "shut it down first"
            const memory = Items.find(loader, "vm-memory")
            memory.children[0].children[0].value = 1024
            memory.commit()
            compare(client.posted, [["/vms/k/settings", { memory: 1024 }]])
            compare(memory.shown, 4096); compare(window.said, "shut it down first")
        }
        function test_a_running_machine_keeps_its_settings_locked() {
            show([windows])
            item("vm-more").clicked()
            wait(20)
            verify(Items.find(loader, "vm-memory").locked); verify(!item("vm-delete").enabled)
        }
        function test_delete_asks_first() {
            show([kali])
            item("vm-more").clicked()
            wait(20)
            item("vm-delete").clicked()
            compare(client.posted, [])
            tryVerify(() => button(sheet(), "Delete it") !== null)
            button(sheet(), "Delete it").clicked()
            compare(client.posted, [["/vms/k/delete", { name: "Kali Linux" }]])
        }
        function test_unprotected_machines_are_offered_protection() {
            show([windows, Object.assign({}, kali, { protected: false, frontend: "gui" })])
            item("vm-protect").clicked()
            compare(client.posted, [["/vms/k/settings", { frontend: "separate" }]])
        }
        function test_a_new_kali() {
            show([kali])
            const form = item("vm-create")
            compare(Items.find(form, "vm-new-name").text, "Kali Linux 2", "a free name")
            compare(Items.find(form, "vm-memory").shown, 4096); compare(Items.find(form, "vm-disk").shown, 100)
            Items.find(form, "vm-make").clicked()
            compare(client.posted, [["/vms/create", { preset: "kali", name: "Kali Linux 2", iso: "", memory: 4096, cpus: 4, disk_gb: 100, vram: 128, audio: "pulse", network: "bridged",
                                                      adapter: "wlan0", frontend: "separate" }]])
        }
        function test_a_new_windows() {
            show([])
            const form = item("vm-create")
            button(Items.find(form, "vm-preset"), "Windows 10").clicked()
            compare(form.iso, "/d/Win10.iso"); compare(Items.find(form, "vm-user").text, "me")
            verify(!Items.find(form, "vm-make").enabled, "not without a password")
            Items.find(form, "vm-password").text = "example"
            button(Items.find(form, "vm-frontend"), "Normal window").clicked()
            compare(form.values.frontend, "gui", "the crash-prone way stays a choice")
            Items.find(form, "vm-make").clicked()
            const body = client.posted[0][1]
            compare([body.preset, body.name, body.user, body.password, body.disk_gb, body.network, body.frontend], ["windows", "Windows 10", "me", "example", 60, "nat", "gui"])
        }
        function test_a_new_answer_leaves_the_form_alone() {
            show([])
            const form = item("vm-create")
            form.set("memory", 2048)
            form.st = client.answer([windows])
            compare(form.values.memory, 2048)
        }
        function test_progress_and_stop() {
            show([], { job: { state: "running", step: "Downloading kali.iso", name: "Kali Linux", error: "", percent: 40 } })
            verify(item("vm-job").visible); verify(!Items.find(item("vm-create"), "vm-make").enabled)
            item("vm-stop").clicked()
            compare(client.posted, [["/vms/stop", {}]])
        }
    }

    TestCase {
        name: "VmWords"
        readonly property var host: ({ cores: 8, memory: 16384, memory_free: 3000 })
        function test_risks() {
            const safe = { frontend: "separate", audio: "pulse", accelerate3d: false, cpus: 4, memory: 2048 }
            compare(Vms.warnings(safe, host, true), [])
            const all = Vms.warnings({ frontend: "gui", audio: "alsa", accelerate3d: true, cpus: 12, memory: 12288 }, host, true)
            compare(all.length, 5)
            compare(Vms.warnings(Object.assign({}, safe, { memory: 4096 }), host, true).length, 1, "less memory free than it wants")
            compare(Vms.warnings(Object.assign({}, safe, { memory: 4096 }), host, false).length, 0, "it runs already")
        }
        function test_sizes() {
            compare(Vms.size("1280 x 720"), [1280, 720]); compare(Vms.size("1280×720"), [1280, 720])
            compare(Vms.sizeOf(1280, 722), "1280x720"); compare(Vms.sizeOf(1000, 700), "")
            compare(Vms.size("12 x 7"), null); compare(Vms.size("x"), null)
        }
        function test_installers() {
            const files = ["Rocky-10.iso", "Win10_22H2.iso", "kali-linux-2026.3-installer-amd64.iso", "kali-linux-2026.4-installer-amd64.iso"].map(n => ({ name: n, path: "/" + n }))
            compare(Vms.guessIso("kali", files), "/kali-linux-2026.4-installer-amd64.iso"); compare(Vms.guessIso("windows", files), "/Win10_22H2.iso")
            compare(Vms.guessIso("other", files), "")
        }
    }
}
