import QtQuick
import QtQuick.Layouts

// A small reading with its name above: "CPU peak  84°C". `tone`: "warn" or "bad" for a value worth a look.
Rectangle {
    id: chip
    property string label
    property string value
    property string tone
    readonly property color ink: tone === "bad" ? theme.bad : tone === "warn" ? theme.warning : theme.foreground
    implicitWidth: Math.max(name.implicitWidth, val.implicitWidth) + 20
    implicitHeight: 44
    radius: 8 * theme.round
    color: theme.button
    Column {
        anchors.centerIn: parent
        Words { id: name; text: chip.label; color: theme.dim; font.pixelSize: 11; elide: Text.ElideNone }
        Words { id: val; text: chip.value; color: chip.ink; font.pixelSize: 14; font.weight: Font.DemiBold; elide: Text.ElideNone }
    }
}
