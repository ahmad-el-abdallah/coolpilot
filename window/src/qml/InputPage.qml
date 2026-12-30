import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import CoolPilot

// Touchpad and mouse speed, the Hyprland input.lua, and the keyboard lighting
ScrollPage {
    id: page
    readonly property bool shown: window.page === "input"
    readonly property var pointer: pointerState.data
    readonly property var lua: inputLua.data || ({})
    readonly property var kbd: keyboard.data
    property var draft: null      // the keyboard lighting changed and not applied yet; the poll never replaces it
    readonly property var kd: draft || (kbd ? { mode: kbd.mode, rgb: kbd.rgb, speed: kbd.speed } : null)
    readonly property var desktops: ({ hyprland: "Hyprland", sway: "Sway", gnome: "GNOME", kde: "KDE Plasma", x11: "X11" })
    readonly property var effects: ({ static: "Static", breathing: "Breathing", color_cycle: "Color cycle", strobe: "Strobe" })

    Poller { id: pointerState; path: "/pointer"; interval: 15000; active: page.shown }
    Poller { id: inputLua; path: "/pointer/input-lua"; interval: 30000; active: page.shown && !!page.pointer && page.pointer.desktop === "hyprland" }
    Poller { id: keyboard; path: "/keyboard"; interval: 15000; active: page.shown }

    function setPointer(kind, value, done) {
        client.call(page, "POST", "/pointer/" + kind, { value: value }, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); pointerState.refresh(); done(false); return }
            pointerState.put(r)
            inputLua.refresh()   // on Hyprland the speed is written into input.lua
            done(true)
        })
    }
    function editKeyboard(key, value) { const n = Object.assign({}, kd); n[key] = value; draft = n }
    function applyKeyboard(next) {
        client.call(page, "POST", "/keyboard", next, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); keyboard.refresh(); return }
            keyboard.put(r)
            draft = null
            window.toast("Keyboard lighting applied", "good")
        })
    }
    function download() {
        const r = files.saveDownload("input.lua", lua.content || "")
        if (r.error) window.toast(r.error, "bad"); else window.toast("Saved to " + r.path, "good")
    }
    property string fileError: ""
    property string toApply: ""       // what the question "Replace your current input.lua?" is about
    property string luaShown: ""      // the file as the editor got it
    property string luaSource: ""     // the same as the service sent it: the editor turns CRLF into LF
    property string luaError: ""      // why the last one wasn't applied
    property bool luaSending: false
    readonly property bool luaEdited: luaEdit.text !== luaShown

    // The file as it is now goes into the editor, but never over what is being typed
    function showLua(force) {
        const text = lua.content || ""
        if (!force && (luaEdited || text === luaSource)) return
        luaSource = text
        luaEdit.text = text
        luaShown = luaEdit.text
    }
    function askApply(text) { toApply = text; sure.open() }
    Connections { target: inputLua; function onDataChanged() { page.showLua(false) } }
    Component.onCompleted: showLua(false)

    function readFile() {
        const r = files.read(pathField.text)
        fileError = r.error || ""
        if (r.error) return
        applySheet.close()
        askApply(r.text)
    }
    function applyLua() {
        sure.close()
        luaError = ""
        luaSending = true
        client.call(page, "POST", "/pointer/input-lua", { content: toApply }, (r, error) => {
            luaSending = false
            if (error !== "") { luaError = error; window.toast("input.lua wasn't applied", "bad"); inputLua.refresh(); return }
            inputLua.put(r)
            showLua(true)
            pointerState.refresh()
            window.toast(r.backup ? "Applied. The previous file is backed up to " + r.backup : "Applied", "good")
        })
    }

    // the file to apply: its place is typed, there is no file dialog
    Sheet {
        id: applySheet
        title: "Apply an input.lua"
        sheetWidth: 520
        onAboutToShow: { page.fileError = ""; pathField.text = "" }
        onOpened: pathField.forceActiveFocus()
        Paragraph { text: "Type where the file is. Your current input.lua is backed up first."; color: theme.dim; Layout.fillWidth: true }
        TextField {
            id: pathField
            Layout.fillWidth: true
            placeholderText: "~/Downloads/input.lua"
            font.family: monoFont; font.pixelSize: 14
            color: theme.foreground
            placeholderTextColor: theme.dim
            selectByMouse: true
            Accessible.name: "Path of the file"
            background: Rectangle { radius: 6 * theme.round; color: theme.button; border.color: pathField.activeFocus ? theme.accent : "transparent" }
            onAccepted: page.readFile()
        }
        Paragraph { visible: page.fileError !== ""; text: page.fileError; color: theme.bad; Layout.fillWidth: true }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            AppButton { text: "Cancel"; onClicked: applySheet.close() }
            AppButton { text: "Continue"; primary: true; onClicked: page.readFile() }
        }
    }
    Sheet {
        id: sure
        title: "Replace your current input.lua?"
        sheetWidth: 480
        Paragraph { text: "Your current one is backed up, the new one is saved as " + (page.lua.path || "input.lua") + " and Hyprland reloads it at once. If Hyprland finds a mistake in it, your current one is put back."; color: theme.dim; Layout.fillWidth: true }
        Paragraph { visible: page.luaEdited && (page.lua.content || "") !== page.luaSource; text: "The file has changed since you started editing here. Those changes will be replaced too."; color: theme.warning; Layout.fillWidth: true }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            AppButton { text: "Cancel"; onClicked: sure.close() }
            AppButton { objectName: "lua-replace"; text: "Replace"; primary: true; onClicked: page.applyLua() }
        }
    }

    ColumnLayout {
        width: parent.width
        spacing: 14

        Card {
            title: "Touchpad & mouse"
            subtitle: "Pointer speed isn't firmware - it's set by your desktop session."
            Badge { visible: !!page.pointer && !!page.pointer.desktop; text: page.pointer && page.pointer.desktop ? (page.desktops[page.pointer.desktop] || page.pointer.desktop) : ""; tone: "info" }
            Words { visible: !page.pointer; text: pointerState.error !== "" ? pointerState.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }
            Words { visible: !!page.pointer && !page.pointer.desktop; text: "No desktop session was found to apply this to."; color: theme.dim; Layout.fillWidth: true }
            Repeater {
                model: page.pointer && page.pointer.desktop ? 2 : 0
                delegate: SettingRow {
                    id: prow
                    required property int index
                    readonly property string kind: index === 0 ? "touchpad" : "mouse"
                    readonly property var side: page.pointer ? page.pointer[kind] : undefined
                    objectName: "pointer-" + kind
                    label: index === 0 ? "Touchpad speed" : "Mouse speed"
                    help: "Pointer sensitivity. Lower is slower."
                    Words { visible: !prow.side || !prow.side.available; text: "Not supported on this desktop"; color: theme.dim }
                    ValueSlider {
                        id: speed
                        visible: !!prow.side && prow.side.available === true
                        Layout.maximumWidth: 420
                        from: prow.side ? prow.side.min : -1
                        to: prow.side ? prow.side.max : 1
                        stepSize: 0.05
                        value: prow.side && prow.side.value !== null ? prow.side.value : 0
                        format: v => v.toFixed(2)
                        onCommitted: (v) => page.setPointer(prow.kind, Math.round(v * 100) / 100, ok => { if (ok) speed.settled(); else speed.snapBack() })
                    }
                }
            }
        }

        Card {
            visible: !!page.pointer && page.pointer.desktop === "hyprland"
            objectName: "hypr-input-lua"
            title: "Hyprland input.lua"
            subtitle: "Change it here, or apply a file. No restart needed."
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                AppButton { text: "Apply a file…"; enabled: !page.luaSending; onClicked: applySheet.open() }
                AppButton { visible: page.lua.available === true; text: "Download"; onClicked: page.download() }
                AppButton { visible: page.lua.available === true; text: "Copy"; onClicked: { files.copy(page.lua.content || ""); window.toast("Copied", "good") } }
                Item { Layout.fillWidth: true }
                AppButton { objectName: "lua-discard"; visible: page.luaEdited; enabled: !page.luaSending; text: "Discard changes"; onClicked: { page.luaError = ""; page.showLua(true) } }
                AppButton { objectName: "lua-apply"; visible: page.lua.available === true; primary: true; enabled: page.luaEdited && !page.luaSending; text: "Apply changes"; onClicked: page.askApply(luaEdit.text) }
            }
            Rectangle {
                visible: page.lua.available === true
                Layout.fillWidth: true
                implicitHeight: Math.min(luaEdit.contentHeight + 24, 420)
                radius: 8 * theme.round
                color: theme.background
                border.color: luaEdit.activeFocus ? theme.accent : theme.line
                Flickable {
                    anchors { fill: parent; margins: 2 }
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: Scroller {}
                    TextArea.flickable: TextArea {
                        id: luaEdit
                        objectName: "lua-edit"
                        padding: 10
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.WrapAnywhere
                        selectByMouse: true
                        readOnly: page.luaSending
                        color: theme.body
                        font.family: monoFont; font.pixelSize: 12
                        background: null
                        Accessible.name: "input.lua"
                    }
                }
            }
            Paragraph { visible: page.luaError !== ""; text: page.luaError; color: theme.bad; Layout.fillWidth: true }
            Words { visible: page.lua.available !== true; text: "No input.lua yet."; color: theme.dim }
        }

        Card {
            objectName: "keyboard-rgb"
            title: "Keyboard lighting"
            subtitle: "Color, effect and speed for the keyboard backlight."
            Words { visible: !page.kbd; text: keyboard.error !== "" ? keyboard.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }
            Words { visible: !!page.kbd && !page.kbd.available; text: "Keyboard RGB isn't exposed by this kernel."; color: theme.dim; Layout.fillWidth: true }
            ColumnLayout {
                visible: !!page.kbd && page.kbd.available === true && !!page.kd
                Layout.fillWidth: true
                spacing: 12
                SettingRow {
                    label: "Effect"
                    Segmented {
                        options: ["static", "breathing", "color_cycle", "strobe"]
                        labels: page.effects
                        current: page.kd ? page.kd.mode : undefined
                        onPicked: (v) => page.editKeyboard("mode", v)
                    }
                }
                SettingRow {
                    label: "Color"
                    help: page.kd && page.kd.mode === "color_cycle" ? "This effect cycles its own colors." : ""
                    ColorPicker {
                        value: page.kd ? page.kd.rgb : [255, 255, 255]
                        locked: !page.kd || page.kd.mode === "color_cycle"
                        onPicked: (rgb) => page.editKeyboard("rgb", rgb)
                    }
                }
                SettingRow {
                    label: "Effect speed"
                    ValueSlider {
                        id: effectSpeed
                        Layout.maximumWidth: 420
                        from: 0; to: 2
                        value: page.kd ? page.kd.speed : 0
                        locked: !page.kd || page.kd.mode === "static"
                        format: v => ["Slow", "Medium", "Fast"][v]
                        onCommitted: (v) => { page.editKeyboard("speed", v); effectSpeed.settled() }
                    }
                }
                SettingControl { key: "kbd_backlight" }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Item { Layout.fillWidth: true }
                    AppButton { text: "Static / off"; onClicked: page.applyKeyboard({ mode: "static", rgb: [255, 255, 255], speed: 0 }) }
                    AppButton { text: "Apply"; primary: true; enabled: page.draft !== null; onClicked: page.applyKeyboard(page.kd) }
                }
            }
        }
    }
}
