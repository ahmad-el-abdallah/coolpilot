import QtQuick
import QtTest
import "../../src/qml"

// The numbers on the displays ("Identify"): one window per sign, gone after the time is up. Run by tests/run-qml.sh.
Item {
    id: root
    width: 200; height: 200
    IdentifySigns { id: signs; seconds: 1 }
    TestCase {
        name: "IdentifySigns"
        when: windowShown
        function test_showsAndGoes() {
            signs.show([{ x: 0, y: 0, text: "1" }, { x: 5000, y: 0, text: "2 | 3" }])
            compare(signs.shown.length, 2)
            signs.show([{ x: 0, y: 0, text: "1" }])   // a second press replaces the first
            compare(signs.shown.length, 1)
            tryVerify(() => signs.shown.length === 0, 3000)
        }
    }
}
