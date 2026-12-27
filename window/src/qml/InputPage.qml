import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import CoolPilot

// Touchpad and mouse speed, the Hyprland input.lua, and the keyboard lighting
// (frontend/src/features/devices/InputPage.tsx).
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
    property string fileText: ""
    function readFile() {
        const r = files.read(pathField.text)
        fileError = r.error || ""
        if (r.error) return
        fileText = r.text
        applySheet.close()
        sure.open()
    }
    function applyFile() {
        sure.close()
        client.call(page, "POST", "/pointer/input-lua", { content: fileText }, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); inputLua.refresh(); return }
            inputLua.put(r)
            window.toast(r.backup ? "Applied — the previous file is backed up to " + r.backup : "Applied", "good")
        })
    }

    // the file to apply: its place is typed, there is no file dialog
    Sheet {
        id: applySheet
        title: "Apply an input.lua"
        sheetWidth: 520
        onAboutToShow: { page.fileError = ""; pathField.text = "" }
        onOpened: pathField.forceActiveFocus()
        Words { text: "Type where the file is. Your current input.lua is backed up first."; color: theme.dim; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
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
        Words { visible: page.fileError !== ""; text: page.fileError; color: theme.bad; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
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
        Words { text: "Your current one is backed up automatically."; color: theme.dim; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            AppButton { text: "Cancel"; onClicked: sure.close() }
            AppButton { text: "Replace"; primary: true; onClicked: page.applyFile() }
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
            subtitle: "Export yours to share with other Omarchy users, or apply one someone shared with you."
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                AppButton { text: "Apply a file…"; onClicked: applySheet.open() }
                AppButton { visible: page.lua.available === true; text: "Download"; onClicked: page.download() }
                AppButton { visible: page.lua.available === true; text: "Copy"; onClicked: { files.copy(page.lua.content || ""); window.toast("Copied", "good") } }
                Item { Layout.fillWidth: true }
            }
            Rectangle {
                visible: page.lua.available === true
                Layout.fillWidth: true
                implicitHeight: Math.min(luaText.contentHeight + 24, 320)
                radius: 8 * theme.round
                color: theme.background
                border.color: theme.line
                Flickable {
                    id: luaView
                    anchors { fill: parent; margins: 12 }
                    contentWidth: width
                    contentHeight: luaText.contentHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: Scroller {}
                    Text {
                        id: luaText
                        width: luaView.width
                        text: page.lua.content || ""
                        textFormat: Text.PlainText
                        wrapMode: Text.WrapAnywhere
                        color: theme.body
                        font.family: monoFont; font.pixelSize: 12
                    }
                }
            }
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
