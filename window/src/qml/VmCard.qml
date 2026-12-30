import QtQuick
import QtQuick.Layouts
import "Vms.js" as Vms

// One virtual machine: its state, what can be done with it, its screen, and (opened) its settings and snapshots.
Card {
    id: card
    property var m: ({})
    property var host: ({})
    property var installers: []
    property var details: null       // {zoom, disk_gb}, asked for when it is opened
    property bool opened: false
    property bool busy: false
    signal toggled()
    signal asked(string what, var body, string message)

    readonly property var look: Vms.state(m)
    readonly property bool on: m.state === "running" || m.state === "paused"
    readonly property bool broken: m.state === "inaccessible"
    readonly property string at: m.width > 0 ? m.width + "x" + m.height : ""
    function set(key, value) {
        const body = {}
        body[key] = value
        if (key === "network" && value === "bridged") body.adapter = m.adapter || host.adapter
        if (key === "adapter") body.network = "bridged"
        asked("settings", body, "Saved")
    }
    function resize(text) {
        const s = Vms.size(text)
        if (!s) { window.toast("Write the size as width x height, such as 1280 x 720", "bad"); return }
        asked("screen", { width: s[0], height: s[1] }, "Screen set to " + s[0] + " x " + s[1])
    }
    function settingsRefused() { settings.snapBack(); disk.snapBack() }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Heading { text: card.m.name || ""; font.pixelSize: 16; elide: Text.ElideRight; Layout.maximumWidth: card.width * .45 }
        Badge { text: card.look[0]; tone: card.look[1] }
        Badge { visible: !card.broken; text: card.m.protected ? "crash-protected" : "not protected"; tone: card.m.protected ? "good" : "warn" }
        Item { Layout.fillWidth: true }
        AppButton { objectName: "vm-more"; visible: !card.broken; flat: true; glyph: card.opened ? "up" : "settings"; text: card.opened ? "Close" : "Settings"; onClicked: card.toggled() }
    }
    Words {
        visible: !card.broken
        text: [card.m.os, Vms.gb(card.m.memory || 0) + " memory", card.m.cpus + (card.m.cpus === 1 ? " processor" : " processors"), card.on && card.at !== "" ? "screen " + card.m.width + " x " + card.m.height : ""].filter(t => t).join("  ·  ")
        color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true
    }
    Banner {
        visible: card.m.state === "aborted"
        tone: "info"
        Paragraph {
            width: Math.min(implicitWidth, parent.width); color: theme.foreground; font.pixelSize: 13
            text: "It was cut off: this computer went off while it was running, or VirtualBox crashed. Start it as usual, and shut machines down before the computer."
        }
    }
    Flow {
        visible: !card.broken
        Layout.fillWidth: true
        spacing: 8
        enabled: !card.busy
        AppButton { objectName: "vm-start"; visible: card.m.off || card.m.state === "saved"; text: card.m.state === "saved" ? "Continue" : "Start"; glyph: "play"; primary: true; busy: card.busy; onClicked: card.asked("start", {}, "Starting " + card.m.name) }
        AppButton { objectName: "vm-window"; visible: card.on && !card.m.window; text: "Open its window"; glyph: "display"; primary: true; onClicked: card.asked("window", {}, "Opening its window") }
        AppButton { visible: card.m.state === "paused"; text: "Resume"; glyph: "play"; primary: true; onClicked: card.asked("resume", {}, "Resumed") }
        AppButton { objectName: "vm-shutdown"; visible: card.m.state === "running"; text: "Shut down"; glyph: "power"; onClicked: card.asked("shutdown", {}, "Asked it to shut down") }
        AppButton { visible: card.m.state === "running"; text: "Pause"; glyph: "pause"; onClicked: card.asked("pause", {}, "Paused") }
        AppButton { visible: card.on; text: "Save and close"; hint: "Keeps everything as it is and continues from there next time"; onClicked: card.asked("save", {}, "Saved") }
        AppButton { visible: card.m.state === "running"; text: "Restart"; glyph: "restart"; hint: "Like the reset button: unsaved work in it is lost"; onClicked: { sure.ask("reset", "Restart " + card.m.name + "?", "Like pressing the reset button: unsaved work in it is lost.", "Restart") } }
        AppButton { objectName: "vm-discard"; visible: card.m.state === "saved"; text: "Forget the saved state"; hint: "Then its settings can change"; onClicked: sure.ask("poweroff", "Forget what " + card.m.name + " was doing?", "It starts from the beginning next time, as after pulling the plug: unsaved work in it is lost.", "Forget it") }
        AppButton { visible: card.on; text: "Power off"; glyph: "stop"; hint: "Like pulling the plug"; onClicked: { sure.ask("poweroff", "Power off " + card.m.name + "?", "Like pulling the plug: unsaved work in it is lost. Shut down is the gentle way.", "Power off") } }
    }

    ColumnLayout {
        visible: card.m.state === "running"
        Layout.fillWidth: true
        spacing: 6
        SettingRow {
            label: "Screen and window size"
            help: card.m.additions > 0 ? (card.host.tiling ? "The window floats at this size. Fill puts it back in its tile." : "The window takes this size.")
                                       : "Works once Guest Additions run in it (they aren't yet)."
            Segmented {
                objectName: "vm-sizes"
                options: Vms.SIZES; labels: Vms.SIZES.reduce((all, s) => { all[s] = s.replace("x", " x "); return all }, {}); current: Vms.sizeOf(card.m.width || 0, card.m.height || 0); locked: card.busy
                onPicked: (v) => card.resize(v)
            }
            RowLayout {
                spacing: 8
                Field { id: custom; objectName: "vm-size"; Layout.maximumWidth: 150; placeholderText: "1440 x 900"; onAccepted: card.resize(text); Accessible.name: "Another size" }
                AppButton { objectName: "vm-size-set"; text: "Set"; enabled: custom.text !== "" && !card.busy; onClicked: card.resize(custom.text) }
                AppButton { visible: card.host.tiling === true; text: "Fill"; hint: "Back into its tile"; enabled: !card.busy; onClicked: card.asked("screen", { fill: true }, "Back in its tile") }
            }
        }
    }

    ColumnLayout {
        visible: card.opened && !card.broken
        Layout.fillWidth: true
        spacing: 12
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: theme.line }
        Banner {
            visible: !card.m.off
            tone: "info"
            Paragraph { width: Math.min(implicitWidth, parent.width); text: "Shut it down to change the greyed-out settings."; color: theme.foreground; font.pixelSize: 13 }
        }
        SettingRow {
            label: "Name"
            RowLayout {
                spacing: 8
                Field { id: rename; objectName: "vm-name"; Layout.maximumWidth: 240; text: card.m.name || ""; enabled: card.m.off === true; Accessible.name: "Name" }
                AppButton { text: "Rename"; enabled: card.m.off === true && !card.busy && rename.text.trim() !== "" && rename.text !== card.m.name; onClicked: card.set("name", rename.text.trim()) }
            }
        }
        VmSettings { id: settings; values: card.m; host: card.host; existing: true; locked: !card.m.off || card.busy; onChanged: (key, value) => card.set(key, value) }
        SettingRow {
            label: "Disk"; help: (card.m.snapshots || []).length ? "A disk with snapshots can't grow." : "It can only grow. Afterwards enlarge the partition inside the machine."
            ValueSlider {
                id: disk
                readonly property int now: card.details && card.details.disk_gb ? card.details.disk_gb : 0
                from: now; to: Math.max(now + 1, 500); value: now; format: (v) => v + " GB"
                locked: !card.m.off || card.busy || now === 0 || (card.m.snapshots || []).length > 0
                onCommitted: (v) => card.set("disk_gb", v)
            }
        }
        SettingRow {
            label: "Zoom"; help: "Makes everything in its window larger or smaller."
            Select {
                options: [50, 75, 100, 125, 150, 175, 200]; current: card.details ? card.details.zoom : 100; custom: card.details ? card.details.zoom + "%" : ""
                labels: ({ 50: "50%", 75: "75%", 100: "100%", 125: "125%", 150: "150%", 175: "175%", 200: "200%" }); enabled: !card.busy
                onPicked: (v) => card.asked("zoom", { percent: v }, "Zoom " + v + "%")
            }
        }
        SettingRow {
            label: "Shared clipboard"
            Select { options: ["bidirectional", "hosttoguest", "guesttohost", "disabled"]; labels: Vms.SHARING; current: card.m.clipboard; enabled: !card.busy && card.m.state !== "saved"; onPicked: (v) => card.set("clipboard", v) }
        }
        SettingRow {
            label: "Drag and drop"
            Select { options: ["bidirectional", "hosttoguest", "guesttohost", "disabled"]; labels: Vms.SHARING; current: card.m.draganddrop; enabled: !card.busy && card.m.state !== "saved"; onPicked: (v) => card.set("draganddrop", v) }
        }
        SettingRow {
            visible: card.m.has_drive === true
            label: "Disc in the drive"; help: "An .iso file from your Downloads folder."
            Select {
                readonly property string file: card.m.disc || ""
                options: [""].concat(card.installers.map(i => i.path)); current: file; custom: file.split("/").pop(); enabled: !card.busy && card.m.state !== "saved"
                labels: card.installers.reduce((all, i) => { all[i.path] = i.name; return all }, { "": "Empty" })
                onPicked: (v) => card.set("disc", v)
            }
        }
        SettingRow {
            label: "Snapshots"; help: "A point to go back to when something breaks."
            RowLayout {
                spacing: 8
                Field { id: shot; objectName: "vm-shot"; Layout.maximumWidth: 240; placeholderText: "Name, such as before update"; Accessible.name: "Snapshot name" }
                AppButton { text: "Take"; enabled: shot.text.trim() !== "" && !card.busy; onClicked: { card.asked("snapshot", { name: shot.text.trim() }, "Snapshot taken"); shot.clear() } }
            }
        }
        Repeater {
            model: (card.m.snapshots || []).length
            delegate: RowLayout {
                id: row
                required property int index
                readonly property var s: card.m.snapshots[index] || ({})
                Layout.fillWidth: true
                spacing: 8
                Words { text: row.s.name || ""; color: theme.foreground }
                Badge { visible: row.s.current === true; text: "latest"; tone: "info" }
                Words { text: row.s.note || ""; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
                AppButton {
                    text: "Go back to it"; enabled: !card.busy && (card.m.off === true || card.m.state === "saved"); hint: enabled ? "" : "Shut it down first"
                    onClicked: sure.ask("restore", "Go back to “" + row.s.name + "”?", "Everything done in " + card.m.name + " since then is lost.", "Go back", { snapshot: row.s.id })
                }
                AppButton { text: "Delete"; flat: true; enabled: !card.busy; onClicked: sure.ask("forget", "Delete the snapshot “" + row.s.name + "”?", "The machine stays as it is now; only the way back is gone. It can take a few minutes.", "Delete", { snapshot: row.s.id }) }
            }
        }
        Flow {
            Layout.fillWidth: true
            spacing: 8
            AppButton { text: "Open its folder"; glyph: "folder"; onClicked: client.openInBrowser("file://" + encodeURI(card.m.folder)) }
            AppButton {
                objectName: "vm-delete"
                text: "Delete machine"; glyph: "trash"; danger: true; enabled: !card.busy && (card.m.off === true || card.m.state === "saved"); hint: enabled ? "" : "Shut it down first"
                onClicked: sure.ask("delete", "Delete " + card.m.name + "?", "Its disk, with everything in it, and its snapshots are deleted. This can't be undone.", "Delete it", { name: card.m.name })
            }
        }
    }

    Confirm {
        id: sure
        property string what
        property var body2: ({})
        danger: true
        function ask(action, question, words, button, more) { what = action; title = question; body = words; okText = button; body2 = more || ({}); open() }
        onAccepted: card.asked(what, body2, ({ reset: "Restarted", poweroff: "Powered off", restore: "Back at the snapshot", forget: "Snapshot deleted", "delete": "Machine deleted" })[what])
    }
}
