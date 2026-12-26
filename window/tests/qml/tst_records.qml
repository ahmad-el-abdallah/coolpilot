import QtQuick
import QtTest
import "../../src/qml/Chart.js" as C
import "../../src/qml/Report.js" as Report

// The arithmetic of the History charts and the words of the repair report. Run by tests/run-qml.sh.
Item {
    TestCase {
        name: "Chart"
        function test_axisStepsAreRoundNumbers() {
            const t = C.niceTicks(41, 83)
            verify(t.length >= 2 && t.length <= 6, JSON.stringify(t))
            for (const v of t) compare(v % 10, 0, "round steps: " + v)
            verify(t[0] >= 41 && t[t.length - 1] <= 83)
        }
        function test_aFlatSeriesStillGetsAnAxis() {
            verify(C.niceTicks(50, 50).length >= 1)
        }
        function test_timeStepsFitTheWidth() {
            const day = 86400
            const t = C.timeTicks(1800000000, 1800000000 + day, 6)
            verify(t.length <= 6 && t.length >= 2, "got " + t.length)
            for (let i = 1; i < t.length; ++i) compare(t[i] - t[i - 1], t[1] - t[0], "evenly spaced")
        }
        function test_aLineBreaksWhereTheLaptopWasOff() {
            const times = [0, 10, 20, 30, 500, 510]
            const d = C.linePath(times, [1, 2, 3, 4, 5, 6], 10, t => t, v => v)
            compare((d.match(/M/g) || []).length, 2, "one break: " + d)
        }
        function test_aMissingValueBreaksTheLineToo() {
            const d = C.linePath([0, 10, 20, 30], [1, null, 3, 4], 10, t => t, v => v)
            compare((d.match(/M/g) || []).length, 2, d)
        }
        function test_stabilityBandsJoinNeighbours() {
            const b = C.stabilityBands([{ t: 0, stab: 1 }, { t: 10, stab: 1 }, { t: 20, stab: 0 }, { t: 100, stab: 1 }], 10)
            compare(b.length, 2)
            compare(b[0].from, 0); compare(b[0].to, 20)
        }
        function test_thePointerFindsTheNearestReadingOrNone() {
            compare(C.nearest([0, 10, 20], 11, 10, 20), 1)
            compare(C.nearest([0, 10, 20], 500, 10, 20), -1)
        }
        function test_rangeStartsAtZeroWhenAsked() {
            compare(C.range([{ values: [5, 9] }], true).lo, 0)
            verify(C.range([{ values: [50, 60] }], false).lo < 50)
        }
    }

    TestCase {
        name: "Report"
        readonly property var base: ({
            generated: 1800000000, window_days: 30,
            device: { name: "Test <Laptop>", vendor: null, model: null, serial: "SER123", bios: "B1", cpu: "CPU", gpu: null, os: "Linux", kernel: "7" },
            warranty: null,
            summary: { sessions: 10, crashes: 2, excluded: 1, first_crash: 1799000000, last_crash: 1799500000, recorded_crashes: 0, stability_on: false, blackbox_since: null },
            crashes: [], excluded: [], machine_checks: { checked: true, count: 0, examples: [] }, tests: [], symptoms: "" })
        function test_theSerialAndTheLeftOutNoteAreThere() {
            const h = Report.build(base, "", "Repair report")
            verify(h.indexOf("SER123") >= 0)
            verify(h.indexOf("intentional power-off") >= 0, "the note about the session marked as intentional")
        }
        function test_wordsFromTheLaptopAndTheOwnerAreEscaped() {
            const h = Report.build(base, "it <script>x</script> & more", "Repair report")
            verify(h.indexOf("<script>") < 0)
            verify(h.indexOf("&lt;script&gt;") >= 0)
            verify(h.indexOf("Test &lt;Laptop&gt;") >= 0)
        }
    }
}
