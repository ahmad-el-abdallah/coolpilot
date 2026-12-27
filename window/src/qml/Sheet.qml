import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T // Overlay, which Basic lacks in Qt 6.4
import QtQuick.Layouts

// The frame of every question the window asks. Escape takes the answer that changes nothing.
Popup {
    id: sheet
    property string title
    default property alias content: body.data
    property int sheetWidth: 600
    parent: T.Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)
    width: Math.min(sheetWidth, parent.width - 32)
    height: Math.min(implicitHeight, parent.height - 32)
    padding: 24
    modal: true
    focus: true
    visible: false
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    T.Overlay.modal: Rectangle { color: theme.light ? "#66202430" : "#b3050609" }
    background: Rectangle { color: theme.panel; border.color: theme.outline; radius: 10 * theme.round }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: window.reducedMotion ? 0 : 110 } }
    exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: window.reducedMotion ? 0 : 80 } }
    contentItem: Item {
        implicitHeight: body.implicitHeight
        LayoutMirroring.enabled: window.mirrored
        LayoutMirroring.childrenInherit: true
        Accessible.role: Accessible.Dialog
        Accessible.name: sheet.title
        Flickable {
            anchors.fill: parent
            contentHeight: body.implicitHeight
            contentWidth: width
            interactive: contentHeight > height
            clip: interactive
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroller {}
            ColumnLayout {
                id: body
                width: parent.width
                spacing: 14
                Heading { text: sheet.title; font.pixelSize: 18; visible: text !== ""; wrapMode: Text.Wrap; Layout.fillWidth: true }
            }
        }
    }
}
