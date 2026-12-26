import QtQuick
import QtQuick.Layouts

// One choice out of a few. `options` is a list of values, `labels` an optional {value: words}.
Flow {
    id: seg
    property var options: []
    property var labels: ({})
    property var current
    property bool locked: false
    signal picked(var value)
    spacing: 6
    Layout.fillWidth: true
    Accessible.role: Accessible.RadioButton
    Repeater {
        model: seg.options.length   // not the array itself: every poll gives a new one, and that would rebuild the buttons
        delegate: AppButton {
            required property int index
            readonly property var opt: seg.options[index]
            text: seg.labels[opt] !== undefined ? seg.labels[opt] : String(opt).replace(/_/g, " ")
            primary: seg.current === opt
            enabled: !seg.locked
            onClicked: if (seg.current !== opt) seg.picked(opt)
        }
    }
}
