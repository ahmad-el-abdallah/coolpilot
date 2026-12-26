import QtQuick
import QtQuick.Layouts
import CoolPilot
import "Chart.js" as C
import "Format.js" as Fmt

// The black box recorder, the crashes, and charts of how the laptop has been (frontend/src/features/diagnostics/HistoryPage.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "history"
    property string range: "24h"
    property bool showAll: false
    readonly property var h: hist.data
    readonly property var bb: blackbox.data
    readonly property var crashes: crashList.data ? crashList.data.crashes : []
    readonly property var pts: h ? h.points : []
    readonly property var times: pts.map(p => p.t)
    readonly property var markers: h ? h.crashes.map(c => ({ t: c.t, label: "Crash · " + Fmt.dateTime(c.t) })) : []
    readonly property var bands: h ? C.stabilityBands(pts, h.bucket) : []
    readonly property color s1: theme.light ? "#2a78d6" : "#3987e5"
    readonly property color s2: theme.light ? "#eb6834" : "#d95926"
    readonly property var ranges: ["6h", "24h", "7d", "30d", "90d"]

    // a new range is asked for at once; the poller drops the old answer
    Poller { id: hist; path: "/history?range=" + page.range; interval: 60000; active: page.shown }
    Poller { id: blackbox; path: "/blackbox"; interval: 15000; active: page.shown }
    Poller { id: crashList; path: "/blackbox/crashes"; interval: 60000; active: page.shown }

    function setRecording(on) {
        client.call(page, "POST", "/blackbox", { enabled: on }, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); return }
            blackbox.put(r)
            window.toast(on ? "Black box on" : "Black box off", "good")
        })
    }
    function size(n) { return n > 1e6 ? (n / 1e6).toFixed(1) + " MB" : Math.round(n / 1e3) + " kB" }
    function deg(v) { return Math.round(v) + "°" }
    function watts(v) { return (v === 0 ? 0 : v.toFixed(v < 10 ? 1 : 0)) + " W" }
    function rpm(v) { return v >= 1000 ? (v / 1000).toFixed(1) + "k" : String(Math.round(v)) }
    function pick(key) { return pts.map(p => p[key]) }

    ColumnLayout {
        width: parent.width
        spacing: 14

        Card {
            visible: !!page.bb
            title: "Black box"
            subtitle: "Records temperatures, load, fans and power every few seconds, straight to disk — so the moments before a freeze are never lost."
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Badge { text: !page.bb ? "" : page.bb.enabled ? (page.bb.running ? "recording" : "not running") : "off"; tone: !page.bb ? "" : page.bb.enabled ? (page.bb.running ? "good" : "warn") : "" }
                Toggle { on: !!page.bb && page.bb.enabled; text: "Black box recording"; onClicked: page.setRecording(!on) }
                Words { text: "Recording"; color: theme.dim; font.pixelSize: 13 }
                Item { Layout.fillWidth: true }
            }
            Words {
                visible: !!page.bb
                Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.dim; font.pixelSize: 12
                text: page.bb ? "Every " + page.bb.interval + " s · " + page.bb.samples.toLocaleString(Qt.locale(), "f", 0) + " readings kept (3 days) · charts kept for a year · "
                                + page.bb.crashes_kept + (page.bb.crashes_kept === 1 ? " crash" : " crashes") + " captured · " + page.size(page.bb.db_bytes)
                                + (page.bb.last ? " · last reading " + new Date(page.bb.last.ts * 1000).toLocaleTimeString(Qt.locale(), "hh:mm:ss") : "") : ""
            }
            Banner { visible: !!page.bb && !!page.bb.error; tone: "bad"; Words { text: page.bb && page.bb.error ? "Recorder error: " + page.bb.error : ""; color: theme.foreground } }
            Banner {
                visible: !!page.bb && !page.bb.running && page.bb.enabled
                Words { text: "The recorder isn't running — it starts with the installed service (reinstall with sudo ./install.sh)."; color: theme.foreground }
            }
        }

        Card {
            title: "Crashes"
            objectName: "last-crash"
            subtitle: page.crashes.length ? page.crashes.length + (page.crashes.length === 1 ? " session" : " sessions") + " ended in a freeze or reset (from the system log). Sessions since the black box started include what the laptop was doing." : ""
            Words { visible: page.crashes.length === 0; text: "No crashes found."; color: theme.dim }
            Repeater {
                model: Math.min(page.crashes.length, page.showAll ? 1000 : 8)
                delegate: CrashCard { required property int index; c: page.crashes[index]; series1: page.s1; series2: page.s2 }
            }
            AppButton {
                visible: page.crashes.length > 8
                flat: true
                text: page.showAll ? "Show fewer" : "Show all " + page.crashes.length
                onClicked: page.showAll = !page.showAll
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Segmented {
                options: page.ranges
                labels: ({ "6h": "6 hours", "24h": "24 hours", "7d": "7 days", "30d": "30 days", "90d": "90 days" })
                current: page.range
                onPicked: (v) => page.range = v
            }
            Words { visible: !!page.h && !!page.h.oldest; text: page.h && page.h.oldest ? "History since " + Fmt.dateTime(page.h.oldest) : ""; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
            Item { Layout.fillWidth: !(page.h && page.h.oldest) }
        }

        Card {
            visible: !!page.h && page.pts.length === 0
            Words { Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.dim
                    text: "No history in this range yet — the black box started recording" + (page.h && page.h.oldest ? " " + Fmt.dateTime(page.h.oldest) : " recently") + ". Charts fill in after a few minutes." }
        }
        Words { visible: !page.h; text: hist.error !== "" ? hist.error : "Loading…"; color: theme.dim }

        Card {
            visible: page.pts.length > 0
            title: "Temperatures"; subtitle: "Average per interval · point at the chart for peaks"
            LineChart {
                times: page.times; from: page.h ? page.h.from : 0; to: page.h ? page.h.to : 1; bucket: page.h ? page.h.bucket : 1
                format: page.deg; markers: page.markers; bands: page.bands; bandLabel: page.bands.length ? "Stability mode on" : ""
                series: [{ key: "cpu", label: "CPU", color: page.s1, values: page.pick("cpu") }, { key: "gpu", label: "GPU", color: page.s2, values: page.pick("gpu") }]
                extraTip: (i) => "Peak CPU " + (page.pts[i].cpu_max !== null ? page.deg(page.pts[i].cpu_max) : "—") + " · GPU " + (page.pts[i].gpu_max !== null ? page.deg(page.pts[i].gpu_max) : "—")
                                 + " · load " + (page.pts[i].usage !== null ? Math.round(page.pts[i].usage) + "%" : "—")
            }
        }
        Card {
            visible: page.pts.length > 0
            title: "Battery power"; subtitle: "Draw while on battery, charge rate while plugged in"
            LineChart {
                times: page.times; from: page.h ? page.h.from : 0; to: page.h ? page.h.to : 1; bucket: page.h ? page.h.bucket : 1
                format: page.watts; zeroBased: true; plotHeight: 150; markers: page.markers; bands: page.bands
                series: [{ key: "bat", label: "Battery", color: page.s1, values: page.pick("bat_w") }]
                extraTip: (i) => (page.pts[i].ac || 0) >= 0.5 ? "on charger" : "on battery"
            }
        }
        Card {
            visible: page.pts.length > 0
            title: "Fan speed"; subtitle: "Average of both fans, rpm"
            LineChart {
                times: page.times; from: page.h ? page.h.from : 0; to: page.h ? page.h.to : 1; bucket: page.h ? page.h.bucket : 1
                format: page.rpm; zeroBased: true; plotHeight: 150; markers: page.markers; bands: page.bands
                series: [{ key: "fan", label: "Fans", color: page.s1, values: page.pick("fan") }]
            }
        }
    }
}
