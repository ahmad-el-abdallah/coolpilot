import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// One of a few big choices, with what it does, what it gives and what it costs.
AbstractButton {
    id: tile
    property string heading
    property string body
    property string plus
    property string minus
    property string values            // the numbers it stands for, in small type
    property string glyph
    property bool active: false
    property string activeLabel: "active"
    property var curve: null          // a small drawing of the fan curve
    property bool choice: true        // false: it only shows, nothing to click

    Layout.fillWidth: true
    Layout.preferredWidth: 1
    Layout.minimumWidth: 0
    Layout.alignment: Qt.AlignTop
    implicitHeight: column.implicitHeight + 28
    padding: 14
    focusPolicy: choice ? Qt.StrongFocus : Qt.NoFocus
    hoverEnabled: choice
    Accessible.name: heading
    Accessible.role: Accessible.RadioButton
    Accessible.checkable: true
    Accessible.checked: active
    Keys.onReturnPressed: click()
    background: Rectangle {
        radius: 10 * theme.round
        color: tile.active ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, .08) : tile.hovered && tile.enabled ? theme.button : "transparent"
        border.color: tile.active ? theme.accent : theme.line
        FocusRing { corner: 10; shown: tile.visualFocus }
    }
    contentItem: ColumnLayout {
        id: column
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Glyph { visible: tile.glyph !== ""; name: tile.glyph; color: tile.active ? theme.accent : theme.dim }
            Heading { text: tile.heading; font.pixelSize: 15 }
            Badge { visible: tile.active; text: tile.activeLabel; tone: "good" }
            Item { Layout.fillWidth: true }
        }
        Words { text: tile.body; visible: text !== ""; color: theme.body; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone; font.pixelSize: 13 }
        Words { text: "+ " + tile.plus; visible: tile.plus !== ""; color: theme.good; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone; font.pixelSize: 12 }
        Words { text: "– " + tile.minus; visible: tile.minus !== ""; color: theme.warning; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone; font.pixelSize: 12 }
        Words { text: tile.values; visible: text !== ""; color: theme.dim; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone; font.pixelSize: 12 }
        FanCurve {
            visible: tile.curve !== null && tile.curve !== undefined
            mini: true
            points: tile.curve || []
            Layout.fillWidth: true
            Layout.preferredHeight: 50
        }
    }
    HoverHandler { cursorShape: tile.choice ? Qt.PointingHandCursor : Qt.ArrowCursor }
}
