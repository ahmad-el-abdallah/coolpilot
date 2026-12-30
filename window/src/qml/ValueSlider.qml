import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A slider that only asks when you let go (so sysfs isn't written to while dragging), with the
// value written next to it and optional quick marks that ask at once.
// `value` is what the laptop has now; `committed(v)` says what to change it to. Until the answer comes
// the handle stays where it was put. Then call settled() if the laptop took it, or snapBack() if not:
// both put the handle where the laptop is.
ColumnLayout {
    id: root
    property real value: 0
    property real from: 0
    property real to: 100
    property real stepSize: 1
    property var marks: []
    property var format: function (v) { return String(v) }
    property bool locked: false
    signal committed(real value)

    readonly property real shown: slider.value   // where the handle is (not always `value`: it moves first)
    property real sent: NaN   // asked for, not answered yet
    onValueChanged: sent = NaN
    // A range that arrives after the value has pushed the handle to its old end: put it back.
    onFromChanged: Qt.callLater(rerange)
    onToChanged: Qt.callLater(rerange)
    function rerange() { if (!slider.pressed && isNaN(sent)) slider.value = root.value }
    function settled() { sent = NaN }
    function snapBack() { slider.value = root.value; sent = NaN }
    function commit() {
        if (Math.abs(slider.value - root.value) < root.stepSize / 1000 || slider.value === sent) return
        sent = slider.value
        committed(slider.value)
    }

    spacing: 6
    Layout.fillWidth: true
    Layout.minimumWidth: 0

    RowLayout {
        Layout.fillWidth: true
        spacing: 12
        Slider {
            id: slider
            Layout.fillWidth: true
            from: root.from; to: root.to; stepSize: root.stepSize
            snapMode: Slider.SnapAlways
            enabled: !root.locked
            Binding { target: slider; property: "value"; value: root.value; when: !slider.pressed && isNaN(root.sent); restoreMode: Binding.RestoreNone }
            onPressedChanged: if (!pressed) root.commit()
            Keys.onReleased: (event) => { if (!event.isAutoRepeat) root.commit() }
            onActiveFocusChanged: if (!activeFocus) root.commit()
            Accessible.name: "Value"
            implicitHeight: 24
            background: Rectangle {
                x: slider.leftPadding; y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: slider.availableWidth; height: 4
                radius: 2 * theme.round
                color: theme.button
                Rectangle { width: slider.visualPosition * parent.width; height: parent.height; radius: parent.radius; color: theme.accent }
            }
            handle: Rectangle {
                x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
                y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: 16; height: 16; radius: 8 * theme.round
                color: slider.pressed ? Qt.darker(theme.accent, 1.15) : theme.accent
                FocusRing { corner: 8; shown: slider.visualFocus }
            }
        }
        Words {
            text: root.format(slider.value)
            color: theme.foreground; font.family: monoFont; font.pixelSize: 13
            Layout.minimumWidth: 74
            horizontalAlignment: Text.AlignRight
        }
    }
    Flow {
        visible: root.marks.length > 0
        Layout.fillWidth: true
        spacing: 4
        Repeater {
            model: root.marks.length
            delegate: AppButton {
                required property int index
                readonly property var mark: root.marks[index]
                text: root.format(mark)
                flat: true; implicitHeight: 22; font.pixelSize: 12; font.weight: Font.Normal
                ink: theme.dim
                enabled: !root.locked
                onClicked: { slider.value = mark; root.sent = NaN; root.commit() }
            }
        }
    }
}
