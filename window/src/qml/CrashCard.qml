import QtQuick
import QtQuick.Layouts
import "Format.js" as Fmt

// One crash found in the system log, with what the black box recorded in its last two minutes.
Rectangle {
    id: card
    property var c
    property color series1: "#3987e5"
    property color series2: "#d95926"
    property bool open: false
    property var samples: null
    readonly property var s: c.summary || ({})
    readonly property var times: samples ? samples.map(x => x.ts) : []
    readonly property real from: times.length ? times[0] : c.end - 120

    function toggle() {
        if (!open && !samples) {
            client.call(card, "GET", "/blackbox/crashes/" + c.boot, {}, (r, error) => {
                if (error !== "") { window.toast(error, "bad"); return }
                samples = r.samples
                open = true
            })
            return
        }
        open = !open
    }
    function deg(v) { return Math.round(v) + "°" }
    function celsius(v) { return v !== null && v !== undefined ? Math.round(v) + "°C" : "—" }

    Layout.fillWidth: true
    implicitHeight: inner.implicitHeight + 24
    radius: 8 * theme.round
    color: theme.background
    border.color: Qt.rgba(theme.bad.r, theme.bad.g, theme.bad.b, .45)
    objectName: "crash-" + c.boot

    ColumnLayout {
        id: inner
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Glyph { name: "warning"; color: theme.bad }
            Words { text: Fmt.dateTime(card.c.end); color: theme.foreground; font.weight: Font.DemiBold; elide: Text.ElideNone }
            Words { text: "after " + Fmt.duration(card.c.minutes) + " of use"; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
            AppButton { visible: card.c.recorded; text: card.open ? "Hide" : "Last 2 minutes"; flat: true; onClicked: card.toggle() }
            Badge { visible: !card.c.recorded; text: "no recording (before the black box)" }
        }
        Flow {
            visible: card.c.recorded
            Layout.fillWidth: true
            spacing: 8
            Chip { label: "CPU peak"; value: card.celsius(card.s.cpu_temp_max); tone: (card.s.cpu_temp_max || 0) >= 90 ? "bad" : (card.s.cpu_temp_max || 0) >= 80 ? "warn" : "" }
            Chip { label: "CPU load"; value: card.s.cpu_usage_avg !== null && card.s.cpu_usage_avg !== undefined ? Math.round(card.s.cpu_usage_avg) + "%" : "—" }
            Chip { label: "GPU peak"; value: card.s.gpu_temp_max !== null && card.s.gpu_temp_max !== undefined ? Math.round(card.s.gpu_temp_max) + "°C" : card.s.gpu_state === "suspended" ? "asleep" : "—" }
            Chip { label: "Power"; value: card.s.ac ? "charger" : "battery" }
            Chip { label: "Mode"; value: (card.s.profile || "?") + (card.s.stability ? " + Stability" : "") }
            Chip { visible: card.s.gap_to_end !== null && card.s.gap_to_end !== undefined && card.s.gap_to_end > 10; label: "Last reading"; value: Math.round(card.s.gap_to_end || 0) + " s before the end" }
        }
        // the charts are built only once opened
        Loader {
            objectName: "crash-charts"
            Layout.fillWidth: true
            active: card.open && card.samples !== null
            visible: active
            sourceComponent: ColumnLayout {
                spacing: 10
                LineChart {
                    times: card.times; from: card.from; to: card.c.end; bucket: 2; plotHeight: 130; format: card.deg
                    markers: [{ t: card.c.end, label: "Froze / reset here" }]
                    series: [{ key: "cpu", label: "CPU °C", color: card.series1, values: card.samples.map(x => x.cpu_temp) },
                             { key: "gpu", label: "GPU °C", color: card.series2, values: card.samples.map(x => x.gpu_temp) }]
                }
                LineChart {
                    times: card.times; from: card.from; to: card.c.end; bucket: 2; plotHeight: 110; zeroBased: true
                    format: v => Math.round(v) + "%"
                    markers: [{ t: card.c.end, label: "Froze / reset here" }]
                    series: [{ key: "use", label: "CPU load", color: card.series1, values: card.samples.map(x => x.cpu_usage) }]
                }
            }
        }
    }
}
