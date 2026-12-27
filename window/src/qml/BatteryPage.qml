import QtQuick
import QtQuick.Layouts
import CoolPilot
import "Format.js" as Fmt

// Charge, charge limit, and screen and keyboard (frontend/src/features/devices/BatteryPage.tsx).
ScrollPage {
    id: page
    readonly property var b: (sensors.data || {}).battery || ({})
    readonly property bool shown: window.page === "battery"
    readonly property var full: fullOnce.data || ({})
    readonly property var alerts: alertsState.data || ({})
    readonly property var low: (alerts.items || []).filter(i => i.kind === "battery_low")[0]

    Poller { id: fullOnce; path: "/battery/full-once"; interval: 20000; active: page.shown }
    Poller { id: alertsState; path: "/alerts"; interval: 15000; active: page.shown }

    function setFull(enabled) {
        client.call(page, "POST", "/battery/full-once", { enabled: enabled }, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); fullOnce.refresh(); return }
            fullOnce.put(r)
            window.toast(enabled ? "Charging to 100% — goes back to " + r.back_to + "% when full" : "Back to the normal charge limit", "good")
            store.refresh()
        })
    }
    function saveAlert(patch, message, done) {
        client.call(page, "POST", "/alerts", { items: { battery_low: patch } }, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); alertsState.refresh(); if (done) done(false); return }
            alertsState.put(r)
            window.toast(message, "good")
            if (done) done(true)
        })
    }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Card {
            title: "Battery"; subtitle: page.b.status || ""
            GridLayout {
                Layout.fillWidth: true
                columns: page.width > 700 ? 4 : 2
                columnSpacing: 14; rowSpacing: 10
                Stat { label: "Charge"; value: Fmt.pct(page.b.percent) }
                Stat { label: "Power"; value: Fmt.watts(page.b.watts); sub: page.b.ac ? "charger connected" : "on battery" }
                Stat { label: "Voltage"; value: page.b.volts ? page.b.volts + " V" : "—" }
                Stat { label: "Health"; value: Fmt.pct(page.b.health); sub: "of original capacity"; tone: page.b.health !== null && page.b.health !== undefined && page.b.health < 80 ? "warn" : "" }
            }
            SettingControl { key: "charge_limit" }
            SettingRow {
                visible: page.full.available === true
                objectName: "setting-full-once"
                label: "Charge to 100% once"
                help: page.full.active
                      ? "Charging to 100% now (" + (page.full.percent === null || page.full.percent === undefined ? "?" : page.full.percent) + "%). Goes back to " + page.full.back_to
                        + "% automatically when the battery is full, or by " + new Date((page.full.until || 0) * 1000).toLocaleString(Qt.locale(), "ddd HH:mm") + " at the latest."
                      : "Need the whole battery for a trip? Lift the limit for one full charge — your normal limit comes back automatically when the battery is full."
                Badge { visible: page.full.active === true; text: "active"; tone: "info" }
                AppButton {
                    Layout.alignment: Qt.AlignLeft
                    text: page.full.active ? "Cancel" : "Charge to 100% once"
                    primary: !page.full.active
                    onClicked: page.setFull(!page.full.active)
                }
            }
            SettingRow {
                visible: page.low !== undefined && page.low.threshold !== undefined
                objectName: "battery-low"
                label: "Low battery warning"
                help: page.alerts.enabled ? "Pops up once when the battery drops to this level while unplugged."
                                          : "Desktop alerts are switched off — turn them on from the Alerts page."
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    ValueSlider {
                        id: lowSlider
                        Layout.maximumWidth: 320
                        from: page.low && page.low.min !== undefined ? page.low.min : 5
                        to: page.low && page.low.max !== undefined ? page.low.max : 50
                        value: page.low && page.low.threshold !== undefined ? page.low.threshold : 0
                        marks: [10, 20, 30]
                        format: v => v + "%"
                        locked: !page.alerts.enabled || !(page.low && page.low.enabled)
                        onCommitted: (v) => page.saveAlert({ threshold: v }, "Warn me when the battery drops to " + v + "%", ok => { if (ok) lowSlider.settled(); else lowSlider.snapBack() })
                    }
                    Toggle {
                        on: page.low !== undefined && page.low.enabled
                        enabled: page.alerts.enabled === true
                        text: "Low battery warning"
                        onClicked: page.saveAlert({ enabled: !on }, "Low battery warning " + (on ? "off" : "on"))
                    }
                }
            }
        }
        Card {
            title: "Display & keyboard"
            SettingControl { key: "screen_brightness" }
            SettingControl { key: "panel_overdrive" }
            SettingControl { key: "kbd_backlight" }
        }
    }
}
