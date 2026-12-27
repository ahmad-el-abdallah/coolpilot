import QtQuick
import QtQuick.Layouts
import CoolPilot
import "Format.js" as Fmt

// Desktop alerts: what to watch, and the ones sent lately (frontend/src/features/alerts/AlertsPage.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "alerts"
    readonly property var info: alertsState.data
    readonly property var marks: ({ cpu_hot: [85, 90, 95], battery_low: [10, 20, 30] })
    property bool testing: false

    Poller { id: alertsState; path: "/alerts"; interval: 15000; active: page.shown }

    function save(body, message, done) {
        client.call(page, "POST", "/alerts", body, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); alertsState.refresh(); if (done) done(false); return }
            alertsState.put(r)
            window.toast(message, "good")
            if (done) done(true)
        })
    }
    function setItem(it, patch, message, done) { const items = {}; items[it.kind] = patch; save({ items: items }, message, done) }
    function test() {
        testing = true
        client.call(page, "POST", "/alerts/test", {}, (r, error) => {
            testing = false
            if (error !== "") { window.toast(error, "bad"); return }
            if (r.sent) window.toast("Test alert sent — you should see it on your desktop now", "good")
            else window.toast("The test alert couldn't be shown: " + r.error, "bad")
        })
    }
    function clearRecent() {
        client.call(page, "DELETE", "/alerts/recent", {}, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); return }
            alertsState.put(r)
        })
    }
    function shownOn(a) {
        if (a.sent) return { text: "shown", badge: "good" }
        return Date.now() / 1000 - a.ts < 3600 ? { text: "waiting for a desktop", badge: "info" } : { text: "not shown", badge: "" }
    }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.info; text: alertsState.error !== "" ? alertsState.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !!page.info
            title: "Desktop alerts"
            subtitle: "CoolPilot watches the laptop in the background and shows a normal desktop notification when something needs your attention — even when this window is closed."
            Toggle {
                on: !!page.info && page.info.enabled
                text: "Desktop alerts"
                onClicked: page.save({ enabled: !on }, on ? "Desktop alerts off" : "Desktop alerts on")
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                AppButton { text: page.testing ? "Sending…" : "Send a test alert"; enabled: !page.testing; onClicked: page.test() }
                Words {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap; elide: Text.ElideNone
                    color: theme.dim; font.pixelSize: 12
                    text: !page.info ? "" : page.info.desktops
                          ? (page.info.desktops === 1 ? "Your desktop is" : page.info.desktops + " desktops are") + " ready to show alerts."
                          : "No logged-in desktop found right now — alerts are kept below and shown once you log in."
                }
            }
            Banner {
                visible: !!page.info && !page.info.enabled
                Words { text: "All alerts are off. The switches below keep your choices for when you turn them back on."; color: theme.foreground }
            }
        }

        Card {
            visible: !!page.info
            title: "What to alert about"
            Repeater {
                model: page.info ? page.info.items.length : 0
                delegate: SettingRow {
                    id: row
                    required property int index
                    readonly property var it: page.info.items[index]
                    objectName: "alert-" + it.kind
                    label: it.label; help: it.help
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        ValueSlider {
                            id: threshold
                            visible: row.it.threshold !== undefined
                            Layout.maximumWidth: 320
                            from: row.it.min !== undefined ? row.it.min : 0
                            to: row.it.max !== undefined ? row.it.max : 100
                            value: row.it.threshold !== undefined ? row.it.threshold : 0
                            marks: page.marks[row.it.kind] || []
                            format: v => v + (row.it.unit || "")
                            locked: !page.info.enabled || !row.it.enabled
                            onCommitted: (v) => page.setItem(row.it, { threshold: v },
                                "Alert when " + (row.it.kind === "battery_low" ? "the battery drops to " : "the CPU reaches ") + v + (row.it.unit || ""),
                                ok => { if (ok) threshold.settled(); else threshold.snapBack() })
                        }
                        Toggle {
                            on: row.it.enabled
                            enabled: page.info.enabled
                            text: row.it.label
                            onClicked: page.setItem(row.it, { enabled: !on }, row.it.label + ": alert " + (on ? "off" : "on"))
                        }
                    }
                }
            }
        }

        Card {
            visible: !!page.info
            title: "Recent alerts"
            AppButton { visible: !!page.info && page.info.recent.length > 0; text: "Clear"; flat: true; onClicked: page.clearRecent() }
            Words { visible: !!page.info && page.info.recent.length === 0; text: "No alerts yet."; color: theme.dim }
            Table {
                visible: !!page.info && page.info.recent.length > 0
                columns: ["When", "Alert", "On the desktop"]
                widths: [1, 3, 1.3]
                rows: page.info ? page.info.recent.map(a => [{ text: Fmt.dateTime(a.ts), mono: true }, { text: a.title + "\n" + a.body, tone: a.critical ? "bad" : "" }, page.shownOn(a)]) : []
            }
        }
    }
}
