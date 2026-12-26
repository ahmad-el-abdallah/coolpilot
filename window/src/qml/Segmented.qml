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
        model: seg.options
        delegate: AppButton {
            required property var modelData
            text: seg.labels[modelData] !== undefined ? seg.labels[modelData] : String(modelData).replace(/_/g, " ")
            primary: seg.current === modelData
            enabled: !seg.locked
            onClicked: if (seg.current !== modelData) seg.picked(modelData)
        }
    }
}
