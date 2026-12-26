import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import CoolPilot
import "Format.js" as Fmt

// The crash test, and what was left behind after a crash (frontend/src/features/diagnostics/CrashDiagnosticsPage.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "diagnostics"
    readonly property var st: diag.data
    readonly property var logs: logsState.data
    readonly property var crashes: crashList.data
    readonly property bool running: !!st && st.running
    property string test: "cpu"
    property int minutes: 10
    property string report: ""
    property var openLog: null
    property string lastMark: ""
    readonly property var help: ({ idle: "No load — does moving alone crash it?", cpu: "All CPU cores at 100%", ram: "Memory stress with verification (also loads CPU)",
                                   gpu: "Discrete GPU 3D load (glmark2)", disk: "SSD read/write stress", all: "CPU + GPU + SSD together" })
    // the laptop seen from above: [area, column, row]
    readonly property var pad: [["7", 0, 0], ["8", 2, 0], ["1", 0, 1], ["2", 1, 1], ["3", 2, 1], ["4", 0, 2], ["5", 1, 2], ["6", 2, 2]]
    readonly property int crashCount: crashes ? crashes.boots.filter(b => b.ending === "crash").length : 0
    readonly property int elapsed: st && st.started ? Math.floor((Date.now() / 1000 - st.started) / 60) : 0

    // asked quickly only while a test runs
    Poller { id: diag; path: "/diag"; interval: page.running ? 2000 : 10000; active: page.shown }
    Poller { id: logsState; path: "/diag/logs"; interval: 15000; active: page.shown }
    Poller { id: crashList; path: "/diag/crashes"; interval: 60000; active: page.shown }
    onRunningChanged: if (!running && st) logsState.refresh()

    function act(method, path, body, message, done) {
        client.call(page, method, path, body, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); return }
            if (message) window.toast(message, "good")
            diag.refresh()
            if (done) done(r)
        })
    }
    function mark(k) { act("POST", "/diag/mark", { area: k }, "", () => { lastMark = st && st.areas[k] ? st.areas[k] : k }) }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.st; text: diag.error !== "" ? diag.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !!page.st
            objectName: "crash-test"
            title: "Crash test"
            subtitle: "Loads one component while logging sensors to disk every 0.5 s. If it freezes, reboot and open “Crash report”."
            Badge { visible: page.running; text: page.running ? "running: " + page.st.test + " · " + page.elapsed + "/" + page.st.minutes + " min" : ""; tone: "warn" }
            Banner { visible: !!page.st && !page.st.available; tone: "bad"; Words { text: "~/crashdiag/crashdiag.sh not found."; color: theme.foreground } }

            // choosing a test
            ColumnLayout {
                visible: !page.running
                Layout.fillWidth: true
                spacing: 10
                GridLayout {
                    Layout.fillWidth: true
                    columns: page.width > 760 ? 3 : 1
                    columnSpacing: 8; rowSpacing: 8
                    Repeater {
                        model: page.st ? page.st.tests.length : 0
                        delegate: AbstractButton {
                            id: tile
                            required property int index
                            readonly property string name: page.st.tests[index]
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            implicitHeight: 58
                            focusPolicy: Qt.StrongFocus
                            Accessible.name: name + ". " + (page.help[name] || "")
                            Accessible.role: Accessible.RadioButton
                            Keys.onReturnPressed: click()
                            onClicked: page.test = name
                            background: Rectangle {
                                radius: 8 * theme.round
                                color: page.test === tile.name ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, .16) : tile.hovered ? theme.buttonHover : theme.button
                                border.color: page.test === tile.name ? theme.accent : "transparent"
                                FocusRing { corner: 8; shown: tile.visualFocus }
                            }
                            contentItem: Column {
                                spacing: 2
                                Words { text: tile.name; color: theme.foreground; font.weight: Font.DemiBold; width: parent.width }
                                Words { text: page.help[tile.name] || ""; color: theme.dim; font.pixelSize: 12; width: parent.width }
                            }
                            hoverEnabled: true
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                        }
                    }
                }
                SettingRow {
                    label: "Minutes"
                    ValueSlider {
                        id: length
                        Layout.maximumWidth: 320
                        from: 1; to: 120
                        value: page.minutes
                        marks: [5, 10, 30, 60]
                        format: v => v + " min"
                        onCommitted: (v) => { page.minutes = v; length.settled() }
                    }
                }
                AppButton {
                    text: "Start test"; primary: true
                    enabled: !!page.st && page.st.available
                    onClicked: page.act("POST", "/diag/start", { test: page.test, minutes: page.minutes }, "Started " + page.test + " test")
                }
            }

            // while it runs
            ColumnLayout {
                visible: page.running
                Layout.fillWidth: true
                spacing: 10
                Words {
                    Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.dim
                    text: "Wait ~2 min, then press on an area of the laptop and click the same area here first. After a crash, the last mark in the log tells where you were pressing." + (page.lastMark ? " Last mark: " + page.lastMark : "")
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.maximumWidth: 520
                    implicitHeight: padGrid.implicitHeight + 24
                    radius: 10 * theme.round
                    color: theme.background; border.color: theme.line
                    GridLayout {
                        id: padGrid
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
                        columns: 3; columnSpacing: 8; rowSpacing: 8
                        Repeater {
                            model: page.pad.length
                            delegate: AppButton {
                                required property int index
                                readonly property var cell: page.pad[index]
                                Layout.column: cell[1]; Layout.row: cell[2]
                                Layout.fillWidth: true; Layout.preferredWidth: 1
                                primary: !!page.st && page.lastMark === page.st.areas[cell[0]]
                                text: cell[0] + "  " + (page.st && page.st.areas[cell[0]] ? page.st.areas[cell[0]] : "")
                                onClicked: page.mark(cell[0])
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    AppButton { text: "9 · lifting / tilting"; primary: !!page.st && page.lastMark === page.st.areas["9"]; onClicked: page.mark("9") }
                    AppButton { text: "0 · not touching"; primary: !!page.st && page.lastMark === page.st.areas["0"]; onClicked: page.mark("0") }
                    Item { Layout.fillWidth: true }
                    AppButton { text: "Stop test"; danger: true; onClicked: page.act("POST", "/diag/stop", {}, "Test stopped — survived") }
                }
            }
            Console { visible: !!page.st && page.st.output.length > 0; text: page.st ? page.st.output.slice(-12).join("\n") : ""; maxHeight: 200 }
        }

        Card {
            visible: !!page.st
            title: "Crash report"
            subtitle: "What the machine was doing right before the last test crashed"
            AppButton { text: "Load report"; onClicked: page.act("GET", "/diag/report", {}, "", r => page.report = r.report) }
            Words { visible: page.report === ""; text: "Click “Load report” after a crash + reboot."; color: theme.dim }
            Console { visible: page.report !== ""; text: page.report; maxHeight: 360 }
        }

        GridLayout {
            visible: !!page.st
            Layout.fillWidth: true
            columns: page.width > 1000 ? 2 : 1
            columnSpacing: 14; rowSpacing: 14
            Card {
                title: "Crash history"
                subtitle: page.crashes ? page.crashCount + " of the last " + page.crashes.boots.length + " sessions ended without a shutdown" : ""
                Table {
                    columns: ["Started", "Length", "Ended"]
                    widths: [1.4, 1, 1.2]
                    rows: page.crashes ? page.crashes.boots.map(b => [Fmt.dateTime(b.start), Fmt.duration(b.minutes),
                        b.ending === "crash" ? { text: "crash / freeze", badge: "bad" } : b.ending === "running" ? { text: "now", badge: "info" } : { text: b.ending, badge: "good" }]) : []
                }
            }
            Card {
                title: "Test logs"
                subtitle: page.logs && page.logs.results.length ? page.logs.results.length + " tests survived" : ""
                Words { visible: !!page.logs && page.logs.logs.length === 0; text: "No test logs yet."; color: theme.dim }
                Table {
                    visible: !!page.logs && page.logs.logs.length > 0
                    columns: ["Log", "Test", "Time", "Marks", ""]
                    widths: [1.3, 0.8, 1.4, 0.6, 0.6]
                    rows: page.logs ? page.logs.logs.map(l => [{ text: l.name.slice(0, 15), mono: true }, l.test, (l.first || "") + "–" + (l.last || ""), l.marks ? String(l.marks) : "", { text: "view", link: true }]) : []
                    onLinked: (row) => page.act("GET", "/diag/logs/" + page.logs.logs[row].name, {}, "", r => page.openLog = r)
                }
                Console { visible: !!page.logs && page.logs.results.length > 0; text: page.logs ? page.logs.results.join("\n") : ""; maxHeight: 140 }
            }
        }

        Card {
            visible: page.openLog !== null
            title: page.openLog ? page.openLog.name : ""
            AppButton { text: "Close"; flat: true; onClicked: page.openLog = null }
            Console { text: page.openLog ? page.openLog.lines.slice(-60).join("\n") : ""; maxHeight: 360 }
            Words { visible: !!page.openLog && page.openLog.kernel.length > 0; text: "Kernel messages"; color: theme.foreground; font.weight: Font.DemiBold }
            Console { visible: !!page.openLog && page.openLog.kernel.length > 0; text: page.openLog ? page.openLog.kernel.join("\n") : ""; maxHeight: 220 }
        }
    }
}
