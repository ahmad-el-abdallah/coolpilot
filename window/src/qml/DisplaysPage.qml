import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import CoolPilot
import "DisplayPlacement.js" as P

// Arrange the displays and set each one (frontend/src/features/devices/DisplaysPage.tsx). Every change is
// sent with confirm: true, so the service undoes it by itself unless it is kept: that is what saves the
// day when the screen you were using goes dark.
ScrollPage {
    id: page
    readonly property bool shown: window.page === "displays"
    readonly property var info: monitorsState.data
    readonly property bool pending: !!info && info.confirm_seconds !== null && info.confirm_seconds !== undefined
    property string picked
    property var moved: ({})       // display -> where it was dragged to, not applied yet
    property bool busy: false
    readonly property var monitors: info && info.monitors ? info.monitors : []
    readonly property bool scaled: info && info.scaled !== undefined ? info.scaled : true
    readonly property var boxes: P.boxesOf(monitors, scaled).map(b => moved[b.name] ? Object.assign({}, b, moved[b.name]) : b)
    readonly property var showing: monitors.filter(m => !m.disabled && !m.mirror_of)
    readonly property var selected: monitors.filter(m => m.name === picked && !m.mirror_of)[0] || showing.filter(m => m.primary)[0] || monitors[0]
    readonly property bool several: monitors.length > 1
    readonly property bool isMoved: Object.keys(moved).length > 0
    readonly property string now: !several || showing.length === monitors.length ? "extend"
        : showing.length === 1 && monitors.every(m => m === showing[0] || m.mirror_of) ? "duplicate"
        : showing.length === 1 && monitors.every(m => m === showing[0] || m.disabled) ? "only:" + showing[0].name : "mixed"

    // asked more often while a change is waiting to be kept
    Poller { id: monitorsState; path: "/monitors"; interval: page.pending ? 2000 : 5000; active: page.shown }

    function send(path, body) {
        busy = true
        client.call(page, "POST", "/monitors/" + path, body, (r, error) => {
            busy = false
            if (error !== "") { window.toast(error, "bad"); monitorsState.refresh(); return }
            if (r.monitors) monitorsState.put(r)
            moved = ({})
        })
    }
    // The window draws the numbers itself (the service can't: it has no display of the user's)
    function identify() {
        const signs = []
        for (const m of showing) {
            const numbers = [m.number].concat(monitors.filter(c => c.mirror_of === m.name).map(c => c.number)).sort((a, b) => a - b)
            signs.push({ x: m.x, y: m.y, text: numbers.join(" | ") })
        }
        signsView.show(signs)
    }
    IdentifySigns { id: signsView }
    function change(changes) { send("arrange", { monitors: changes, confirm: true }) }
    function project(value) {
        const i = value.indexOf(":")
        const body = { mode: i < 0 ? value : value.slice(0, i), confirm: true }
        if (i >= 0 && value.slice(i + 1) !== "") body.name = value.slice(i + 1)
        send("project", body)
    }
    function applyMoves() { change(boxes.filter(b => !b.off).map(b => ({ name: b.name, x: b.x, y: b.y }))) }
    onPendingChanged: if (pending) keep.open(); else keep.close()
    Component.onCompleted: if (pending) keep.open()

    // "Keep these display settings?": counts down here too, but the service is the one that undoes it
    Sheet {
        id: keep
        title: "Keep these display settings?"
        sheetWidth: 440
        closePolicy: Popup.NoAutoClose
        property int left: page.info && page.pending ? page.info.confirm_seconds : 0
        Connections { target: page; function onInfoChanged() { if (page.pending) keep.left = page.info.confirm_seconds } }
        Timer {
            interval: 1000; repeat: true; running: keep.visible
            onTriggered: { keep.left = Math.max(0, keep.left - 1); if (keep.left === 0) monitorsState.refresh() }
        }
        Words { text: "Going back to the previous settings in " + keep.left + (keep.left === 1 ? " second." : " seconds."); color: theme.foreground; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; Accessible.role: Accessible.StaticText }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            AppButton { text: "Revert"; enabled: !page.busy; onClicked: page.send("revert", {}) }
            AppButton { text: "Keep changes"; primary: true; enabled: !page.busy; onClicked: page.send("keep", {}) }
        }
    }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.info; text: monitorsState.error !== "" ? monitorsState.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }
        Card {
            visible: !!page.info && !page.info.available
            title: "Displays"
            Words { text: "CoolPilot can't arrange displays on this desktop. It works on Hyprland, GNOME, KDE Plasma, Sway and X11 desktops."; color: theme.foreground; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
        }
        Card {
            visible: !!page.info && page.info.available === true
            objectName: "display-canvas"
            title: "Displays"
            subtitle: page.several ? "Select a display to change its settings. Drag one to where it stands on your desk." : "Connect another display and it appears here."
            DisplayArrangement {
                Layout.fillWidth: true
                boxes: page.boxes
                selected: page.selected ? page.selected.name : ""
                onSelect: (name) => page.picked = name
                onMoved: (name, x, y) => { const n = Object.assign({}, page.moved); n[name] = { x: x, y: y }; page.moved = n }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                AppButton { visible: page.isMoved; text: "Apply"; primary: true; enabled: !page.busy; onClicked: page.applyMoves() }
                AppButton { visible: page.isMoved; text: "Cancel"; enabled: !page.busy; onClicked: page.moved = ({}) }
                AppButton { visible: !page.isMoved; text: "Identify"; enabled: !page.busy; onClicked: page.identify() }
                Item { Layout.fillWidth: true }
                Select {
                    visible: page.several
                    enabled: !page.busy
                    Accessible.name: "Multiple displays"
                    custom: "Custom"
                    options: ["duplicate", "extend"].concat(page.monitors.map(m => "only:" + m.name))
                    labels: { const l = { duplicate: "Duplicate these displays", extend: "Extend these displays" }; for (const m of page.monitors) l["only:" + m.name] = "Show only on " + m.number; return l }
                    current: page.now
                    onPicked: (v) => page.project(v)
                }
            }
        }
        Card {
            id: sel
            visible: !!page.info && page.info.available === true && !!page.selected
            readonly property var m: page.selected || ({})
            readonly property bool off: m.disabled || !m.mode
            readonly property var mode: P.parseMode(m.mode)
            readonly property var modes: (m.available_modes || []).map(n => Object.assign({ name: n }, P.parseMode(n)))
            readonly property var sizes: { const seen = {}; return modes.filter(x => seen[x.size] ? false : (seen[x.size] = true)).sort((a, b) => b.width * b.height - a.width * a.height) }
            readonly property var rates: modes.filter(x => x.size === mode.size).sort((a, b) => b.rate - a.rate)
            readonly property var scales: (m.scales && m.scales[mode.size]) || [m.scale]
            readonly property var scale: scales.filter(s => Math.abs(s - m.scale) < 0.01)[0]
            readonly property var sources: page.monitors.length > 2 ? page.showing.filter(x => x !== m) : []
            readonly property var orientations: ["Landscape", "Portrait", "Landscape (flipped)", "Portrait (flipped)"]
            // a new resolution keeps the refresh rate if it can
            function withSize(size) {
                return modes.filter(x => x.size === size).sort((a, b) => Math.abs(a.rate - mode.rate) - Math.abs(b.rate - mode.rate))[0].name
            }
            title: m.number + " · " + m.label
            subtitle: off ? "This display is off." : m.name + (m.description && m.description !== m.label ? " · " + m.description : "")

            Badge { visible: !sel.off && sel.m.primary && page.several; text: "Main display"; tone: "good" }
            AppButton { visible: sel.off; text: "Turn on"; primary: true; enabled: !page.busy; onClicked: page.change([{ name: sel.m.name, enabled: true }]) }
            SettingRow {
                visible: !sel.off && page.several && !sel.m.primary
                label: "Main display"; help: "The one your desktop starts on."
                AppButton { text: "Make this my main display"; enabled: !page.busy; Layout.alignment: Qt.AlignLeft; onClicked: page.change([{ name: sel.m.name, primary: true }]) }
            }
            SettingRow {
                visible: !sel.off && (sel.scales.length > 1 || sel.scale === undefined)
                label: "Scale"; help: "Change the size of text, apps and other items."
                Select {
                    enabled: !page.busy
                    options: sel.scales
                    labels: { const l = {}; for (const s of sel.scales) l[s] = Math.round(s * 100) + "%"; return l }
                    current: sel.scale
                    custom: Math.round(sel.m.scale * 100) + "%"
                    onPicked: (v) => page.change([{ name: sel.m.name, scale: Number(v) }])
                }
            }
            SettingRow {
                visible: !sel.off
                label: "Display resolution"
                Select {
                    enabled: !page.busy
                    options: sel.sizes.map(x => x.size)
                    labels: { const l = {}; sel.sizes.forEach((x, i) => l[x.size] = x.width + " × " + x.height + (i === 0 ? " (Recommended)" : "")); return l }
                    current: sel.mode.size
                    onPicked: (v) => page.change([{ name: sel.m.name, mode: sel.withSize(v) }])
                }
            }
            SettingRow {
                visible: !sel.off
                label: "Refresh rate"
                Select {
                    enabled: !page.busy
                    options: sel.rates.map(x => x.name)
                    labels: { const l = {}; for (const x of sel.rates) l[x.name] = Number(x.rate.toFixed(2)) + " Hz"; return l }
                    current: sel.m.mode
                    onPicked: (v) => page.change([{ name: sel.m.name, mode: v }])
                }
            }
            SettingRow {
                visible: !sel.off
                label: "Display orientation"
                Select {
                    enabled: !page.busy
                    options: [0, 1, 2, 3]
                    labels: ({ 0: sel.orientations[0], 1: sel.orientations[1], 2: sel.orientations[2], 3: sel.orientations[3] })
                    current: sel.m.transform
                    onPicked: (v) => page.change([{ name: sel.m.name, transform: Number(v) }])
                }
            }
            SettingRow {
                visible: !sel.off && sel.sources.length > 0
                label: "This display"
                Select {
                    enabled: !page.busy
                    options: ["extend"].concat(sel.sources.map(s => s.name), ["off"])
                    labels: { const l = { extend: "Extend the desktop to it", off: "Disconnect it" }; for (const s of sel.sources) l[s.name] = "Show the same as " + s.number; return l }
                    current: "extend"
                    onPicked: (v) => page.change([v === "off" ? { name: sel.m.name, enabled: false } : { name: sel.m.name, mirror_of: v }])
                }
            }
        }
    }
}
