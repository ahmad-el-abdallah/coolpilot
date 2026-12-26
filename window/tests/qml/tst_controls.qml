import QtQuick
import QtTest
import "../../src/qml"

// The two controls that take the mouse and the keyboard: ValueSlider (only asks when let go, goes back
// when the laptop says no) and FanCurve (points can't pass their neighbours). Run by tests/run-qml.sh.
Item {
    id: root
    width: 600; height: 500

    // what the real window gives them
    QtObject {
        id: theme
        readonly property color accent: "#6f6"; readonly property color accentForeground: "#000"; readonly property color background: "#000"
        readonly property color bad: "#f66"; readonly property color body: "#ccc"; readonly property color button: "#223"; readonly property color buttonHover: "#334"
        readonly property color dim: "#889"; readonly property color foreground: "#fff"; readonly property color line: "#223"; readonly property color outline: "#334"
        readonly property color panel: "#112"; readonly property color warning: "#fc6"; readonly property real round: 1
    }
    QtObject { id: window; readonly property bool mirrored: false; readonly property bool reducedMotion: true }
    readonly property string monoFont: "monospace"

    ValueSlider { id: slider; x: 10; y: 10; width: 400; from: 0; to: 100; value: 20; marks: [10, 50] }
    FanCurve {
        id: curve; x: 10; y: 100; width: 500; height: 250
        points: [[30, 20], [40, 40], [50, 60], [60, 80]]
    }
    SignalSpy { id: committed; target: slider; signalName: "committed" }
    SignalSpy { id: edited; target: curve; signalName: "edited" }

    TestCase {
        name: "ValueSlider"
        when: windowShown
        function init() { committed.clear() }

        function test_dragAsksOnlyWhenLetGo() {
            mousePress(slider, 20, 20)
            mouseMove(slider, 150, 20)
            mouseMove(slider, 250, 20)
            compare(committed.count, 0, "nothing is asked while dragging")
            mouseRelease(slider, 250, 20)
            compare(committed.count, 1)
            const asked = committed.signalArguments[0][0]
            verify(asked > 20)
            // until the laptop answers, the handle stays where it was put
            wait(20)
            compare(slider.shown, asked)
            slider.settled()
            compare(slider.shown, 20, "then it shows what the laptop has")
        }
        function test_markAsksAtOnce() {
            committed.clear()
            // the mark buttons are below the slider
            const mark = slider.children[slider.children.length - 1].children[1]
            mouseClick(mark)
            compare(committed.count, 1)
            compare(committed.signalArguments[0][0], 50)
        }
        function test_snapBackAfterFailure() {
            slider.value = 20
            wait(10)
            mousePress(slider, 20, 20); mouseMove(slider, 300, 20); mouseRelease(slider, 300, 20)
            slider.snapBack()
            compare(slider.value, 20)
            // and it follows the laptop again afterwards
            slider.value = 70
            wait(10)
            verify(slider.value === 70)
        }
    }

    TestCase {
        name: "FanCurve"
        when: windowShown
        function init() { edited.clear(); curve.selected = 0; curve.points = [[30, 20], [40, 40], [50, 60], [60, 80]]; wait(10) }

        // where a point is on screen
        function at(i) { return Qt.point(curve.px(curve.points[i][0]), curve.py(curve.points[i][1])) }

        function test_dragMovesAPointAndAsksOnRelease() {
            const p = at(1)
            mousePress(curve, p.x, p.y)
            mouseMove(curve, p.x + 20, p.y - 20)
            compare(edited.count, 0)
            mouseRelease(curve, p.x + 20, p.y - 20)
            compare(edited.count, 1)
            const got = edited.signalArguments[0][0]
            verify(got[1][0] > 40 && got[1][1] > 40)
        }
        function test_pointsCannotPassTheirNeighbours() {
            const p = at(1)
            mousePress(curve, p.x, p.y)
            mouseMove(curve, curve.px(100), curve.py(250)) // far to the top right
            mouseRelease(curve, curve.px(100), curve.py(250))
            const got = edited.signalArguments[0][0]
            compare(got[1][0], 50, "no further than the next point's temperature")
            compare(got[1][1], 60, "no louder than the next point")
        }
        function test_keyboardMovesTheSelectedPoint() {
            curve.forceActiveFocus()
            keyClick(Qt.Key_Up)
            compare(edited.count, 1)
            compare(edited.signalArguments[0][0][0][1], 23)
        }
        function test_readOnlyCurveIgnoresTheMouse() {
            curve.editable = false
            const p = at(1)
            mousePress(curve, p.x, p.y); mouseMove(curve, p.x + 30, p.y); mouseRelease(curve, p.x + 30, p.y)
            compare(edited.count, 0)
            curve.editable = true
        }
    }
}
