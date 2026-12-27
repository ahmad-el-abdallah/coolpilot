import QtQuick
import QtTest
import "../../src/qml"
import "../../src/qml/DisplayPlacement.js" as P

// What the desktop pages (Displays, Workspaces, Input, Night Light) are made of: where a dragged display
// may land, the drag itself inside a scrolling page, the drop-down list, the time field, and a slider
// that only fills in a draft. Run by tests/run-qml.sh.
Item {
    id: root
    width: 700; height: 800

    QtObject {
        id: theme
        readonly property color accent: "#6f6"; readonly property color accentForeground: "#000"; readonly property color background: "#000"
        readonly property color bad: "#f66"; readonly property color body: "#ccc"; readonly property color button: "#223"; readonly property color buttonHover: "#334"
        readonly property color dim: "#889"; readonly property color foreground: "#fff"; readonly property color line: "#223"; readonly property color outline: "#334"
        readonly property color panel: "#112"; readonly property color warning: "#fc6"; readonly property real round: 1; readonly property bool light: false
    }
    QtObject { id: window; readonly property bool mirrored: false; readonly property bool reducedMotion: true; readonly property bool keyboardMoved: false }
    readonly property string monoFont: "monospace"

    // a page that scrolls, as the real ones do, with the arrangement in it
    Flickable {
        id: page
        x: 0; y: 0; width: 600; height: 300
        contentWidth: 600; contentHeight: 900
        clip: true
        DisplayArrangement {
            id: arrange
            y: 20; width: 560
            boxes: [{ name: "A", x: 0, y: 0, width: 1536, height: 864, number: "1", label: "Laptop", off: false },
                    { name: "B", x: 1536, y: 0, width: 1920, height: 1080, number: "2", label: "Dell", off: false }]
            selected: "A"
        }
    }
    SignalSpy { id: moved; target: arrange; signalName: "moved" }

    Flickable {
        id: fanPage
        x: 10; y: 520; width: 500; height: 240
        contentWidth: 500; contentHeight: 900; clip: true
        FanCurve { id: fanCurve; width: 480; height: 220; points: [[30, 20], [40, 40], [50, 60], [60, 80]] }
    }
    SignalSpy { id: fanEdited; target: fanCurve; signalName: "edited" }

    Select { id: list; x: 10; y: 400; width: 200; options: ["a", "b", "c"]; labels: ({ a: "Alpha", b: "Beta", c: "Gamma" }); current: "a" }
    SignalSpy { id: picked; target: list; signalName: "picked" }
    TimeField { id: time; x: 300; y: 400; value: "07:00" }
    SignalSpy { id: edited; target: time; signalName: "edited" }
    ValueSlider { id: draftSlider; x: 10; y: 460; width: 400; from: 1000; to: 6500; stepSize: 100; value: 4000 }
    SignalSpy { id: committed; target: draftSlider; signalName: "committed" }

    TestCase {
        name: "DisplayPlacement"
        function test_landsNextToAnotherDisplayNeverOnIt() {
            const other = { x: 0, y: 0, width: 1920, height: 1080 }
            const spot = P.place({ x: 1000, y: 300, width: 1920, height: 1080 }, [other], 12)
            verify(spot.x >= 1920 || spot.x + 1920 <= 0 || spot.y >= 1080 || spot.y + 1080 <= 0, "touches, doesn't cover: " + JSON.stringify(spot))
        }
        function test_edgesLineUpWhenAlmostInLine() {
            const other = { x: 0, y: 0, width: 1920, height: 1080 }
            const spot = P.place({ x: 1925, y: 7, width: 1280, height: 720 }, [other], 12)
            compare(spot.x, 1920); compare(spot.y, 0)
        }
        function test_aloneItStays() {
            const box = { x: 5, y: 6, width: 10, height: 10 }
            compare(P.place(box, [], 12), box)
        }
        function test_modeAndSizeOnTheDesk() {
            compare(P.parseMode("2560x1440@59.95Hz").size, "2560x1440")
            compare(P.parseMode("2560x1440@59.95Hz").rate, 59.95)
            // 1920 wide at 125% is 1536 on the desk; upright, the width and height swap
            compare(P.desktopSize({ mode: "1920x1080@60Hz", scale: 1.25, transform: 0 }, true).width, 1536)
            compare(P.desktopSize({ mode: "1920x1080@60Hz", scale: 1, transform: 1 }, true).width, 1080)
            compare(P.desktopSize({ mode: "1920x1080@60Hz", scale: 2, transform: 0 }, false).width, 1920)
        }
        function test_offDisplaysStandToTheRight() {
            const boxes = P.boxesOf([{ name: "A", number: 1, label: "L", mode: "1920x1080@60Hz", scale: 1, transform: 0, x: 0, y: 0, disabled: false, mirror_of: null },
                                     { name: "B", number: 2, label: "R", mode: "1920x1080@60Hz", scale: 1, transform: 0, x: 0, y: 0, disabled: true, mirror_of: null }], true)
            compare(boxes.length, 2)
            verify(boxes[1].off && boxes[1].x > 1920)
        }
        function test_aMirrorSharesTheNumberOfItsSource() {
            const boxes = P.boxesOf([{ name: "A", number: 1, label: "L", mode: "1920x1080@60Hz", scale: 1, transform: 0, x: 0, y: 0, disabled: false, mirror_of: null },
                                     { name: "B", number: 2, label: "R", mode: "1920x1080@60Hz", scale: 1, transform: 0, x: 0, y: 0, disabled: false, mirror_of: "A" }], true)
            compare(boxes.length, 1)
            compare(boxes[0].number, "1 | 2")
            compare(boxes[0].label, "Same picture")
        }
    }

    TestCase {
        name: "DisplayArrangement"
        when: windowShown
        function init() { moved.clear(); page.contentY = 0 }

        function test_dragInAScrollingPageMovesTheDisplayNotThePage() {
            const b = arrange.children[2]   // the second display (after the frame and the first)
            verify(b.width > 10)
            const start = b.mapToItem(root, b.width / 2, b.height / 2)
            mousePress(root, start.x, start.y)
            for (let i = 1; i <= 8; ++i) mouseMove(root, start.x - 8 * i, start.y + 14 * i)   // mostly downwards, which a page would take
            mouseRelease(root, start.x - 64, start.y + 112)
            compare(page.contentY, 0, "the page stayed")
            compare(moved.count, 1, "and the display moved")
            compare(moved.signalArguments[0][0], "B")
        }
        function test_aClickOnlySelects() {
            const picks = []
            arrange.select.connect(n => picks.push(n))
            const b = arrange.children[2]
            const p = b.mapToItem(root, b.width / 2, b.height / 2)
            mouseClick(root, p.x, p.y)
            compare(picks[0], "B")
            compare(moved.count, 0)
        }
    }

    TestCase {
        name: "Select"
        when: windowShown
        function init() { picked.clear(); list.forceActiveFocus() }
        function test_asksForTheChoiceAndKeepsTheOldOneUntilTold() {
            compare(list.displayText, "Alpha")
            keyClick(Qt.Key_Down)
            compare(picked.count, 1)
            compare(picked.signalArguments[0][0], "b")
            compare(list.displayText, "Alpha", "stays until the laptop says it took it")
            list.current = "b"
            compare(list.displayText, "Beta")
            list.current = "a"
        }
        function test_aValueNotInTheListShowsItsOwnWords() {
            list.custom = "Custom"
            list.current = "zzz"
            compare(list.displayText, "Custom")
            list.current = "a"
        }
    }

    TestCase {
        name: "TimeField"
        when: windowShown
        function init() { edited.clear(); time.value = "07:00"; time.forceActiveFocus() }
        function test_aGoodTimeIsPassedOn() {
            time.selectAll()
            keyClick("2"); keyClick("1"); keyClick(":"); keyClick("3"); keyClick("0")
            compare(time.text, "21:30")
            verify(edited.count >= 1)
            compare(edited.signalArguments[edited.count - 1][0], "21:30")
        }
        function test_aHalfTypedTimeIsNotPassedOnAndGoesBack() {
            time.selectAll()
            keyClick("2"); keyClick("1")
            compare(edited.count, 0)
            time.focus = false
            compare(time.text, "07:00")
        }
    }

    TestCase {
        name: "SliderFillingADraft"
        when: windowShown
        function init() { committed.clear(); draftSlider.value = 4000; wait(10) }
        // Night Light and the keyboard colour only change a draft: nothing is sent, so nobody would tell the
        // slider the laptop took it. settled() in the handler keeps the handle following its value.
        function test_theHandleFollowsItsValueAfterADraftEdit() {
            draftSlider.committed.connect(v => { draftSlider.value = v; draftSlider.settled() })
            mousePress(draftSlider, 30, 20); mouseMove(draftSlider, 200, 20); mouseRelease(draftSlider, 200, 20)
            compare(committed.count, 1)
            const first = draftSlider.value
            verify(first !== 4000)
            // and it can be moved again straight away
            committed.clear()
            mousePress(draftSlider, 200, 20); mouseMove(draftSlider, 300, 20); mouseRelease(draftSlider, 300, 20)
            compare(committed.count, 1)
            verify(draftSlider.value !== first)
        }
    }

    TestCase {
        name: "FanCurveInAScrollingPage"
        when: windowShown
        // the Fans page scrolls: a drag that goes mostly sideways-and-down must move the point, not the page
        function test_dragMovesThePointNotThePage() {
            fanPage.contentY = 0; fanEdited.clear()
            const p = fanCurve.mapToItem(root, fanCurve.px(40), fanCurve.py(40))
            mousePress(root, p.x, p.y)
            for (let i = 1; i <= 8; ++i) mouseMove(root, p.x + 3 * i, p.y + 12 * i)
            mouseRelease(root, p.x + 24, p.y + 96)
            compare(fanPage.contentY, 0, "the page stayed")
            compare(fanEdited.count, 1)
        }
    }
}
