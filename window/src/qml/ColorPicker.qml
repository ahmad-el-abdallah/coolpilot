import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Colour swatches and R / G / B sliders (frontend/src/features/devices/ColorPicker.tsx). `value` is [r, g, b];
// `picked(rgb)` says what it was changed to, once per pick or release. There is no colour dialog: the
// sliders reach every colour.
ColumnLayout {
    id: picker
    property var value: [255, 255, 255]
    property bool locked: false
    signal picked(var rgb)

    readonly property var swatches: [[255, 255, 255], [255, 0, 0], [255, 120, 0], [255, 220, 0], [0, 200, 60],
                                     [0, 180, 255], [40, 80, 255], [160, 40, 255], [255, 0, 160]]
    function same(a, b) { return a[0] === b[0] && a[1] === b[1] && a[2] === b[2] }
    function channel(i, v) { const n = value.slice(); n[i] = v; picked(n) }

    spacing: 10
    Layout.fillWidth: true
    opacity: locked ? .45 : 1

    Flow {
        Layout.fillWidth: true
        spacing: 8
        Repeater {
            model: picker.swatches.length
            delegate: AbstractButton {
                id: swatch
                required property int index
                readonly property var rgb: picker.swatches[index]
                readonly property bool active: picker.same(rgb, picker.value)
                width: 26; height: 26
                enabled: !picker.locked
                focusPolicy: Qt.StrongFocus
                Accessible.name: "rgb(" + rgb.join(",") + ")"
                Accessible.role: Accessible.Button
                Keys.onReturnPressed: click()
                onClicked: picker.picked(rgb)
                background: Rectangle {
                    radius: 13 * theme.round
                    color: Qt.rgba(swatch.rgb[0] / 255, swatch.rgb[1] / 255, swatch.rgb[2] / 255, 1)
                    border.width: swatch.active ? 3 : 1
                    border.color: swatch.active ? theme.foreground : theme.outline
                    FocusRing { corner: 13; shown: swatch.visualFocus }
                }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
            }
        }
        // what the keyboard shows now
        Rectangle {
            width: 52; height: 26; radius: 6 * theme.round
            color: Qt.rgba(picker.value[0] / 255, picker.value[1] / 255, picker.value[2] / 255, 1)
            border.color: theme.outline
            Accessible.name: "Chosen color"
        }
    }
    Repeater {
        model: 3
        delegate: ValueSlider {
            id: channel
            required property int index
            Layout.maximumWidth: 420
            from: 0; to: 255
            value: picker.value[index]
            locked: picker.locked
            format: v => "RGB"[index] + " " + v
            // nothing is sent from here: the new colour only goes into the draft, so the handle stays where it was put
            onCommitted: (v) => { picker.channel(index, v); channel.settled() }
        }
    }
}
