import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: control
    property string glyph
    property bool primary: false
    property bool flat: false
    property bool danger: false      // it takes something away
    property bool busy: false
    property bool large: false
    property string badge            // T3 instead of an icon
    property color ink: danger ? theme.background : primary ? theme.accentForeground : flat ? theme.body : theme.foreground
    property string hint

    implicitHeight: 28
    // From the label's own width, never the shortened one.
    readonly property real iconRoom: (busy ? 14 : glyph !== "" ? (implicitHeight >= 34 ? 16 : 14) : badge !== "" ? 15 : 0)
    readonly property real gap: text !== "" && iconRoom > 0 ? (implicitHeight >= 40 ? 10 : 8) : 0
    implicitWidth: Math.ceil(iconRoom + gap + (text !== "" ? words.implicitWidth : 0)) + leftPadding + rightPadding
    readonly property real side: text ? (implicitHeight >= 40 ? 18 : implicitHeight >= 34 ? 13 : 10) : (implicitHeight - 16) / 2
    property real tail: 0 // room after the label, for an arrow
    leftPadding: side + (window.mirrored ? tail : 0)
    rightPadding: side + (window.mirrored ? 0 : tail)
    font.pixelSize: implicitHeight >= 40 ? 15 : 14
    font.weight: Font.Medium
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    opacity: enabled || busy ? 1 : .45
    Accessible.name: text || hint
    Accessible.role: Accessible.Button
    Keys.onReturnPressed: click()
    Keys.onEnterPressed: click()

    background: Rectangle {
        radius: (control.implicitHeight >= 40 ? 8 : 6) * theme.round
        color: control.danger ? (control.down ? Qt.darker(theme.bad, 1.15) : control.hovered ? Qt.lighter(theme.bad, 1.06) : theme.bad)
             : control.primary ? (control.down ? Qt.darker(theme.accent, 1.15) : control.hovered ? Qt.lighter(theme.accent, 1.06) : theme.accent)
             : control.flat ? (control.down || control.hovered ? theme.button : "transparent")
             : control.down ? theme.outline : control.hovered ? theme.buttonHover : theme.button
        FocusRing { corner: parent.radius; shown: control.visualFocus }
    }
    contentItem: Item {
        Row {
            id: row
            anchors.centerIn: parent
            spacing: control.implicitHeight >= 40 ? 10 : 8
            Item {
                visible: control.busy
                width: 14; height: 14
                anchors.verticalCenter: parent.verticalCenter
                Glyph {
                    name: "refresh"; size: 14; color: control.ink
                    RotationAnimator on rotation { running: control.busy && control.visible && !window.reducedMotion; from: 0; to: 360; duration: 1100; loops: Animation.Infinite }
                }
            }
            Glyph {
                visible: control.glyph !== "" && !control.busy
                name: control.glyph; color: control.ink
                size: control.implicitHeight >= 34 ? 16 : 14
                anchors.verticalCenter: parent.verticalCenter
            }
            Words {
                visible: control.badge !== "" && !control.busy
                text: control.badge; color: theme.accent
                font.pixelSize: 12; font.weight: Font.Bold
                anchors.verticalCenter: parent.verticalCenter
            }
            Words {
                id: words
                visible: control.text !== ""
                text: control.text; color: control.ink; font: control.font
                width: Math.min(Math.ceil(implicitWidth), Math.max(0, control.availableWidth - control.iconRoom - control.gap))
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
    Tip { text: control.hint; shown: control.hovered && control.hint !== "" }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
