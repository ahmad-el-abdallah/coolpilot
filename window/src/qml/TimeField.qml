import QtQuick
import QtQuick.Controls.Basic

// A time of day as HH:MM. `value` is the last good one; `edited(text)` says a new good one was typed.
TextField {
    id: field
    property string value: "00:00"
    signal edited(string text)

    function isTime(t) { return /^([01]\d|2[0-3]):[0-5]\d$/.test(t) }
    readonly property bool valid: isTime(text)
    text: value
    onValueChanged: text = value
    inputMethodHints: Qt.ImhPreferNumbers
    maximumLength: 5
    validator: RegularExpressionValidator { regularExpression: /^[0-2]?\d?:?[0-5]?\d?$/ }
    onTextEdited: if (isTime(text)) edited(text)   // the text itself: `valid` may not have caught up yet
    onActiveFocusChanged: if (!activeFocus && !isTime(text)) text = value
    implicitWidth: 84
    implicitHeight: 30
    font.family: monoFont
    font.pixelSize: 14
    color: valid ? theme.foreground : theme.bad
    selectionColor: theme.accent
    selectedTextColor: theme.accentForeground
    horizontalAlignment: TextInput.AlignHCenter
    placeholderText: "HH:MM"
    Accessible.name: "Time, hours and minutes"
    background: Rectangle {
        radius: 6 * theme.round
        color: theme.button
        border.color: field.activeFocus ? theme.accent : "transparent"
    }
}
