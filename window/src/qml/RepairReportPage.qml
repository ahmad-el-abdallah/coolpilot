import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import CoolPilot
import "Format.js" as Fmt
import "Report.js" as Report

// Everything a service center needs about the fault, in one document (frontend/src/features/diagnostics/RepairReportPage.tsx).
// "Save as PDF" lays the same words out on A4 pages; there is no print dialog.
ScrollPage {
    id: page
    readonly property bool shown: window.page === "report"
    property string days: "30"
    readonly property var r: reportState.data
    readonly property var s: r ? r.summary : null
    property string symptoms: ""
    property bool dirty: false
    readonly property string title: r ? "Repair report - " + r.device.name : "Repair report"
    readonly property var recorded: r ? r.crashes.filter(c => c.recorded) : []
    readonly property bool coolAtCrash: recorded.length > 0 && recorded.every(c => (c.summary.cpu_temp_max || 0) < 90 && (c.summary.gpu_temp_max || 0) < 87)

    // the length of the report is asked for at once when it changes
    Poller { id: reportState; path: "/report?days=" + page.days; interval: 120000; active: page.shown }
    // a poll never replaces words being typed
    onRChanged: if (r && !dirty) symptoms = r.symptoms

    function exclude(boot, out) {
        client.call(page, "POST", "/report/exclude", { boot: boot, excluded: out }, (res, error) => {
            if (error !== "") window.toast(error, "bad"); else window.toast(out ? "Left out of the report" : "Back in the report", "good")
            reportState.refresh()
        })
    }
    function saveSymptoms() {
        client.call(page, "POST", "/report/symptoms", { symptoms: symptoms }, (res, error) => {
            if (error !== "") { window.toast(error, "bad"); reportState.refresh(); return }
            dirty = false
            window.toast("Symptoms saved", "good")
            reportState.refresh()
        })
    }
    function html() { return Report.build(r, symptoms, title) }
    function fileName(ext) { return title.replace(/[^\w-]+/g, "-").toLowerCase() + ext }
    function savePdf() {
        const saved = files.savePdf(fileName(".pdf"), html())
        if (saved.error) window.toast(saved.error, "bad"); else window.toast("Saved to " + saved.path, "good")
    }
    function saveHtml() {
        const saved = files.saveDownload(fileName(".html"), html())
        if (saved.error) window.toast(saved.error, "bad"); else window.toast("Saved to " + saved.path, "good")
    }
    function mce() {
        const m = r.machine_checks
        return !m.checked ? "Could not read the kernel log." : m.count === 0 ? "None logged in the last " + r.window_days + " days — the CPU did not report any internal hardware error before the freezes." : m.count + " logged:"
    }
    function celsius(v) { return v !== null && v !== undefined ? Math.round(v) + "°C" : "—" }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.r; text: reportState.error !== "" ? reportState.error : "Collecting the report…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !!page.r
            title: "Repair report"
            subtitle: "Everything a service center needs about the fault, in one document. Review it, add your own words, then save it as a PDF."
            objectName: "repair-report"
            Segmented {
                options: ["14", "30", "90"]
                labels: ({ "14": "Last 14 days", "30": "Last 30 days", "90": "Last 90 days" })
                current: page.days
                onPicked: (v) => page.days = v
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                AppButton { text: "Save as PDF"; primary: true; onClicked: page.savePdf() }
                AppButton { text: "Download as HTML"; onClicked: page.saveHtml() }
                Words { text: "Goes into your Downloads folder. Includes your serial number — only share it with the repair center."; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
            }
        }

        Card {
            visible: !!page.r
            title: page.title
            subtitle: page.r ? "Generated " + Fmt.dateTime(page.r.generated) + " · covers the last " + page.r.window_days + " days" : ""

            Words { text: "Device"; color: theme.foreground; font.weight: Font.DemiBold; font.pixelSize: 15 }
            Table {
                columns: ["", ""]
                widths: [1, 3]
                rows: page.r ? [["Model", page.r.device.name + (page.r.device.model && page.r.device.model !== page.r.device.name ? " (" + page.r.device.model + ")" : "")],
                                ["Serial number", { text: page.r.device.serial || "—", mono: true }], ["BIOS", page.r.device.bios], ["CPU", page.r.device.cpu || "—"]]
                                .concat(page.r.device.gpu ? [["GPU", page.r.device.gpu]] : [])
                                .concat([["Operating system", (page.r.device.os || "Linux") + " (kernel " + page.r.device.kernel + ")"]])
                                .concat(page.r.warranty ? [["Warranty", (page.r.warranty.territory ? page.r.warranty.territory + ", " : "") + (page.r.warranty.start ? page.r.warranty.start + " → " : "until ") + page.r.warranty.end + (page.r.warranty.note ? " · " + page.r.warranty.note : "")]] : []) : []
            }

            Words { text: "Symptoms"; color: theme.foreground; font.weight: Font.DemiBold; font.pixelSize: 15 }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 110
                radius: 6 * theme.round
                color: theme.button
                border.color: notes.activeFocus ? theme.accent : "transparent"
                ScrollView {
                    anchors.fill: parent
                    TextArea {
                        id: notes
                        text: page.symptoms
                        wrapMode: TextArea.Wrap
                        color: theme.foreground; placeholderTextColor: theme.dim
                        selectionColor: theme.accent; selectedTextColor: theme.accentForeground
                        font.pixelSize: 14
                        padding: 10
                        placeholderText: "Describe the problem in your own words, e.g. “The laptop freezes or restarts by itself under load, especially when it is moved or picked up. It started last month.”"
                        background: null
                        Accessible.name: "Symptoms"
                        onTextChanged: if (text !== page.symptoms) { page.symptoms = text; page.dirty = true }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                AppButton { text: "Save"; enabled: page.dirty; onClicked: page.saveSymptoms() }
                Words { visible: page.dirty; text: "unsaved changes"; color: theme.dim; font.pixelSize: 12 }
                Item { Layout.fillWidth: true }
            }

            Words { text: "Summary"; color: theme.foreground; font.weight: Font.DemiBold; font.pixelSize: 15 }
            GridLayout {
                Layout.fillWidth: true
                columns: page.width > 700 ? 5 : 2
                columnSpacing: 14; rowSpacing: 10
                Stat { label: "Sessions"; value: page.s ? String(page.s.sessions) : "" }
                Stat { label: "Ended in a crash"; value: page.s ? page.s.crashes + (page.s.sessions ? " (" + Math.round(100 * page.s.crashes / page.s.sessions) + "%)" : "") : ""; tone: page.s && page.s.crashes ? "bad" : "good" }
                Stat { label: "First crash"; value: page.s && page.s.first_crash ? Fmt.dateOnly(page.s.first_crash) : "—" }
                Stat { label: "Last crash"; value: page.s && page.s.last_crash ? Fmt.dateOnly(page.s.last_crash) : "—" }
                Stat { label: "CPU hardware errors (MCE)"; value: page.r ? String(page.r.machine_checks.checked ? page.r.machine_checks.count : "?") : "" }
            }
            Words {
                Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.dim; font.pixelSize: 13
                text: "A “crash” is a session that ended without a normal shutdown: the system log stops abruptly (freeze or spontaneous restart)."
                      + (page.s && page.s.stability_on ? " A low-power, low-temperature “Stability mode” is currently in use as a workaround to reduce the freezes." : "")
            }

            Words { text: "Crash timeline"; color: theme.foreground; font.weight: Font.DemiBold; font.pixelSize: 15 }
            Words { visible: !!page.r && page.r.crashes.length === 0; text: "No crashes in this period."; color: theme.dim }
            Table {
                visible: !!page.r && page.r.crashes.length > 0
                columns: ["When", "After", "CPU peak", "CPU load", "GPU peak", "Power", ""]
                widths: [1.3, 0.8, 0.8, 0.8, 0.8, 0.8, 1]
                rows: page.r ? page.r.crashes.map(c => [Fmt.dateTime(c.end), Fmt.duration(c.minutes)].concat(c.recorded
                      ? [page.celsius(c.summary.cpu_temp_max), c.summary.cpu_usage_avg !== null && c.summary.cpu_usage_avg !== undefined ? Math.round(c.summary.cpu_usage_avg) + "%" : "—", page.celsius(c.summary.gpu_temp_max), c.summary.ac ? "charger" : "battery"]
                      : ["not recorded (before monitoring)", "", "", ""]).concat([{ text: "Not a fault", link: true }])) : []
                onLinked: (row) => page.exclude(page.r.crashes[row].boot, true)
            }
            Words {
                visible: !!page.s && page.s.excluded > 0
                Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.dim; font.pixelSize: 13
                text: page.s ? (page.s.excluded === 1 ? "1 other session without a normal shutdown was marked by the owner as an intentional power-off and is not counted."
                                                      : page.s.excluded + " other sessions without a normal shutdown were marked by the owner as intentional power-offs and are not counted.") : ""
            }
            Words {
                visible: !!page.r && page.r.excluded.length > 0
                text: page.r ? "Sessions you left out (" + page.r.excluded.length + ")" : ""; color: theme.dim; font.pixelSize: 13
            }
            Table {
                visible: !!page.r && page.r.excluded.length > 0
                columns: ["When", "Length", ""]
                widths: [1.5, 1, 1]
                rows: page.r ? page.r.excluded.map(x => [Fmt.dateTime(x.end), Fmt.duration(x.minutes), { text: "put back", link: true }]) : []
                onLinked: (row) => page.exclude(page.r.excluded[row].boot, false)
            }
            Words {
                visible: !!page.s && page.s.recorded_crashes > 0
                Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.dim; font.pixelSize: 13
                text: "For recorded crashes the values are from the last two minutes before the freeze (sampled every 2 s and written to disk)."
                      + (page.coolAtCrash ? " In every recorded crash the CPU stayed below 90 °C and the GPU below 87 °C, i.e. the machine was not overheating when it stopped." : "")
            }

            Words { text: "CPU hardware errors (machine checks)"; color: theme.foreground; font.weight: Font.DemiBold; font.pixelSize: 15 }
            Words { Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.body; text: page.r ? page.mce() : "" }
            Console { visible: !!page.r && page.r.machine_checks.examples.length > 0; text: page.r ? page.r.machine_checks.examples.join("\n") : ""; maxHeight: 160 }

            Words { text: "Stress tests performed"; color: theme.foreground; font.weight: Font.DemiBold; font.pixelSize: 15 }
            Words { visible: !!page.r && page.r.tests.length === 0; text: "No stress tests recorded."; color: theme.dim }
            Table {
                visible: !!page.r && page.r.tests.length > 0
                columns: ["When", "Test", "Ran for", "Result"]
                rows: page.r ? page.r.tests.map(t => [Fmt.dateTime(t.start), t.test, t.seconds < 90 ? t.seconds + " s" : Math.round(t.seconds / 60) + " min",
                                                    t.result === "crashed" ? { text: "machine crashed", tone: "bad" } : t.result]) : []
            }
        }
    }
}
