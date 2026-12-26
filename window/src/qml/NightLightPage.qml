import QtQuick
import QtQuick.Layouts
import CoolPilot

// The blue-light filter (frontend/src/features/devices/NightLightPage.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "nightlight"
    readonly property var info: light.data
    property var draft: null      // what was changed and not applied yet; the poll never replaces it
    readonly property var d: draft || fromData(info)
    readonly property bool dirty: draft !== null
    readonly property var marks: [6500, 5000, 4000, 3000, 2000]

    Poller { id: light; path: "/nightlight"; interval: 15000; active: page.shown }

    function fromData(s) {
        if (!s) return ({ mode: "off", permanent_temp: 4000, day_temp: 6500, day_time: "07:00", night_temp: 4000, night_time: "20:00" })
        return { mode: s.mode, permanent_temp: s.permanent_temp, day_temp: s.day_temp, day_time: s.day_time, night_temp: s.night_temp, night_time: s.night_time }
    }
    function edit(key, value) { const n = Object.assign({}, d); n[key] = value; draft = n }
    // Whether applying this would change hyprsunset's file. Any such change restarts a running daemon, since it only
    // reads the file when it starts (even a plain temperature change would leave an old profile to fire at midnight).
    function changed() {
        if (!info) return false
        if (d.mode !== info.mode) return true
        if (d.mode === "permanent") return d.permanent_temp !== info.permanent_temp
        if (d.mode === "schedule") return d.day_temp !== info.day_temp || d.day_time !== info.day_time || d.night_temp !== info.night_temp || d.night_time !== info.night_time
        return false
    }
    readonly property bool willRestart: !!info && info.daemon_running && d.mode !== "off" && changed()
    readonly property bool needsDaemon: !!info && info.mode !== "off" && !info.daemon_running
    property bool busy: false

    function apply() {
        busy = true
        client.call(page, "POST", "/nightlight", d, (r, error) => {
            busy = false
            if (error !== "") { window.toast(error, "bad"); light.refresh(); return }
            light.put(r)
            draft = null
            window.toast(r.restarted ? "Applied — hyprsunset restarted to pick up the change" : "Applied", "good")
        })
    }
    function reapply() {
        client.call(page, "POST", "/nightlight", { mode: info.mode }, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); light.refresh(); return }
            light.put(r)
            window.toast("Re-applied", "good")
        })
    }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.info; text: light.error !== "" ? light.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }
        Card {
            visible: !!page.info && !page.info.available
            title: "Night Light"
            Words { text: "Not supported — this isn't a Hyprland session."; color: theme.foreground; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
        }
        Card {
            visible: !!page.info && page.info.available === true
            title: "Night Light"
            subtitle: "A blue-light filter via Hyprland's own hyprsunset daemon."
            objectName: "nightlight-page"
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Badge { visible: page.needsDaemon; text: "hyprsunset isn't running"; tone: "bad" }
                Badge { visible: !page.needsDaemon && !!page.info && page.info.mode !== "off"; text: "Currently " + (page.info ? page.info.live_temp : "") + "K"; tone: "good" }
                Badge { visible: !page.needsDaemon && !!page.info && page.info.mode === "off"; text: "Off"; tone: "info" }
                AppButton { visible: page.needsDaemon; flat: true; text: "Re-apply"; onClicked: page.reapply() }
                Item { Layout.fillWidth: true }
            }
            SettingRow {
                label: "Mode"
                Segmented {
                    options: ["off", "permanent", "schedule"]
                    labels: ({ off: "Off", permanent: "Permanent", schedule: "Schedule" })
                    current: page.d.mode
                    onPicked: (v) => page.edit("mode", v)
                }
            }
            SettingRow {
                visible: page.d.mode === "permanent"
                label: "Temperature"
                ValueSlider {
                    id: perm
                    Layout.maximumWidth: 420
                    from: 1000; to: 6500; stepSize: 100; marks: page.marks
                    format: v => v + "K"
                    value: page.d.permanent_temp
                    onCommitted: (v) => { page.edit("permanent_temp", v); perm.settled() }
                }
            }
            SettingRow {
                visible: page.d.mode === "schedule"
                label: "Day temperature"
                ValueSlider {
                    id: dayT
                    Layout.maximumWidth: 420
                    from: 1000; to: 6500; stepSize: 100; marks: page.marks
                    format: v => v + "K"
                    value: page.d.day_temp
                    onCommitted: (v) => { page.edit("day_temp", v); dayT.settled() }
                }
            }
            SettingRow {
                visible: page.d.mode === "schedule"
                label: "Day starts at"
                TimeField { value: page.d.day_time; onEdited: (t) => page.edit("day_time", t) }
            }
            SettingRow {
                visible: page.d.mode === "schedule"
                label: "Night temperature"
                ValueSlider {
                    id: nightT
                    Layout.maximumWidth: 420
                    from: 1000; to: 6500; stepSize: 100; marks: page.marks
                    format: v => v + "K"
                    value: page.d.night_temp
                    onCommitted: (v) => { page.edit("night_temp", v); nightT.settled() }
                }
            }
            SettingRow {
                visible: page.d.mode === "schedule"
                label: "Night starts at"
                TimeField { value: page.d.night_time; onEdited: (t) => page.edit("night_time", t) }
            }
            Words {
                visible: page.willRestart
                text: "Applying this briefly restarts hyprsunset — you may see a short flash back to normal colors while it reloads."
                color: theme.dim; font.pixelSize: 12; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                AppButton { visible: page.dirty; flat: true; text: "Reset"; onClicked: page.draft = null }
                AppButton { text: "Apply"; primary: true; enabled: page.dirty && !page.busy; busy: page.busy; onClicked: page.apply() }
            }
        }
    }
}
