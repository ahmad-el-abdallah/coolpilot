import QtQuick
import QtQuick.Templates as T
import QtTest
import "../../src/qml"
import "Items.js" as Items

// Input & Keyboard: the editor of Hyprland's input.lua, and what it sends when it is applied.
Item {
    id: root
    width: 1000; height: 1600
    FakeTheme { id: theme }
    readonly property string monoFont: "monospace"
    QtObject {
        id: window
        readonly property bool mirrored: false; readonly property bool reducedMotion: true; readonly property bool keyboardMoved: false
        property var activeFocusItem: null
        property string page: "input"
        property string said: ""
        function toast(text, kind) { said = text }
    }
    QtObject {
        id: files
        function read(path) { return { text: "-- from a file\n", path: path } }
        function copy(text) { }
    }
    QtObject {
        id: client
        property string saved
        property string refusal: ""
        readonly property var side: ({ available: true, value: 0, min: -1, max: 1 })
        property var posted: []
        function call(owner, method, path, body, done) {
            if (path === "/pointer/input-lua") {
                if (method === "POST") {
                    posted.push(body.content)
                    if (refusal !== "") return done({}, refusal)
                    saved = body.content
                }
                return done({ available: true, content: saved, path: "/home/me/.config/hypr/input.lua", backup: method === "POST" ? "/b" : undefined }, "")
            }
            if (path === "/pointer") return done({ desktop: "hyprland", touchpad: side, mouse: side }, "")
            done({ available: false, mode: "static", rgb: [255, 255, 255], speed: 0 }, "")
        }
    }
    QtObject { id: store; readonly property var byKey: ({}) }
    Loader { id: loader; anchors.fill: parent; active: false; source: "../../src/qml/InputPage.qml" }

    TestCase {
        name: "InputLua"
        when: windowShown
        function item(name) { return Items.find(loader, name) }
        function replace() { return Items.find(root.T.Overlay.overlay, "lua-replace") }
        function init() {
            client.saved = "-- old\r\nx = 1\n"; client.refusal = ""; client.posted = []; window.said = ""
            loader.active = true
            tryVerify(() => item("lua-edit") && item("lua-edit").text !== "")
        }
        function cleanup() { loader.active = false }

        function test_theFileIsShownAndNothingIsToApply() {
            compare(item("lua-edit").text, "-- old\nx = 1\n")
            verify(!item("lua-apply").enabled); verify(!item("lua-discard").visible)
        }
        function test_changesAreAppliedAfterTheQuestion() {
            item("lua-edit").text = "-- new\n"
            verify(item("lua-apply").enabled)
            item("lua-apply").clicked()
            compare(client.posted.length, 0)
            tryVerify(() => replace())
            replace().clicked()
            compare(client.posted, ["-- new\n"])
            compare(item("lua-edit").text, "-- new\n")
            verify(!item("lua-apply").enabled)
        }
        function test_aRefusedChangeStaysToBeCorrected() {
            client.refusal = "that input.lua has a problem"
            item("lua-edit").text = "-- broken\n"
            item("lua-apply").clicked()
            tryVerify(() => replace())
            replace().clicked()
            compare(loader.item.luaError, client.refusal)
            compare(item("lua-edit").text, "-- broken\n")
            verify(item("lua-apply").enabled)
            item("lua-discard").clicked()
            compare(item("lua-edit").text, "-- old\nx = 1\n"); compare(loader.item.luaError, "")
        }
        function test_aFileChangedElsewhereNeverReplacesWhatIsTyped() {
            item("lua-edit").text = "-- typing\n"
            client.saved = "-- elsewhere\n"
            loader.item.setPointer("mouse", 0.5, () => {})   // asks for the file again
            compare(item("lua-edit").text, "-- typing\n")
            item("lua-discard").clicked()
            compare(item("lua-edit").text, "-- elsewhere\n")
        }
        function test_anAppliedFileIsShown() {
            loader.item.readFile()
            tryVerify(() => replace())
            replace().clicked()
            compare(client.posted, ["-- from a file\n"])
            compare(item("lua-edit").text, "-- from a file\n")
        }
    }
}
